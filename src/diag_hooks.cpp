// fablepub - diagnostic hooks (CMake option FABLEPUB_DIAG_HOOKS).
//
// Each hook wraps a recompiled function: REX_HOOK_RAW(sub_X) replaces the weak alias sub_X
// everywhere (direct and indirect calls), logs, and runs the original body __imp__sub_X.
// Addresses and roles were worked out from the generated code; see PLAN.md (Phase 3).

#include "generated/default/fablepub_funcs.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

uint32_t Load32(const u8* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, sizeof(v));
  return std::byteswap(v);
}

std::string ReadAscii(const u8* base, uint32_t addr, size_t max = 120) {
  std::string s;
  if (!addr) return "<null>";
  for (size_t i = 0; i < max; ++i) {
    const char c = static_cast<char>(base[addr + i]);
    if (!c) break;
    s.push_back((c >= 0x20 && c < 0x7f) ? c : '?');
  }
  return s;
}

std::string ReadWide(const u8* base, uint32_t addr, size_t max = 120) {
  std::string s;
  if (!addr) return "<null>";
  for (size_t i = 0; i < max; ++i) {
    const uint16_t c = static_cast<uint16_t>(base[addr + i * 2] << 8 | base[addr + i * 2 + 1]);
    if (!c) break;
    s.push_back((c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?');
  }
  return s;
}

}  // namespace

// Logs r3-r6 and the caller on entry, and r3 on return.
#define FABLEPUB_TRACE_CALL(fn, label)                                                           \
  REX_HOOK_RAW(fn) {                                                                             \
    const uint32_t a3 = ctx.r3.u32, a4 = ctx.r4.u32, a5 = ctx.r5.u32, a6 = ctx.r6.u32;           \
    const uint32_t lr = static_cast<uint32_t>(ctx.lr);                                           \
    __imp__##fn(ctx, base);                                                                      \
    REXLOG_INFO("[diag] " label " (r3={:08X} r4={:08X} r5={:08X} r6={:08X} from {:08X}) -> {:08X}", \
                a3, a4, a5, a6, lr, ctx.r3.u32);                                                 \
  }

// --- libjpeg ---------------------------------------------------------------------------------
// The game's libjpeg error_exit: longjmps back to the loader's setjmp, so log before running it.
// jpeg_error_mgr: msg_code @+20, msg_parm.i[0..1] @+24/+28, jpeg_message_table @+112.
REX_HOOK_RAW(sub_821B27C0) {
  const uint32_t cinfo = ctx.r3.u32;
  const uint32_t err = cinfo ? Load32(base, cinfo) : 0;
  if (err) {
    const uint32_t code = Load32(base, err + 20);
    const uint32_t table = Load32(base, err + 112);
    const uint32_t text = (table && code < 200) ? Load32(base, table + code * 4) : 0;
    REXLOG_WARN("[diag] libjpeg error_exit: code={} parm=({}, {}) \"{}\" (from {:08X})", code,
                Load32(base, err + 24), Load32(base, err + 28), ReadAscii(base, text),
                static_cast<uint32_t>(ctx.lr));
  }
  __imp__sub_821B27C0(ctx, base);
}
FABLEPUB_TRACE_CALL(sub_821A0128, "jpeg loader (setjmp)")

// --- Every function that calls longjmp (codegen turns those calls into ppc_longjmp) -------------
// libpng's png_error(png_ptr, msg) and libjpeg's error_exit end here. Log before the jump; when
// r4 looks like a guest string, print it (png_error passes the message in r4).
namespace {
bool LooksLikeGuestPtr(uint32_t p) { return p >= 0x40000000 && p < 0x90000000; }
}  // namespace
#define FABLEPUB_TRACE_LONGJMP_CALLER(fn)                                                         \
  REX_HOOK_RAW(fn) {                                                                             \
    const uint32_t r3 = ctx.r3.u32, r4 = ctx.r4.u32;                                             \
    REXLOG_WARN("[diag] longjmp path " #fn " r3={:08X} r4={:08X} '{}' (from {:08X})", r3, r4,    \
                LooksLikeGuestPtr(r4) ? ReadAscii(base, r4, 80) : std::string(),                 \
                static_cast<uint32_t>(ctx.lr));                                                  \
    __imp__##fn(ctx, base);                                                                      \
  }
FABLEPUB_TRACE_LONGJMP_CALLER(sub_8212A360)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_8219E230)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_821D9180)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_821D91B8)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_822C7880)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_822C79E8)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823908A8)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_82391850)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823B1000)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823B8390)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823B8B50)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823C5848)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823C5E58)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823C8518)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823D0870)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823D8608)
FABLEPUB_TRACE_LONGJMP_CALLER(sub_823F4628)

