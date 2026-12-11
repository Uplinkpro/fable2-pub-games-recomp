// fablepub - point and click on the game's XUI menus (see point_and_click.h).

#include "point_and_click.h"

#include "generated/default/fablepub_funcs.h"

#include "flash_pointer.h"
#include "virtual_pad.h"
#include "xui_tree.h"

#include <rex/logging/log_category.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fablepub::pnc {
namespace {

using xui::Class;
using xui::Load32;
using xui::Rect;
using xui::Transform;

constexpr float kLayoutWidth = 1280.0f;
constexpr float kLayoutHeight = 720.0f;
constexpr int kMaxNodes = 1000;
constexpr uint32_t kFocusUser0 = 0x82513A30;  // see xui_tree.cpp
constexpr uint32_t kUserShared = 255;

// UI thread -> guest thread.
struct Pending {
  std::mutex mutex;
  bool hover_moved = false;
  float hover_x = 0.0f;
  float hover_y = 0.0f;
  std::vector<std::pair<float, float>> clicks;
  int escapes = 0;
  bool slide_moved = false;  // only the latest slide position matters
  float slide_x = 0.0f;
  float slide_y = 0.0f;
};

Pending& GetPending() {
  static Pending pending;
  return pending;
}

struct Target {
  uint32_t handle = 0;
  uint32_t data = 0;  // the element data block
  Transform world;    // the control's full transform, view included
  Rect rect;
  uint32_t prompt = 0;  // the pad button of an on-screen prompt; 0 for a control that takes focus
  bool slider = false;  // an XuiSlider: pressed and dragged, never pressed with A
  bool carousel = false;  // a list showing one item that left and right change (Controls)
  std::string id;
};

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

std::mutex g_lit_mutex;
LitPrompt g_lit;  // guarded by g_lit_mutex
// After a click puts the stats card away, more clicks wait until it is gone: a second B would
// leave the menu under it.
Clock::time_point g_card_closing;  // guest thread only
constexpr auto kCardCloseTime = 700ms;

// On-screen button prompts, by the id of the button's visual (Skin.xur).
uint32_t PromptButton(std::string_view visual) {
  static constexpr std::pair<std::string_view, uint32_t> kPrompts[] = {
      {"Button_A_Overlay", vpad::kA},      {"Button_B_Overlay", vpad::kB},
      {"Button_X_Overlay", vpad::kX},      {"Button_Y_Overlay", vpad::kY},
      {"Button_RightTrigger", vpad::kRightTrigger}, {"Button_LeftTrigger", vpad::kLeftTrigger},
      {"Button_LB", vpad::kLeftShoulder},  {"Button_RB", vpad::kRightShoulder},
      {"Button_Back", vpad::kBack},        {"Button_StartGame", vpad::kStart},
      {"Button_Start", vpad::kStart},      {"Button_RIGHT", vpad::kDpadRight},
      {"Button_A", vpad::kA},              {"Button_B", vpad::kB}};
  for (const auto& [prefix, button] : kPrompts) {
    if (visual.starts_with(prefix)) return button;
  }
  return 0;
}

bool IsInteractive(const uint8_t* base, uint32_t handle) {
  return xui::IsA(base, handle, Class::kButton) || xui::IsA(base, handle, Class::kCheckbox) ||
         xui::IsA(base, handle, Class::kListItem) || xui::IsA(base, handle, Class::kEdit);
}

void Unite(Rect& into, const Rect& r, bool& any) {
  if (!any) {
    into = r;
    any = true;
    return;
  }
  into.left = std::min(into.left, r.left);
  into.top = std::min(into.top, r.top);
  into.right = std::max(into.right, r.right);
  into.bottom = std::max(into.bottom, r.bottom);
}

// The union of a control's visible pictures (or, for a prompt, everything it shows), which is what
// the player sees; the control's own bounds often stick out past it or fall short of it.
void VisibleBounds(const uint8_t* base, uint32_t data, const Transform& parent, bool with_text,
                   Rect& bounds, bool& any, int& budget) {
  for (; data && budget > 0; data = Load32(base, data + xui::elem::kNext), --budget) {
    if (!(Load32(base, data + xui::elem::kFlags) & xui::elem::kFlagShown)) continue;
    const Transform world = parent * xui::LocalTransform(base, data);
    const uint32_t handle = xui::Handle(base, data);
    if (xui::IsA(base, handle, Class::kImage) || (with_text && xui::IsA(base, handle, Class::kText))) {
      Unite(bounds, xui::ScreenRect(base, data, world), any);
    }
    VisibleBounds(base, Load32(base, data + xui::elem::kFirstChild), world, with_text, bounds, any,
                  budget);
  }
}

// A button prompt's picture and label (the Button_X_Overlay visuals: an image, and a text
// presenter whose id starts with "text_"). XUI draws the picture at its own size from the image
// element's corner, and the label from the presenter's corner at the prompts' font size.
bool PromptParts(const uint8_t* base, uint32_t control_data, const Transform& control_world,
                 LitPrompt& out) {
  bool icon = false, text = false;
  int budget = 32;
  auto walk = [&](auto&& self, uint32_t data, const Transform& parent) -> void {
    for (; data && budget > 0; data = Load32(base, data + xui::elem::kNext), --budget) {
      if (!(Load32(base, data + xui::elem::kFlags) & xui::elem::kFlagShown)) continue;
      const Transform world = parent * xui::LocalTransform(base, data);
      const Rect r = xui::ScreenRect(base, data, world);
      if (!icon && xui::IsA(base, xui::Handle(base, data), Class::kImage)) {
        out.icon[0] = r.left;
        out.icon[1] = r.top;
        out.icon[2] = r.right;
        out.icon[3] = r.bottom;
        out.icon_scale = world.a;
        icon = true;
      } else if (!text && xui::Id(base, data).starts_with("text_")) {
        out.text[0] = r.left;
        out.text[1] = r.top;
        out.text[2] = r.right;
        out.text[3] = r.bottom;
        out.text_scale = world.a;
        text = true;
      }
      self(self, Load32(base, data + xui::elem::kFirstChild), world);
    }
  };
  walk(walk, Load32(base, control_data + xui::elem::kFirstChild), control_world);
  return icon && text;
}

// How far a prompt's label reaches: its presenter is far wider than the word, so take about half
// an em a character (the prompts' font is 32 scene units), within the presenter.
float LabelWidth(const std::string& label, const LitPrompt& parts) {
  size_t chars = 0;
  for (const char c : label) chars += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
  const float width = static_cast<float>(chars) * 0.5f * 32.0f * parts.text_scale;
  return std::min(width, parts.text[2] - parts.text[0]);
}

void Collect(const uint8_t* base, uint32_t data, const Transform& parent,
             std::vector<Target>& out, int& budget) {
  for (; data && budget > 0; data = Load32(base, data + xui::elem::kNext), --budget) {
    const uint32_t flags = Load32(base, data + xui::elem::kFlags);
    if (!(flags & xui::elem::kFlagShown)) continue;  // hidden, with everything inside it
    const Transform world = parent * xui::LocalTransform(base, data);
    const uint32_t handle = xui::Handle(base, data);
    // A list that shows one item at a time across a wide strip is a carousel (Controls' game
    // list, "< Fortune's Tower >"): its halves step it left and right.
    if (xui::IsA(base, handle, Class::kList) || xui::IsA(base, handle, Class::kCommonList)) {
      int shown_items = 0;
      int items_budget = 64;
      for (uint32_t c = Load32(base, data + xui::elem::kFirstChild); c && items_budget > 0;
           c = Load32(base, c + xui::elem::kNext), --items_budget) {
        if ((Load32(base, c + xui::elem::kFlags) & xui::elem::kFlagShown) &&
            IsInteractive(base, xui::Handle(base, c))) {
          ++shown_items;
        }
      }
      const Rect r = xui::ScreenRect(base, data, world);
      if (shown_items == 1 && r.right - r.left > 2.0f * (r.bottom - r.top)) {
        Target t;
        t.handle = handle;
        t.data = data;
        t.world = world;
        t.carousel = true;
        t.id = xui::Id(base, data);
        t.rect = r;
        out.push_back(std::move(t));
        continue;
      }
    }
    // Sliders are plain controls drawn by an XuiSlider visual (the Settings volumes).
    const bool slider =
        xui::IsA(base, handle, Class::kControl) &&
        xui::Id(base, Load32(base, data + xui::elem::kFirstChild)).starts_with("XuiSlider");
    if (IsInteractive(base, handle) || slider) {
      if (flags & xui::elem::kFlagDisabled) continue;
      const uint32_t visual = Load32(base, data + xui::elem::kFirstChild);
      const std::string visual_id = xui::Id(base, visual);
      if (visual_id.starts_with("XuiButtonOffscreen")) continue;  // input catchers, never shown
      Target t;
      t.handle = handle;
      t.data = data;
      t.world = world;
      t.slider = slider;
      t.prompt = slider ? 0 : PromptButton(visual_id);
      t.id = xui::Id(base, data);
      t.rect = xui::ScreenRect(base, data, world);
      bool any = false;
      Rect shown;
      int inner_budget = 64;
      VisibleBounds(base, visual, world, t.prompt != 0, shown, any, inner_budget);
      if (any) {
        if (t.prompt) {
          t.rect = shown;
        } else {
          bool unused = true;
          Unite(t.rect, shown, unused);
        }
      }
      // A prompt answers on its label as well as its button picture.
      LitPrompt parts;
      if (t.prompt && PromptParts(base, data, world, parts)) {
        const float width = LabelWidth(xui::ControlText(base, handle), parts);
        if (width > 0.0f) {
          bool keep = true;
          Unite(t.rect, Rect{parts.text[0], parts.text[1], parts.text[0] + width, parts.text[3]},
                keep);
        }
      }
      // Only what is on screen can be pointed at.
      if (t.rect.right <= 0.0f || t.rect.bottom <= 0.0f || t.rect.left >= kLayoutWidth ||
          t.rect.top >= kLayoutHeight) {
        continue;
      }
      out.push_back(std::move(t));
      continue;  // controls do not nest
    }
    Collect(base, Load32(base, data + xui::elem::kFirstChild), world, out, budget);
  }
}

// The interactive scene: the nearest scene holding the focused element, with its full transform.
uint32_t FocusedScene(const uint8_t* base, Transform& world) {
  uint32_t data = xui::ElementData(base, xui::FocusHandle(base, 0));
  if (!data) return 0;
  uint32_t scene = 0;
  for (int i = 0; data && i < 64; ++i, data = Load32(base, data + xui::elem::kParent)) {
    if (!scene && xui::IsA(base, xui::Handle(base, data), Class::kScene)) scene = data;
  }
  if (!scene) return 0;
  // The scene's transform: its own and its ancestors', under the view transform.
  std::vector<uint32_t> chain;
  for (uint32_t d = scene; d && chain.size() < 64; d = Load32(base, d + xui::elem::kParent)) {
    chain.push_back(d);
  }
  world = xui::ViewTransform();
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    world = world * xui::LocalTransform(base, *it);
  }
  return scene;
}

