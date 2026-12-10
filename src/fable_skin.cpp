// fablepub - the Fable skin for every runtime screen (fable_ui.h).
//
// The runtime draws its screens with ImGui: prompts and message boxes, the achievements list and
// toast, settings, console and the debug overlay. Three things dress all of them in the game's own
// look without changing the runtime:
//
//  - A theme. Ink on parchment, the game's typeface (Maiandra GD), roomier metrics, and text baked
//    at the screen's real density: ImGui bakes glyphs at io.DisplayFramebufferScale, which the
//    runtime leaves at 1, so its text was rasterized for 1280x720 and stretched to the window.
//  - Marker colours. The window, popup, title bar, button and separator slots get colours nothing
//    else uses (pure green with a small red index).
//  - A pass just before ImGui renders (a context hook, RenderPre). It finds what each window drew
//    in the marker colours, hides it, and puts the game's art in its place, underneath the window's
//    own content (spliced at the front of the window's draw list): parchment for windows and
//    popups, the main menu's bars for buttons (their labels turn cream, as on the menu), the
//    heading flourish under title bars, dividers for separators, and gold frames around icons.
//
// The art and typeface come from the player's copy of the game (fable_art.cpp).

#include "fable_ui.h"
#include "fable_ui_internal.h"

#include "flash_pointer.h"
#include "point_and_click.h"
#include "pointer_input.h"
#include "virtual_pad.h"

#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ui/style.h>
#include <rex/ui/ui_system.h>

#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string_view>
#include <vector>

namespace fablepub::fable_ui {
namespace {

using rex::ui::Color;

std::atomic<bool> g_ready{false};
std::atomic<bool> g_modal{false};
rex::ui::IUISystem* g_ui = nullptr;
rex::hid::IInputSystem* g_input = nullptr;
rex::kernel::TitleRuntime* g_title = nullptr;

class ContextScope {
 public:
  explicit ContextScope(ImGuiContext* context) : previous_(ImGui::GetCurrentContext()) {
    ImGui::SetCurrentContext(context);
  }
  ~ContextScope() { ImGui::SetCurrentContext(previous_); }
  ContextScope(const ContextScope&) = delete;
  ContextScope& operator=(const ContextScope&) = delete;

