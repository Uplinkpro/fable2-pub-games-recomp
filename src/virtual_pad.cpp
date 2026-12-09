// fablepub - a virtual controller merged into user 0's real pad (see virtual_pad.h).
//
// The guest wrappers hooked here are the game's only input reads:
//   sub_82197710  XInputGetState(user, pState), from sub_82134E40, polled every frame by the
//                 Flash screens and the game logic (not at all on XUI-only menus)
//   sub_82197740  XInputGetKeystroke(user, flags, pKeystroke), from sub_82135BA8
//   sub_82197720  XInputGetKeystrokeEx(pUser, flags, pKeystroke), the XUI input pump sub_820BC068
// The keystroke paths are polled once per frame on every screen.

#include "virtual_pad.h"

#include "generated/default/fablepub_funcs.h"

#include <rex/logging/log_category.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>
#include <utility>

namespace fablepub::vpad {
namespace {

using namespace std::chrono_literals;

// A path counts as polled when the game read it this recently.
constexpr auto kPathActive = 250ms;
// Shortest press and gap while the game polls XInputGetState. The Flash movies sample the pad on
// their own frames (30 fps or less), so presses there last at least two of them.
constexpr auto kMinDownPad = 70ms;
constexpr auto kMinGapPad = 50ms;
// Shortest press and gap on keystroke-only screens (XUI menus): two frames, so a press that opens
// a Flash screen is over before that screen reads the pad.
constexpr auto kMinDownKeys = 30ms;
constexpr auto kMinGapKeys = 30ms;
// A path that is never polled stops holding a press back after this long.
constexpr auto kPollWait = 400ms;
// Presses that waited this long in a lane are dropped (the game was loading).
constexpr auto kStale = 2s;
constexpr size_t kMaxQueued = 8;
// Keystroke repeat while a button is held, as the runtime's KeystrokeSynth.
constexpr auto kRepeatDelay = 400ms;
constexpr auto kRepeatRate = 100ms;

constexpr uint16_t kKeystrokeKeyDown = 0x0001;
constexpr uint16_t kKeystrokeKeyUp = 0x0002;
constexpr uint16_t kKeystrokeRepeat = 0x0004;
constexpr uint32_t kUserAny = 0xFF;
constexpr uint32_t kFlagGamepad = 0x1;

// VK_PAD_* for each button bit, 0 for the two unused bits.
constexpr std::array<uint16_t, 18> kKeyForBit = {
    0x5810, 0x5811, 0x5812, 0x5813,  // D-pad up, down, left, right
    0x5814, 0x5815, 0x5816, 0x5817,  // START, BACK, left and right thumb press
    0x5805, 0x5804, 0, 0,            // left and right shoulder
    0x5800, 0x5801, 0x5802, 0x5803,  // A, B, X, Y
    0x5806, 0x5807,                  // left and right trigger
};

struct Press {
  uint32_t buttons = 0;
  Channel channel = kBoth;
  bool held = false;      // stays down until its source lets go
  bool released = false;  // the source let go
  Clock::time_point queued;
};

struct LaneState {
  std::deque<Press> queue;  // the front one plays once started
  bool started = false;
  bool down = false;  // in the down phase, else in the gap after it
  Clock::time_point phase_start;
  uint32_t pad_polls = 0;  // polls of each path during the current phase
  uint32_t key_polls = 0;
};

struct State {
  std::mutex mutex;
  std::array<LaneState, static_cast<size_t>(Lane::kCount)> lanes;
  Clock::time_point last_pad_poll;
  Clock::time_point last_key_poll;
  // Keystroke synthesis from the virtual buttons.
  uint32_t key_held = 0;
  int repeat_bit = -1;
  bool repeating = false;
  Clock::time_point repeat_time;
  // A screen of our own has the input (SetCapture): real key presses queue here instead.
  bool capture = false;
  std::deque<uint16_t> captured;
};

constexpr uint32_t kErrorEmpty = 0x10D2;  // ERROR_EMPTY: no keystroke waiting
constexpr size_t kMaxCaptured = 32;

State& GetState() {
  static State state;
  return state;
}

bool Capturing() {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  return s.capture;
}

Stats g_stats;

bool PhaseDone(const State& s, const LaneState& lane, const Press& press, Clock::time_point now) {
  const auto elapsed = now - lane.phase_start;
  if (lane.down && press.held && !press.released) return false;
  const bool pad = (press.channel & kPadState) && now - s.last_pad_poll < kPathActive;
  const bool keys = (press.channel & kKeystrokes) && now - s.last_key_poll < kPathActive;
  const auto min = pad ? (lane.down ? kMinDownPad : kMinGapPad)
                       : (lane.down ? kMinDownKeys : kMinGapKeys);
  if (elapsed < min) return false;
  if (elapsed >= kPollWait) return true;
  return (!pad || lane.pad_polls > 0) && (!keys || lane.key_polls > 0);
}

void StartPhase(LaneState& lane, bool down, Clock::time_point now) {
  lane.down = down;
  lane.phase_start = now;
  lane.pad_polls = 0;
  lane.key_polls = 0;
}

// Moves every lane to its phase at `now`. Mutex held.
void Advance(State& s, Clock::time_point now) {
  for (LaneState& lane : s.lanes) {
    if (lane.started && PhaseDone(s, lane, lane.queue.front(), now)) {
      if (lane.down) {
        StartPhase(lane, false, now);
      } else {
        lane.queue.pop_front();
        lane.started = false;
      }
    }
    if (!lane.started) {
      while (!lane.queue.empty() && !lane.queue.front().held &&
             now - lane.queue.front().queued > kStale) {
        lane.queue.pop_front();
      }
      if (!lane.queue.empty()) {
        lane.started = true;
        StartPhase(lane, true, now);
      }
    }
  }
}

uint32_t Level(const State& s, Channel path) {
  uint32_t level = 0;
  for (const LaneState& lane : s.lanes) {
    if (lane.started && lane.down && (lane.queue.front().channel & path)) {
      level |= lane.queue.front().buttons;
    }
  }
  return level;
}

void CountPoll(State& s, Channel path, Clock::time_point now) {
  for (LaneState& lane : s.lanes) {
    if (!lane.started) continue;
    if (path == kPadState) {
      ++lane.pad_polls;
    } else {
      ++lane.key_polls;
    }
  }
  (path == kPadState ? s.last_pad_poll : s.last_key_poll) = now;
}

// The virtual buttons the game sees in XInputGetState now.
uint32_t PollPad() {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  const auto now = Clock::now();
  Advance(s, now);
  const uint32_t level = Level(s, kPadState);
  CountPoll(s, kPadState, now);
  return level;
}

// The next virtual keystroke, from changes of the virtual buttons since the last one.
bool PollKeystroke(uint16_t& vk, uint16_t& flags) {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  const auto now = Clock::now();
  Advance(s, now);
  const uint32_t level = Level(s, kKeystrokes);
  CountPoll(s, kKeystrokes, now);
  const uint32_t changed = level ^ s.key_held;
  for (const bool releases : {true, false}) {  // releases first, then presses
    for (size_t bit = 0; bit < kKeyForBit.size(); ++bit) {
      const uint32_t mask = 1u << bit;
      if (!(changed & mask) || !kKeyForBit[bit]) continue;
      const bool down = (level & mask) != 0;
      if (releases && !down) {
        s.key_held &= ~mask;
        if (s.repeat_bit == static_cast<int>(bit)) s.repeat_bit = -1;
        vk = kKeyForBit[bit];
        flags = kKeystrokeKeyUp;
        return true;
      }
      if (!releases && down) {
        s.key_held |= mask;
        s.repeat_bit = static_cast<int>(bit);
        s.repeating = false;
        s.repeat_time = now;
        vk = kKeyForBit[bit];
        flags = kKeystrokeKeyDown;
        return true;
      }
    }
  }
  if (s.repeat_bit >= 0 && (s.key_held & (1u << s.repeat_bit)) &&
      now - s.repeat_time >= (s.repeating ? kRepeatRate : kRepeatDelay)) {
    s.repeating = true;
    s.repeat_time = now;
    vk = kKeyForBit[s.repeat_bit];
    flags = kKeystrokeKeyDown | kKeystrokeRepeat;
    return true;
  }
  return false;
}

void Store16(u8* base, uint32_t addr, uint16_t v) {
  base[addr] = static_cast<u8>(v >> 8);
  base[addr + 1] = static_cast<u8>(v);
}

uint32_t Load32(const u8* base, uint32_t addr) {
  return static_cast<uint32_t>(base[addr]) << 24 | static_cast<uint32_t>(base[addr + 1]) << 16 |
         static_cast<uint32_t>(base[addr + 2]) << 8 | base[addr + 3];
}

// After the real keystroke call: when it found nothing, hand the game a virtual keystroke.
void AfterKeystrokePoll(PPCContext& ctx, u8* base, uint32_t user, uint32_t flags,
                        uint32_t keystroke, uint32_t user_ptr) {
  g_stats.keystroke_polls++;
  g_stats.last_keystroke_ret = ctx.r3.u32;
  if (Capturing()) {
    // Our screen has the input: its presses (real, or virtual from scripts) go to the queue and
    // the game hears nothing.
    uint16_t vk = 0, key_flags = 0;
    bool got = false;
    if (ctx.r3.u32 == 0 && keystroke) {
      vk = static_cast<uint16_t>(base[keystroke] << 8 | base[keystroke + 1]);
      key_flags = static_cast<uint16_t>(base[keystroke + 4] << 8 | base[keystroke + 5]);
      got = true;
    } else if ((user == 0 || user == kUserAny) && (flags & kFlagGamepad)) {
      got = PollKeystroke(vk, key_flags);
    }
    if (got && (key_flags & kKeystrokeKeyDown)) {
      State& s = GetState();
      std::lock_guard lock(s.mutex);
      if (s.captured.size() < kMaxCaptured) s.captured.push_back(vk);
    }
    if (keystroke) std::memset(base + keystroke, 0, 8);
    ctx.r3.u64 = kErrorEmpty;
    return;
  }
  if (ctx.r3.u32 == 0) {  // ERROR_SUCCESS: a real keystroke goes first
    g_stats.keystroke_real++;
    return;
  }
  if (!keystroke || (user != 0 && user != kUserAny) || !(flags & kFlagGamepad)) return;
  uint16_t vk = 0, key_flags = 0;
  if (!PollKeystroke(vk, key_flags)) return;
  Store16(base, keystroke + 0, vk);         // VirtualKey
  Store16(base, keystroke + 2, 0);          // Unicode
  Store16(base, keystroke + 4, key_flags);  // Flags
  base[keystroke + 6] = 0;                  // UserIndex
  base[keystroke + 7] = 0;                  // HidCode
  if (user_ptr) std::memset(base + user_ptr, 0, 4);
  ctx.r3.u64 = 0;  // ERROR_SUCCESS
  g_stats.keystroke_injected++;
}

}  // namespace

void Tap(Lane lane, uint32_t buttons, Channel channel) {
  if (!buttons) return;
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  LaneState& l = s.lanes[static_cast<size_t>(lane)];
  if (l.queue.size() >= kMaxQueued) return;
  l.queue.push_back({buttons, channel, false, false, Clock::now()});
}

void Hold(Lane lane, uint32_t buttons, bool down) {
  if (!buttons) return;
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  LaneState& l = s.lanes[static_cast<size_t>(lane)];
  if (down) {
    if (l.queue.size() < kMaxQueued) l.queue.push_back({buttons, kBoth, true, false, Clock::now()});
    return;
  }
  for (Press& press : l.queue) {
    if (press.held && !press.released && press.buttons == buttons) {
      press.released = true;
      break;
    }
  }
}

void SetCapture(bool on) {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  s.capture = on;
  s.captured.clear();
}

bool TakeCapturedKey(uint16_t& vk) {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  if (s.captured.empty()) return false;
  vk = s.captured.front();
  s.captured.pop_front();
  return true;
}

void ReleaseAll() {
  State& s = GetState();
  std::lock_guard lock(s.mutex);
  for (size_t i = 0; i < s.lanes.size(); ++i) {
    if (static_cast<Lane>(i) == Lane::kScript) continue;
    s.lanes[i].queue.clear();
    s.lanes[i].started = false;
  }
}

uint32_t ButtonFromName(const char* name, size_t length) {
  static constexpr std::pair<std::string_view, uint32_t> kNames[] = {
      {"A", kA},           {"B", kB},           {"X", kX},           {"Y", kY},
      {"LB", kLeftShoulder}, {"RB", kRightShoulder}, {"LT", kLeftTrigger}, {"RT", kRightTrigger},
      {"UP", kDpadUp},     {"DOWN", kDpadDown}, {"LEFT", kDpadLeft}, {"RIGHT", kDpadRight},
      {"START", kStart},   {"BACK", kBack},     {"LS", kLeftThumb},  {"RS", kRightThumb}};
  const std::string_view wanted(name, length);
  for (const auto& [text, button] : kNames) {
    if (text == wanted) return button;
  }
  return 0;
}

Stats& GetStats() { return g_stats; }

}  // namespace fablepub::vpad