// --- Content enumeration (Fable II link research) ------------------------------------------------
// XContentCreateEnumerator wrapper: (user, device, content type, flags, items, pcbBuffer, phEnum).
REX_HOOK_RAW(sub_82197338) {
  const uint32_t user = ctx.r3.u32, device = ctx.r4.u32, type = ctx.r5.u32, flags = ctx.r6.u32,
                 items = ctx.r7.u32;
  const uint32_t lr = static_cast<uint32_t>(ctx.lr);
  __imp__sub_82197338(ctx, base);
  REXLOG_INFO("[diag] XContentCreateEnumerator(user={}, device={:08X}, type={:08X}, flags={:08X}, "
              "items={}) from {:08X} -> {:08X}",
              user, device, type, flags, items, lr, ctx.r3.u32);
}

// --- PNG decoders (the setjmp callers inside each libpng copy) ----------------------------------
FABLEPUB_TRACE_CALL(sub_821D83D0, "png decode, XUI libpng (setjmp)")
FABLEPUB_TRACE_CALL(sub_821B5C78, "png decode, game libpng (setjmp)")

// --- XUI setup (sub_820BBEA8 font, sub_820BBF90 package + skin) --------------------------------
REX_HOOK_RAW(sub_820FE950) {  // XuiRegisterTypeface(const TYPEFACEDESCRIPTOR*, BOOL bDefault)
  const uint32_t desc = ctx.r3.u32, is_default = ctx.r4.u32;
  const std::string face = ReadWide(base, Load32(base, desc));
  const std::string url = ReadWide(base, Load32(base, desc + 4));
  __imp__sub_820FE950(ctx, base);
  REXLOG_INFO("[diag] XuiRegisterTypeface('{}', '{}', default={}) -> {:08X}", face, url,
              is_default, ctx.r3.u32);
}
REX_HOOK_RAW(sub_820BCE40) {  // load a file into memory (FablePub.xzp)
  const std::string path = ReadAscii(base, ctx.r4.u32);
  __imp__sub_820BCE40(ctx, base);
  REXLOG_INFO("[diag] load file to memory '{}' -> {:08X}", path, ctx.r3.u32);
}
// sub_820A5FF8 loads the localized string table and stores the locale subfolder (NULL for
// English) at 0x82507DE4; sub_820F1CA8 compares old/new locale (0 = unchanged, normal for EN);
// sub_820F88B0 is a generic string-assign helper (too noisy to trace).
FABLEPUB_TRACE_CALL(sub_820A5FF8, "load string table (sub_820A5FF8)")
FABLEPUB_TRACE_CALL(sub_820E66D0, "locale reload (sub_820E66D0)")

// --- CarbonatedLogoScene init (sub_820A8D78) ----------------------------------------------------
REX_HOOK_RAW(sub_820A9260) {  // set the scene's background image path (wide string in r4)
  const std::string path = ReadWide(base, ctx.r4.u32);
  __imp__sub_820A9260(ctx, base);
  REXLOG_INFO("[diag] set background image '{}' -> {:08X}", path, ctx.r3.u32);
}
REX_HOOK_RAW(sub_821454A0) {  // create a Scaleform movie from a path (ASCII in r4)
  const std::string path = ReadAscii(base, ctx.r4.u32);
  __imp__sub_821454A0(ctx, base);
  REXLOG_INFO("[diag] create flash movie '{}' -> {:08X}", path, ctx.r3.u32);
}
FABLEPUB_TRACE_CALL(sub_820A8D78, "CarbonatedLogoScene init")

// --- Frame loop activity ------------------------------------------------------------------------
// main (sub_820A1688) loops update (sub_820A1090) + render (sub_820A1358). Count what each frame
// does and log a summary every 300 frames, to compare with Xenia (which polls
// XamInputGetKeystrokeEx and XNotifyGetNext every frame on this screen).
namespace {
struct FrameStats {
  std::atomic<uint32_t> update{0}, render{0}, keystroke{0}, keystroke_ok{0}, pad_state{0},
      signin_query{0}, last_signin{0xFFFFFFFF}, last_keystroke_ret{0};
};
FrameStats g_stats;
}  // namespace