 private:
  ImGuiContext* previous_;
};

// --- Marker colours -------------------------------------------------------------------------------

enum class Mark : uint8_t {
  kNone,
  kWindow,
  kPopup,
  kTitle,
  kButton,
  kButtonLit,
  kButtonPressed,
  kSeparator,
  kBorder,
};
constexpr uint8_t kMarkGreen = 0xF7;
constexpr uint8_t kMarkBlue = 0x03;

Color MarkColor(Mark mark) {
  return Color::FromRGBA8(static_cast<uint8_t>(mark), kMarkGreen, kMarkBlue, 255);
}

Mark MarkOf(ImU32 col) {
  const auto r = static_cast<uint8_t>(col >> IM_COL32_R_SHIFT);
  const auto g = static_cast<uint8_t>(col >> IM_COL32_G_SHIFT);
  const auto b = static_cast<uint8_t>(col >> IM_COL32_B_SHIFT);
  if (g != kMarkGreen || b != kMarkBlue || r == 0 || r > static_cast<uint8_t>(Mark::kBorder)) {
    return Mark::kNone;
  }
  return static_cast<Mark>(r);
}

// --- Theme ----------------------------------------------------------------------------------------

Color Rgb(uint32_t rrggbb, float alpha = 1.0f) { return Color::FromRGB8(rrggbb, alpha); }

void ApplyTheme(rex::ui::IUISystem& ui) {
  rex::ui::Style& style = ui.GetStyle();
  const Color ink = Rgb(0x2B1A0E);
  const Color gold = Rgb(0xC9972F);
  const Color clear = Color::FromRGBA(0, 0, 0, 0);

  rex::ui::Palette& p = style.palette;
  p.accent = MarkColor(Mark::kButton);
  p.button_alpha = 1.0f;
  p.accent_hovered = MarkColor(Mark::kButtonLit);
  p.accent_active = MarkColor(Mark::kButtonPressed);
  p.panel = MarkColor(Mark::kWindow);
  p.panel_popup = MarkColor(Mark::kPopup);
  p.text = ink;
  p.text_muted = ink.WithAlpha(0.6f);
  p.text_disabled = Rgb(0x806850);
  // Frame and child borders: ink, except around buttons, where the skin pass drops them.
  p.border = MarkColor(Mark::kBorder);
  p.success = Rgb(0x2E6B1F);
  p.warning = Rgb(0x9A5B00);
  p.error = Rgb(0x9B1C1C);
  p.info = Rgb(0x1F5D6B);
  p.highlight = Rgb(0x85561A);
  p.shadow = clear;
  p.overlay_dim = Rgb(0x0C0602, 0.55f);

  rex::ui::ControlPalette& c = p.controls;
  c.frame = ink.WithAlpha(0.11f);
  c.frame_hovered = ink.WithAlpha(0.16f);
  c.frame_active = ink.WithAlpha(0.22f);
  c.title = c.title_active = c.title_collapsed = MarkColor(Mark::kTitle);
  c.menu_bar = clear;
  c.scrollbar = clear;
  c.scrollbar_grab = Rgb(0x6B4A2E, 0.45f);
  c.scrollbar_grab_hovered = Rgb(0x6B4A2E, 0.65f);
  c.scrollbar_grab_active = Rgb(0x6B4A2E, 0.8f);
  c.check_mark = Rgb(0x8B1A1A);
  c.slider_grab = Rgb(0xB07A22);
  c.slider_grab_active = Rgb(0x85561A);
  c.header = gold.WithAlpha(0.28f);
  c.header_hovered = gold.WithAlpha(0.42f);
  c.header_active = Rgb(0xB07A22, 0.55f);
  c.separator = c.separator_hovered = c.separator_active = MarkColor(Mark::kSeparator);
  c.resize_grip = ink.WithAlpha(0.15f);
  c.resize_grip_hovered = ink.WithAlpha(0.3f);
  c.resize_grip_active = ink.WithAlpha(0.45f);
  c.tab = gold.WithAlpha(0.25f);
  c.tab_hovered = gold.WithAlpha(0.45f);
  c.tab_active = gold.WithAlpha(0.4f);
  c.tab_unfocused = ink.WithAlpha(0.08f);
  c.tab_unfocused_active = gold.WithAlpha(0.3f);
  c.plot_lines = ink;
  c.plot_lines_hovered = Rgb(0x8B1A1A);
  c.plot_histogram = gold;
  c.plot_histogram_hovered = Rgb(0xB07A22);
  c.selection = gold.WithAlpha(0.35f);
  c.table_header = ink.WithAlpha(0.08f);
  c.table_border_strong = ink.WithAlpha(0.35f);
  c.table_border_light = ink.WithAlpha(0.18f);
  c.table_row = clear;
  c.table_row_alt = ink.WithAlpha(0.04f);
  c.text_link = Rgb(0x8B1A1A);
  c.tree_lines = ink.WithAlpha(0.3f);
  c.nav_cursor = Rgb(0x8B1A1A);
  c.nav_windowing_highlight = gold.WithAlpha(0.7f);
  c.nav_windowing_dim = Rgb(0x0C0602, 0.35f);

  rex::ui::Metrics& m = style.metrics;
  m.window_rounding = 0;
  m.rounding = 6;
  m.frame_rounding = 5;
  m.child_rounding = 4;
  m.popup_rounding = 0;
  m.grab_rounding = 4;
  m.border = 0;
  m.window_padding = {22, 18};
  m.item_spacing = {10, 7};
  m.frame_padding = {14, 6};
  m.icon_size = 56;
  m.row_rounding = 6;
  m.toast_rounding = 0;
  m.toast_padding = 26;
  m.toast_width = 420;
  m.toast_height = 96;
  m.toast_stack_height = 112;
  m.footer_height = 42;
  m.side_panel_width = 200;
  m.button_width = 160;
  m.value_width = 210;
  // Full strength: the parchment takes the window alpha the overlays ask for as its fade.
  m.window_alpha.overlay = 1.0f;
  m.window_alpha.panel = 1.0f;
  m.window_alpha.toast = 1.0f;
  m.window_alpha.hud = 1.0f;

  rex::ui::AchievementsStyle& a = style.achievements;
  a.unlocked_title = ink;
  a.unlocked_desc = Rgb(0x5C422C);
  a.locked_title = Rgb(0x75593C);
  a.locked_desc = Rgb(0x86705A);
  a.badge_gamerscore = Rgb(0x85561A);
  a.row_unlocked_bg = gold.WithAlpha(0.16f);
  a.header_text = ink;
  a.progress_bar = gold;
  a.unlocked_icon_tint = rex::ui::colors::kWhite;
  a.locked_icon_tint = Color::FromRGBA(0.55f, 0.5f, 0.45f, 0.85f);
  a.window_padding = {26, 22};
  a.item_spacing = {10, 8};

  style.toast.text = ink;
  style.toast.title = Rgb(0x8B1A1A);
  // trace, dev, debug, info, warn, error, critical: inks that read on parchment
  style.console.level = {{Rgb(0x958066), Rgb(0x6B3F7A), Rgb(0x1F5D6B), ink, Rgb(0x9A5B00),
                          Rgb(0x9B1C1C), Rgb(0xC0101A)}};
  style.console.completion_bg = Rgb(0xEADBB8, 0.98f);
  style.console.completion_highlight = gold.WithAlpha(0.4f);
  // The build stamp sits over the game itself, not on parchment.
  style.debug.muted_text = Rgb(0xEADBB8, 0.45f);
  style.settings.warning = Rgb(0x9A5B00);
  style.settings.lifecycle_hot_reload = Rgb(0x2E6B1F);
  style.settings.lifecycle_restart = Rgb(0x9A5B00);
  style.settings.lifecycle_init_only = Rgb(0x9B1C1C);
  style.settings.lifecycle_unknown = ink;

  // ImGui settings the runtime's palette and metrics do not cover (it leaves these alone).
  ImGuiStyle& s = ui.GetImGuiStyle();
  s.FontSizeBase = kTextSize;
  s._NextFrameFontSizeBase = kTextSize;
  s.WindowTitleAlign = ImVec2(0.5f, 0.5f);
  s.WindowMenuButtonPosition = ImGuiDir_None;
  s.FrameBorderSize = 1.0f;
  s.PopupBorderSize = 0.0f;
  s.ChildBorderSize = 1.0f;
  s.TabBorderSize = 0.0f;
  s.ScrollbarSize = 12.0f;
  s.GrabMinSize = 14.0f;
  s.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
  s.IndentSpacing = 18.0f;
  s.CellPadding = ImVec2(8.0f, 4.0f);
  s.SeparatorTextBorderSize = 2.0f;
}

// --- Art drawing ----------------------------------------------------------------------------------

struct Slice {
  float left, top, right, bottom;  // source pixels kept unstretched at the edges
};

// A 9-slice: the corners keep their shape (scaled by `scale`), the edges stretch one way and the
// middle both ways.
void NineSlice(ImDrawList& dl, const Image& image, ImVec2 a, ImVec2 b, Slice s, float scale,
               ImU32 tint) {
  if (!image || b.x <= a.x || b.y <= a.y) return;
  float l = s.left * scale, t = s.top * scale, r = s.right * scale, bt = s.bottom * scale;
  const float w = b.x - a.x, h = b.y - a.y;
  if (l + r > w) {
    const float k = w / (l + r);
    l *= k;
    r *= k;
  }
  if (t + bt > h) {
    const float k = h / (t + bt);
    t *= k;
    bt *= k;
  }
  const float xs[4] = {a.x, a.x + l, b.x - r, b.x};
  const float ys[4] = {a.y, a.y + t, b.y - bt, b.y};
  const float us[4] = {0.0f, s.left / image.width, 1.0f - s.right / image.width, 1.0f};
  const float vs[4] = {0.0f, s.top / image.height, 1.0f - s.bottom / image.height, 1.0f};
  const ImTextureRef ref = image.texture->GetTexRef();
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 3; ++x) {
      if (xs[x + 1] <= xs[x] || ys[y + 1] <= ys[y]) continue;
      dl.AddImage(ref, ImVec2(xs[x], ys[y]), ImVec2(xs[x + 1], ys[y + 1]), ImVec2(us[x], vs[y]),
                  ImVec2(us[x + 1], vs[y + 1]), tint);
    }
  }
}

