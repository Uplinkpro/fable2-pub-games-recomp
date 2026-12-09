// fablepub - ReXGlue Recompiled Project
//
// Hooks that replace guest functions with host behaviour (always built).

#include "generated/default/fablepub_funcs.h"

#include "fable_ui.h"
#include "fablepub_app.h"

#include <rex/logging/log_category.h>

#include <bit>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

// XShowAchievementsUI(user): the game asks the console to show its achievements screen. The
// runtime only stubs XamShowAchievementsUI, so open our achievements screen in the game's style
// (fable_ui.h), or the runtime's own overlay when the game's art could not be read.
REX_HOOK_RAW(sub_821973D0) {
  if (!fablepub::fable_ui::ShowAchievements()) fablepub::ShowRuntimeOverlay("achievements");
  ctx.r3.u64 = 0;  // ERROR_SUCCESS
}

// --- Menu labels -------------------------------------------------------------------------------
// "Return to Arcade" calls XamLoaderLaunchTitle with no title, which ends the game here: there is
// no Arcade to go back to. The main menu says "Exit Game" instead. English only: the strings are
// matched exactly, so other languages keep their own text.

namespace {

constexpr uint32_t kStringTable = 0x82507DE0;  // the game's Strings.xus (XUI string table)
constexpr uint32_t kReturnLabel = 86;          // "Return to Arcade" (the trial's end screen)
constexpr uint32_t kReturnTooltip = 133;       // the main menu's tooltip for it
constexpr uint32_t kMainMenuReturnButton = 80;  // MainMenuScene: btnReturnToArcade's handle
constexpr std::u16string_view kOldLabel = u"Return to Arcade";
constexpr std::u16string_view kNewLabel = u"Exit Game";
constexpr std::u16string_view kOldTooltip = u"Exit game and return to Xbox LIVE Arcade";
constexpr std::u16string_view kNewTooltip = u"Close Fable II Pub Games";

uint32_t Load32(const u8* base, uint32_t addr) {
  return static_cast<uint32_t>(base[addr]) << 24 | static_cast<uint32_t>(base[addr + 1]) << 16 |
         static_cast<uint32_t>(base[addr + 2]) << 8 | base[addr + 3];
}

std::u16string ReadWide(const u8* base, uint32_t at, size_t max) {
  std::u16string s;
  for (size_t i = 0; i < max; ++i) {
    const char16_t c = static_cast<char16_t>(base[at + i * 2] << 8 | base[at + i * 2 + 1]);
    if (!c) break;
    s.push_back(c);
  }
  return s;
}

// A string table entry's text, as sub_821D7318 looks it up: table->entries[index]->text.
uint32_t TableString(const u8* base, uint32_t index) {
  const uint32_t table = Load32(base, kStringTable);
  const uint32_t entries = table ? Load32(base, table + 8) : 0;
  const uint32_t entry = entries ? Load32(base, entries + index * 4) : 0;
  return entry ? Load32(base, entry + 4) : 0;
}

// Rewrites a table string in place when it holds the English original (the new text is shorter,
// so it fits). Returns the string's address once it reads `to`, else 0.
uint32_t Relabel(u8* base, uint32_t index, std::u16string_view from, std::u16string_view to) {
  static_assert(true);
  const uint32_t text = TableString(base, index);
  if (!text) return 0;
  const std::u16string now = ReadWide(base, text, from.size() + 1);
  if (now == to) return text;
  if (now != from || to.size() > from.size()) return 0;
  for (size_t i = 0; i <= to.size(); ++i) {
    const char16_t c = i < to.size() ? to[i] : u'\0';
    base[text + i * 2] = static_cast<u8>(c >> 8);
    base[text + i * 2 + 1] = static_cast<u8>(c);
  }
  return text;
}

}  // namespace

// Loads the language's Strings.xus (sub_820A5FF8, at start and on a language change).
REX_HOOK_RAW(sub_820A5FF8) {
  __imp__sub_820A5FF8(ctx, base);
  const bool label = Relabel(base, kReturnLabel, kOldLabel, kNewLabel) != 0;
  const bool tooltip = Relabel(base, kReturnTooltip, kOldTooltip, kNewTooltip) != 0;
  REXLOG_INFO("[menu] string table {:08X} loaded; Exit Game label {}, tooltip {}",
              Load32(base, kStringTable), label ? "set" : "not English",
              tooltip ? "set" : "not English");
}