REX_HOOK_RAW(sub_820A1090) {  // per-frame update (calls XNotifyGetNext)
  g_stats.update++;
  __imp__sub_820A1090(ctx, base);
}
REX_HOOK_RAW(sub_820A1358) {  // per-frame render
  const uint32_t n = ++g_stats.render;
  __imp__sub_820A1358(ctx, base);
  if (n % 300 == 0) {
    REXLOG_INFO(
        "[diag] frames={} updates={} keystroke polls={} (ok={}, last ret={:08X}) pad polls={} "
        "signin queries={} (last state={})",
        n, g_stats.update.load(), g_stats.keystroke.load(), g_stats.keystroke_ok.load(),
        g_stats.last_keystroke_ret.load(), g_stats.pad_state.load(), g_stats.signin_query.load(),
        g_stats.last_signin.load());
  }
}
// --- Scripted input (env FABLEPUB_INPUT_SCRIPT) --------------------------------------------------
// The game reads buttons through XInputGetKeystroke wrappers: sub_82197740(user, flags, pKeystroke)
// and sub_82197720(pUser, flags, pKeystroke), both ending in XamInputGetKeystrokeEx. When the
// variable is set, e.g. "24:A,34:START", each entry is delivered as a key-down at that many seconds
// after process start, then a key-up five polls later, through the same path a real pad uses.
namespace {
struct ScriptedKey {
  double at;
  uint16_t vk;
  std::string name;
  bool keystroke = true;  // deliver through XInputGetKeystroke (XUI menus)
  bool pad = true;        // hold in XInputGetState (the Flash games)
};
struct InputScript {
  std::mutex mutex;
  std::vector<ScriptedKey> keys;
  size_t next = 0;
  int up_in_polls = -1;
  uint16_t up_vk = 0;
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};
InputScript g_input_script;  // constructed at static init, so times count from process start

InputScript& Script() {
  InputScript& script = g_input_script;
  static std::once_flag once;
  std::call_once(once, [] {
    const char* env = std::getenv("FABLEPUB_INPUT_SCRIPT");
    if (!env) return;
    static const std::pair<std::string_view, uint16_t> kButtons[] = {
        {"A", 0x5800},      {"B", 0x5801},     {"X", 0x5802},     {"Y", 0x5803},
        {"RB", 0x5804},     {"LB", 0x5805},    {"LT", 0x5806},    {"RT", 0x5807},
        {"UP", 0x5810},     {"DOWN", 0x5811},  {"LEFT", 0x5812},  {"RIGHT", 0x5813},
        {"START", 0x5814},  {"BACK", 0x5815}};
    std::string_view rest(env);
    while (!rest.empty()) {
      const size_t end = rest.find_first_of(",;");
      std::string_view item = rest.substr(0, end);
      rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
      const size_t colon = item.find(':');
      if (colon == std::string_view::npos) continue;
      const double at = std::strtod(std::string(item.substr(0, colon)).c_str(), nullptr);
      std::string_view name = item.substr(colon + 1);
      // "k.A" = keystroke only, "p.A" = pad state only, "A" = both. XUI menus read keystrokes and
      // some also react to the pad, so menu navigation is safest with "k.".
      bool keystroke = true, pad = true;
      if (name.starts_with("k.")) pad = false, name.remove_prefix(2);
      else if (name.starts_with("p.")) keystroke = false, name.remove_prefix(2);
      for (const auto& [button, vk] : kButtons) {
        if (button == name) script.keys.push_back({at, vk, std::string(name), keystroke, pad});
      }
    }
    REXLOG_INFO("[input] script '{}': {} key presses", env, script.keys.size());
  });
  return script;
}

// Returns true when a scripted key event is due, with its virtual key and keystroke flags.
bool NextScriptedKey(uint16_t& vk, uint16_t& flags, std::string& name, double& t) {
  InputScript& s = Script();
  std::lock_guard lock(s.mutex);
  t = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
  if (s.up_in_polls > 0) {
    --s.up_in_polls;
    return false;
  }
  if (s.up_in_polls == 0) {
    s.up_in_polls = -1;
    vk = s.up_vk;
    flags = 0x0002;  // XINPUT_KEYSTROKE_KEYUP
    name = "up";
    return true;
  }
  while (s.next < s.keys.size() && !s.keys[s.next].keystroke && t >= s.keys[s.next].at) {
    ++s.next;  // pad-only entries are not keystrokes
  }
  if (s.next < s.keys.size() && t >= s.keys[s.next].at) {
    vk = s.keys[s.next].vk;
    name = s.keys[s.next].name;
    flags = 0x0001;  // XINPUT_KEYSTROKE_KEYDOWN
    s.up_vk = vk;
    s.up_in_polls = 5;
    ++s.next;
    return true;
  }
  return false;
}

void Store16(u8* base, uint32_t addr, uint16_t v) {
  base[addr] = static_cast<u8>(v >> 8);
  base[addr + 1] = static_cast<u8>(v);
}

// Called after the original wrapper ran; injects a scripted keystroke if one is due.
void AfterKeystrokePoll(PPCContext& ctx, u8* base, uint32_t keystroke, uint32_t user_ptr) {
  g_stats.keystroke++;
  g_stats.last_keystroke_ret = ctx.r3.u32;
  if (ctx.r3.u32 == 0) g_stats.keystroke_ok++;
  uint16_t vk = 0, flags = 0;
  std::string name;
  double t = 0;
  if (ctx.r3.u32 == 0 || !keystroke || !NextScriptedKey(vk, flags, name, t)) return;
  Store16(base, keystroke + 0, vk);     // VirtualKey
  Store16(base, keystroke + 2, 0);      // Unicode
  Store16(base, keystroke + 4, flags);  // Flags
  base[keystroke + 6] = 0;              // UserIndex
  base[keystroke + 7] = 0;              // HidCode
  if (user_ptr) std::memset(base + user_ptr, 0, 4);
  ctx.r3.u64 = 0;  // ERROR_SUCCESS
  REXLOG_INFO("[input] t={:.1f}s {} {:04X} ({})", t, flags == 1 ? "down" : "up", vk, name);
}
}  // namespace