using fablepub::vpad::AfterKeystrokePoll;
using fablepub::vpad::kUserAny;
using fablepub::vpad::Load32;

REX_HOOK_RAW(sub_82197740) {  // XInputGetKeystroke(user, flags, pKeystroke)
  const uint32_t user = ctx.r3.u32, flags = ctx.r4.u32, keystroke = ctx.r5.u32;
  __imp__sub_82197740(ctx, base);
  AfterKeystrokePoll(ctx, base, user, flags, keystroke, 0);
}

REX_HOOK_RAW(sub_82197720) {  // XInputGetKeystrokeEx(pUser, flags, pKeystroke)
  const uint32_t user_ptr = ctx.r3.u32, flags = ctx.r4.u32, keystroke = ctx.r5.u32;
  const uint32_t user = user_ptr ? Load32(base, user_ptr) : kUserAny;
  __imp__sub_82197720(ctx, base);
  AfterKeystrokePoll(ctx, base, user, flags, keystroke, user_ptr);
}

// XINPUT_STATE: dwPacketNumber @0, wButtons @4, bLeftTrigger @6, bRightTrigger @7, thumbs @8.
// The game ignores the packet number (sub_82134E40 finds presses from wButtons changes).
REX_HOOK_RAW(sub_82197710) {  // XInputGetState(user, pState)
  const uint32_t user = ctx.r3.u32, state = ctx.r4.u32;
  __imp__sub_82197710(ctx, base);
  if (user != 0) return;
  if (fablepub::vpad::Capturing()) {  // our screen has the input: the game sees an idle pad
    if (state && ctx.r3.u32 == 0) std::memset(base + state + 4, 0, 12);
    return;
  }
  fablepub::vpad::GetStats().pad_polls++;
  const uint32_t buttons = fablepub::vpad::PollPad();
  if (!state || !buttons) return;
  if (ctx.r3.u32 != 0) {  // no real pad: report a connected, idle one
    std::memset(base + state, 0, 16);
    ctx.r3.u64 = 0;  // ERROR_SUCCESS
  }
  const uint16_t held = static_cast<uint16_t>(base[state + 4] << 8 | base[state + 5]);
  fablepub::vpad::Store16(base, state + 4, static_cast<uint16_t>(held | (buttons & 0xFFFF)));
  if (buttons & fablepub::vpad::kLeftTrigger) base[state + 6] = 255;
  if (buttons & fablepub::vpad::kRightTrigger) base[state + 7] = 255;
}