struct PaperSpec {
  Art art;
  Slice slice;
  float reference;  // the panel size at which the corners draw at full scale
};

PaperSpec SpecOf(Paper paper) {
  switch (paper) {
    case Paper::kScrolled:
      return {Art::kPaperScrolled, {150, 150, 150, 150}, 520.0f};
    case Paper::kWide:
      return {Art::kPaperWide, {170, 150, 170, 150}, 540.0f};
    case Paper::kPlain:
    default:
      return {Art::kPaperPlain, {70, 60, 70, 60}, 300.0f};
  }
}

void Shadow(ImDrawList& dl, ImVec2 a, ImVec2 b, float alpha) {
  for (int i = 0; i < 4; ++i) {
    const float e = 2.0f + static_cast<float>(i) * 5.0f;
    dl.AddRectFilled(ImVec2(a.x - e, a.y - e + 8.0f), ImVec2(b.x + e, b.y + e + 8.0f),
                     IM_COL32(0, 0, 0, static_cast<int>(alpha * (44 - i * 9))), 10.0f + e);
  }
}

}  // namespace

void DrawImage(ImDrawList& dl, const Image& image, ImVec2 min, ImVec2 max, ImU32 tint) {
  if (!image) return;
  dl.AddImage(image.texture->GetTexRef(), min, max, ImVec2(0, 0), ImVec2(1, 1), tint);
}

void DrawPaper(ImDrawList& dl, ImVec2 min, ImVec2 max, Paper paper, float alpha) {
  if (alpha <= 0.0f) return;
  const PaperSpec spec = SpecOf(paper);
  const Image& image = GetArt(spec.art);
  const float size = std::min(max.x - min.x, max.y - min.y);
  // The torn edges overhang the window a little, as a sheet laid on the table would.
  const float out = std::clamp(size * 0.03f, 4.0f, 14.0f);
  const ImVec2 a(min.x - out, min.y - out), b(max.x + out, max.y + out);
  Shadow(dl, a, b, alpha);
  if (!image) {
    dl.AddRectFilled(a, b, Fade(IM_COL32(232, 214, 176, 255), alpha), 4.0f);
    return;
  }
  const float scale = std::clamp(size / spec.reference, 0.22f, 0.75f);
  NineSlice(dl, image, a, b, spec.slice, scale, Fade(IM_COL32_WHITE, alpha));
}

void DrawMenuBar(ImDrawList& dl, ImVec2 a, ImVec2 b, bool lit, bool pressed, float alpha) {
  const Image& image = GetArt(lit || pressed ? Art::kMenuBarLit : Art::kMenuBar);
  if (!image) {
    dl.AddRectFilled(a, b, Fade(IM_COL32(58, 42, 20, 255), alpha), 8.0f);
    return;
  }
  // The bar fills rows 5..70 of the art's 76 (the rest is glow). Its right end is rounded
  // (columns 348..392) and its left end is flat, so the left cap is the right one mirrored.
  const float bar = b.y - a.y;
  const float h = bar * 76.0f / 64.0f;
  const float y0 = (a.y + b.y - h) * 0.5f, y1 = y0 + h;
  const float w = b.x - a.x;
  const float cap = std::min(44.0f * h / 76.0f, w * 0.5f);
  const float u_cap0 = 348.0f / image.width, u_cap1 = 392.0f / image.width;
  const float u_mid0 = 140.0f / image.width, u_mid1 = 300.0f / image.width;
  const ImU32 tint = Fade(pressed ? IM_COL32(214, 196, 176, 255) : IM_COL32_WHITE, alpha);
  const ImTextureRef ref = image.texture->GetTexRef();
  dl.AddImage(ref, ImVec2(a.x, y0), ImVec2(a.x + cap, y1), ImVec2(u_cap1, 0), ImVec2(u_cap0, 1),
              tint);
  if (w > cap * 2.0f) {
    dl.AddImage(ref, ImVec2(a.x + cap, y0), ImVec2(b.x - cap, y1), ImVec2(u_mid0, 0),
                ImVec2(u_mid1, 1), tint);
  }
  dl.AddImage(ref, ImVec2(b.x - cap, y0), ImVec2(b.x, y1), ImVec2(u_cap0, 0), ImVec2(u_cap1, 1),
              tint);
}

void DrawOrnament(ImDrawList& dl, ImVec2 centre, float width, float alpha) {
  const Image& image = GetArt(Art::kTitleOrnament);
  if (!image) return;
  // The flourish spans columns 14..439 of the art.
  const float scale = width / (439.0f - 14.0f);
  const float w = image.width * scale, h = image.height * scale;
  dl.AddImage(image.texture->GetTexRef(), ImVec2(centre.x - w * 0.5f, centre.y - h * 0.5f),
              ImVec2(centre.x + w * 0.5f, centre.y + h * 0.5f), ImVec2(0, 0), ImVec2(1, 1),
              Fade(IM_COL32_WHITE, alpha));
}

