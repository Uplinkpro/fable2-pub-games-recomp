// fablepub - point and click on the game's XUI menus (docs/POINT_AND_CLICK.md).
//
// The pointer layer (pointer_input.cpp) reports hovers and clicks in layout coordinates
// (1280x720). Once per frame, right before the game's XUI input pump (sub_820BC068), the guest
// thread hit-tests them against the live XUI tree of the focused scene (xui_tree.h):
//   hover over a menu item   it takes focus, as if the D-pad had moved there
//   click a menu item        it takes focus, then A presses it
//   click a button prompt    ("A Select", "B Back", ...) presses that pad button
//   click elsewhere          nothing, unless the screen has nothing to click (title screens and
//                            the Flash games for now), where a click is A
#pragma once

namespace fablepub::pnc {

/** The pointer moved to a layout position. Any thread. */
void Hover(float x, float y);

/** A click or tap at a layout position. Any thread. */
void Click(float x, float y);

/** The Escape key: pause in the games, back on the menus. Any thread. */
void Escape();

}  // namespace fablepub::pnc
