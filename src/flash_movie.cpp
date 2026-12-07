// fablepub - calls into the game's Scaleform movies from host code (see flash_movie.h).

#include "flash_movie.h"

#include "generated/default/fablepub_funcs.h"

#include <rex/logging/log_category.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace fablepub::flash {
namespace {

constexpr uint32_t kMovieVtable = 0x82051C30;  // GFxMovieRoot
constexpr uint32_t kSlotSetVariable = 44;
constexpr uint32_t kSlotGetVariable = 48;
constexpr uint32_t kSlotInvokeArgs = 72;
constexpr uint32_t kValueSize = 16;
constexpr uint32_t kScratchSize = 512;
constexpr uint32_t kSetVarNormal = 1;  // as the game passes it
constexpr size_t kMaxPath = 160;
constexpr size_t kMaxArgs = 8;

uint32_t Load32(const uint8_t* base, uint32_t addr) {
  return static_cast<uint32_t>(base[addr]) << 24 | static_cast<uint32_t>(base[addr + 1]) << 16 |
         static_cast<uint32_t>(base[addr + 2]) << 8 | base[addr + 3];
}

void Store32(uint8_t* base, uint32_t addr, uint32_t v) {
  base[addr] = static_cast<uint8_t>(v >> 24);
  base[addr + 1] = static_cast<uint8_t>(v >> 16);
  base[addr + 2] = static_cast<uint8_t>(v >> 8);
  base[addr + 3] = static_cast<uint8_t>(v);
}

void StoreDouble(uint8_t* base, uint32_t addr, double v) {
  uint64_t bits;
  std::memcpy(&bits, &v, sizeof(bits));
  Store32(base, addr, static_cast<uint32_t>(bits >> 32));
  Store32(base, addr + 4, static_cast<uint32_t>(bits));
}

double LoadDouble(const uint8_t* base, uint32_t addr) {
  const uint64_t bits = static_cast<uint64_t>(Load32(base, addr)) << 32 | Load32(base, addr + 4);
  double v;
  std::memcpy(&v, &bits, sizeof(v));
  return v;
}

// Scratch memory on the guest stack, below the current stack pointer, for one call into the
// movie. The callee's frames go below it.
struct Scratch {
  uint32_t area;     // our data: [area, area + kScratchSize)
  uint32_t call_sp;  // the stack pointer the callee starts with
  uint32_t next;

