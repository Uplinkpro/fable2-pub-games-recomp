// fablepub - host services that guest-function hooks can call.
#pragma once

#include <string_view>

namespace fablepub {

/** Opens one of the runtime's overlays ("achievements", "settings", ...). Any thread. */
void ShowRuntimeOverlay(std::string_view name);

/** Shows a runtime prompt with two buttons, as the runtime's own message boxes do (diagnostic
 * scripts use it to check their look). Any thread. */
void ShowTestPrompt(std::string_view title, std::string_view body);

/** Unlocks an achievement with its toast (diagnostic scripts only: the unlock is saved). */
void UnlockAchievementForTest(unsigned id);

}  // namespace fablepub
