// fablepub - the runtime's own screens (prompts, achievements, toasts, settings, console, debug)
// dressed in the game's art: its parchment, menu bars, ornaments, button icons and typeface, read
// from the player's copy of the game at runtime. See docs/FABLE_UI.md.
#pragma once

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

/** Loads the game's art and typeface and restyles every runtime screen. Call once the title is
 * loaded (TitleApp::OnTitleLaunch); the work runs on the UI thread. Safe to call again after a
 * title restart. */
void Install(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
             rex::kernel::TitleRuntime& title);

/** Opens the achievements screen. Any thread. False until the game's art is loaded. */
bool ShowAchievements();

/** True while a Fable screen owns the input: the pad hooks hand it the presses while the game sees
 * an idle pad, and the pointer layer leaves the mouse to it. Any thread. */
bool IsModalOpen();

}  // namespace fablepub::fable_ui
