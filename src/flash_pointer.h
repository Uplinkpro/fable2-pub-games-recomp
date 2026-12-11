// fablepub - point and click inside the Flash screens (docs/POINT_AND_CLICK.md).
//
// Runs on the guest thread from point_and_click.cpp when the focused XUI scene has no menu items
// of its own, so the screen is driven by its Flash movie. Card grids (CardMenu: the table variants,
// patrons, inventory, concept art) are handled generically: Flash's own hitTest finds the card under
// the pointer, and the menu's own Left/Right/Up/Down calls move the selection there, exactly as the
// D-pad would.
#pragma once

#include <cstdint>

struct PPCContext;

namespace fablepub::flash_pointer {

/** Selects the item under a layout position. True when there was one. */
bool Hover(PPCContext& ctx, uint8_t* base, float x, float y);

enum class ClickResult {
  kNoAdapter,  // the screen's movie has no point-and-click support
  kMissed,     // nothing there
  kHandled,
};

/** Selects and activates the item under a layout position. */
ClickResult Click(PPCContext& ctx, uint8_t* base, float x, float y);

/** Per-frame work: activates a clicked item once the selection has moved onto it. */
void Tick(PPCContext& ctx, uint8_t* base);

/** Whether an XUI menu sits over the Flash screen (the pause menu, Help & Options): the screen
 * under it takes no input, so its added controls hide. Guest thread. */
void SetMenuOver(bool over);

/** Escape: Start (the pause menu) while one of the games runs, B (back) on any other screen. A
 * held trigger prompt is let go first. Guest thread. */
void Escape(PPCContext& ctx, uint8_t* base);

/** Presses a clicked prompt's button: a tap, or for LT and RT a hold until the next click, since
 * the screens show what they open (odds, stats) only while the trigger is held. Guest thread. */
void PressPrompt(uint32_t button);

/** Lets go of a held trigger prompt. True when one was held: the click that did it is used up.
 * Guest thread. */
bool ReleaseHeldPrompt();

/**
 * The bet buttons added beside a game's bet panel for mouse and touch: up and down on the table
 * bet in Fortune's Tower and Spinnerbox (the stick or D-pad), more and less on the chosen spot in
 * Keystone (A and B). Shown while the game takes bets and the pointer is in use. Layout
 * coordinates (1280x720). Drawn by fable_ui, clicked through Click.
 */
struct BetButtons {
  bool shown = false;
  float panel_x0 = 0, panel_y0 = 0, panel_x1 = 0, panel_y1 = 0;
  bool on_left = false;  // the tab sits on the panel's left side (near the screen's right edge)
  int hot = 0;           // 1 up, 2 down: under the pointer
  int pressed = 0;       // 1 or 2: clicked a moment ago
};

/**
 * Whether a character's stats card is up: the big card the character menus flip over on View
 * Stats or the held "Stats" trigger, on a dimmed screen whose menu does not take input until the
 * card is put away (B, or letting go of the trigger). Guest thread.
 */
bool StatsCardOpen(PPCContext& ctx, uint8_t* base);

/** Whether a layout position is on a slider the pointer can drag (Pay Debt's amount). Any thread. */
bool SliderAt(float x, float y);

/** Whether the wheel moves a slider on this screen, as left and right would. Any thread. */
bool WheelSlides();

/** Moves the slider to a layout position: pressed on it, and dragged. Guest thread. */
void Slide(PPCContext& ctx, uint8_t* base, float x, float y);

/** The bet buttons as last published. Any thread. */
BetButtons GetBetButtons();

/** The tab and its two buttons for a panel: {x0, y0, x1, y1} each. */
void BetButtonRects(const BetButtons& b, float tab[4], float up[4], float down[4]);

}  // namespace fablepub::flash_pointer