REX_HOOK_RAW(sub_82197740) {  // XInputGetKeystroke(user, flags, pKeystroke)
  const uint32_t keystroke = ctx.r5.u32;
  __imp__sub_82197740(ctx, base);
  AfterKeystrokePoll(ctx, base, keystroke, 0);
}
REX_HOOK_RAW(sub_82197720) {  // XInputGetKeystrokeEx(pUser, flags, pKeystroke)
  const uint32_t keystroke = ctx.r5.u32, user_ptr = ctx.r3.u32;
  __imp__sub_82197720(ctx, base);
  AfterKeystrokePoll(ctx, base, keystroke, user_ptr);
}
// XInputGetState(user, pState): the Flash games poll the pad state every frame instead of the
// keystroke queue. Each scripted press is also held in wButtons for 150 ms.
// XINPUT_STATE: dwPacketNumber @0, wButtons @4, bLeftTrigger @6, bRightTrigger @7, thumbs @8.
namespace {
uint16_t PadMaskFor(uint16_t vk) {
  switch (vk) {
    case 0x5800: return 0x1000;  // A
    case 0x5801: return 0x2000;  // B
    case 0x5802: return 0x4000;  // X
    case 0x5803: return 0x8000;  // Y
    case 0x5804: return 0x0200;  // RB
    case 0x5805: return 0x0100;  // LB
    case 0x5810: return 0x0001;  // D-pad up
    case 0x5811: return 0x0002;  // D-pad down
    case 0x5812: return 0x0004;  // D-pad left
    case 0x5813: return 0x0008;  // D-pad right
    case 0x5814: return 0x0010;  // START
    case 0x5815: return 0x0020;  // BACK
    default: return 0;
  }
}
// Buttons and trigger values the script holds at this moment.
void ScriptedPadState(uint16_t& buttons, uint8_t& lt, uint8_t& rt) {
  InputScript& s = Script();
  std::lock_guard lock(s.mutex);
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
  buttons = 0;
  lt = rt = 0;
  for (const ScriptedKey& k : s.keys) {
    if (!k.pad || t < k.at || t >= k.at + 0.15) continue;
    buttons |= PadMaskFor(k.vk);
    if (k.vk == 0x5806) lt = 255;
    if (k.vk == 0x5807) rt = 255;
  }
}
std::atomic<uint32_t> g_injected_packet{0};
}  // namespace

REX_HOOK_RAW(sub_82197710) {  // XInputGetState(user, pState)
  const uint32_t state = ctx.r4.u32;
  __imp__sub_82197710(ctx, base);
  g_stats.pad_state++;
  uint16_t buttons;
  uint8_t lt, rt;
  ScriptedPadState(buttons, lt, rt);
  if (!state || (!buttons && !lt && !rt)) return;
  if (ctx.r3.u32 != 0) {  // no real pad: report a connected, idle one
    std::memset(base + state, 0, 16);
  }
  const uint16_t held = static_cast<uint16_t>(base[state + 4] << 8 | base[state + 5]) | buttons;
  Store16(base, state + 4, held);
  base[state + 6] = std::max<uint8_t>(base[state + 6], lt);
  base[state + 7] = std::max<uint8_t>(base[state + 7], rt);
  // A new packet number, so code that ignores unchanged packets sees the press.
  const uint32_t packet = 0x80000000u | ++g_injected_packet;
  base[state] = static_cast<u8>(packet >> 24);
  base[state + 1] = static_cast<u8>(packet >> 16);
  base[state + 2] = static_cast<u8>(packet >> 8);
  base[state + 3] = static_cast<u8>(packet);
  ctx.r3.u64 = 0;  // ERROR_SUCCESS
}
#define FABLEPUB_COUNT_SIGNIN(fn)             \
  REX_HOOK_RAW(fn) {                          \
    __imp__##fn(ctx, base);                   \
    g_stats.signin_query++;                   \
    g_stats.last_signin = ctx.r3.u32;         \
  }
FABLEPUB_COUNT_SIGNIN(sub_82196EC8)
FABLEPUB_COUNT_SIGNIN(sub_82196ED0)
FABLEPUB_TRACE_CALL(sub_821973C0, "XShowSigninUI wrapper")