void DrawLineBreak(ImDrawList& dl, ImVec2 min, ImVec2 max, float alpha) {
  // A rule pressed into the parchment: an ink line over a lighter one, tapering at both ends,
  // with a small lozenge in the middle on long rules.
  const float y = std::floor((min.y + max.y) * 0.5f) + 0.5f;
  const float x0 = min.x + 4.0f, x1 = max.x - 4.0f, mid = (x0 + x1) * 0.5f;
  if (x1 <= x0) return;
  const float taper = std::min(40.0f, (x1 - x0) * 0.25f);
  const ImU32 dark = Fade(IM_COL32(74, 50, 30, 255), alpha * 0.42f);
  const ImU32 clear_dark = dark & ~IM_COL32_A_MASK;
  const ImU32 light = Fade(IM_COL32(255, 246, 222, 255), alpha * 0.55f);
  const ImU32 clear_light = light & ~IM_COL32_A_MASK;
  dl.AddRectFilledMultiColor(ImVec2(x0, y - 0.5f), ImVec2(x0 + taper, y + 0.5f), clear_dark, dark,
                             dark, clear_dark);
  dl.AddRectFilled(ImVec2(x0 + taper, y - 0.5f), ImVec2(x1 - taper, y + 0.5f), dark);
  dl.AddRectFilledMultiColor(ImVec2(x1 - taper, y - 0.5f), ImVec2(x1, y + 0.5f), dark, clear_dark,
                             clear_dark, dark);
  dl.AddRectFilledMultiColor(ImVec2(x0, y + 0.5f), ImVec2(x0 + taper, y + 1.5f), clear_light, light,
                             light, clear_light);
  dl.AddRectFilled(ImVec2(x0 + taper, y + 0.5f), ImVec2(x1 - taper, y + 1.5f), light);
  dl.AddRectFilledMultiColor(ImVec2(x1 - taper, y + 0.5f), ImVec2(x1, y + 1.5f), light,
                             clear_light, clear_light, light);
  if (x1 - x0 > 160.0f) {
    const ImU32 gem = Fade(IM_COL32(133, 86, 18, 255), alpha * 0.75f);
    dl.AddQuadFilled(ImVec2(mid - 5.0f, y), ImVec2(mid, y - 3.5f), ImVec2(mid + 5.0f, y),
                     ImVec2(mid, y + 3.5f), gem);
  }
}

void DrawIconFrame(ImDrawList& dl, ImVec2 a, ImVec2 b, float alpha) {
  dl.AddRect(ImVec2(a.x - 3.5f, a.y - 3.5f), ImVec2(b.x + 3.5f, b.y + 3.5f),
             Fade(IM_COL32(52, 30, 10, 255), alpha * 0.55f), 4.0f, 0, 2.0f);
  dl.AddRect(ImVec2(a.x - 2.0f, a.y - 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f), Fade(ink::kGold, alpha),
             3.0f, 0, 2.5f);
  dl.AddRect(ImVec2(a.x - 0.5f, a.y - 0.5f), ImVec2(b.x + 0.5f, b.y + 0.5f),
             Fade(IM_COL32(255, 238, 176, 255), alpha * 0.45f), 2.0f, 0, 1.0f);
}

void DrawFocus(ImDrawList& dl, ImVec2 a, ImVec2 b, float alpha) {
  const Image& image = GetArt(Art::kRowFocus);
  if (!image) {
    dl.AddRect(a, b, Fade(ink::kGold, alpha), 8.0f, 0, 2.0f);
    return;
  }
  // The glowing outline fills columns 19..428 and rows 19..77 of the art's 450x104.
  const float out = 10.0f;
  NineSlice(dl, image, ImVec2(a.x - out, a.y - out), ImVec2(b.x + out, b.y + out),
            Slice{48, 40, 48, 40}, 0.6f, Fade(IM_COL32_WHITE, alpha));
}

namespace {

// --- The skin pass --------------------------------------------------------------------------------

enum class Kind { kSkip, kChild, kPanel, kWide, kPrompt, kToast, kPopup };

Kind KindOf(const ImGuiWindow& window) {
  const std::string_view name = window.Name ? window.Name : "";
  if (name.find("##fable") != std::string_view::npos) return Kind::kSkip;  // drawn by fable_ui
  if (window.Flags & ImGuiWindowFlags_ChildWindow) return Kind::kChild;
  if ((window.Flags & ImGuiWindowFlags_Modal) || name.find("###prompt") != std::string_view::npos) {
    return Kind::kPrompt;
  }
  if (name == "##ach_toast") return Kind::kToast;
  if (window.Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup)) return Kind::kPopup;
  // The achievements list gets the scrolled sheet; the busy tools (settings, console, debug) the
  // plain one, whose edges stay clear of their contents.
  if (name.starts_with("Achievements##")) return Kind::kWide;
  return Kind::kPanel;
}

struct Found {
  Mark mark;
  ImRect box;
  float alpha;
  int first, last;  // its vertices, [first, last)
};

bool IsButton(Mark mark) {
  return mark == Mark::kButton || mark == Mark::kButtonLit || mark == Mark::kButtonPressed;
}

