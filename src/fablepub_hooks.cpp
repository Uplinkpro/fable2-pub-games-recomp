// fablepub - ReXGlue Recompiled Project
//
// Hooks that replace guest functions with host behaviour (always built).

#include "generated/default/fablepub_funcs.h"

#include "fablepub_app.h"

// XShowAchievementsUI(user): the game asks the console to show its achievements screen. The
// runtime only stubs XamShowAchievementsUI, so open the runtime's achievements overlay instead.
REX_HOOK_RAW(sub_821973D0) {
  fablepub::ShowRuntimeOverlay("achievements");
  ctx.r3.u64 = 0;  // ERROR_SUCCESS
}
