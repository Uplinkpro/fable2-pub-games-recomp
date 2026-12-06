// fablepub - ReXGlue Recompiled Project

#include <rex/app/title_app.h>
#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "fablepub_app.h"
#include "generated/default/fablepub_init.h"

class FablepubApp;

namespace {
std::atomic<FablepubApp*> g_app{nullptr};
}  // namespace

class FablepubApp : public rex::app::TitleApp {
 public:
  FablepubApp() : TitleApp("fablepub", kPPCImageConfig) { g_app = this; }
  ~FablepubApp() override { g_app = nullptr; }

 protected:
  // Title-layer defaults: the player's config file and command line still override them.
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    if (auto result = TitleApp::OnConfigure(settings); !result) {
      return result;
    }
    // Full XBLA license (bit 0). The default 0 runs the game as the trial ("Unlock Full Game").
    if (auto result = settings.SetText(rex::SettingLayer::kTitle, "kernel.license_mask", "1");
        !result) {
      REXLOG_WARN("fablepub: could not default kernel.license_mask to 1");
    }
#ifdef _WIN32
    // Saves, profile data and caches in a per-user folder, not next to the executable (where a
    // clean build or a second build configuration would lose or split them).
    if (const char* appdata = std::getenv("APPDATA"); appdata && *appdata) {
      const auto user_root = (std::filesystem::path(appdata) / "fablepub" / "user").generic_string();
      if (auto result = settings.SetText(rex::SettingLayer::kTitle, "app.user_root", user_root);
          !result) {
        REXLOG_WARN("fablepub: could not default app.user_root to {}", user_root);
      }
    }
#endif
    return {};
  }
};

namespace fablepub {

void ShowRuntimeOverlay(std::string_view name) {
  FablepubApp* app = g_app.load();
  if (!app) return;
  rex::ui::IUISystem& ui = app->GetUI();
  ui.PostTask([&ui, overlay = std::string(name)] { ui.ShowOverlay(overlay, true); });
}

}  // namespace fablepub

REX_TITLE_APP(FablepubApp)
