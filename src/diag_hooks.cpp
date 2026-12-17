// fablepub - diagnostic hooks (CMake option FABLEPUB_DIAG_HOOKS).
//
// Each hook wraps a recompiled function: REX_HOOK_RAW(sub_X) replaces the weak alias sub_X
// everywhere (direct and indirect calls), logs, and runs the original body __imp__sub_X.
// Addresses and roles were worked out from the generated code; see PLAN.md (Phase 3).

#include "generated/default/fablepub_funcs.h"

#include "fable_ui.h"
#include "fablepub_app.h"
#include "flash_movie.h"
#include "pointer_input.h"
#include "virtual_pad.h"
#include "xui_tree.h"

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
// English) at 0x82507DE4 (hooked in fablepub_hooks.cpp, which logs it); sub_820F1CA8 compares
// old/new locale (0 = unchanged, normal for EN); sub_820F88B0 is a generic string-assign helper
// (too noisy to trace).
FABLEPUB_TRACE_CALL(sub_820E66D0, "locale reload (sub_820E66D0)")

// --- CarbonatedLogoScene init (sub_820A8D78) ----------------------------------------------------
REX_HOOK_RAW(sub_820A9260) {  // set the scene's background image path (wide string in r4)
  const std::string path = ReadWide(base, ctx.r4.u32);
  __imp__sub_820A9260(ctx, base);
  REXLOG_INFO("[diag] set background image '{}' -> {:08X}", path, ctx.r3.u32);
}
// Movie creation (sub_821454A0) is logged by flash_movie.cpp.
FABLEPUB_TRACE_CALL(sub_820A8D78, "CarbonatedLogoScene init")

// --- fscommand and a fixed random seed (Phase 5 validation against Xenia) -----------------------
// The game's GFx FSCommandHandler::Callback(handler, movie, command, args): every fscommand from
// the games' SWFs goes through it (the XUI menus send none). Logged as "[fscmd] command|args", the
// same line the Xenia patch from tools\xenia-fscmd-patch.py prints through DbgPrint, so
// tools\fscmd-diff.py can compare the two (see PLAN.md, Phase 5).
//
// AS2 Math.random (sub_82402A50) and random() (sub_82412A40) draw from Scaleform's global
// multiply-with-carry generator at 0x8250336C: 8 state words, carry at +32, index at +36
// (sub_8247E2A8). A static initializer (sub_824CEA00) seeds it once through sub_8247E318 with the
// tick count (sub_821D6910) and an xorshift over the 8 words. With FABLEPUB_RANDOM_SEED set
// (0-32767, scripts\run-game.ps1 -Seed), that number replaces the tick count, and every fscommand
// re-seeds the generator with the seed plus the number of fscommands so far, leaving out those
// whose number depends on frame timing (see below). The games draw random numbers every frame for their effects,
// so without the re-seeding the state at a shuffle or roll would depend on frame timing. The Xenia
// patch (--seed) does the same, so deals, rolls and spins can be compared between the two.
namespace {
constexpr uint32_t kRandomGenerator = 0x8250336C;
bool g_seed_on = false;
uint32_t g_seed = 0;

void SeedGenerator(u8* base, uint32_t gen, uint32_t s) {
  const auto store = [&](uint32_t addr, uint32_t v) {
    const uint32_t be = std::byteswap(v);
    std::memcpy(base + addr, &be, sizeof(be));
  };
  store(gen + 36, 7);
  store(gen + 32, 362436);
  for (uint32_t i = 0; i < 8; ++i) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    store(gen + i * 4, s);
  }
}
}  // namespace

REX_HOOK_RAW(sub_8247E318) {
  const uint32_t gen = ctx.r3.u32;
  __imp__sub_8247E318(ctx, base);
  const char* env = std::getenv("FABLEPUB_RANDOM_SEED");
  if (!env || !*env) return;
  g_seed = static_cast<uint32_t>(std::strtoul(env, nullptr, 0)) & 0x7FFF;
  g_seed_on = true;
  SeedGenerator(base, gen, g_seed);
  REXLOG_INFO("[diag] random generator {:08X} seeded with {} (FABLEPUB_RANDOM_SEED)", gen, g_seed);
}