// Appends `src` to the front (under everything) or the back (over everything) of `dst`. ImGui
// keeps every command's VtxOffset at 0 here (the renderer is not told it handles offsets), so the
// 16-bit indices address the whole vertex buffer and move by the vertices put in front.
void Splice(ImDrawList& dst, ImDrawList& src, bool front) {
  src._PopUnusedDrawCmd();
  const int nv = src.VtxBuffer.Size, ni = src.IdxBuffer.Size;
  if (nv == 0 || ni == 0 || dst.VtxBuffer.Size + nv >= 0xFFFF) return;
  const int old_v = dst.VtxBuffer.Size, old_i = dst.IdxBuffer.Size;
  dst._PopUnusedDrawCmd();
  dst.VtxBuffer.resize(old_v + nv);
  dst.IdxBuffer.resize(old_i + ni);
  ImVector<ImDrawCmd> commands;
  commands.reserve(dst.CmdBuffer.Size + src.CmdBuffer.Size);
  if (front) {
    std::memmove(dst.VtxBuffer.Data + nv, dst.VtxBuffer.Data, old_v * sizeof(ImDrawVert));
    std::memcpy(dst.VtxBuffer.Data, src.VtxBuffer.Data, nv * sizeof(ImDrawVert));
    std::memmove(dst.IdxBuffer.Data + ni, dst.IdxBuffer.Data, old_i * sizeof(ImDrawIdx));
    for (int i = ni; i < ni + old_i; ++i) dst.IdxBuffer.Data[i] += static_cast<ImDrawIdx>(nv);
    std::memcpy(dst.IdxBuffer.Data, src.IdxBuffer.Data, ni * sizeof(ImDrawIdx));
    for (const ImDrawCmd& cmd : src.CmdBuffer) commands.push_back(cmd);
    for (ImDrawCmd cmd : dst.CmdBuffer) {
      cmd.IdxOffset += ni;
      commands.push_back(cmd);
    }
  } else {
    std::memcpy(dst.VtxBuffer.Data + old_v, src.VtxBuffer.Data, nv * sizeof(ImDrawVert));
    for (int i = 0; i < ni; ++i) {
      dst.IdxBuffer.Data[old_i + i] = static_cast<ImDrawIdx>(src.IdxBuffer.Data[i] + old_v);
    }
    for (const ImDrawCmd& cmd : dst.CmdBuffer) commands.push_back(cmd);
    for (ImDrawCmd cmd : src.CmdBuffer) {
      cmd.IdxOffset += old_i;
      commands.push_back(cmd);
    }
  }
  dst.CmdBuffer.swap(commands);
  dst._VtxCurrentIdx += nv;
  dst._VtxWritePtr = dst.VtxBuffer.Data + dst.VtxBuffer.Size;
  dst._IdxWritePtr = dst.IdxBuffer.Data + dst.IdxBuffer.Size;
}

ImDrawList& Scratch(int which, ImTextureRef atlas, const ImRect& clip) {
  static ImDrawList* lists[2] = {};
  ImDrawList*& list = lists[which];
  if (!list) list = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
  list->_ResetForNewFrame();
  list->PushClipRect(clip.Min, clip.Max);
  list->PushTexture(atlas);
  return *list;
}