std::vector<Target> CollectTargets(const uint8_t* base) {
  std::vector<Target> targets;
  Transform world;
  const uint32_t scene = FocusedScene(base, world);
  if (!scene) return targets;
  int budget = kMaxNodes;
  Collect(base, Load32(base, scene + xui::elem::kFirstChild), world, targets, budget);
  return targets;
}

// The target under a point; when rectangles overlap, the one whose centre is nearest.
const Target* HitTest(const std::vector<Target>& targets, float x, float y) {
  const Target* best = nullptr;
  float best_distance = 0.0f;
  for (const Target& t : targets) {
    if (!t.rect.Contains(x, y)) continue;
    const float dx = x - (t.rect.left + t.rect.right) * 0.5f;
    const float dy = y - (t.rect.top + t.rect.bottom) * 0.5f;
    const float distance = dx * dx + dy * dy;
    if (!best || distance < best_distance) {
      best = &t;
      best_distance = distance;
    }
  }
  return best;
}

// Calls a guest function with up to three arguments and restores every register afterwards.
uint32_t CallGuest(PPCContext& ctx, u8* base, PPCFunc* fn, uint32_t r3, uint32_t r4,
                   uint32_t r5) {
  const PPCContext saved = ctx;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  fn(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

// Moves focus the way XUI's own navigation does (sub_820E8B18), on the focus slot the screen
// uses: user 0's on some screens, the shared one on others.
void Focus(PPCContext& ctx, u8* base, const Target& target) {
  if (xui::FocusHandle(base, 0) == target.handle) return;
  const uint32_t user = Load32(base, kFocusUser0) ? 0 : kUserShared;
  CallGuest(ctx, base, sub_820E8B18, target.handle, user, 0);
}

// The stats card's Back prompt, lit over the dimmed menu while the card is up. A few times a
// second: the card and the menu under it stay put while it shows.
void UpdateLitPrompt(PPCContext& ctx, u8* base) {
  static Clock::time_point last;
  const auto now = Clock::now();
  if (now - last < 100ms) return;
  last = now;
  LitPrompt next;
  if (flash_pointer::StatsCardOpen(ctx, base)) {
    for (const Target& t : CollectTargets(base)) {
      if (t.prompt != vpad::kB || !PromptParts(base, t.data, t.world, next)) continue;
      next.label = xui::ControlText(base, t.handle);
      next.button = t.prompt;
      next.shown = !next.label.empty();
      break;
    }
  }
  std::lock_guard lock(g_lit_mutex);
  if (next.shown != g_lit.shown) {
    REXLOG_INFO("[pointer] stats card {}{}", next.shown ? "up, lit prompt '" : "away",
                next.shown ? next.label + "'" : std::string());
  }
  next.hot = next.shown && g_lit.hot;
  g_lit = std::move(next);
}

// Under the lit prompt: its picture and about as far right as its label reaches (the label's
// element is much wider than the word).
// --- XUI sliders ----------------------------------------------------------------------------------
// An XuiSlider moves a step at a time with left and right, and its scene applies each change (the
// volumes). A press or drag sets a goal on its bar, and the knob is walked there with those same
// steps, one each time the last has shown, so the scene sees what a pad would do.

std::mutex g_slider_mutex;
std::vector<Rect> g_slider_rects;  // the sliders on screen, for the pointer layer; guarded

struct XuiSlide {
  uint32_t handle = 0;  // the slider being walked, 0 when none
  float goal = 0.0f;    // where on its bar the knob should be, 0 to 1
  float last = -1.0f;   // where the knob was at the last step
  float step = 0.0f;    // how far a step moves it, once seen
  int stuck = 0;        // steps that moved nothing: the end of the bar
  Clock::time_point next;
};
XuiSlide g_slide;  // guest thread only
constexpr auto kSlideStepTime = 90ms;

// The slider's bar and knob (GraphicBar, and barTracker inside SliderBody).
bool SliderParts(const uint8_t* base, const Target& t, Rect& bar, Rect& knob) {
  bool has_bar = false, has_knob = false;
  int budget = 48;
  auto walk = [&](auto&& self, uint32_t data, const Transform& parent) -> void {
    for (; data && budget > 0; data = Load32(base, data + xui::elem::kNext), --budget) {
      const Transform world = parent * xui::LocalTransform(base, data);
      const std::string id = xui::Id(base, data);
      if (id == "GraphicBar") {
        bar = xui::ScreenRect(base, data, world);
        has_bar = true;
      } else if (id == "barTracker") {
        knob = xui::ScreenRect(base, data, world);
        has_knob = true;
      }
      self(self, Load32(base, data + xui::elem::kFirstChild), world);
    }
  };
  walk(walk, Load32(base, t.data + xui::elem::kFirstChild), t.world);
  return has_bar && has_knob && bar.right > bar.left;
}

float KnobAt(const Rect& bar, const Rect& knob) {
  return std::clamp(((knob.left + knob.right) * 0.5f - bar.left) / (bar.right - bar.left), 0.0f,
                    1.0f);
}

// Sets a slider's goal from a layout x: its knob's middle goes under the pointer.
void SlideTo(PPCContext& ctx, u8* base, const Target& t, float x) {
  Rect bar, knob;
  if (!SliderParts(base, t, bar, knob)) return;
  Focus(ctx, base, t);
  const float goal = std::clamp((x - bar.left) / (bar.right - bar.left), 0.0f, 1.0f);
  if (g_slide.handle != t.handle) {
    g_slide = {};
    g_slide.handle = t.handle;
    REXLOG_INFO("[pointer] slide '{}' to {:.2f}", t.id, goal);
  }
  if (goal != g_slide.goal) g_slide.stuck = 0;
  g_slide.goal = goal;
}

// The slider under a press or drag: the one whose band holds y, else the nearest.
bool SlideXui(PPCContext& ctx, u8* base, const std::vector<Target>& targets, float x, float y) {
  const Target* best = nullptr;
  float best_distance = 0.0f;
  for (const Target& t : targets) {
    if (!t.slider) continue;
    const float distance = std::abs((t.rect.top + t.rect.bottom) * 0.5f - y);
    if (!best || distance < best_distance) {
      best = &t;
      best_distance = distance;
    }
  }
  if (!best) return false;
  SlideTo(ctx, base, *best, x);
  return true;
}

// One step toward the goal, when the last one has shown.
void TickSlide(PPCContext& ctx, u8* base) {
  if (!g_slide.handle || Clock::now() < g_slide.next) return;
  const std::vector<Target> targets = CollectTargets(base);
  const auto it = std::find_if(targets.begin(), targets.end(),
                               [](const Target& t) { return t.handle == g_slide.handle; });
  Rect bar, knob;
  if (it == targets.end() || !SliderParts(base, *it, bar, knob)) {
    g_slide = {};
    return;
  }
  const float at = KnobAt(bar, knob);
  if (g_slide.last >= 0.0f) {
    const float moved = std::abs(at - g_slide.last);
    if (moved < 0.002f) {
      if (++g_slide.stuck >= 2) {  // at an end of the bar
        g_slide = {};
        return;
      }
    } else {
      g_slide.step = moved;
      g_slide.stuck = 0;
    }
  }
  const float tolerance = g_slide.step > 0.0f ? g_slide.step * 0.5f : 0.02f;
  if (std::abs(g_slide.goal - at) <= tolerance) {
    g_slide = {};
    return;
  }
  if (xui::FocusHandle(base, 0) != it->handle) Focus(ctx, base, *it);
  vpad::Tap(vpad::Lane::kPointerSteps, g_slide.goal > at ? vpad::kDpadRight : vpad::kDpadLeft,
            vpad::kKeystrokes);
  g_slide.last = at;
  g_slide.next = Clock::now() + kSlideStepTime;
}

// Whether the focused scene has menu items of its own: an XUI menu over a Flash screen (the
// pause menu over a table) holds the input. Also publishes where its sliders are. A few times a
// second.
void UpdateMenuOver(const u8* base) {
  static Clock::time_point last;
  const auto now = Clock::now();
  if (now - last < 100ms) return;
  last = now;
  const std::vector<Target> targets = CollectTargets(base);
  flash_pointer::SetMenuOver(
      std::any_of(targets.begin(), targets.end(), [](const Target& t) { return !t.prompt; }));
  std::vector<Rect> sliders;
  for (const Target& t : targets) {
    if (t.slider) sliders.push_back(t.rect);
  }
  std::lock_guard lock(g_slider_mutex);
  g_slider_rects = std::move(sliders);
}

bool OverLitPrompt(float x, float y) {
  std::lock_guard lock(g_lit_mutex);
  if (!g_lit.shown) return false;
  const float label = LabelWidth(g_lit.label, g_lit);
  const float x0 = std::min(g_lit.icon[0], g_lit.text[0]) - 4.0f;
  const float y0 = std::min(g_lit.icon[1], g_lit.text[1]) - 4.0f;
  const float x1 = std::max(g_lit.icon[2], g_lit.text[0] + label) + 4.0f;
  const float y1 = std::max(g_lit.icon[3], g_lit.text[3]) + 4.0f;
  return x >= x0 && x < x1 && y >= y0 && y < y1;
}

void RunFrame(PPCContext& ctx, u8* base) {
  bool hover_moved, slide_moved;
  float hover_x, hover_y, slide_x, slide_y;
  std::vector<std::pair<float, float>> clicks;
  int escapes;
  {
    Pending& p = GetPending();
    std::lock_guard lock(p.mutex);
    hover_moved = std::exchange(p.hover_moved, false);
    hover_x = p.hover_x;
    hover_y = p.hover_y;
    slide_moved = std::exchange(p.slide_moved, false);
    slide_x = p.slide_x;
    slide_y = p.slide_y;
    clicks.swap(p.clicks);
    escapes = std::exchange(p.escapes, 0);
  }
  UpdateMenuOver(base);
  flash_pointer::Tick(ctx, base);
  UpdateLitPrompt(ctx, base);
  if (slide_moved && !SlideXui(ctx, base, CollectTargets(base), slide_x, slide_y)) {
    flash_pointer::Slide(ctx, base, slide_x, slide_y);
  }
  TickSlide(ctx, base);
  for (; escapes > 0; --escapes) flash_pointer::Escape(ctx, base);
  if (!hover_moved && clicks.empty()) return;
  // A stats card over the menu: the menu under it waits, and any click puts the card away, as B
  // or letting go of the held trigger would.
  if (flash_pointer::StatsCardOpen(ctx, base)) {
    if (hover_moved) {
      const bool hot = OverLitPrompt(hover_x, hover_y);
      std::lock_guard lock(g_lit_mutex);
      g_lit.hot = hot;
    }
    if (clicks.empty()) return;
    const auto [x, y] = clicks.front();
    if (flash_pointer::ReleaseHeldPrompt()) return;
    if (Clock::now() - g_card_closing < kCardCloseTime) return;
    g_card_closing = Clock::now();
    vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kB);
    REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): put the stats card away (B)", x, y);
    return;
  }
  const std::vector<Target> targets = CollectTargets(base);
  // A scene with menu items of its own is driven by XUI; one with only button prompts (the card
  // grids, the games) is driven by its Flash movie.
  const bool xui_menu =
      std::any_of(targets.begin(), targets.end(), [](const Target& t) { return !t.prompt; });
  if (hover_moved) {
    const Target* t = HitTest(targets, hover_x, hover_y);
    if (t && !t->prompt) {
      Focus(ctx, base, *t);
    } else if (!t && !xui_menu) {
      flash_pointer::Hover(ctx, base, hover_x, hover_y);
    }
  }
  for (const auto& [x, y] : clicks) {
    // A held trigger prompt ("Stats") lets go on the next click, which does nothing else.
    if (flash_pointer::ReleaseHeldPrompt()) continue;
    const Target* t = HitTest(targets, x, y);
    if (t && t->prompt) {
      flash_pointer::PressPrompt(t->prompt);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): prompt '{}'", x, y, t->id);
    } else if (t && t->slider) {
      SlideTo(ctx, base, *t, x);  // A would answer the dialog's own default (Confirm)
    } else if (t && t->carousel) {
      Focus(ctx, base, *t);
      const bool right = x >= (t->rect.left + t->rect.right) * 0.5f;
      vpad::Tap(vpad::Lane::kPointerPrimary, right ? vpad::kDpadRight : vpad::kDpadLeft,
                vpad::kKeystrokes);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): '{}' {}", x, y, t->id,
                  right ? "right" : "left");
    } else if (t) {
      Focus(ctx, base, *t);
      vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA, vpad::kKeystrokes);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): '{}'", x, y, t->id);
    } else if (xui_menu) {
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): nothing there", x, y);
    } else if (flash_pointer::Click(ctx, base, x, y) == flash_pointer::ClickResult::kNoAdapter) {
      // Nothing on this screen can be pointed at yet (title screens, the games): a click is A.
      vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): A (nothing to point at)", x, y);
    }
  }
}

}  // namespace

