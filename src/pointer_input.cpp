// fablepub - mouse and touch input (see pointer_input.h).
//
// Window events arrive on the UI thread through IUIEventListener. They only queue presses on the
// virtual pad; the game picks those up on its own thread when it polls input. A touch screen
// reaches this through SDL's mouse emulation (a tap is a left click, a swipe a left drag).

#include "pointer_input.h"

#include "fable_ui.h"
#include "point_and_click.h"
#include "virtual_pad.h"

#include <rex/logging/log_category.h>
#include <rex/ui/ui_event.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <mutex>

namespace fablepub::pointer {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using rex::MouseButton;
using vpad::Lane;

constexpr float kLayoutWidth = 1280.0f;
constexpr float kLayoutHeight = 720.0f;
// A click may move this far (layout pixels) and still count as a click, not a drag.
constexpr float kTapSlop = 28.0f;
// Drag distance per D-pad step.
constexpr float kDragStep = 96.0f;
// A press held this long without dragging is a long press (B), like Windows' press-and-hold
// right click, so a touch screen can go back.
constexpr auto kLongPress = 500ms;
// The click that brings the window to the front does nothing.
constexpr auto kFocusClickGuard = 150ms;
// A partial wheel turn is forgotten after this long.
constexpr auto kWheelForget = 1s;

struct Mapping {
  Lane lane;
  uint32_t buttons;
};

// The buttons other than the left one, which is the primary contact.
Mapping MapButton(MouseButton button) {
  switch (button) {
    case MouseButton::kRight:
      return {Lane::kPointerRight, vpad::kB};
    case MouseButton::kMiddle:
      return {Lane::kPointerMiddle, vpad::kY};
    case MouseButton::kX1:  // back
      return {Lane::kPointerX1, vpad::kLeftShoulder};
    case MouseButton::kX2:  // forward
      return {Lane::kPointerX2, vpad::kRightShoulder};
    default:
      return {Lane::kCount, 0};
  }
}

const char* ButtonName(uint32_t buttons) {
  switch (buttons) {
    case vpad::kA: return "A";
    case vpad::kB: return "B";
    case vpad::kY: return "Y";
    case vpad::kLeftShoulder: return "LB";
    case vpad::kRightShoulder: return "RB";
    case vpad::kDpadUp: return "up";
    case vpad::kDpadDown: return "down";
    case vpad::kDpadLeft: return "left";
    case vpad::kDpadRight: return "right";
    default: return "?";
  }
}

class Listener final : public rex::ui::IUIEventListener {
 public:
  void OnUIEvent(const rex::ui::UIEvent& event) override;
  void OnInputEvent(rex::InputEvent& event) override;
};

struct State {
  std::mutex mutex;
  rex::ui::IUISystem* ui = nullptr;
  rex::hid::IInputSystem* input = nullptr;
  rex::SettingsRegistry* registry = nullptr;
  Settings* settings = nullptr;
  rex::SettingBase* letterbox = nullptr;
  Listener listener;
  rex::ScopeGuard guard;
  // The primary contact: the left button, or a finger through SDL's mouse emulation.
  bool primary_down = false;
  bool dragging = false;
  Clock::time_point primary_time;
  float start_x = 0.0f;
  float start_y = 0.0f;
  float anchor_x = 0.0f;  // where the next drag step is measured from
  float anchor_y = 0.0f;
  // Other buttons held, by MouseButton.
  std::array<bool, 5> held{};
  float wheel_x = 0.0f;  // partial wheel turns
  float wheel_y = 0.0f;
  Clock::time_point last_wheel;
  Clock::time_point focus_gained;
};

State& GetState() {
  static State* state = new State;  // never destroyed: events may outlive static destruction
  return *state;
}

bool UsesLetterbox(State& s) {
  if (!s.letterbox && s.registry) {
    if (auto found = s.registry->Find("gpu.xenos.present_letterbox")) s.letterbox = *found;
  }
  return !s.letterbox || s.letterbox->GetText() != "false";
}

// Same fit as the presenter (gpu/xenos/host/present_policy.h, ComputePresentRect, no overscan
// cutoff): the 16:9 image is centred, with bars on two sides when letterboxing.
bool ToLayout(State& s, float window_x, float window_y, float& x, float& y) {
  if (!s.input) return false;
  const rex::PointerState pointer = s.input->GetPointer();
  if (!pointer.window_width || !pointer.window_height) return false;
  const double width = pointer.window_width, height = pointer.window_height;
  double left = 0.0, top = 0.0, shown_width = width, shown_height = height;
  if (UsesLetterbox(s)) {
    if (width * 9.0 > height * 16.0) {
      shown_width = height * 16.0 / 9.0;
      left = (width - shown_width) / 2.0;
    } else {
      shown_height = width * 9.0 / 16.0;
      top = (height - shown_height) / 2.0;
    }
  }
  x = static_cast<float>((window_x - left) * kLayoutWidth / shown_width);
  y = static_cast<float>((window_y - top) * kLayoutHeight / shown_height);
  return true;
}

void PrimaryDown(State& s, float x, float y) {
  s.primary_down = true;
  s.dragging = false;
  s.primary_time = Clock::now();
  s.start_x = s.anchor_x = x;
  s.start_y = s.anchor_y = y;
}

void PrimaryMove(State& s, float x, float y) {
  if (!s.primary_down) return;
  if (!s.dragging) {
    if (std::hypot(x - s.start_x, y - s.start_y) < kTapSlop) return;
    s.dragging = true;
  }
  for (int steps = 0; steps < 16; ++steps) {
    const float dx = x - s.anchor_x, dy = y - s.anchor_y;
    if (std::max(std::fabs(dx), std::fabs(dy)) < kDragStep) break;
    uint32_t button;
    if (std::fabs(dx) >= std::fabs(dy)) {
      button = dx > 0.0f ? vpad::kDpadRight : vpad::kDpadLeft;
      s.anchor_x += dx > 0.0f ? kDragStep : -kDragStep;
    } else {
      button = dy > 0.0f ? vpad::kDpadDown : vpad::kDpadUp;
      s.anchor_y += dy > 0.0f ? kDragStep : -kDragStep;
    }
    vpad::Tap(Lane::kPointerSteps, button);
    REXLOG_INFO("[pointer] drag: {}", ButtonName(button));
  }
}

void PrimaryUp(State& s, float x, float y, bool cancel) {
  if (!s.primary_down) return;
  if (!cancel) PrimaryMove(s, x, y);
  s.primary_down = false;
  if (cancel || s.dragging) return;
  if (Clock::now() - s.primary_time >= kLongPress) {
    vpad::Tap(Lane::kPointerPrimary, vpad::kB);
    REXLOG_INFO("[pointer] long press at ({:.0f}, {:.0f}): B", x, y);
    return;
  }
  pnc::Click(x, y);  // the guest thread finds what was clicked
}

void OtherButton(State& s, MouseButton button, bool down) {
  const Mapping mapping = MapButton(button);
  const size_t index = static_cast<size_t>(button);
  if (!mapping.buttons || index >= s.held.size() || s.held[index] == down) return;
  s.held[index] = down;
  vpad::Hold(mapping.lane, mapping.buttons, down);
  if (down) REXLOG_INFO("[pointer] button {}: {}", index, ButtonName(mapping.buttons));
}

void Wheel(State& s, float scroll_x, float scroll_y) {
  const auto now = Clock::now();
  if (now - s.last_wheel > kWheelForget) s.wheel_x = s.wheel_y = 0.0f;
  s.last_wheel = now;
  s.wheel_x += scroll_x;
  s.wheel_y += scroll_y;
  auto spend = [](float& turns, uint32_t positive, uint32_t negative) {
    for (; turns >= 1.0f; turns -= 1.0f) vpad::Tap(Lane::kPointerSteps, positive);
    for (; turns <= -1.0f; turns += 1.0f) vpad::Tap(Lane::kPointerSteps, negative);
  };
  spend(s.wheel_y, vpad::kDpadUp, vpad::kDpadDown);  // positive is away from the player
  spend(s.wheel_x, vpad::kDpadRight, vpad::kDpadLeft);
}

// Lets go of everything without pressing anything (focus lost, an overlay took the input).
void CancelAll(State& s) {
  PrimaryUp(s, 0.0f, 0.0f, true);
  for (size_t i = 0; i < s.held.size(); ++i) {
    if (s.held[i]) OtherButton(s, static_cast<MouseButton>(i), false);
  }
  s.wheel_x = s.wheel_y = 0.0f;
}

void Listener::OnUIEvent(const rex::ui::UIEvent& event) {
  if (event.GetType() != rex::ui::UIEvent::Type::kFocus) return;
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  if (s.ui && s.ui->IsFocused()) {
    s.focus_gained = Clock::now();
  } else {
    CancelAll(s);
    vpad::ReleaseAll();
  }
}

void Listener::OnInputEvent(rex::InputEvent& event) {
  using Type = rex::InputEvent::Type;
  // Scripted test runs (scripts\run-game.ps1 -InputScript) ignore the real mouse.
  static const bool script_only = std::getenv("FABLEPUB_SCRIPT_ONLY") != nullptr;
  if (script_only) return;
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  if (!s.ui || !s.settings || !s.settings->mouse.Get()) return;
  // The runtime's own menus and dialogs hold the pad; leave the game alone while they are open.
  // Focus needs no check: a click on a background window focuses it first, and that click is
  // skipped (kFocusClickGuard).
  // A Fable screen of our own (fable_ui.h) takes the mouse through ImGui the same way.
  const bool blocked = s.ui->IsExclusiveInputActive() || fable_ui::IsModalOpen();
  float x = 0.0f, y = 0.0f;
  switch (event.type) {
    case Type::kButtonDown:
      if (blocked || Clock::now() - s.focus_gained < kFocusClickGuard ||
          !ToLayout(s, event.x, event.y, x, y)) {
        return;
      }
      if (event.button == MouseButton::kLeft) {
        PrimaryDown(s, x, y);
      } else {
        OtherButton(s, event.button, true);
      }
      break;
    case Type::kButtonUp:
      if (!ToLayout(s, event.x, event.y, x, y)) {
        x = s.anchor_x;
        y = s.anchor_y;
      }
      if (event.button == MouseButton::kLeft) {
        PrimaryUp(s, x, y, blocked);
      } else {
        OtherButton(s, event.button, false);
      }
      break;
    case Type::kMotion:
      if (blocked || !ToLayout(s, event.x, event.y, x, y)) break;
      if (s.primary_down) {
        PrimaryMove(s, x, y);
      } else {
        pnc::Hover(x, y);
      }
      break;
    case Type::kWheel:
      if (!blocked) Wheel(s, event.scroll_x, event.scroll_y);
      break;
    case Type::kKeyDown:
      // Escape pauses a game (its pause menu has Exit), or goes back on a menu: the one key a
      // mouse player needs that the mouse has no button for.
      if (!blocked && !event.repeat && event.key == rex::VirtualKey::kEscape) pnc::Escape();
      break;
    default:
      break;
  }
}

}  // namespace

