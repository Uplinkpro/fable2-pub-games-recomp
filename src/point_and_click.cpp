// fablepub - point and click on the game's XUI menus (see point_and_click.h).

#include "point_and_click.h"

#include "generated/default/fablepub_funcs.h"

#include "flash_pointer.h"
#include "virtual_pad.h"
#include "xui_tree.h"

#include <rex/logging/log_category.h>

#include <algorithm>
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
};

Pending& GetPending() {
  static Pending pending;
  return pending;
}

struct Target {
  uint32_t handle = 0;
  Rect rect;
  uint32_t prompt = 0;  // the pad button of an on-screen prompt; 0 for a control that takes focus
  std::string id;
};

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

void Collect(const uint8_t* base, uint32_t data, const Transform& parent,
             std::vector<Target>& out, int& budget) {
  for (; data && budget > 0; data = Load32(base, data + xui::elem::kNext), --budget) {
    const uint32_t flags = Load32(base, data + xui::elem::kFlags);
    if (!(flags & xui::elem::kFlagShown)) continue;  // hidden, with everything inside it
    const Transform world = parent * xui::LocalTransform(base, data);
    const uint32_t handle = xui::Handle(base, data);
    if (IsInteractive(base, handle)) {
      if (flags & xui::elem::kFlagDisabled) continue;
      const uint32_t visual = Load32(base, data + xui::elem::kFirstChild);
      const std::string visual_id = xui::Id(base, visual);
      if (visual_id.starts_with("XuiButtonOffscreen")) continue;  // input catchers, never shown
      Target t;
      t.handle = handle;
      t.prompt = PromptButton(visual_id);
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

void RunFrame(PPCContext& ctx, u8* base) {
  bool hover_moved;
  float hover_x, hover_y;
  std::vector<std::pair<float, float>> clicks;
  int escapes;
  {
    Pending& p = GetPending();
    std::lock_guard lock(p.mutex);
    hover_moved = std::exchange(p.hover_moved, false);
    hover_x = p.hover_x;
    hover_y = p.hover_y;
    clicks.swap(p.clicks);
    escapes = std::exchange(p.escapes, 0);
  }
  flash_pointer::Tick(ctx, base);
  for (; escapes > 0; --escapes) flash_pointer::Escape(ctx, base);
  if (!hover_moved && clicks.empty()) return;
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
    const Target* t = HitTest(targets, x, y);
    if (t && t->prompt) {
      vpad::Tap(vpad::Lane::kPointerPrimary, t->prompt);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): prompt '{}'", x, y, t->id);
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

}  // namespace fablepub::pnc

// The XUI input pump: reads every pad keystroke and hands it to XuiProcessInput. Hovers and
// clicks are applied first, so a click's A press reaches the element it focused.
REX_HOOK_RAW(sub_820BC068) {
  fablepub::pnc::RunFrame(ctx, base);
  __imp__sub_820BC068(ctx, base);
}