LitPrompt GetLitPrompt() {
  std::lock_guard lock(g_lit_mutex);
  return g_lit;
}

bool SliderAt(float x, float y) {
  std::lock_guard lock(g_slider_mutex);
  return std::any_of(g_slider_rects.begin(), g_slider_rects.end(),
                     [&](const Rect& r) { return r.Contains(x, y); });
}

void Hover(float x, float y) {
  Pending& p = GetPending();
  std::lock_guard lock(p.mutex);
  p.hover_moved = true;
  p.hover_x = x;
  p.hover_y = y;
}

void Click(float x, float y) {
  Pending& p = GetPending();
  std::lock_guard lock(p.mutex);
  if (p.clicks.size() < 8) p.clicks.emplace_back(x, y);
}

void Escape() {
  Pending& p = GetPending();
  std::lock_guard lock(p.mutex);
  if (p.escapes < 2) ++p.escapes;
}

void Slide(float x, float y) {
  Pending& p = GetPending();
  std::lock_guard lock(p.mutex);
  p.slide_moved = true;
  p.slide_x = x;
  p.slide_y = y;
}

}  // namespace fablepub::pnc

// The XUI input pump: reads every pad keystroke and hands it to XuiProcessInput. Hovers and
// clicks are applied first, so a click's A press reaches the element it focused.
REX_HOOK_RAW(sub_820BC068) {
  fablepub::pnc::RunFrame(ctx, base);
  __imp__sub_820BC068(ctx, base);
}