REX_HOOK_RAW(sub_821400B8) {
  const std::string command = ReadAscii(base, ctx.r5.u32, 200);
  const std::string args = ctx.r6.u32 ? ReadAscii(base, ctx.r6.u32, 400) : std::string();
  if (g_seed_on) {
    // The same tests as the Xenia cave. Not counted, because how many arrive depends on frame
    // timing: "Pro..." (Profile|Begin/End), "Pa???S..." with arguments "u..."
    // (PauseSound|undefined, every frame) and arguments "M_fl??????I..." (M_flitSpinImageNN).
    const auto at = [](const std::string& s, size_t i) { return i < s.size() ? s[i] : '\0'; };
    const bool profile = at(command, 0) == 'P' && at(command, 1) == 'r' && at(command, 2) == 'o';
    const bool pause = at(command, 0) == 'P' && at(command, 1) == 'a' && at(command, 5) == 'S' &&
                       ctx.r6.u32 && at(args, 0) == 'u';
    const bool flit = at(args, 0) == 'M' && at(args, 1) == '_' && at(args, 2) == 'f' &&
                      at(args, 3) == 'l' && at(args, 10) == 'I';
    if (!(ctx.r5.u32 && (profile || pause || flit))) ++g_seed;
    SeedGenerator(base, kRandomGenerator, g_seed);
  }
  REXLOG_INFO("[fscmd] {}|{}", command, args);
  __imp__sub_821400B8(ctx, base);
}