void SkinWindow(ImGuiWindow& window, ImTextureRef atlas, ImU32 text_rgb, ImU32 disabled_rgb,
                const ImRect& screen) {
  ImDrawList& dl = *window.DrawList;
  const Kind kind = KindOf(window);
  if (kind == Kind::kSkip || dl.VtxBuffer.Size == 0) return;

  // Find the runs of vertices drawn in a marker colour (each run is one shape), and hide them.
  static std::vector<Found> found;
  found.clear();
  ImDrawVert* v = dl.VtxBuffer.Data;
  const int n = dl.VtxBuffer.Size;
  for (int i = 0; i < n;) {
    const Mark mark = MarkOf(v[i].col);
    if (mark == Mark::kNone) {
      ++i;
      continue;
    }
    const ImU32 rgb = v[i].col & ~IM_COL32_A_MASK;
    Found f{mark, ImRect(v[i].pos, v[i].pos), 0.0f, i, i};
    for (; i < n && (v[i].col & ~IM_COL32_A_MASK) == rgb; ++i) {
      f.box.Add(v[i].pos);
      f.alpha = std::max(f.alpha, static_cast<float>(v[i].col >> IM_COL32_A_SHIFT) / 255.0f);
      if (mark != Mark::kBorder) v[i].col = 0;  // borders are settled below
    }
    f.last = i;
    if (f.alpha > 0.0f) found.push_back(f);
  }

  // Borders: ink around fields and panes, none around buttons (the bar art has its own rim).
  bool any_button = false;
  for (const Found& f : found) any_button |= IsButton(f.mark);
  for (const Found& f : found) {
    if (f.mark != Mark::kBorder) continue;
    bool around_button = false;
    for (const Found& b : found) {
      if (!IsButton(b.mark)) continue;
      ImRect outer = b.box, inner = b.box;
      outer.Expand(3.0f);
      inner.Expand(-3.0f);
      around_button |= outer.Contains(f.box) && f.box.Contains(inner);
    }
    for (int k = f.first; k < f.last; ++k) {
      const ImU32 alpha = v[k].col >> IM_COL32_A_SHIFT;
      v[k].col = around_button ? 0 : (IM_COL32(43, 26, 14, 0) | ((alpha * 85 / 255) << IM_COL32_A_SHIFT));
    }
  }

  // Button labels turn cream, as on the main menu's bars.
  if (any_button) {
    for (int i = 0; i < n; ++i) {
      const ImU32 rgb = v[i].col & ~IM_COL32_A_MASK;
      if (rgb != text_rgb && rgb != disabled_rgb) continue;
      for (const Found& f : found) {
        if (!IsButton(f.mark)) continue;
        ImRect box = f.box;
        box.Expand(2.0f);
        if (!box.Contains(v[i].pos)) continue;
        const ImU32 cream = rgb == disabled_rgb ? IM_COL32(200, 180, 150, 0)
                            : f.mark == Mark::kButton ? (ink::kCream & ~IM_COL32_A_MASK)
                                                      : (ink::kCreamLit & ~IM_COL32_A_MASK);
        v[i].col = cream | (v[i].col & IM_COL32_A_MASK);
        break;
      }
    }
  }

  // Gold frames around icons: images in textures that are neither the font atlas nor our art.
  ImDrawList& over = Scratch(1, atlas, window.InnerClipRect);
  for (const ImDrawCmd& cmd : dl.CmdBuffer) {
    const ImTextureData* tex = cmd.TexRef._TexData;
    if (cmd.ElemCount == 0 || cmd.UserCallback || !tex || tex == atlas._TexData ||
        IsArtTexture(tex)) {
      continue;
    }
    ImRect box(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
    float alpha = 0.0f;
    for (unsigned k = 0; k < cmd.ElemCount; ++k) {
      const ImDrawVert& vert = v[dl.IdxBuffer.Data[cmd.IdxOffset + k] + cmd.VtxOffset];
      box.Add(vert.pos);
      alpha = std::max(alpha, static_cast<float>(vert.col >> IM_COL32_A_SHIFT) / 255.0f);
    }
    if (box.GetWidth() >= 20.0f && box.GetHeight() >= 20.0f && alpha > 0.0f) {
      DrawIconFrame(over, box.Min, box.Max, alpha);
    }
  }

  // The art goes under the window's content: parchment, flourish, bars and dividers.
  ImDrawList& under = Scratch(0, atlas, screen);
  float panel_alpha = 0.0f;
  for (const Found& f : found) {
    if (f.mark == Mark::kWindow || f.mark == Mark::kPopup) panel_alpha = std::max(panel_alpha, f.alpha);
  }
  if (panel_alpha > 0.0f && kind != Kind::kChild) {
    const ImRect r = window.Rect();
    DrawPaper(under, r.Min, r.Max, kind == Kind::kWide ? Paper::kWide : Paper::kPlain,
              panel_alpha);
  }
  under.PushClipRect(window.InnerClipRect.Min - ImVec2(12, 12),
                     window.InnerClipRect.Max + ImVec2(12, 12), true);
  for (const Found& f : found) {
    switch (f.mark) {
      case Mark::kTitle: {
        // Under the centred title text, at the foot of the title bar.
        under.PushClipRect(screen.Min, screen.Max);
        DrawOrnament(under, ImVec2(f.box.GetCenter().x, f.box.Max.y - 1.0f),
                     std::min(f.box.GetWidth() * 0.62f, 250.0f), f.alpha);
        under.PopClipRect();
        break;
      }
      case Mark::kButton:
      case Mark::kButtonLit:
      case Mark::kButtonPressed:
        DrawMenuBar(under, f.box.Min, f.box.Max, f.mark == Mark::kButtonLit,
                    f.mark == Mark::kButtonPressed, f.alpha);
        break;
      case Mark::kSeparator:
        if (f.box.GetWidth() >= f.box.GetHeight()) {
          DrawLineBreak(under, f.box.Min, f.box.Max, f.alpha);
        } else {
          under.AddLine(ImVec2(f.box.GetCenter().x, f.box.Min.y),
                        ImVec2(f.box.GetCenter().x, f.box.Max.y),
                        Fade(IM_COL32(92, 66, 44, 255), f.alpha * 0.35f));
        }
        break;
      default:
        break;
    }
  }
  under.PopClipRect();

  Splice(dl, under, true);
  Splice(dl, over, false);
}

void DrawBetButtons(ImGuiContext& g);
void DrawLitPrompt(ImGuiContext& g);

void OnRenderPre(ImGuiContext* context, ImGuiContextHook*) {
  if (!g_ready.load(std::memory_order_relaxed)) return;
  ImGuiContext& g = *context;
  const ImTextureRef atlas = g.IO.Fonts->TexRef;
  const ImU32 text = ImGui::ColorConvertFloat4ToU32(g.Style.Colors[ImGuiCol_Text]) & ~IM_COL32_A_MASK;
  const ImU32 disabled =
      ImGui::ColorConvertFloat4ToU32(g.Style.Colors[ImGuiCol_TextDisabled]) & ~IM_COL32_A_MASK;
  const ImRect screen(ImVec2(-64, -64), g.IO.DisplaySize + ImVec2(64, 64));
  for (ImGuiWindow* window : g.Windows) {
    if (!window->Active || !window->DrawList) continue;
    // Message boxes sit in the middle of the screen, as the console's do. ImGui centres a modal
    // only on its first appearance and with the size it guessed then; this keeps it centred from
    // its first (hidden, measuring) frame on.
    if (KindOf(*window) == Kind::kPrompt) {
      // Message boxes speak up, at the size of the game's own menu text. An auto-sized window
      // takes its width from what it measured the frame before, and wrapped text never widens it,
      // so measure again as a new window does: with room to spare, hidden for two more frames, so
      // the message keeps the lines it needs and the box then shrinks around it.
      constexpr float kPromptScale = 1.25f;
      if (window->FontWindowScale != kPromptScale) {
        window->FontWindowScale = kPromptScale;
        const float roomy = std::min(g.IO.DisplaySize.x * 0.5f, 600.0f);
        window->DC.IdealMaxPos.x =
            std::max(window->DC.IdealMaxPos.x, window->DC.CursorStartPos.x + roomy);
        if (window->HiddenFramesCannotSkipItems < 2) window->HiddenFramesCannotSkipItems = 2;
      }
      const ImVec2 centred = ImFloor((g.IO.DisplaySize - window->Size) * 0.5f);
      if (window->Pos.x != centred.x || window->Pos.y != centred.y) {
        ImGui::SetWindowPos(window, centred, ImGuiCond_Always);
      }
    }
    // The debug panel keeps the size of its first frame, too small for this text and its later
    // lines: let it fit its contents every frame.
    if (window->Name && std::string_view(window->Name) == "Debug##overlay") {
      ImGui::SetWindowSize(window, ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    }
    if (window->Hidden) continue;
    SkinWindow(*window, atlas, text, disabled, screen);
  }
  DrawBetButtons(g);
  DrawLitPrompt(g);
}

// Layout positions (1280x720, letterboxed in the window) in ImGui's own units.
struct LayoutMap {
  float per_pixel = 0.0f;  // ImGui units per window pixel
  explicit LayoutMap(ImGuiContext& g) {
    const rex::PointerState pointer = g_input ? g_input->GetPointer() : rex::PointerState{};
    if (pointer.window_width && g.IO.DisplaySize.x > 0.0f) {
      per_pixel = g.IO.DisplaySize.x / static_cast<float>(pointer.window_width);
    }
  }
  explicit operator bool() const { return per_pixel > 0.0f; }
  ImVec2 operator()(float x, float y) const {
    float wx = 0.0f, wy = 0.0f;
    pointer::LayoutToWindow(x, y, wx, wy);
    return ImVec2(wx * per_pixel, wy * per_pixel);
  }
  // ImGui units per layout pixel.
  float Scale() const { return (*this)(1.0f, 0.0f).x - (*this)(0.0f, 0.0f).x; }
};

// A prompt of the game's own lit over its dimmed self (point_and_click.h, LitPrompt): its button
// picture where XUI draws it, at its own size, and its label in the prompts' gold, at their size
// and on their baseline, so the dimmed copy under it disappears.
void DrawLitPrompt(ImGuiContext& g) {
  static float alpha = 0.0f;
  static pnc::LitPrompt last;
  const pnc::LitPrompt now = pnc::GetLitPrompt();
  if (now.shown) last = now;
  alpha += ((now.shown ? 1.0f : 0.0f) - alpha) * std::min(1.0f, g.IO.DeltaTime * 14.0f);
  if (alpha < 0.02f || !last.shown) return;
  const LayoutMap map(g);
  if (!map) return;
  const float k = map.Scale();
  ImDrawList& dl = *ImGui::GetForegroundDrawList();

  Art art = Art::kButtonB;
  switch (last.button) {
    case vpad::kA: art = Art::kButtonA; break;
    case vpad::kX: art = Art::kButtonX; break;
    case vpad::kY: art = Art::kButtonY; break;
    default: break;
  }
  if (const Image& icon = GetArt(art)) {
    const ImVec2 a = map(last.icon[0], last.icon[1]);
    const ImVec2 size(icon.width * last.icon_scale * k, icon.height * last.icon_scale * k);
    dl.AddImage(icon.texture->GetTexRef(), a, a + size, ImVec2(0, 0), ImVec2(1, 1),
                Fade(IM_COL32_WHITE, alpha));
  }
  // The prompts' text: the game font at 32 scene units (measured off the footer prompts). ImGui
  // sizes a font by its ascent to descent (2455 of Maiandra GD's 2048 units to the em), XUI by the
  // em; both put the baseline an ascent below the top.
  constexpr float kPromptEm = 32.0f;
  constexpr float kEmToImGui = 2455.0f / 2048.0f;
  ImFont* font = GameFont() ? GameFont() : ImGui::GetFont();
  const float size = kPromptEm * last.text_scale * k * kEmToImGui;
  const ImU32 colour = last.hot ? IM_COL32(240, 220, 130, 255) : IM_COL32(210, 186, 84, 255);
  dl.AddText(font, size, map(last.text[0], last.text[1]), Fade(colour, alpha),
             last.label.c_str(), last.label.c_str() + last.label.size());
}

// The bet buttons beside a game's bet panel (flash_pointer.h, BetButtons): a slim board made
// like the panel's own, dark wood with a gold rim, holding the game's own amber chevron up and
// down. It fades in while the pointer is in use and the game takes bets.
void DrawBetButtons(ImGuiContext& g) {
  static float alpha = 0.0f;
  static float glow[3] = {};  // [1] up, [2] down: the hover glow, eased in and out
  static flash_pointer::BetButtons last;
  const flash_pointer::BetButtons now = flash_pointer::GetBetButtons();
  if (now.shown) last = now;
  const float ease = std::min(1.0f, g.IO.DeltaTime * 12.0f);
  alpha += ((now.shown ? 1.0f : 0.0f) - alpha) * ease;
  for (int which = 1; which <= 2; ++which) {
    glow[which] += ((now.shown && now.hot == which ? 1.0f : 0.0f) - glow[which]) * ease;
  }
  if (alpha < 0.02f || !last.shown) return;

  const LayoutMap map(g);
  if (!map) return;
  float tab[4], up[4], down[4];
  flash_pointer::BetButtonRects(last, tab, up, down);
  const ImVec2 a = map(tab[0], tab[1]), b = map(tab[2], tab[3]);
  const float w = b.x - a.x;
  const float unit = w / 28.0f;  // strokes keep their weight against the board at any size
  const float radius = 5.0f * unit;
  ImDrawList& dl = *ImGui::GetForegroundDrawList();

  // The board, built as the panels' own: a soft drop shadow, dark wood darkening downwards, a
  // gold rim with a dark keyline inside it and a glint along the top edge.
  dl.AddRectFilled(a + ImVec2(1.0f, 2.0f) * unit, b + ImVec2(2.0f, 3.0f) * unit,
                   Fade(IM_COL32(0, 0, 0, 70), alpha), radius + unit);
  dl.AddRectFilled(a + ImVec2(1.0f, 1.5f) * unit, b + ImVec2(1.0f, 1.5f) * unit,
                   Fade(IM_COL32(0, 0, 0, 110), alpha), radius);
  const int first_vertex = dl.VtxBuffer.Size;
  dl.AddRectFilled(a, b, Fade(IM_COL32(255, 255, 255, 236), alpha), radius);
  ImGui::ShadeVertsLinearColorGradientKeepAlpha(&dl, first_vertex, dl.VtxBuffer.Size, a,
                                                ImVec2(a.x, b.y), IM_COL32(50, 33, 18, 255),
                                                IM_COL32(17, 11, 6, 255));
  const float rim = 1.5f * unit;
  dl.AddRect(a, b, Fade(IM_COL32(201, 156, 66, 255), alpha), radius, 0, rim);
  dl.AddRect(a + ImVec2(rim, rim), b - ImVec2(rim, rim), Fade(IM_COL32(58, 37, 15, 255), alpha),
             std::max(0.0f, radius - rim), 0, 0.9f * unit);
  dl.AddLine(ImVec2(a.x + radius, a.y + 0.6f * unit), ImVec2(b.x - radius, a.y + 0.6f * unit),
             Fade(IM_COL32(255, 230, 160, 170), alpha), 0.7f * unit);

  // Between the two: a short gold rule that fades out towards the rim.
  const float mid = (a.y + b.y) * 0.5f;
  const float rule = (w - 2.0f * rim) * 0.5f - 3.0f * unit;
  const float cx = (a.x + b.x) * 0.5f;
  const ImU32 rule_on = Fade(IM_COL32(201, 156, 66, 200), alpha);
  const ImU32 rule_off = Fade(IM_COL32(201, 156, 66, 0), alpha);
  dl.AddRectFilledMultiColor(ImVec2(cx - rule, mid - 0.5f * unit), ImVec2(cx, mid + 0.5f * unit),
                             rule_off, rule_on, rule_on, rule_off);
  dl.AddRectFilledMultiColor(ImVec2(cx, mid - 0.5f * unit), ImVec2(cx + rule, mid + 0.5f * unit),
                             rule_on, rule_off, rule_off, rule_on);

  const Image& arrow = GetArt(Art::kArrow);
  for (int which = 1; which <= 2; ++which) {
    const float* r = which == 1 ? up : down;
    const ImVec2 ra = map(r[0], r[1]), rb = map(r[2], r[3]);
    const ImVec2 c = (ra + rb) * 0.5f;
    const bool pressed = last.pressed == which && now.shown;
    // Lamplight behind the chevron under the pointer: rings fading outwards.
    if (glow[which] > 0.01f) {
      for (int ring = 3; ring >= 1; --ring) {
        dl.AddCircleFilled(c, w * (0.16f + 0.1f * ring),
                           Fade(IM_COL32(255, 186, 84, 34), alpha * glow[which]), 24);
      }
    }
    // arrow.png's triangle fills about two thirds of the picture.
    const float size = w * (pressed ? 0.68f : 0.78f);
    const ImVec2 half(size * 0.5f, size * 0.5f * (45.0f / 52.0f));
    const ImU32 tint = Fade(glow[which] > 0.5f || pressed ? IM_COL32(255, 248, 222, 255)
                                                          : IM_COL32(236, 208, 150, 255),
                            alpha);
    if (arrow) {
      // The art points down; the up chevron is the same picture flipped.
      const ImVec2 uv0 = which == 1 ? ImVec2(0, 1) : ImVec2(0, 0);
      const ImVec2 uv1 = which == 1 ? ImVec2(1, 0) : ImVec2(1, 1);
      dl.AddImage(arrow.texture->GetTexRef(), c - half, c + half, uv0, uv1, tint);
    } else {
      const float s = which == 1 ? -1.0f : 1.0f;
      dl.AddTriangleFilled(ImVec2(c.x - half.x, c.y - s * half.y),
                           ImVec2(c.x + half.x, c.y - s * half.y), ImVec2(c.x, c.y + s * half.y),
                           tint);
    }
  }
}

// Text baked for the real screen: ImGui rasterizes glyphs at DisplayFramebufferScale.
void OnNewFramePre(ImGuiContext* context, ImGuiContextHook*) {
  if (!g_input) return;
  ImGuiIO& io = context->IO;
  const rex::PointerState pointer = g_input->GetPointer();
  if (pointer.window_width == 0 || io.DisplaySize.x <= 0.0f) return;
  const float scale =
      std::clamp(static_cast<float>(pointer.window_width) / io.DisplaySize.x, 1.0f, 4.0f);
  io.DisplayFramebufferScale = ImVec2(scale, scale);
}

void InstallOnUIThread() {
  rex::ui::IUISystem& ui = *g_ui;
  ImGuiIO& io = ui.GetImGuiIO();
  ImGuiContext* context = io.Ctx;
  if (!context) return;
  ContextScope scope(context);
  if (!LoadArt(*g_title)) return;
  ApplyTheme(ui);
  if (ImFont* font = GameFont()) io.FontDefault = font;
  static bool hooked = false;
  if (!hooked) {
    ImGuiContextHook hook;
    hook.Type = ImGuiContextHookType_NewFramePre;
    hook.Callback = OnNewFramePre;
    ImGui::AddContextHook(context, &hook);
    hook.Type = ImGuiContextHookType_RenderPre;
    hook.Callback = OnRenderPre;
    ImGui::AddContextHook(context, &hook);
    hooked = true;
  }
  g_ready = true;
  REXLOG_INFO("[fable_ui] runtime screens restyled with the game's art");
}

}  // namespace

void Install(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
             rex::kernel::TitleRuntime& title) {
  g_ui = &ui;
  g_input = &input;
  g_title = &title;
  if (ui.IsHeadless() || !ui.HasWindow()) return;
  ui.PostTask([] { InstallOnUIThread(); });
}

bool ShowAchievements() {
  if (!g_ready.load() || !g_ui) return false;
  g_ui->PostTask([] {
    ContextScope scope(g_ui->GetImGuiIO().Ctx);
    OpenAchievements(*g_ui, *g_input, *g_title);
  });
  return true;
}

bool IsModalOpen() { return g_modal.load(std::memory_order_relaxed); }

void SetModalOpen(bool open) {
  g_modal = open;
  vpad::SetCapture(open);
}

}  // namespace fablepub::fable_ui
