// fablepub - ReXGlue Recompiled Project

#include <rex/app/title_app.h>
#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <rex/kernel/title_runtime.h>
#include <rex/ui/dialog.h>
#include <rex/xam/achievement_manager.h>

#include "fable2_link.h"
#include "fable_ui.h"
#include "fablepub_app.h"
#include "generated/default/fablepub_init.h"
#include "pointer_input.h"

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
    registry_ = &settings;
    if (auto result = settings.Register(pointer_settings_); !result) {
      REXLOG_WARN("fablepub: could not register the fablepub.* settings");
    }
    if (auto result = settings.Register(fable2_settings_); !result) {
      REXLOG_WARN("fablepub: could not register fablepub.fable2_saves: {}", result.error().message);
    }
    // Hide an idle mouse cursor; moving the mouse shows it again.
    if (auto result = settings.SetText(rex::SettingLayer::kTitle, "ui.cursor_timeout", "3");
        !result) {
      REXLOG_WARN("fablepub: could not default ui.cursor_timeout to 3");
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

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    if (auto result = TitleApp::OnTitleLaunch(title); !result) {
      return result;
    }
    fablepub::pointer::Start(GetUI(), GetInput(), *registry_, pointer_settings_);
    // The runtime's own screens in the game's art and typeface, read from the player's copy.
    fablepub::fable_ui::Install(GetUI(), GetInput(), title);
    // Fable II heroes and gold from the Fable 2 recomp's saves (fablepub.fable2_saves).
    fablepub::fable2::Install(title, fable2_settings_);
    title_ = &title;
    return {};
  }

  void OnStop() override {
    TitleApp::OnStop();
    fablepub::pointer::Stop();
  }

  // The main menu's "Exit Game" (the game's "Return to Arcade", see fablepub_hooks.cpp) ends the
  // title normally: close the window, as the label says, instead of the runtime's "Title exited:
  // Restart / Exit" prompt. Other exits (a crash, a data error) still show the prompt.
  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    if (reason != rex::kernel::TitleExitReason::kNormalExit) {
      TitleApp::OnTitleExit(reason);
      return;
    }
    REXLOG_INFO("fablepub: the game exited; closing");
    rex::app::RequestShutdown(0);
  }

 public:
  rex::kernel::TitleRuntime* GetTitle() const { return title_; }

 private:
  rex::SettingsRegistry* registry_ = nullptr;
  rex::kernel::TitleRuntime* title_ = nullptr;
  fablepub::pointer::Settings pointer_settings_;
  fablepub::fable2::Settings fable2_settings_;
};

namespace fablepub {

void ShowRuntimeOverlay(std::string_view name) {
  FablepubApp* app = g_app.load();
  if (!app) return;
  rex::ui::IUISystem& ui = app->GetUI();
  ui.PostTask([&ui, overlay = std::string(name)] { ui.ShowOverlay(overlay, true); });
}

void ShowTestPrompt(std::string_view title, std::string_view body) {
  FablepubApp* app = g_app.load();
  if (!app) return;
  app->GetUI().ShowPrompt(
      rex::ui::PromptConfig{.title = std::string(title),
                            .body = std::string(body),
                            .buttons = {"Restart", "Exit"}},
      [](const rex::ui::PromptResult& result) {
        REXLOG_INFO("fablepub: test prompt answered: {}",
                    result.canceled ? std::string("cancelled") : std::to_string(result.button));
      });
}

void UnlockAchievementForTest(unsigned id) {
  FablepubApp* app = g_app.load();
  if (!app || !app->GetTitle()) return;
  app->GetTitle()->GetAchievementManager().UnlockAchievement(
      id, rex::xam::AchievementNotification::kShow);
}

}  // namespace fablepub

REX_TITLE_APP(FablepubApp)