// --- Scripted input (env FABLEPUB_INPUT_SCRIPT) --------------------------------------------------
// Entries "seconds:action", separated by "," or ";", timed from process start:
//   A B X Y LB RB LT RT UP DOWN LEFT RIGHT START BACK LS RS   a pad button press; "k.A" reaches
//                                                            only the keystroke path, "p.A" only
//                                                            XInputGetState
//   click@640x360                    a left click (or tap) at a layout position (1280x720)
//   hold@640x360                     a long press (0.7 s)
//   rclick  mclick  x1click  x2click the other mouse buttons
//   wheel@-2                         wheel turns, positive away from the player
//   drag@100x360>900x360             a left drag over 0.4 s
// Buttons go through the virtual pad and mouse actions through the pointer layer, the same path
// real input takes.
namespace {
using fablepub::pointer::ScriptAction;

struct ScriptEvent {
  double at = 0.0;
  bool pointer = false;
  bool dump = false;  // log the live XUI tree
  std::string probe;  // log variables of the movie with this name
  uint32_t buttons = 0;
  fablepub::vpad::Channel channel = fablepub::vpad::kBoth;
  ScriptAction action = ScriptAction::kMove;
  rex::MouseButton mouse = rex::MouseButton::kLeft;
  float x = 0.0f, y = 0.0f, wheel = 0.0f;
  std::string text;  // logged when the entry starts, empty for its later steps
  std::string command;   // a screen to open (RunScreenCommand), empty for input
  std::string argument;
};

struct InputScript {
  std::vector<ScriptEvent> events;  // in time order
  size_t next = 0;
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};
InputScript g_input_script;  // constructed at static init, so times count from process start

bool ParsePoint(std::string_view text, float& x, float& y) {
  const size_t sep = text.find('x');
  if (sep == std::string_view::npos) return false;
  x = std::strtof(std::string(text.substr(0, sep)).c_str(), nullptr);
  y = std::strtof(std::string(text.substr(sep + 1)).c_str(), nullptr);
  return true;
}

bool ParseEntry(std::vector<ScriptEvent>& out, double at, std::string_view entry) {
  const size_t at_sign = entry.find('@');
  const std::string_view verb = entry.substr(0, at_sign);
  const std::string_view arg =
      at_sign == std::string_view::npos ? std::string_view() : entry.substr(at_sign + 1);
  bool first = true;
  auto pointer = [&](double t, ScriptAction action, rex::MouseButton mouse, float x, float y,
                     float wheel = 0.0f) {
    ScriptEvent e;
    e.at = t;
    e.pointer = true;
    e.action = action;
    e.mouse = mouse;
    e.x = x;
    e.y = y;
    e.wheel = wheel;
    if (first) e.text = std::string(entry);
    first = false;
    out.push_back(std::move(e));
  };
  static const std::pair<std::string_view, rex::MouseButton> kClicks[] = {
      {"click", rex::MouseButton::kLeft},  {"rclick", rex::MouseButton::kRight},
      {"mclick", rex::MouseButton::kMiddle}, {"x1click", rex::MouseButton::kX1},
      {"x2click", rex::MouseButton::kX2}};
  for (const auto& [name, mouse] : kClicks) {
    if (verb != name) continue;
    float x = 640.0f, y = 360.0f;
    if (!arg.empty() && !ParsePoint(arg, x, y)) return false;
    pointer(at, ScriptAction::kDown, mouse, x, y);
    pointer(at + 0.08, ScriptAction::kUp, mouse, x, y);
    return true;
  }
  if (verb == "overlay" || verb == "fableach" || verb == "prompt" || verb == "unlock") {
    ScriptEvent e;
    e.at = at;
    e.command = std::string(verb);
    e.argument = std::string(arg);
    e.text = std::string(entry);
    out.push_back(std::move(e));
    return true;
  }
  if (verb == "esc") {  // the Escape key
    pointer(at, ScriptAction::kEscape, rex::MouseButton::kLeft, 0.0f, 0.0f);
    return true;
  }
  if (verb == "dumpxui" || verb == "flashprobe") {
    ScriptEvent e;
    e.at = at;
    e.dump = verb == "dumpxui";
    e.probe = verb == "flashprobe" ? std::string(arg) : std::string();
    e.text = std::string(entry);
    out.push_back(std::move(e));
    return true;
  }
  if (verb == "move") {  // hover
    float x = 640.0f, y = 360.0f;
    if (!ParsePoint(arg, x, y)) return false;
    pointer(at, ScriptAction::kMove, rex::MouseButton::kLeft, x, y);
    return true;
  }
  if (verb == "hold") {  // a long press
    float x = 640.0f, y = 360.0f;
    if (!arg.empty() && !ParsePoint(arg, x, y)) return false;
    pointer(at, ScriptAction::kDown, rex::MouseButton::kLeft, x, y);
    pointer(at + 0.7, ScriptAction::kUp, rex::MouseButton::kLeft, x, y);
    return true;
  }
  if (verb == "wheel") {
    pointer(at, ScriptAction::kWheel, rex::MouseButton::kLeft, 0.0f, 0.0f,
            std::strtof(std::string(arg).c_str(), nullptr));
    return true;
  }
  if (verb == "drag") {
    const size_t sep = arg.find('>');
    float x0, y0, x1, y1;
    if (sep == std::string_view::npos || !ParsePoint(arg.substr(0, sep), x0, y0) ||
        !ParsePoint(arg.substr(sep + 1), x1, y1)) {
      return false;
    }
    constexpr int kSteps = 8;
    pointer(at, ScriptAction::kDown, rex::MouseButton::kLeft, x0, y0);
    for (int i = 1; i <= kSteps; ++i) {
      const float f = static_cast<float>(i) / kSteps;
      pointer(at + 0.05 * i, ScriptAction::kMove, rex::MouseButton::kLeft, x0 + (x1 - x0) * f,
              y0 + (y1 - y0) * f);
    }
    pointer(at + 0.05 * kSteps + 0.05, ScriptAction::kUp, rex::MouseButton::kLeft, x1, y1);
    return true;
  }
  ScriptEvent e;
  e.at = at;
  e.text = std::string(entry);
  std::string_view name = entry;
  if (name.starts_with("k.")) {
    e.channel = fablepub::vpad::kKeystrokes;
    name.remove_prefix(2);
  } else if (name.starts_with("p.")) {
    e.channel = fablepub::vpad::kPadState;
    name.remove_prefix(2);
  }
  e.buttons = fablepub::vpad::ButtonFromName(name.data(), name.size());
  if (!e.buttons) return false;
  out.push_back(std::move(e));
  return true;
}

void LoadInputScript(InputScript& script) {
  const char* env = std::getenv("FABLEPUB_INPUT_SCRIPT");
  if (!env) return;
  std::string_view rest(env);
  size_t entries = 0;
  while (!rest.empty()) {
    const size_t end = rest.find_first_of(",;");
    const std::string_view item = rest.substr(0, end);
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
    const size_t colon = item.find(':');
    if (colon == std::string_view::npos) continue;
    const double at = std::strtod(std::string(item.substr(0, colon)).c_str(), nullptr);
    if (ParseEntry(script.events, at, item.substr(colon + 1))) {
      ++entries;
    } else {
      REXLOG_WARN("[input] script entry '{}' not understood", item);
    }
  }
  std::stable_sort(script.events.begin(), script.events.end(),
                   [](const ScriptEvent& a, const ScriptEvent& b) { return a.at < b.at; });
  REXLOG_INFO("[input] script '{}': {} entries", env, entries);
}

// Logs what GetVariable and Invoke return for the card menus and games (Flash research).
void FlashProbe(PPCContext& ctx, u8* base, const std::string& name) {
  using fablepub::flash::Value;
  fablepub::flash::LogMovies();
  const uint32_t movie = fablepub::flash::FindMovie(name.c_str());
  REXLOG_INFO("[flash] probe '{}': movie {:08X}", name, movie);
  if (!movie) return;
  auto show = [&](const std::string& path) {
    Value v;
    const bool ok = fablepub::flash::GetVariable(ctx, base, movie, path.c_str(), v);
    REXLOG_INFO("[flash]   {} = ok {} type {} num {} bool {} text '{}'", path, ok, v.type, v.number,
                v.boolean, v.text);
    return v;
  };
  for (const char* path : {"_root.cardMenu.cardsPerRow", "_root.cardMenu.cardsPerColumn",
                           "_root.cardMenu.selectedCard", "_root.cardMenu.numberOfSelections",
                           "_root.cardMenu.numberOfCards", "_root.cardMenu.SetSelectionMode",
                           "pubGame.variantName", "_root._width", "_root._height", "_root._xscale",
                           "_root._xmouse"}) {
    show(path);
  }
  for (int n = 1; n <= 6; ++n) {
    const std::string clip = "_root.button" + std::to_string(n);
    Value x, y, w, h, alpha, frame;
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._x").c_str(), x);
    if (x.type == fablepub::flash::kUndefined) continue;
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._y").c_str(), y);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._width").c_str(), w);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._height").c_str(), h);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._alpha").c_str(), alpha);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + ".button._currentframe").c_str(), frame);
    REXLOG_INFO("[flash]   {} at ({:.1f}, {:.1f}) size {:.1f}x{:.1f} alpha {:.0f} icon frame {} "
                "-> layout ({:.0f}, {:.0f})",
                clip, x.number, y.number, w.number, h.number, alpha.number, frame.number,
                0.72 * x.number - 8, 0.72 * y.number - 108);
  }
  for (int id = 0; id < 16; ++id) {  // Keystone arch spots
    const std::string clip = "_root.overs.out" + std::to_string(id + 3) + "over";
    Value x, y, w, h, alpha;
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._x").c_str(), x);
    if (x.type == fablepub::flash::kUndefined) break;
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._y").c_str(), y);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._width").c_str(), w);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._height").c_str(), h);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._alpha").c_str(), alpha);
    // Where it really is: the centre of the stage points its hitTest accepts.
    Value ox, oy, sx, sy;
    fablepub::flash::GetVariable(ctx, base, movie, "_root.overs._x", ox);
    fablepub::flash::GetVariable(ctx, base, movie, "_root.overs._y", oy);
    fablepub::flash::GetVariable(ctx, base, movie, "_root.overs._xscale", sx);
    fablepub::flash::GetVariable(ctx, base, movie, "_root.overs._yscale", sy);
    const double guess_x = ox.number + sx.number / 100.0 * (x.number + w.number / 2);
    const double guess_y = oy.number + sy.number / 100.0 * (y.number + h.number / 2);
    double sum_x = 0, sum_y = 0;
    int hits = 0;
    for (int gy = -6; gy <= 6; ++gy) {
      for (int gx = -6; gx <= 6; ++gx) {
        const double px = guess_x + gx * 25.0, py = guess_y + gy * 25.0;
        Value r;
        fablepub::flash::Invoke(ctx, base, movie, (clip + ".hitTest").c_str(),
                                {fablepub::flash::Arg::Number(px), fablepub::flash::Arg::Number(py),
                                 fablepub::flash::Arg::Bool(true)},
                                &r);
        if (r.AsBool()) {
          sum_x += px;
          sum_y += py;
          ++hits;
        }
      }
    }
    REXLOG_INFO("[flash]   {} local ({:.1f}, {:.1f}) size {:.1f}x{:.1f} alpha {:.0f}; overs at "
                "({:.1f}, {:.1f}) scale {:.0f}%; {} hits, centre layout ({:.0f}, {:.0f})",
                clip, x.number, y.number, w.number, h.number, alpha.number, ox.number, oy.number,
                sx.number, hits, hits ? 0.72 * sum_x / hits - 8 : 0.0,
                hits ? 0.72 * sum_y / hits - 108 : 0.0);
  }
  show("pubGame.current");
  show("pubGame.blockGameInput");
  // Fortune's Tower prompts: root-level clips, so _x/_y are stage coordinates.
  // Fortune's Tower's tutorial panel: nested clips, so scan the whole stage for their hits.
  if (Value panel = show("_root.foregroundclip.Tutorial._alpha"); panel.AsNumber() > 50.0) {
    for (const char* name : {"TClip", "TClip.Abutton", "TClip.AButtonText", "TClip.Bbutton",
                             "TClip.BButtonText", "TClip.LSbutton", "TClip.LSButtonText",
                             "TClip.LTbutton", "TClip.LTButtonText"}) {
      const std::string clip = std::string("_root.foregroundclip.Tutorial.") + name;
      Value alpha;
      fablepub::flash::GetVariable(ctx, base, movie, (clip + "._alpha").c_str(), alpha);
      double sum_x = 0, sum_y = 0, min_x = 1e9, min_y = 1e9, max_x = -1e9, max_y = -1e9;
      int hits = 0;
      for (double py = 0; py < 1300; py += 20) {
        for (double px = 0; px < 1800; px += 20) {
          Value r;
          fablepub::flash::Invoke(ctx, base, movie, (clip + ".hitTest").c_str(),
                                  {fablepub::flash::Arg::Number(px),
                                   fablepub::flash::Arg::Number(py),
                                   fablepub::flash::Arg::Bool(true)},
                                  &r);
          if (!r.AsBool()) continue;
          sum_x += px;
          sum_y += py;
          min_x = std::min(min_x, px), max_x = std::max(max_x, px);
          min_y = std::min(min_y, py), max_y = std::max(max_y, py);
          ++hits;
        }
      }
      auto lx = [](double v) { return 0.72 * v - 8; };
      auto ly = [](double v) { return 0.72 * v - 108; };
      REXLOG_INFO("[flash]   {} alpha {:.0f}: {} hits, centre layout ({:.0f}, {:.0f}), box "
                  "({:.0f}, {:.0f})-({:.0f}, {:.0f})",
                  clip, alpha.number, hits, hits ? lx(sum_x / hits) : 0.0,
                  hits ? ly(sum_y / hits) : 0.0, hits ? lx(min_x) : 0.0, hits ? ly(min_y) : 0.0,
                  hits ? lx(max_x) : 0.0, hits ? ly(max_y) : 0.0);
    }
  }
  for (const char* name : {"Abutton", "AButtonText", "Bbutton", "BButtonText", "Xbutton",
                           "Ybutton", "YButtonText", "LTbutton", "RTbutton", "LSbutton",
                           "LSButtonText"}) {
    const std::string clip = std::string("_root.") + name;
    Value x, y, w, h, alpha;
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._x").c_str(), x);
    if (x.type == fablepub::flash::kUndefined) continue;
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._y").c_str(), y);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._width").c_str(), w);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._height").c_str(), h);
    fablepub::flash::GetVariable(ctx, base, movie, (clip + "._alpha").c_str(), alpha);
    double sum_x = 0, sum_y = 0;
    int hits = 0;
    for (int gy = -8; gy <= 8; ++gy) {
      for (int gx = -12; gx <= 12; ++gx) {
        const double px = x.number + gx * 20.0, py = y.number + gy * 12.0;
        Value r;
        fablepub::flash::Invoke(ctx, base, movie, (clip + ".hitTest").c_str(),
                                {fablepub::flash::Arg::Number(px), fablepub::flash::Arg::Number(py),
                                 fablepub::flash::Arg::Bool(true)},
                                &r);
        if (r.AsBool()) {
          sum_x += px;
          sum_y += py;
          ++hits;
        }
      }
    }
    REXLOG_INFO("[flash]   {} at ({:.1f}, {:.1f}) size {:.1f}x{:.1f} alpha {:.0f}; {} hits, centre "
                "layout ({:.0f}, {:.0f})",
                clip, x.number, y.number, w.number, h.number, alpha.number, hits,
                hits ? 0.72 * sum_x / hits - 8 : 0.0, hits ? 0.72 * sum_y / hits - 108 : 0.0);
  }
  for (int c = 0; c < 16; ++c) {
    const std::string card = "_root.CardMovie" + std::to_string(c);
    Value x, y, w, h, vis;
    fablepub::flash::GetVariable(ctx, base, movie, (card + "._x").c_str(), x);
    if (x.type == fablepub::flash::kUndefined) break;
    fablepub::flash::GetVariable(ctx, base, movie, (card + "._y").c_str(), y);
    fablepub::flash::GetVariable(ctx, base, movie, (card + "._width").c_str(), w);
    fablepub::flash::GetVariable(ctx, base, movie, (card + "._height").c_str(), h);
    fablepub::flash::GetVariable(ctx, base, movie, (card + "._visible").c_str(), vis);
    Value hit_center, hit_far;
    const bool ok = fablepub::flash::Invoke(
        ctx, base, movie, (card + ".hitTest").c_str(),
        {fablepub::flash::Arg::Number(x.number), fablepub::flash::Arg::Number(y.number),
         fablepub::flash::Arg::Bool(true)},
        &hit_center);
    fablepub::flash::Invoke(ctx, base, movie, (card + ".hitTest").c_str(),
                            {fablepub::flash::Arg::Number(5.0), fablepub::flash::Arg::Number(5.0),
                             fablepub::flash::Arg::Bool(true)},
                            &hit_far);
    REXLOG_INFO("[flash]   {} at ({:.1f}, {:.1f}) size {:.1f}x{:.1f} visible {} hitTest centre "
                "{} (ok {} type {}) corner {}",
                card, x.number, y.number, w.number, h.number, vis.AsBool(), hit_center.AsBool(), ok,
                hit_center.type, hit_far.AsBool());
  }
}

