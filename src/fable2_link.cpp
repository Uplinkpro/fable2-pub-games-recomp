// fablepub - Fable II link (see fable2_link.h and docs/FABLE2_LINK.md).

#include "fable2_link.h"

#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/xam/content_manager.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace fablepub::fable2 {
namespace {

namespace fs = std::filesystem;

constexpr uint32_t kFable2TitleId = 0x4D5307F1;
constexpr const char* kFable2TitleDir = "4D5307F1";
constexpr const char* kSavedGameDir = "00000001";  // content type of saved games
constexpr size_t kBackupsKept = 10;

bool IsDir(const fs::path& p) {
  std::error_code ec;
  return fs::is_directory(p, ec);
}

bool IsXuidName(const std::string& name) {
  return name.size() == 16 && std::all_of(name.begin(), name.end(), [](char c) {
           return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
         });
}

/** The profile folders (XUIDs) under a content root that hold Fable II content. */
std::vector<fs::path> ProfilesWithFable2(const fs::path& root) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    if (IsDir(it->path()) && IsXuidName(it->path().filename().string()) &&
        IsDir(it->path() / kFable2TitleDir)) {
      out.push_back(it->path());
    }
  }
  return out;
}

/**
 * The content root (the folder holding <XUID>\4D5307F1) for what the player picked: that root,
 * a profile folder, the 4D5307F1 folder, the Fable 2 recomp's folder with its "saves" inside, or
 * its RecompLauncher install folder (recompdata\saves).
 */
std::optional<fs::path> FindContentRoot(const fs::path& picked) {
  const fs::path p = picked.lexically_normal();
  if (!ProfilesWithFable2(p).empty()) return p;
  const std::string name = p.filename().string();
  if (IsXuidName(name) && IsDir(p / kFable2TitleDir)) return p.parent_path();
  const bool title_dir = std::equal(name.begin(), name.end(), std::string(kFable2TitleDir).begin(),
                                    std::string(kFable2TitleDir).end(), [](char a, char b) {
                                      return std::toupper(static_cast<unsigned char>(a)) == b;
                                    });
  if (title_dir && IsXuidName(p.parent_path().filename().string())) {
    return p.parent_path().parent_path();
  }
  if (!ProfilesWithFable2(p / "saves").empty()) return p / "saves";
  // Fable II Recomp installed by RecompLauncher: <install>\recompdata\saves.
  if (!ProfilesWithFable2(p / "recompdata" / "saves").empty()) return p / "recompdata" / "saves";
  return std::nullopt;
}

/** Copies every profile's Fable II folder to <user root>/fable2-backups/<time>/ and keeps 10. */
void Backup(const std::vector<fs::path>& profiles) {
  const fs::path user_root = REX_PATHS().user_root.Get();
  if (user_root.empty()) return;
  const fs::path backups = user_root / "fable2-backups";
  // Named by local time, as the player reads it: 20261217-152151.
  const std::time_t now = std::time(nullptr);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &now);
#else
  localtime_r(&now, &local);
#endif
  char stamp[32];
  std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
  const fs::path dest = backups / stamp;
  std::error_code ec;
  for (const fs::path& profile : profiles) {
    const fs::path to = dest / profile.filename() / kFable2TitleDir;
    fs::create_directories(to, ec);
    fs::copy(profile / kFable2TitleDir, to, fs::copy_options::recursive, ec);
    if (ec) {
      REXLOG_WARN("fablepub: Fable II saves were not backed up to {}: {}", to.string(),
                  ec.message());
      return;
    }
  }
  REXLOG_INFO("fablepub: Fable II saves backed up to {}", dest.string());

  std::vector<fs::path> all;
  for (fs::directory_iterator it(backups, ec), end; !ec && it != end; it.increment(ec)) {
    if (IsDir(it->path())) all.push_back(it->path());
  }
  std::sort(all.begin(), all.end());  // the names sort by time
  while (all.size() > kBackupsKept) {
    fs::remove_all(all.front(), ec);
    all.erase(all.begin());
  }
}

}  // namespace

void Install(rex::kernel::TitleRuntime& title, const Settings& settings) {
  const fs::path picked = settings.fable2_saves.Get();
  if (picked.empty()) return;
  const std::optional<fs::path> root = FindContentRoot(picked);
  if (!root) {
    REXLOG_WARN(
        "fablepub: no Fable II saves in '{}' (fablepub.fable2_saves): it should hold "
        "<profile>\\4D5307F1, like the Fable 2 recomp's saves folder",
        picked.string());
    return;
  }
  const std::vector<fs::path> profiles = ProfilesWithFable2(*root);
  for (const fs::path& profile : profiles) {
    std::vector<std::string> saves;
    std::error_code ec;
    for (fs::directory_iterator it(profile / kFable2TitleDir / kSavedGameDir, ec), end;
         !ec && it != end; it.increment(ec)) {
      saves.push_back(it->path().filename().string());
    }
    std::string list;
    for (const std::string& s : saves) list += (list.empty() ? "" : ", ") + s;
    REXLOG_INFO("fablepub: Fable II saves of profile {}: {}", profile.filename().string(),
                list.empty() ? std::string("none") : list);
  }
  Backup(profiles);
  title.GetContentManager().SetTitleContentRoot(kFable2TitleId, *root);
  REXLOG_INFO("fablepub: Fable II link on, Fable II content in '{}'", root->string());
}

}  // namespace fablepub::fable2
