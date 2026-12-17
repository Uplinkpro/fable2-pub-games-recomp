// fablepub - Fable II link: Pub Games reads and writes the Fable 2 recomp's saves in place
// (docs/FABLE2_LINK.md).
//
// On the console, Pub Games lists the player's Fable II saves (title 4D5307F1, one of its
// alternate title IDs) on character select, merges a patron with a Fable II hero and writes the
// hero's Pub Games gold into the Fable II save. With fablepub.fable2_saves set, the runtime keeps
// title 4D5307F1's content in that folder, so the same happens with the Fable 2 recomp's saves.
// Before the game runs, the Fable II saves are copied to <user root>/fable2-backups/<time>/.
#pragma once

#include <filesystem>

#include <rex/setting.h>

namespace rex::kernel {
class TitleRuntime;
}

namespace fablepub::fable2 {

class Settings final : public rex::SettingOwner {
 public:
  Settings() : SettingOwner("fablepub") {}

  REX_SETTING(std::filesystem::path, fable2_saves, "",
              "The Fable 2 recomp's saves folder (or its install folder), for Fable II heroes and "
              "gold. Empty: no link",
              rex::kInitOnly);
};

/** Links the Fable II saves when the setting names them. Call when the title launches. */
void Install(rex::kernel::TitleRuntime& title, const Settings& settings);

}  // namespace fablepub::fable2