// Opens one of the screens the runtime draws, to check its look: overlay@<name>, fableach, prompt,
// unlock@<id> (unlocks for real: run with a scratch --app.user_root).
void RunScreenCommand(const std::string& command, const std::string& argument) {
  if (command == "overlay") {
    fablepub::ShowRuntimeOverlay(argument);
  } else if (command == "fableach") {
    if (!fablepub::fable_ui::ShowAchievements()) REXLOG_WARN("[input] the Fable screens are not ready");
  } else if (command == "prompt") {
    fablepub::ShowTestPrompt("Title exited", "The title has exited.");
  } else if (command == "unlock") {
    fablepub::UnlockAchievementForTest(static_cast<unsigned>(std::strtoul(argument.c_str(), nullptr, 10)));
  }
}

// Plays the entries that are due. Guest thread, once per frame.
void RunInputScript(PPCContext& ctx, u8* base) {
  InputScript& s = g_input_script;
  static std::once_flag once;
  std::call_once(once, [&] { LoadInputScript(s); });
  if (s.next >= s.events.size()) return;
  const double t =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
  for (; s.next < s.events.size() && t >= s.events[s.next].at; ++s.next) {
    const ScriptEvent& e = s.events[s.next];
    if (!e.text.empty()) REXLOG_INFO("[input] t={:.1f}s {}", t, e.text);
    if (!e.command.empty()) {
      RunScreenCommand(e.command, e.argument);
    } else if (e.dump) {
      fablepub::xui::DumpTree(base);
    } else if (!e.probe.empty()) {
      FlashProbe(ctx, base, e.probe);
    } else if (e.pointer) {
      fablepub::pointer::Inject(e.action, e.mouse, e.x, e.y, e.wheel);
    } else {
      fablepub::vpad::Tap(fablepub::vpad::Lane::kScript, e.buttons, e.channel);
    }
  }
}
}  // namespace