  Scratch(const PPCContext& ctx, uint8_t* base) {
    const uint32_t sp = ctx.r1.u32;
    area = (sp - 256 - kScratchSize) & ~15u;
    call_sp = (area - 128) & ~15u;
    Store32(base, call_sp, sp);  // back chain
    next = area;
  }
  uint32_t Alloc(uint32_t size) {
    const uint32_t at = (next + 7) & ~7u;
    next = at + size;
    return next <= area + kScratchSize ? at : 0;
  }
  uint32_t String(uint8_t* base, const char* s) {
    const size_t length = std::min(std::strlen(s), kMaxPath);
    const uint32_t at = Alloc(static_cast<uint32_t>(length) + 1);
    if (!at) return 0;
    std::memcpy(base + at, s, length);
    base[at + length] = 0;
    return at;
  }
};

// Calls a virtual function of a guest object and restores every register afterwards.
uint32_t CallVirtual(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t slot,
                     uint32_t call_sp, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7) {
  if (!object) return 0;
  const uint32_t vtable = Load32(base, object);
  if (!vtable) return 0;
  PPCFunc* fn = rex::ppc::ResolveFunction(Load32(base, vtable + slot));
  if (!fn) return 0;
  const PPCContext saved = ctx;
  ctx.r1.u64 = call_sp;
  ctx.r3.u64 = object;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.r6.u64 = r6;
  ctx.r7.u64 = r7;
  fn(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

void ClearValue(uint8_t* base, uint32_t at) { std::memset(base + at, 0, kValueSize); }

void ReadValue(const uint8_t* base, uint32_t at, Value& out) {
  out.type = Load32(base, at) & 0x0F;  // the low bits name the type
  out.number = 0.0;
  out.boolean = false;
  out.text.clear();
  switch (out.type) {
    case kBoolean:
      out.boolean = base[at + 8] != 0;
      break;
    case kNumber:
      out.number = LoadDouble(base, at + 8);
      break;
    case kString: {
      const uint32_t text = Load32(base, at + 8);
      for (uint32_t i = 0; text && i < 128 && base[text + i]; ++i) {
        out.text.push_back(static_cast<char>(base[text + i]));
      }
      break;
    }
    default:
      break;
  }
}

// Writes a GFxValue; a string goes into the scratch area. False when it does not fit.
bool WriteArg(uint8_t* base, Scratch& scratch, uint32_t at, const Arg& arg) {
  ClearValue(base, at);
  Store32(base, at, arg.type);
  if (arg.type == kBoolean) {
    base[at + 8] = arg.number != 0.0 ? 1 : 0;
  } else if (arg.type == kString) {
    const uint32_t text = scratch.String(base, arg.text ? arg.text : "");
    if (!text) return false;
    Store32(base, at + 8, text);
  } else {
    StoreDouble(base, at + 8, arg.number);
  }
  return true;
}

struct MovieRecord {
  uint32_t movie;
  std::string path;
};

struct Movies {
  std::mutex mutex;
  std::vector<MovieRecord> list;
};

Movies& GetMovies() {
  static Movies movies;
  return movies;
}

bool ContainsNoCase(const std::string& text, const char* needle) {
  const size_t n = std::strlen(needle);
  if (n > text.size()) return false;
  for (size_t i = 0; i + n <= text.size(); ++i) {
    size_t j = 0;
    while (j < n && std::tolower(static_cast<unsigned char>(text[i + j])) ==
                        std::tolower(static_cast<unsigned char>(needle[j]))) {
      ++j;
    }
    if (j == n) return true;
  }
  return false;
}

}  // namespace

bool GetVariable(PPCContext& ctx, uint8_t* base, uint32_t movie, const char* path, Value& out) {
  Scratch scratch(ctx, base);
  const uint32_t value = scratch.Alloc(kValueSize);
  const uint32_t text = scratch.String(base, path);
  if (!value || !text) return false;
  ClearValue(base, value);
  const bool ok =
      (CallVirtual(ctx, base, movie, kSlotGetVariable, scratch.call_sp, value, text, 0, 0) & 0xFF) != 0;
  ReadValue(base, value, out);
  return ok;
}

bool SetVariable(PPCContext& ctx, uint8_t* base, uint32_t movie, const char* path,
                 const Arg& arg) {
  Scratch scratch(ctx, base);
  const uint32_t value = scratch.Alloc(kValueSize);
  const uint32_t text = scratch.String(base, path);
  if (!value || !text || !WriteArg(base, scratch, value, arg)) return false;
  return (CallVirtual(ctx, base, movie, kSlotSetVariable, scratch.call_sp, text, value,
                      kSetVarNormal, 0) & 0xFF) != 0;
}

bool Invoke(PPCContext& ctx, uint8_t* base, uint32_t movie, const char* path,
            std::initializer_list<Arg> args, Value* result) {
  if (args.size() > kMaxArgs) return false;
  Scratch scratch(ctx, base);
  const uint32_t value = scratch.Alloc(kValueSize);
  const uint32_t array = scratch.Alloc(kValueSize * static_cast<uint32_t>(kMaxArgs));
  const uint32_t text = scratch.String(base, path);
  if (!value || !array || !text) return false;
  ClearValue(base, value);
  uint32_t at = array;
  for (const Arg& arg : args) {
    if (!WriteArg(base, scratch, at, arg)) return false;
    at += kValueSize;
  }
  const bool ok = (CallVirtual(ctx, base, movie, kSlotInvokeArgs, scratch.call_sp, text, value,
                               args.size() ? array : 0, static_cast<uint32_t>(args.size())) &
                   0xFF) != 0;
  if (result) ReadValue(base, value, *result);
  return ok;
}

uint32_t FindMovie(const char* name) {
  Movies& m = GetMovies();
  std::lock_guard lock(m.mutex);
  for (auto it = m.list.rbegin(); it != m.list.rend(); ++it) {
    if (ContainsNoCase(it->path, name)) return it->movie;
  }
  return 0;
}

uint32_t NewestInteractiveMovie(std::string* path) {
  Movies& m = GetMovies();
  std::lock_guard lock(m.mutex);
  for (auto it = m.list.rbegin(); it != m.list.rend(); ++it) {
    if (ContainsNoCase(it->path, "MenuBackground") || ContainsNoCase(it->path, "LogoSplash")) {
      continue;
    }
    if (path) *path = it->path;
    return it->movie;
  }
  return 0;
}

void LogMovies() {
  Movies& m = GetMovies();
  std::lock_guard lock(m.mutex);
  for (const MovieRecord& r : m.list) REXLOG_INFO("[flash] movie {:08X} '{}'", r.movie, r.path);
}

}  // namespace fablepub::flash

// Creates a Scaleform movie from a path (ASCII in r4) into *r5. The movies are remembered by path.
REX_HOOK_RAW(sub_821454A0) {
  const uint32_t path = ctx.r4.u32, out = ctx.r5.u32;
  std::string text;
  for (uint32_t i = 0; path && i < 160 && base[path + i]; ++i) {
    text.push_back(static_cast<char>(base[path + i]));
  }
  __imp__sub_821454A0(ctx, base);
  const uint32_t movie = out ? fablepub::flash::Load32(base, out) : 0;
  const uint32_t vtable = movie ? fablepub::flash::Load32(base, movie) : 0;
  REXLOG_INFO("[flash] create movie '{}' -> {:08X} (result {:08X}) vtable {:08X} [{:08X} {:08X} "
              "{:08X} {:08X}]",
              text, movie, ctx.r3.u32, vtable, vtable ? fablepub::flash::Load32(base, vtable) : 0,
              vtable ? fablepub::flash::Load32(base, vtable + 4) : 0,
              vtable ? fablepub::flash::Load32(base, vtable + 8) : 0,
              vtable ? fablepub::flash::Load32(base, vtable + 12) : 0);
  if (!movie) return;
  fablepub::flash::Movies& m = fablepub::flash::GetMovies();
  std::lock_guard lock(m.mutex);
  if (m.list.size() >= 64) m.list.erase(m.list.begin());
  m.list.push_back({movie, std::move(text)});
}

// The game screen's per-frame update. The games load their movie (game:\games\<name>\game.swf)
// through the screen (sub_8213FCC0), not sub_821454A0: it sits at +44, the game folder at +608.
REX_HOOK_RAW(sub_8213FE00) {
  const uint32_t screen = ctx.r3.u32;
  const uint32_t movie = screen ? fablepub::flash::Load32(base, screen + 44) : 0;
  if (movie && fablepub::flash::Load32(base, movie) == fablepub::flash::kMovieVtable) {
    fablepub::flash::Movies& m = fablepub::flash::GetMovies();
    std::lock_guard lock(m.mutex);
    if (std::none_of(m.list.begin(), m.list.end(),
                     [&](const fablepub::flash::MovieRecord& r) { return r.movie == movie; })) {
      std::string path;
      for (uint32_t i = 0; i < 200 && base[screen + 608 + i]; ++i) {
        path.push_back(static_cast<char>(base[screen + 608 + i]));
      }
      path += "\\game.swf";
      REXLOG_INFO("[flash] game movie '{}' -> {:08X}", path, movie);
      if (m.list.size() >= 64) m.list.erase(m.list.begin());
      m.list.push_back({movie, std::move(path)});
    }
  }
  __imp__sub_8213FE00(ctx, base);
}

// The movie's scalar deleting destructor (vtable 0x82051C30, slot 0): forget the movie first.
REX_HOOK_RAW(sub_82427320) {
  const uint32_t movie = ctx.r3.u32;
  {
    fablepub::flash::Movies& m = fablepub::flash::GetMovies();
    std::lock_guard lock(m.mutex);
    std::erase_if(m.list, [&](const fablepub::flash::MovieRecord& r) {
      if (r.movie != movie) return false;
      REXLOG_INFO("[flash] movie {:08X} '{}' destroyed", r.movie, r.path);
      return true;
    });
  }
  __imp__sub_82427320(ctx, base);
}
