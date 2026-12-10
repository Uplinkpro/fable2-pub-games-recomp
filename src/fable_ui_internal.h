// fablepub - shared parts of the Fable-styled runtime screens (fable_ui.h): the game's art, the
// ink palette and the drawing helpers.
#pragma once

// ImVec2 arithmetic; must come before the first <imgui.h>, so include this header first.
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include <imgui.h>
#include <imgui_internal.h>

#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace rex::hid {
class IInputSystem;
}
namespace rex::kernel {
class TitleRuntime;
}
namespace rex::ui {
class IUISystem;
}

namespace fablepub::fable_ui {

// --- The game's art (fable_art.cpp) ------------------------------------------------------------

enum class Art : int {
  kPaperPlain,     // Overlay_Paper_Medium_Half: parchment with torn edges
  kPaperScrolled,  // Overlay_Paper_Medium_Accents: tall parchment with scrolled gold corners
  kPaperWide,      // Overlay_Paper_Large_Accents: wide parchment with scrolled gold corners
  kMenuBar,        // Menu_backframe: the main menu's gold-rimmed button bar
  kMenuBarLit,     // Menu_backframe_over: the same bar, glowing under focus
  kLineBreak,      // Line_Break: a faint divider
  kTitleOrnament,  // title_ornament: the flourish under a heading
  kRowFocus,       // bar_focus: a glowing outline around a focused row
  kButtonA,        // A_overlay .. Y_overlay: the pad button prompts
  kButtonB,
  kButtonX,
  kButtonY,
  kArrow,          // arrow: the gold chevron of the game's menus (points down)
  kLocked,    // media\Locked.png: a closed brass padlock
  kUnlocked,  // media\Unlocked.png: an open one
  kCount,
};

struct Image {
  ImTextureData* texture = nullptr;  // registered with ImGui, null when the file was missing
  float width = 0.0f;
  float height = 0.0f;
  explicit operator bool() const { return texture != nullptr; }
};

/** Reads the art and the typeface from the game files. UI thread, the UI's ImGui context current.
 * True when the art loaded (the screens keep the runtime's look otherwise). */
bool LoadArt(rex::kernel::TitleRuntime& title);
const Image& GetArt(Art art);
/** True for a texture of the art above (the skin pass frames every other image as an icon). */
bool IsArtTexture(const ImTextureData* texture);
/** The game's menu typeface, Maiandra GD (media\Font_EN.ttf), or null. */
ImFont* GameFont();
/** Decodes a PNG into a texture registered with ImGui. ImGui context current. */
Image MakeImage(std::span<const std::byte> png);
/** Reads a whole file from the title's file system ("game:\media\..."), empty on failure. */
std::vector<uint8_t> ReadGameFile(rex::kernel::TitleRuntime& title, std::string_view path);

// --- Colours ------------------------------------------------------------------------------------

namespace ink {
constexpr ImU32 kText = IM_COL32(43, 26, 14, 255);       // iron-gall ink on parchment
constexpr ImU32 kSoft = IM_COL32(92, 66, 44, 255);       // secondary text
constexpr ImU32 kFaded = IM_COL32(128, 104, 78, 255);    // disabled, small print
constexpr ImU32 kLocked = IM_COL32(108, 86, 62, 255);    // what is still to earn
constexpr ImU32 kGold = IM_COL32(201, 151, 52, 255);     // gold leaf
constexpr ImU32 kGoldDark = IM_COL32(133, 86, 18, 255);  // gold text on parchment
constexpr ImU32 kCrimson = IM_COL32(139, 26, 26, 255);
constexpr ImU32 kCream = IM_COL32(246, 231, 193, 255);   // text on the menu bars
constexpr ImU32 kCreamLit = IM_COL32(255, 246, 222, 255);
}  // namespace ink

/** ImU32 with its alpha scaled. */
inline ImU32 Fade(ImU32 color, float alpha) {
  const float a = static_cast<float>(color >> IM_COL32_A_SHIFT) * alpha;
  const ImU32 byte = static_cast<ImU32>(a < 0.0f ? 0.0f : a > 255.0f ? 255.0f : a + 0.5f);
  return (color & ~IM_COL32_A_MASK) | (byte << IM_COL32_A_SHIFT);
}

// --- Drawing (fable_skin.cpp) -------------------------------------------------------------------

/** Text sizes of the Fable screens, in layout units (the UI draws at 1280x720 and scales). */
inline constexpr float kTextSize = 18.0f;
inline constexpr float kHeadingSize = 36.0f;

enum class Paper { kPlain, kScrolled, kWide };

/** A parchment sheet a little larger than [min, max], with its soft shadow. */
void DrawPaper(ImDrawList& dl, ImVec2 min, ImVec2 max, Paper paper, float alpha);
/** The main menu's button bar across [min, max]: gold rim, dark wood, glowing when lit. */
void DrawMenuBar(ImDrawList& dl, ImVec2 min, ImVec2 max, bool lit, bool pressed, float alpha);
/** The heading flourish, centred under a title. */
void DrawOrnament(ImDrawList& dl, ImVec2 centre, float width, float alpha);
/** A faint divider across [min, max] (a horizontal line's box). */
void DrawLineBreak(ImDrawList& dl, ImVec2 min, ImVec2 max, float alpha);
/** A gold frame around an icon. */
void DrawIconFrame(ImDrawList& dl, ImVec2 min, ImVec2 max, float alpha);
/** The glowing outline of a focused row. */
void DrawFocus(ImDrawList& dl, ImVec2 min, ImVec2 max, float alpha);
void DrawImage(ImDrawList& dl, const Image& image, ImVec2 min, ImVec2 max,
               ImU32 tint = IM_COL32_WHITE);

// --- Screens (fable_achievements.cpp) -----------------------------------------------------------

/** Opens the achievements screen. UI thread. */
void OpenAchievements(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
                      rex::kernel::TitleRuntime& title);
void SetModalOpen(bool open);

}  // namespace fablepub::fable_ui