void Start(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input, rex::SettingsRegistry& registry,
           Settings& settings) {
  State& s = GetState();
  {
    std::lock_guard lock(s.mutex);
    if (s.ui) return;  // already listening (the title restarted)
    s.ui = &ui;
    s.input = &input;
    s.registry = &registry;
    s.settings = &settings;
  }
  s.guard = ui.AddEventListener(s.listener);
  REXLOG_INFO("[pointer] mouse and touch input {}",
              settings.mouse.Get() ? "on" : "off (fablepub.mouse=false)");
}

void Stop() {
  State& s = GetState();
  s.guard = rex::ScopeGuard();  // removes the listener
  std::lock_guard lock(s.mutex);
  CancelAll(s);
  s.ui = nullptr;
  s.input = nullptr;
  s.registry = nullptr;
  s.settings = nullptr;
  s.letterbox = nullptr;
}

void Inject(ScriptAction action, MouseButton button, float x, float y, float wheel) {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  switch (action) {
    case ScriptAction::kMove:
      if (s.primary_down) {
        PrimaryMove(s, x, y);
      } else {
        pnc::Hover(x, y);
      }
      break;
    case ScriptAction::kDown:
      if (button == MouseButton::kLeft) {
        PrimaryDown(s, x, y);
      } else {
        OtherButton(s, button, true);
      }
      break;
    case ScriptAction::kUp:
      if (button == MouseButton::kLeft) {
        PrimaryUp(s, x, y, false);
      } else {
        OtherButton(s, button, false);
      }
      break;
    case ScriptAction::kWheel:
      Wheel(s, 0.0f, wheel);
      break;
    case ScriptAction::kEscape:
      pnc::Escape();
      break;
  }
}

bool WindowToLayout(float window_x, float window_y, float& x, float& y) {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  return ToLayout(s, window_x, window_y, x, y);
}

}  // namespace fablepub::pointer