// --- Main menu without Leaderboards ------------------------------------------------------------
// Leaderboards need Xbox LIVE, which is gone: the button only opened an empty "not signed in"
// dialog. It is hidden the way the game hides "Unlock Full Game" in the full version
// (sub_820ACA18(button, false)), and the buttons under it move up one row.

namespace {

// Element handles on the scene objects: MainMenuScene (sub_820B5A70) and the in-game
// PauseScene (sub_820B6EA8), with the buttons under Leaderboards in screen order.
constexpr uint32_t kMainMenuLeaderboards = 64;
constexpr uint32_t kMainMenuBelowLeaderboards[] = {68, 72, 76, 80};  // Achievements .. Exit Game
constexpr uint32_t kPauseLeaderboards = 24;
constexpr uint32_t kPauseBelowLeaderboards[] = {16, 20};  // Achievements, Cash Out & Exit Game

void Store32(u8* base, uint32_t addr, uint32_t v) {
  base[addr] = static_cast<u8>(v >> 24);
  base[addr + 1] = static_cast<u8>(v >> 16);
  base[addr + 2] = static_cast<u8>(v >> 8);
  base[addr + 3] = static_cast<u8>(v);
}

float LoadFloat(const u8* base, uint32_t addr) { return std::bit_cast<float>(Load32(base, addr)); }

// Calls a guest function with two arguments, with a frame below the current stack, and
// restores every register afterwards.
void CallGuest(PPCContext& ctx, u8* base, PPCFunc* fn, uint32_t r3, uint32_t r4,
               uint32_t call_sp) {
  const PPCContext saved = ctx;
  Store32(base, call_sp, saved.r1.u32);  // back chain
  ctx.r1.u64 = call_sp;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  fn(ctx, base);
  ctx = saved;
}

template <size_t N>
void HideLeaderboards(PPCContext& ctx, u8* base, uint32_t scene, const char* name,
                      uint32_t leaderboards_offset, const uint32_t (&below)[N]) {
  const uint32_t leaderboards = Load32(base, scene + leaderboards_offset);
  const uint32_t next = Load32(base, scene + below[0]);
  if (!leaderboards || !next) return;
  // A position (3 floats) on the guest stack, below the caller's frame; calls go below it.
  const uint32_t vec = (ctx.r1.u32 - 256) & ~15u;
  const uint32_t call_sp = (vec - 128) & ~15u;
  CallGuest(ctx, base, sub_820EA4C0, leaderboards, vec, call_sp);  // get position
  const float top = LoadFloat(base, vec + 4);
  CallGuest(ctx, base, sub_820EA4C0, next, vec, call_sp);
  const float row = LoadFloat(base, vec + 4) - top;
  CallGuest(ctx, base, sub_820ACA18, leaderboards, 0, call_sp);  // hide
  for (const uint32_t offset : below) {
    const uint32_t button = Load32(base, scene + offset);
    if (!button) continue;
    CallGuest(ctx, base, sub_820EA4C0, button, vec, call_sp);
    Store32(base, vec + 4, std::bit_cast<uint32_t>(LoadFloat(base, vec + 4) - row));
    CallGuest(ctx, base, sub_820EA520, button, vec, call_sp);  // set position
  }
  REXLOG_INFO("[menu] {}: Leaderboards hidden, {} buttons moved up {:.0f}", name, N, row);
}

}  // namespace

// MainMenuScene's init (sub_820B5A70) finds its buttons. "Return to Arcade"'s own text comes
// from the scene file, so it gets the relabelled table string; Leaderboards goes.
REX_HOOK_RAW(sub_820B5A70) {
  const uint32_t scene = ctx.r3.u32;
  __imp__sub_820B5A70(ctx, base);
  HideLeaderboards(ctx, base, scene, "main menu", kMainMenuLeaderboards,
                   kMainMenuBelowLeaderboards);
  const uint32_t button = Load32(base, scene + kMainMenuReturnButton);
  const uint32_t text = Relabel(base, kReturnLabel, kOldLabel, kNewLabel);
  if (!button || !text) return;
  const PPCContext saved = ctx;
  ctx.r3.u64 = button;
  ctx.r4.u64 = text;
  sub_820FE378(ctx, base);  // set an element's text (XM_SET_TEXT)
  ctx = saved;
}

// The in-game PauseScene's init (sub_820B6EA8): Leaderboards goes here too.
REX_HOOK_RAW(sub_820B6EA8) {
  const uint32_t scene = ctx.r3.u32;
  __imp__sub_820B6EA8(ctx, base);
  HideLeaderboards(ctx, base, scene, "pause menu", kPauseLeaderboards, kPauseBelowLeaderboards);
}
