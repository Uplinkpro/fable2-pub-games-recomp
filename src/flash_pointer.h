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

/** Escape: Start (the pause menu) while one of the games runs, B (back) on any other screen. A
 * held trigger prompt is let go first. Guest thread. */
void Escape(PPCContext& ctx, uint8_t* base);

}  // namespace fablepub::flash_pointer
