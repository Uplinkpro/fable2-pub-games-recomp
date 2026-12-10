// fablepub - mouse and touch input (docs/POINT_AND_CLICK.md, milestone 1).
//
// Turns window pointer events into presses of the virtual pad (virtual_pad.h), so every screen can
// be played with a mouse or a touch screen:
//   left click or tap      A
//   long press (0.5 s)     B, like Windows' press-and-hold right click (touch has no right button)
//   drag or swipe          D-pad steps in the drag direction, one per 96 layout pixels
//   wheel                  D-pad up / down (a tilt wheel or touchpad gives left / right)
//   right click            B
//   middle click           Y
//   back / forward button  LB / RB
// Positions are kept in the game's 1280x720 layout space, matched to the presented image.
#pragma once

#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

namespace fablepub::pointer {

/** The fablepub.* pointer settings. The app owns one and registers it in OnConfigure. */
class Settings final : public rex::SettingOwner {
 public:
  Settings() : SettingOwner("fablepub") {}

  REX_SETTING(bool, mouse, true, "Mouse clicks, wheel and drags (and touch taps) press pad buttons");
};

/** Starts turning the window's pointer input into pad presses. UI thread. */
void Start(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input, rex::SettingsRegistry& registry,
           Settings& settings);

/** Stops it. UI thread, before the UI system shuts down. */
void Stop();

/** Pointer actions for input scripts, in layout coordinates (0-1280, 0-720). Any thread. */
enum class ScriptAction : uint8_t { kMove, kDown, kUp, kWheel, kEscape };
void Inject(ScriptAction action, rex::MouseButton button, float x, float y, float wheel = 0.0f);

/** True when the mouse or touch was used in the last 30 seconds. Any thread. */
bool RecentlyUsed();

/** Maps layout coordinates to window pixels, letterbox included. False before the window has a
 * size. Any thread. */
bool LayoutToWindow(float x, float y, float& window_x, float& window_y);

/** Maps window pixels to layout coordinates. False before the window has a size. Any thread. */
bool WindowToLayout(float window_x, float window_y, float& x, float& y);

}  // namespace fablepub::pointer
