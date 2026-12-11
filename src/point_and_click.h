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
// While a character's stats card covers a menu, the menu under it is left alone: any click puts
// the card away, and the menu's own Back prompt is drawn lit over the dimmed one (LitPrompt).
#pragma once

#include <cstdint>
#include <string>

namespace fablepub::pnc {

/**
 * A prompt of the game's own drawn at full strength over its dimmed self, when a screen dims the
 * menu that holds it but still answers it (the stats card's Back). Layout coordinates (1280x720).
 */
struct LitPrompt {
  bool shown = false;
  float icon[4] = {};       // the button picture's element: x0, y0, x1, y1
  float icon_scale = 1.0f;  // layout pixels per pixel of the picture, drawn from the corner
  float text[4] = {};       // the label's element; the label starts at its corner
  float text_scale = 1.0f;  // layout pixels per scene unit of the label
  std::string label;        // the prompt's own text, UTF-8
  uint32_t button = 0;
  bool hot = false;  // under the pointer
};

/** The lit prompt as last published. Any thread. */
LitPrompt GetLitPrompt();

/** The pointer moved to a layout position. Any thread. */
void Hover(float x, float y);

/** A click or tap at a layout position. Any thread. */
void Click(float x, float y);

/** The Escape key: pause in the games, back on the menus. Any thread. */
void Escape();

/** A press on a slider moved to a layout position (SliderAt, flash_pointer::SliderAt). Any
 * thread. */
void Slide(float x, float y);

/** Whether a layout position is on an XUI slider (the Settings volumes). Any thread. */
bool SliderAt(float x, float y);

}  // namespace fablepub::pnc