// --- Frame loop activity ------------------------------------------------------------------------
// main (sub_820A1688) loops update (sub_820A1090) + render (sub_820A1358). Count what each frame
// does and log a summary every 300 frames. The keystroke paths are polled once per frame on every
// screen; XInputGetState only on the Flash screens.
namespace {
struct FrameStats {
  std::atomic<uint32_t> update{0}, render{0}, signin_query{0}, last_signin{0xFFFFFFFF};
};
FrameStats g_stats;
}  // namespace

REX_HOOK_RAW(sub_820A1090) {  // per-frame update (calls XNotifyGetNext and polls the pad)
  g_stats.update++;
  RunInputScript(ctx, base);
  __imp__sub_820A1090(ctx, base);
}
REX_HOOK_RAW(sub_820A1358) {  // per-frame render
  const uint32_t n = ++g_stats.render;
  __imp__sub_820A1358(ctx, base);
  if (n % 300 == 0) {
    const fablepub::vpad::Stats& input = fablepub::vpad::GetStats();
    REXLOG_INFO(
        "[diag] frames={} updates={} keystroke polls={} (real={}, virtual={}, last ret={:08X}) "
        "pad polls={} signin queries={} (last state={})",
        n, g_stats.update.load(), input.keystroke_polls.load(), input.keystroke_real.load(),
        input.keystroke_injected.load(), input.last_keystroke_ret.load(), input.pad_polls.load(),
        g_stats.signin_query.load(), g_stats.last_signin.load());
  }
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
