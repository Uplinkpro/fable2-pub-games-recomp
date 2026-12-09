// fablepub - a virtual controller merged into user 0's real pad.
//
// The game reads the pad through two paths: XInputGetState every frame (the Flash games and the
// game's own logic) and XInputGetKeystroke (the XUI menus). A real pad reaches both, so the
// virtual one does too: its buttons are ORed into user 0's XInputGetState result, and keystrokes
// are synthesized from their changes, like the runtime does for a real pad. Mouse, touch and
// scripted input all press buttons here, from any thread. The guest reads them on its own thread
// when it polls, so nothing calls into guest code from elsewhere.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace fablepub::vpad {

/** XINPUT_GAMEPAD wButtons bits, plus the two triggers as bits 16 and 17. */
enum Button : uint32_t {
  kDpadUp = 0x0001,
  kDpadDown = 0x0002,
  kDpadLeft = 0x0004,
  kDpadRight = 0x0008,
  kStart = 0x0010,
  kBack = 0x0020,
  kLeftThumb = 0x0040,
  kRightThumb = 0x0080,
  kLeftShoulder = 0x0100,
  kRightShoulder = 0x0200,
  kA = 0x1000,
  kB = 0x2000,
  kX = 0x4000,
  kY = 0x8000,
  kLeftTrigger = 0x10000,
  kRightTrigger = 0x20000,
};

/** The input paths a press reaches. A real pad reaches both. */
enum Channel : uint8_t {
  kPadState = 1,   // XInputGetState
  kKeystrokes = 2, // XInputGetKeystroke
  kBoth = 3,
};

/** Independent sources. Presses on one lane play in order; lanes play at the same time. */
enum class Lane : uint8_t {
  kPointerPrimary,  // left click or tap
  kPointerRight,
  kPointerMiddle,
  kPointerX1,
  kPointerX2,
  kPointerSteps,  // wheel turns and drag steps
  kPointerLatch,  // a clicked trigger prompt, held until the next click
  kPointerKeys,   // keyboard shortcuts of the pointer layer (Escape: Start)
  kScript,        // FABLEPUB_INPUT_SCRIPT button presses
  kCount,
};

using Clock = std::chrono::steady_clock;

/**
 * Queues a short press on a lane. It stays down for at least 70 ms and until the game has polled
 * it, then up for at least 50 ms before the lane's next press. Any thread.
 */
void Tap(Lane lane, uint32_t buttons, Channel channel = kBoth);

/**
 * Starts (down = true) or ends a press that stays down while its source holds it. A hold that
 * ends early still plays as a short press. Any thread.
 */
void Hold(Lane lane, uint32_t buttons, bool down);

/** Drops every queued and held press of the pointer lanes, for example when the window loses
 * focus. Any thread. */
void ReleaseAll();

/**
 * While on, the game sees an idle pad and no keystrokes, and the real key presses (pad and
 * keyboard-as-pad) queue for a screen of our own that has the input (fable_ui.h). Any thread.
 */
void SetCapture(bool on);

/** Takes the next captured key press (a VK_PAD_* code, repeats included), false when none. */
bool TakeCapturedKey(uint16_t& vk);

/** Returns the buttons a scripted name such as "A", "LB" or "UP" stands for, 0 when none. */
uint32_t ButtonFromName(const char* name, size_t length);

/** Poll counters for the diagnostic frame log. */
struct Stats {
  std::atomic<uint32_t> keystroke_polls{0};
  std::atomic<uint32_t> keystroke_real{0};       // polls that returned a real keystroke
  std::atomic<uint32_t> keystroke_injected{0};   // polls that returned a virtual keystroke
  std::atomic<uint32_t> last_keystroke_ret{0};
  std::atomic<uint32_t> pad_polls{0};
};
Stats& GetStats();

}  // namespace fablepub::vpad
