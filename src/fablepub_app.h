// fablepub - host services that guest-function hooks can call.
#pragma once

#include <string_view>

namespace fablepub {

/** Opens one of the runtime's overlays ("achievements", "settings", ...). Any thread. */
void ShowRuntimeOverlay(std::string_view name);

}  // namespace fablepub
