// fablepub - calls into the game's Scaleform (GFx 2.x) movies from host code.
//
// The movie interface (GFxMovieView) is reached through its vtable, the way the game's own host
// code does it (docs/POINT_AND_CLICK.md, "Flash internals"):
//   +44 SetVariable(path, const GFxValue& value, SetVarType)
//   +48 GetVariable(GFxValue* out, path)
//   +68 Invoke(path, GFxValue* result, const char* format, ...)
//   +72 Invoke(path, GFxValue* result, const GFxValue* args, UInt count)
// GFxValue is 16 bytes: type (u32) at +0, value at +8 (double for numbers).
// Every call here runs guest code, so it must be made on the guest thread from inside a hook.
#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>

struct PPCContext;

namespace fablepub::flash {

/** GFxValue types. */
enum ValueType : uint32_t {
  kUndefined = 0,
  kNull = 1,
  kBoolean = 2,
  kNumber = 3,
  kString = 4,
};

struct Value {
  uint32_t type = kUndefined;
  double number = 0.0;
  bool boolean = false;
  std::string text;

  bool IsNumber() const { return type == kNumber; }
  double AsNumber(double fallback = 0.0) const {
    return type == kNumber ? number : type == kBoolean ? (boolean ? 1.0 : 0.0) : fallback;
  }
  bool AsBool() const { return type == kBoolean ? boolean : type == kNumber && number != 0.0; }
};

/** An argument for Invoke and SetVariable: a number, a boolean or a string (which must outlive
 * the call). */
struct Arg {
  uint32_t type;
  double number;
  const char* text = nullptr;
  static Arg Number(double v) { return {kNumber, v, nullptr}; }
  static Arg Bool(bool v) { return {kBoolean, v ? 1.0 : 0.0, nullptr}; }
  static Arg String(const char* s) { return {kString, 0.0, s}; }
};

/** Reads a variable or property by path ("_root.cardMenu.selectedCard", "_root.mc._x"). */
bool GetVariable(PPCContext& ctx, uint8_t* base, uint32_t movie, const char* path, Value& out);

/** Sets a variable by path. */
bool SetVariable(PPCContext& ctx, uint8_t* base, uint32_t movie, const char* path,
                 const Arg& value);

/** Calls an ActionScript function by path, with number or boolean arguments. */
bool Invoke(PPCContext& ctx, uint8_t* base, uint32_t movie, const char* path,
            std::initializer_list<Arg> args = {}, Value* result = nullptr);

/** The game's live movies by file name: the newest created from a path containing `name`, or 0. */
uint32_t FindMovie(const char* name);

/** The newest live movie other than the menu background and logo, with its path, or 0. */
uint32_t NewestInteractiveMovie(std::string* path = nullptr);

/** Logs every movie created so far (diagnostics). */
void LogMovies();

}  // namespace fablepub::flash
