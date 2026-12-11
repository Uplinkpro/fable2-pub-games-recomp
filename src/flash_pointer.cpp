// fablepub - point and click inside the Flash screens (see flash_pointer.h).

#include "flash_pointer.h"

#include "generated/default/fablepub_funcs.h"

#include "flash_movie.h"
#include "pointer_input.h"
#include "virtual_pad.h"

#include <rex/logging/log_category.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace fablepub::flash_pointer {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using flash::Arg;
using flash::Value;

// The movies share XUI's stage: 1800x1300, shown at 0.72 into the 1280x720 layout.
constexpr double kViewScale = 0.72;
constexpr double kViewX = -8.0;
constexpr double kViewY = -108.0;
constexpr int kMaxCards = 100;
// A clicked card is activated once the selection has had time to move there.
constexpr auto kActivateDelay = 250ms;

void ToStage(float x, float y, double& stage_x, double& stage_y) {
  stage_x = (x - kViewX) / kViewScale;
  stage_y = (y - kViewY) / kViewScale;
}

int Number(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& path, int fallback) {
  Value v;
  if (!flash::GetVariable(ctx, base, movie, path.c_str(), v) || !v.IsNumber()) return fallback;
  return static_cast<int>(v.number);
}

bool Bool(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& path) {
  Value v;
  return flash::GetVariable(ctx, base, movie, path.c_str(), v) && v.AsBool();
}

double Real(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& path,
            double fallback) {
  Value v;
  if (!flash::GetVariable(ctx, base, movie, path.c_str(), v) || !v.IsNumber()) return fallback;
  return v.number;
}

// A clip's stage position and the x scale its parent applies, from the _x/_y and scale chain
// down from _root (prompts are never rotated). False when the clip does not exist.
bool StagePos(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& path, double& x,
              double& y, double& parent_scale) {
  x = Real(ctx, base, movie, "_root._x", 0.0);
  y = Real(ctx, base, movie, "_root._y", 0.0);
  double sx = Real(ctx, base, movie, "_root._xscale", 100.0) / 100.0;
  double sy = Real(ctx, base, movie, "_root._yscale", 100.0) / 100.0;
  parent_scale = sx;
  for (size_t dot = path.find('.'); dot != std::string::npos;) {
    const size_t next = path.find('.', dot + 1);
    const std::string clip = path.substr(0, next);
    Value local;
    if (!flash::GetVariable(ctx, base, movie, (clip + "._x").c_str(), local) ||
        !local.IsNumber()) {
      return false;
    }
    parent_scale = sx;
    x += sx * local.number;
    y += sy * Real(ctx, base, movie, clip + "._y", 0.0);
    sx *= Real(ctx, base, movie, clip + "._xscale", 100.0) / 100.0;
    sy *= Real(ctx, base, movie, clip + "._yscale", 100.0) / 100.0;
    dot = next;
  }
  return true;
}

// --- Card grids (CardMenu) --------------------------------------------------------------------

struct CardMenu {
  int per_row = 0;
  int per_column = 0;
  int selections = 0;
  int selected = 0;
  int first_movie = 0;  // CardMovie index of selection 0
  bool set_mode = false;
  bool frozen = false;
};

bool ReadCardMenu(PPCContext& ctx, uint8_t* base, uint32_t movie, CardMenu& m) {
  m.per_row = Number(ctx, base, movie, "_root.cardMenu.cardsPerRow", -1);
  if (m.per_row < 0) return false;  // not a card menu
  m.per_column = Number(ctx, base, movie, "_root.cardMenu.cardsPerColumn", 1);
  m.selections = std::min(Number(ctx, base, movie, "_root.cardMenu.numberOfSelections", 0), kMaxCards);
  m.selected = Number(ctx, base, movie, "_root.cardMenu.selectedCard", 0);
  m.set_mode = Bool(ctx, base, movie, "_root.cardMenu.SetSelectionMode");
  m.frozen = Bool(ctx, base, movie, "_root.cardMenu.FreezeInput");
  m.first_movie = 0;
  // CardMenu.GetCMovie: in a card set, selection i is CardMovie(StartingCardIndex + i).
  if (!m.set_mode && Number(ctx, base, movie, "_root.cardMenu.numberOfCardSets", 0) > 0) {
    const int set = Number(ctx, base, movie, "_root.cardMenu.selectedCardSet", 0);
    m.first_movie = Number(
        ctx, base, movie, "_root.CardSetData" + std::to_string(set) + ".StartingCardIndex", 0);
  }
  return true;
}

// The selection under a stage position; the selected card wins where cards overlap.
int CardAt(PPCContext& ctx, uint8_t* base, uint32_t movie, const CardMenu& m, double x, double y) {
  int hit = -1;
  for (int i = 0; i < m.selections; ++i) {
    const std::string path = "_root.CardMovie" + std::to_string(m.first_movie + i) + ".hitTest";
    Value result;
    if (!flash::Invoke(ctx, base, movie, path.c_str(),
                       {Arg::Number(x), Arg::Number(y), Arg::Bool(true)}, &result) ||
        !result.AsBool()) {
      continue;
    }
    if (i == m.selected) return i;
    if (hit < 0) hit = i;
  }
  return hit;
}

// Selects a card the way the menu's own Left/Right/Up/Down do once they have picked the next
// card (CardMenu.Right: DeselectCard, LastSelectedCard, selectedCard, SelectCard), straight to the
// target: one card turns away and one comes forward, whatever the layout. The Change Character
// screen lays its cards out by column and steps by column, so walking there with D-pad steps
// planned for rows set off a string of cards.
void MoveSelection(PPCContext& ctx, uint8_t* base, uint32_t movie, const CardMenu& m, int target) {
  if (target == m.selected || m.selected < 0 || m.selected >= m.selections || target < 0 ||
      target >= m.selections || m.frozen) {
    return;
  }
  if (Bool(ctx, base, movie, "_root.cardMenu.AttemptingToMerge")) return;  // Character.Left & co
  // The menu refuses to move while the card it just left is still turning.
  const int last = Number(ctx, base, movie, "_root.cardMenu.LastSelectedCard", -1);
  if (last >= 0 && last != m.selected) {
    const std::string data = "_root.CardData" + std::to_string(m.first_movie + last);
    Value front;
    const bool turned = flash::GetVariable(ctx, base, movie, (data + ".Front").c_str(), front) &&
                        front.type == flash::kBoolean && !front.boolean;
    if (turned || Bool(ctx, base, movie, data + ".Flipping")) return;
  }
  flash::Invoke(ctx, base, movie, "_root.cardMenu.DeselectCard", {Arg::Number(m.selected)});
  flash::SetVariable(ctx, base, movie, "_root.cardMenu.LastSelectedCard", Arg::Number(m.selected));
  flash::SetVariable(ctx, base, movie, "_root.cardMenu.selectedCard", Arg::Number(target));
  flash::Invoke(ctx, base, movie, "_root.cardMenu.SelectCard", {Arg::Number(target)});
}

// --- The games ---------------------------------------------------------------------------------

enum class Game { kNone, kSpinnerbox, kKeystone, kFortunesTower };

// Which game a movie runs, from class constants: MageDice.legendFadeTime is 0.25 (seconds),
// Keystone's 250 (ms); WizardsTower has none, but has YButtonText.
Game GameOf(PPCContext& ctx, uint8_t* base, uint32_t movie) {
  Value v;
  if (flash::GetVariable(ctx, base, movie, "pubGame.legendFadeTime", v) && v.IsNumber()) {
    return v.number < 10.0 ? Game::kSpinnerbox : Game::kKeystone;
  }
  if (flash::GetVariable(ctx, base, movie, "pubGame.YButtonText", v) &&
      v.type == flash::kString) {
    return Game::kFortunesTower;
  }
  return Game::kNone;
}

bool Shown(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& clip) {
  Value visible, alpha;
  if (!flash::GetVariable(ctx, base, movie, (clip + "._visible").c_str(), visible) ||
      visible.type == flash::kUndefined || !visible.AsBool()) {
    return false;
  }
  return flash::GetVariable(ctx, base, movie, (clip + "._alpha").c_str(), alpha) &&
         alpha.AsNumber() > 50.0;
}

bool HitTest(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& clip, double x,
             double y) {
  Value result;
  return flash::Invoke(ctx, base, movie, (clip + ".hitTest").c_str(),
                       {Arg::Number(x), Arg::Number(y), Arg::Bool(true)}, &result) &&
         result.AsBool();
}

// Button prompt icons pick their button by frame label (MageDice.aButtonFrame = "a", ...).
constexpr std::array<std::pair<const char*, uint32_t>, 8> kIconLabels = {{
    {"a", vpad::kA}, {"b", vpad::kB}, {"x", vpad::kX}, {"y", vpad::kY},
    {"lt", vpad::kLeftTrigger}, {"rt", vpad::kRightTrigger},
    // Stick prompts ("Adjust Bet"): a click steps up, as pushing the stick up does; the wheel
    // goes both ways.
    {"ls", vpad::kDpadUp}, {"rs", vpad::kDpadUp}}};

struct IconFrames {
  uint32_t movie = 0;
  std::string kind;                              // which prompt family the icon belongs to
  std::vector<std::pair<int, uint32_t>> frames;  // frame number -> button, first label wins
};
std::vector<IconFrames> g_icons;  // guest thread only

// AS2 has no _currentlabel, so the label frames are learned once per movie and prompt family by
// stepping one icon through the labels and back, within a single call (nothing is drawn between).
uint32_t IconButton(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& icon,
                    const std::string& kind) {
  auto known = std::find_if(g_icons.begin(), g_icons.end(), [&](const IconFrames& f) {
    return f.movie == movie && f.kind == kind;
  });
  if (known == g_icons.end()) {
    const int original = Number(ctx, base, movie, icon + "._currentframe", -1);
    if (original < 0) return 0;
    std::erase_if(g_icons, [&](const IconFrames& f) { return f.movie != movie; });
    IconFrames learned{movie, kind, {}};
    const std::string go = icon + ".gotoAndStop";
    for (const auto& [label, button] : kIconLabels) {
      flash::Invoke(ctx, base, movie, go.c_str(), {Arg::String(label)});
      learned.frames.emplace_back(Number(ctx, base, movie, icon + "._currentframe", -1), button);
    }
    flash::Invoke(ctx, base, movie, go.c_str(), {Arg::Number(original)});
    g_icons.push_back(std::move(learned));
    known = g_icons.end() - 1;
  }
  const int frame = Number(ctx, base, movie, icon + "._currentframe", -1);
  for (const auto& [f, button] : known->frames) {
    if (f == frame) return button;
  }
  return 0;
}

// The prompt a click is on, among prompts laid out in rows (an icon ".button" with its label to
// the right; Spinnerbox has two rows, the others one). A prompt's hit area includes its label's
// fixed-width box, which reaches under the next prompt's icon, so the first hit is not enough:
// the click picks the nearest row, and in it each prompt owns the strip from its icon to the next
// prompt's icon, shown or not. 0 when the click is on no prompt that is up.
uint32_t PromptInRow(PPCContext& ctx, uint8_t* base, uint32_t movie,
                     const std::vector<std::string>& clips, const std::string& kind, double x,
                     double y) {
  struct Icon {
    size_t clip;
    double left, y;
  };
  std::vector<Icon> icons;
  for (size_t i = 0; i < clips.size(); ++i) {
    const std::string icon = clips[i] + ".button";
    double icon_x, icon_y, scale;
    if (!StagePos(ctx, base, movie, icon, icon_x, icon_y, scale)) continue;
    // A full icon width to the left covers the icon whether it is drawn from its centre or edge.
    icons.push_back({i, icon_x - scale * Real(ctx, base, movie, icon + "._width", 0.0), icon_y});
  }
  if (icons.empty()) return 0;
  const auto nearest = std::min_element(icons.begin(), icons.end(), [&](auto& a, auto& b) {
    return std::abs(a.y - y) < std::abs(b.y - y);
  });
  constexpr double kSameRow = 25.0;  // stage units
  int owner = -1;
  double owner_left = 0.0;
  for (const Icon& icon : icons) {
    if (std::abs(icon.y - nearest->y) > kSameRow || icon.left > x) continue;
    if (owner < 0 || icon.left > owner_left) {
      owner = static_cast<int>(icon.clip);
      owner_left = icon.left;
    }
  }
  if (owner < 0) return 0;
  const std::string& clip = clips[owner];
  if (!Shown(ctx, base, movie, clip) || !HitTest(ctx, base, movie, clip, x, y)) return 0;
  return IconButton(ctx, base, movie, clip + ".button", kind);
}

// --- Trigger prompts ------------------------------------------------------------------------------
// LT and RT prompts (odds, quick tips, stats) show their overlay only while the trigger is held, so
// a click holds the trigger down until the next click.

struct Latch {
  uint32_t movie = 0;
  uint32_t button = 0;
};
Latch g_latch;  // guest thread only

void ReleaseLatch(const char* why) {
  if (!g_latch.button) return;
  vpad::Hold(vpad::Lane::kPointerLatch, g_latch.button, false);
  REXLOG_INFO("[pointer] release {:05X} ({})", g_latch.button, why);
  g_latch = {};
}

// Presses a clicked prompt's button: a tap, or for a trigger a hold until the next click.
void HoldOrTap(uint32_t movie, uint32_t button) {
  if (button & (vpad::kLeftTrigger | vpad::kRightTrigger)) {
    vpad::Hold(vpad::Lane::kPointerLatch, button, true);
    g_latch = {movie, button};
    return;
  }
  vpad::Tap(vpad::Lane::kPointerPrimary, button);
}

// --- Overlay menus (OverlayManager: banking, pause and the other in-game dialogs) --------------
// Each is a clip under _root.overlays with rows line<N>, a highlight select<N> on the current
// row, and prompts button1..3. The current row only changes through the D-pad (the menu redraws
// its highlight when its own navigation moves), so hover steps there with real D-pad presses.

// By instance name: OverlayManager attaches the yes/no alerts (library symbols overlay_alert1 and
// overlay_alert2) as overlay_quitgame ("Are you certain?"), overlay_needchips and overlay_star.
// The alerts come first: they open over the menus that asked.
constexpr const char* kOverlayNames[] = {
    "overlay_quitgame",      "overlay_needchips",  "overlay_star",       "overlay_cashout",
    "overlay_banksub",       "overlay_bank",       "overlay_shim_settings", "overlay_shim_merge",
    "overlay_shim_pause",    "overlay_shim",       "overlay_help",       "overlay_quicktips",
    "overlay_controller",    "overlay_tournamentwin", "overlay_standings", "overlay_tutorial",
    "overlay_tutorial2"};
constexpr int kMaxRows = 10;
constexpr auto kRowStepTime = 140ms;  // one D-pad press and release, as the menus read them

bool IsHint(const std::string& overlay) {
  return overlay.find("overlay_tutorial") != std::string::npos;
}

std::string ActiveOverlay(PPCContext& ctx, uint8_t* base, uint32_t movie) {
  for (const char* name : kOverlayNames) {
    const std::string clip = std::string("_root.overlays.") + name;
    if (Shown(ctx, base, movie, clip)) return clip;
  }
  return {};
}

int OverlayRowAt(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& overlay,
                 double x, double y) {
  // Only a menu has rows to pick: its highlights select<N>. The dialogs (the bank's amounts, the
  // cash-out summary) name their lines of text line<N> too, and those are not to be pressed.
  Value highlight;
  if (!flash::GetVariable(ctx, base, movie, (overlay + ".select0._visible").c_str(), highlight) ||
      highlight.type == flash::kUndefined) {
    return -1;
  }
  for (int n = 0; n < kMaxRows; ++n) {
    const std::string line = overlay + ".line" + std::to_string(n);
    Value visible;
    if (!flash::GetVariable(ctx, base, movie, (line + "._visible").c_str(), visible) ||
        visible.type == flash::kUndefined) {
      break;
    }
    if (visible.AsBool() && HitTest(ctx, base, movie, line, x, y)) return n;
  }
  return -1;
}

int OverlayCurrentRow(PPCContext& ctx, uint8_t* base, uint32_t movie, const std::string& overlay) {
  for (int n = 0; n < kMaxRows; ++n) {
    if (Shown(ctx, base, movie, overlay + ".select" + std::to_string(n))) return n;
  }
  return -1;
}

uint32_t OverlayPromptAt(PPCContext& ctx, uint8_t* base, uint32_t movie,
                         const std::string& overlay, double x, double y) {
  std::vector<std::string> clips;
  for (int n = 1; n <= 3; ++n) clips.push_back(overlay + ".button" + std::to_string(n));
  return PromptInRow(ctx, base, movie, clips, "overlay", x, y);
}

Clock::time_point g_rows_busy_until;  // guest thread only

// Presses the D-pad toward a row, unless earlier presses are still being read.
Clock::duration StepRows(int from, int to) {
  const auto now = Clock::now();
  if (from < 0 || from == to || now < g_rows_busy_until) return {};
  const int steps = std::abs(to - from);
  for (int i = 0; i < steps; ++i) {
    vpad::Tap(vpad::Lane::kPointerSteps, to > from ? vpad::kDpadDown : vpad::kDpadUp,
              vpad::kPadState);
  }
  const Clock::duration busy = kRowStepTime * steps;
  g_rows_busy_until = now + busy;
  return busy;
}

// The pad button of the prompt under a stage position, 0 when none.
uint32_t PromptAt(PPCContext& ctx, uint8_t* base, uint32_t movie, Game game, double x, double y) {
  if (game == Game::kKeystone && Shown(ctx, base, movie, "_root.notice") &&
      Shown(ctx, base, movie, "_root.notice.button1") &&
      HitTest(ctx, base, movie, "_root.notice.button1", x, y)) {
    // The centre notice's prompt ("Inside Bets").
    if (const uint32_t button =
            IconButton(ctx, base, movie, "_root.notice.button1.button", "legend")) {
      return button;
    }
  }
  if (game == Game::kSpinnerbox || game == Game::kKeystone) {
    // Legends _root.button1..5 along the bottom: an icon ("button") and a label.
    std::vector<std::string> clips;
    for (int n = 1; n <= 6; ++n) clips.push_back("_root.button" + std::to_string(n));
    if (const uint32_t button = PromptInRow(ctx, base, movie, clips, "legend", x, y)) {
      return button;
    }
  } else if (game == Game::kFortunesTower) {
    // Prompts are an icon <B>button and a label <B>ButtonText. "Change Bet" is the stick (LS):
    // a click steps the bet up, as pushing the stick up does; the wheel goes both ways.
    static constexpr std::pair<const char*, uint32_t> kButtons[] = {
        {"A", vpad::kA},   {"B", vpad::kB},           {"X", vpad::kX},
        {"Y", vpad::kY},   {"LT", vpad::kLeftTrigger}, {"RT", vpad::kRightTrigger},
        {"LS", vpad::kDpadUp}};
    auto prompt_at = [&](const std::string& parent, int* shown, uint32_t* only) -> uint32_t {
      for (const auto& [name, button] : kButtons) {
        // The icon says whether the prompt is up: a tutorial step clears a label's text but
        // only fades its icon, and an empty label still hit-tests.
        const std::string icon = parent + name + "button";
        if (!Shown(ctx, base, movie, icon)) continue;
        if (shown) ++*shown;
        if (only) *only = button;
        if (HitTest(ctx, base, movie, icon, x, y) ||
            HitTest(ctx, base, movie, parent + name + "ButtonText", x, y)) {
          return button;
        }
      }
      return 0;
    };
    // The tutorial's panel (WizardsTower.DisplayTutorialDialog) has its own prompts; the
    // table's stay hidden for the whole tutorial (SetButtonText returns early).
    constexpr const char* kPanel = "_root.foregroundclip.Tutorial";
    if (Shown(ctx, base, movie, kPanel)) {
      int shown = 0;
      uint32_t only = 0;
      if (const uint32_t button = prompt_at(std::string(kPanel) + ".TClip.", &shown, &only)) {
        return button;
      }
      // While the panel is up the game waits for its prompt and takes no other input, so a
      // click anywhere answers its one prompt ("Continue", "Deal Hand", "Adjust Bet", ...).
      // The last step offers two (End Tutorial, Tower Odds): those need a hit.
      if (shown == 1) return only;
    }
    // WizardsTower.SetButtonText: _root.<B>button and _root.<B>ButtonText.
    if (const uint32_t button = prompt_at("_root.", nullptr, nullptr)) return button;
  }
  return 0;
}

// Keystone's bet spots: ids 0-15 are the arch (out3-out18), 16-45 the inside bets. Their
// highlight clips _root.overs.<name>over double as hit areas.
std::string SpotName(int id) {
  static constexpr const char* kSpecial[] = {"keystone", "high",  "low",    "odd",    "even",
                                             "red",      "black", "pair",   "straight", "trips",
                                             "trip2s",   "trip3s", "trip4s", "trip5s"};
  if (id < 16) return "out" + std::to_string(id + 3);
  if (id < 32) return "in" + std::to_string(id - 13);
  return kSpecial[id - 32];
}

std::string SpotClip(int id) { return "_root.overs." + SpotName(id) + "over"; }

// The current spot while the game takes bets (its highlight is up and input is not blocked).
int KeystoneCursor(PPCContext& ctx, uint8_t* base, uint32_t movie) {
  const int current = Number(ctx, base, movie, "pubGame.current", -1);
  if (current < 0 || current > 45) return -1;
  if (Bool(ctx, base, movie, "pubGame.blockGameInput")) return -1;
  Value alpha;
  if (!flash::GetVariable(ctx, base, movie, (SpotClip(current) + "._alpha").c_str(), alpha) ||
      alpha.AsNumber() < 50.0) {
    return -1;
  }
  return current;
}

int SpotAt(PPCContext& ctx, uint8_t* base, uint32_t movie, int current, double x, double y) {
  const int first = current < 16 ? 0 : 16, last = current < 16 ? 15 : 45;  // the current group
  for (int id = first; id <= last; ++id) {
    if (HitTest(ctx, base, movie, SpotClip(id), x, y)) return id;
  }
  return -1;
}

void JumpToSpot(PPCContext& ctx, uint8_t* base, uint32_t movie, int id) {
  flash::Invoke(ctx, base, movie, "pubGame.JumpToNewLocation", {Arg::Number(id), Arg::Bool(false)});
  // What Keystone.Bet does after its own Navigate moves the cursor.
  flash::SetVariable(ctx, base, movie, "pubGame.blockIncreaseBet", Arg::Bool(true));
  flash::SetVariable(ctx, base, movie, "pubGame.blockDecreaseBet", Arg::Bool(true));
  flash::SetVariable(ctx, base, movie, "pubGame.betLimitReached", Arg::Bool(false));
}

// --- Delayed activation --------------------------------------------------------------------------

enum class Pick { kCard, kSpot, kOverlayRow };

struct PendingActivate {
  uint32_t movie = 0;
  Pick kind = Pick::kCard;
  int target = -1;
  Clock::time_point at;
  std::string overlay;
};
PendingActivate g_pending;  // guest thread only

// --- Bet buttons ----------------------------------------------------------------------------------
// Fortune's Tower and Spinnerbox change the table bet with the stick or D-pad, Keystone the bet on
// the chosen spot with A and B: nothing there to click. The bet buttons are a slim tab of two
// chevrons on the side of the game's own bet panel (fable_ui draws them in the game's art).

// Each game's bet panel and its plate, the gold-framed board, in the panel clip's own
// coordinates (read from the SWFs). The clip's bounding box is no use here: the plate's drop
// shadow and the sparkles that play over its frame reach well past the board.
struct BetPanel {
  Game game;
  const char* clip;
  double x0, y0, x1, y1;
};
constexpr BetPanel kBetPanels[] = {
    {Game::kFortunesTower, "_root.BetInfo", -142.0, -72.0, 143.5, 67.0},
    {Game::kSpinnerbox, "_root.betStats", 37.5, 15.0, 277.0, 133.0},
    {Game::kKeystone, "_root.spaceStats", -209.0, -79.0, 152.0, 84.0},
};

struct StageBox {
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// Where a panel's plate is on the stage, from the clip's live position and scale.
bool PlateBox(PPCContext& ctx, uint8_t* base, uint32_t movie, const BetPanel& panel,
              StageBox& out) {
  double x, y, parent_scale;
  if (!StagePos(ctx, base, movie, panel.clip, x, y, parent_scale)) return false;
  const std::string clip = panel.clip;
  const double sx = parent_scale * Real(ctx, base, movie, clip + "._xscale", 100.0) / 100.0;
  const double sy = parent_scale * Real(ctx, base, movie, clip + "._yscale", 100.0) / 100.0;
  out = {x + panel.x0 * sx, y + panel.y0 * sy, x + panel.x1 * sx, y + panel.y1 * sy};
  return out.x1 > out.x0 && out.y1 > out.y0;
}

bool g_menu_over = false;  // guest thread only

std::mutex g_bet_mutex;
BetButtons g_bet;                // published for fable_ui; guarded by g_bet_mutex
Game g_bet_game = Game::kNone;   // guest thread only
Clock::time_point g_bet_updated;  // guest thread only
Clock::time_point g_bet_pressed_at;

// Spinnerbox shows "Adjust Bet" (the stick's legend) while its bet can change.
bool AdjustBetShown(PPCContext& ctx, uint8_t* base, uint32_t movie) {
  for (int n = 1; n <= 6; ++n) {
    const std::string clip = "_root.button" + std::to_string(n);
    if (Shown(ctx, base, movie, clip) &&
        IconButton(ctx, base, movie, clip + ".button", "legend") == vpad::kDpadUp) {
      return true;
    }
  }
  return false;
}

// Whether the bet buttons show, and beside which panel. A few times a second, while the pointer
// is in use: controller players never see them.
void UpdateBetButtons(PPCContext& ctx, uint8_t* base) {
  const auto now = Clock::now();
  if (now - g_bet_updated < 100ms) return;
  g_bet_updated = now;
  BetButtons next;
  Game game = Game::kNone;
  const uint32_t movie =
      pointer::RecentlyUsed() && !g_menu_over ? flash::NewestInteractiveMovie() : 0;
  if (movie) game = GameOf(ctx, base, movie);
  if (game != Game::kNone) {
    const std::string overlay = ActiveOverlay(ctx, base, movie);
    bool takes_bets = false;
    if (overlay.empty() || IsHint(overlay)) {
      switch (game) {
        case Game::kFortunesTower:
          // The stick's "Change Bet" legend shows while the bet can change (tables whose limit
          // is above the minimum); the tutorial's own step for it shows the legend in its panel.
          takes_bets = Shown(ctx, base, movie, "_root.LSbutton") ||
                       Bool(ctx, base, movie, "pubGame.TutorialPauseUntilLS");
          break;
        case Game::kSpinnerbox:
          takes_bets = AdjustBetShown(ctx, base, movie);
          break;
        case Game::kKeystone:
          takes_bets = KeystoneCursor(ctx, base, movie) >= 0;
          break;
        default:
          break;
      }
    }
    const BetPanel* panel = nullptr;
    for (const BetPanel& p : kBetPanels) {
      if (p.game == game) panel = &p;
    }
    StageBox box;
    if (takes_bets && panel && Shown(ctx, base, movie, panel->clip) &&
        PlateBox(ctx, base, movie, *panel, box)) {
      next.shown = true;
      next.panel_x0 = static_cast<float>(box.x0 * kViewScale + kViewX);
      next.panel_y0 = static_cast<float>(box.y0 * kViewScale + kViewY);
      next.panel_x1 = static_cast<float>(box.x1 * kViewScale + kViewX);
      next.panel_y1 = static_cast<float>(box.y1 * kViewScale + kViewY);
      next.on_left = next.panel_x1 + 44.0f > 1270.0f;
    }
  }
  std::lock_guard lock(g_bet_mutex);
  if (next.shown != g_bet.shown) {
    float tab[4] = {}, up[4] = {}, down[4] = {};
    if (next.shown) BetButtonRects(next, tab, up, down);
    REXLOG_INFO("[pointer] bet buttons {} (up {:.0f}x{:.0f}, down {:.0f}x{:.0f})",
                next.shown ? "shown" : "hidden", (up[0] + up[2]) * 0.5f, (up[1] + up[3]) * 0.5f,
                (down[0] + down[2]) * 0.5f, (down[1] + down[3]) * 0.5f);
  }
  next.hot = next.shown ? g_bet.hot : 0;
  next.pressed = now - g_bet_pressed_at < 160ms ? g_bet.pressed : 0;
  g_bet = next;
  g_bet_game = game;
}

// 1 (up) or 2 (down) under a layout position, 0 when none.
int BetButtonAt(float x, float y) {
  std::lock_guard lock(g_bet_mutex);
  if (!g_bet.shown) return 0;
  float tab[4], up[4], down[4];
  BetButtonRects(g_bet, tab, up, down);
  auto in = [&](const float r[4]) { return x >= r[0] && x < r[2] && y >= r[1] && y < r[3]; };
  return in(up) ? 1 : in(down) ? 2 : 0;
}

void PressBetButton(int which) {
  // Keystone: A and B raise and lower the bet on the chosen spot; the others step the table bet
  // as the stick does.
  const bool keystone = g_bet_game == Game::kKeystone;
  const uint32_t button = which == 1 ? (keystone ? vpad::kA : vpad::kDpadUp)
                                     : (keystone ? vpad::kB : vpad::kDpadDown);
  vpad::Tap(vpad::Lane::kPointerPrimary, button);
  std::lock_guard lock(g_bet_mutex);
  g_bet.pressed = which;
  g_bet_pressed_at = Clock::now();
}

// --- Sliders ------------------------------------------------------------------------------------
// Pay Debt's amount (TransferScreen.swf), the tables' bank (borrow and repay) and their settings
// (sound and music volume): a thumb that runs from an end marker thumb0 to thumb1, its value kept
// by the script, which moves the thumb and the numbers from it every frame. The stick changes the
// value a step at a time; a press on the bar sets it there and drags it.

// Pay Debt: one dialog, _root.overlay_banksub, with the prompts button1 (A, Confirm) and button2
// (B, Cancel). The scene hands A and B to TransferScreen.AButton and BButton.
constexpr const char* kTransfer = "_root.overlay_banksub";

bool IsTransferScreen(const std::string& path) {
  return path.find("TransferScreen") != std::string::npos;
}

struct Slider {
  std::string thumb0, thumb1;  // where the thumb's left edge sits at nothing and at all
  std::string value;           // the script's variable
  std::string max;             // its limit, or "" for max_value
  double max_value = 0.0;
  double step = 1.0;
  std::string overlay;  // a settings slider: its overlay, whose current row it must be
  int row = -1;
};

std::vector<Slider> SlidersOnScreen(PPCContext& ctx, uint8_t* base, uint32_t movie,
                                    const std::string& path) {
  std::vector<Slider> out;
  if (IsTransferScreen(path)) {
    const std::string clip = kTransfer;
    if (Shown(ctx, base, movie, clip)) {
      out.push_back({clip + ".thumb0", clip + ".thumb1", "_root.cardMenu.bankSliderDelta",
                     "_root.cardMenu.bankSliderMax"});
    }
    return out;
  }
  if (GameOf(ctx, base, movie) == Game::kNone) return out;
  // OverlayManager keeps both on itself (pubGame.overlayManager) and draws them in its overlays.
  const std::string overlay = ActiveOverlay(ctx, base, movie);
  if (overlay == "_root.overlays.overlay_banksub") {
    out.push_back({overlay + ".thumb0", overlay + ".thumb1",
                   "pubGame.overlayManager.bankSliderDelta", "pubGame.overlayManager.bankSliderMax"});
  } else if (overlay == "_root.overlays.overlay_shim_settings") {
    // Volumes 0 to 10 in halves; the stick changes the chosen row's, shimSliderDelta.
    for (const auto& [name, row] : {std::pair{"Sound", 0}, std::pair{"Music", 1}}) {
      out.push_back({overlay + ".thumb0" + name, overlay + ".thumb1" + name,
                     "pubGame.overlayManager.shimSliderDelta", "", 10.0, 0.5, overlay, row});
    }
  }
  return out;
}

// A slider's bar on the stage: from the thumb's place at nothing to its far edge at all, and a
// band about the bar tall enough to press on.
bool SliderTrack(PPCContext& ctx, uint8_t* base, uint32_t movie, const Slider& slider,
                 StageBox& track, double& thumb_width) {
  double x0, y0, x1, y1, s0, s1;
  if (!StagePos(ctx, base, movie, slider.thumb0, x0, y0, s0) ||
      !StagePos(ctx, base, movie, slider.thumb1, x1, y1, s1) || x1 <= x0) {
    return false;
  }
  // The thumb's box: the markers are copies of it, hidden.
  thumb_width = s0 * Real(ctx, base, movie, slider.thumb0 + "._width", 13.0);
  const double height = s0 * Real(ctx, base, movie, slider.thumb0 + "._height", 35.0);
  track = {x0, y0 - 0.5 * height, x1 + thumb_width, y0 + 1.5 * height};
  return true;
}

std::mutex g_slider_mutex;
std::vector<std::array<float, 4>> g_slider_tracks;  // layout coordinates; guarded
Clock::time_point g_slider_updated;                 // guest thread only

void UpdateSlider(PPCContext& ctx, uint8_t* base) {
  const auto now = Clock::now();
  if (now - g_slider_updated < 100ms) return;
  g_slider_updated = now;
  std::vector<std::array<float, 4>> tracks;
  std::string path;
  if (const uint32_t movie = flash::NewestInteractiveMovie(&path)) {
    for (const Slider& slider : SlidersOnScreen(ctx, base, movie, path)) {
      StageBox track;
      double thumb_width;
      if (!SliderTrack(ctx, base, movie, slider, track, thumb_width)) continue;
      tracks.push_back({static_cast<float>(track.x0 * kViewScale + kViewX),
                        static_cast<float>(track.y0 * kViewScale + kViewY),
                        static_cast<float>(track.x1 * kViewScale + kViewX),
                        static_cast<float>(track.y1 * kViewScale + kViewY)});
    }
  }
  std::lock_guard lock(g_slider_mutex);
  if (tracks.size() != g_slider_tracks.size()) {
    for (const auto& t : tracks) {
      REXLOG_INFO("[pointer] slider ({:.0f}, {:.0f})-({:.0f}, {:.0f})", t[0], t[1], t[2], t[3]);
    }
    if (tracks.empty()) REXLOG_INFO("[pointer] sliders gone");
  }
  g_slider_tracks = std::move(tracks);
}

// A click on the Pay Debt dialog: its prompts, or the slider (a press there is normally a slide).
ClickResult TransferClick(PPCContext& ctx, uint8_t* base, uint32_t movie, double x, double y) {
  const std::string clip = kTransfer;
  if (const uint32_t button =
          PromptInRow(ctx, base, movie, {clip + ".button1", clip + ".button2"}, "transfer", x, y)) {
    vpad::Tap(vpad::Lane::kPointerPrimary, button);
    REXLOG_INFO("[pointer] click Pay Debt prompt {:05X}", button);
    return ClickResult::kHandled;
  }
  REXLOG_INFO("[pointer] click Pay Debt at ({:.0f}, {:.0f}): nothing there", x, y);
  return ClickResult::kMissed;
}

}  // namespace

bool SliderAt(float x, float y) {
  std::lock_guard lock(g_slider_mutex);
  return std::any_of(g_slider_tracks.begin(), g_slider_tracks.end(), [&](const auto& t) {
    return x >= t[0] - 8.0f && x < t[2] + 8.0f && y >= t[1] && y < t[3];
  });
}

bool WheelSlides() {
  std::lock_guard lock(g_slider_mutex);
  return !g_slider_tracks.empty();
}

void Slide(PPCContext& ctx, uint8_t* base, float x, float y) {
  std::string path;
  const uint32_t movie = flash::NewestInteractiveMovie(&path);
  if (!movie) return;
  double stage_x, stage_y;
  ToStage(x, y, stage_x, stage_y);
  // The slider pressed: the one whose bar is nearest, up or down (a drag may stray off it).
  const Slider* best = nullptr;
  StageBox best_track;
  double best_thumb = 0.0, best_distance = 0.0;
  const std::vector<Slider> sliders = SlidersOnScreen(ctx, base, movie, path);
  for (const Slider& slider : sliders) {
    StageBox track;
    double thumb_width;
    if (!SliderTrack(ctx, base, movie, slider, track, thumb_width)) continue;
    const double distance = std::abs((track.y0 + track.y1) * 0.5 - stage_y);
    if (!best || distance < best_distance) {
      best = &slider;
      best_track = track;
      best_thumb = thumb_width;
      best_distance = distance;
    }
  }
  if (!best) return;
  // A settings row takes the stick only while it is the chosen one: move there first.
  if (best->row >= 0) {
    const int current = OverlayCurrentRow(ctx, base, movie, best->overlay);
    if (current != best->row) {
      StepRows(current, best->row);
      return;
    }
  }
  // The thumb's middle follows the pointer.
  const double span = best_track.x1 - best_thumb - best_track.x0;
  const double along = std::clamp((stage_x - best_thumb * 0.5 - best_track.x0) / span, 0.0, 1.0);
  const double max =
      best->max.empty() ? best->max_value : Real(ctx, base, movie, best->max, 0.0);
  const double value = std::round(along * max / best->step) * best->step;
  if (value == Real(ctx, base, movie, best->value, -1.0)) return;
  flash::SetVariable(ctx, base, movie, best->value.c_str(), Arg::Number(value));
  REXLOG_INFO("[pointer] slider {} to {} of {}", best->value, value, max);
}

bool StatsCardOpen(PPCContext& ctx, uint8_t* base) {
  std::string path;
  const uint32_t movie = flash::NewestInteractiveMovie(&path);
  if (!movie || path.find("Character") == std::string::npos) return false;
  // Character.TriggerActivate: triggerToggle flips the chosen card over; on the show and bank
  // screens (SCREEN_SHOW 1, SCREEN_BANK 3) it comes up big over the dimmed menu.
  if (!Bool(ctx, base, movie, "_root.cardMenu.triggerToggle")) return false;
  const int screen = Number(ctx, base, movie, "_root.cardMenu.CurrentScreen", -1);
  return screen == 1 || screen == 3;
}

BetButtons GetBetButtons() {
  std::lock_guard lock(g_bet_mutex);
  return g_bet;
}

void BetButtonRects(const BetButtons& b, float tab[4], float up[4], float down[4]) {
  const float h = b.panel_y1 - b.panel_y0;
  const float w = std::clamp(h * 0.3f, 24.0f, 30.0f);
  const float x0 = b.on_left ? b.panel_x0 - 4.0f - w : b.panel_x1 + 4.0f;
  const float mid = (b.panel_y0 + b.panel_y1) * 0.5f;
  const float t[4] = {x0, b.panel_y0, x0 + w, b.panel_y1};
  const float u[4] = {x0, b.panel_y0, x0 + w, mid};
  const float d[4] = {x0, mid, x0 + w, b.panel_y1};
  std::copy(t, t + 4, tab);
  std::copy(u, u + 4, up);
  std::copy(d, d + 4, down);
}

bool Hover(PPCContext& ctx, uint8_t* base, float x, float y) {
  std::string path;
  const uint32_t movie = flash::NewestInteractiveMovie(&path);
  if (!movie) return false;
  const int bet_hot = BetButtonAt(x, y);
  {
    std::lock_guard lock(g_bet_mutex);
    g_bet.hot = bet_hot;
  }
  if (bet_hot) return true;
  double stage_x, stage_y;
  ToStage(x, y, stage_x, stage_y);
  const Game game = GameOf(ctx, base, movie);
  if (game != Game::kNone) {
    const std::string overlay = ActiveOverlay(ctx, base, movie);
    if (!overlay.empty() && !IsHint(overlay)) {
      const int row = OverlayRowAt(ctx, base, movie, overlay, stage_x, stage_y);
      if (row < 0) return false;
      const int current = OverlayCurrentRow(ctx, base, movie, overlay);
      if (current >= 0 && row != current && StepRows(current, row) > Clock::duration::zero()) {
        REXLOG_INFO("[pointer] hover {} row {} (was {})", overlay, row, current);
      }
      return true;
    }
  }
  if (game == Game::kKeystone) {
    const int current = KeystoneCursor(ctx, base, movie);
    if (current < 0) return false;
    const int spot = SpotAt(ctx, base, movie, current, stage_x, stage_y);
    if (spot < 0) return false;
    if (spot != current) {
      JumpToSpot(ctx, base, movie, spot);
      REXLOG_INFO("[pointer] hover spot {} (was {})", SpotName(spot), SpotName(current));
    }
    return true;
  }
  CardMenu m;
  if (!ReadCardMenu(ctx, base, movie, m) || m.set_mode || m.frozen || m.selections <= 0) {
    return false;
  }
  const int card = CardAt(ctx, base, movie, m, stage_x, stage_y);
  if (card < 0) return false;
  // A card flipped to its info side holds the selection (CardMenu.Left & co refuse to move).
  Value front;
  const std::string front_path =
      "_root.CardData" + std::to_string(m.first_movie + m.selected) + ".Front";
  if (flash::GetVariable(ctx, base, movie, front_path.c_str(), front) &&
      front.type == flash::kBoolean && !front.boolean) {
    return true;
  }
  if (card != m.selected) {
    MoveSelection(ctx, base, movie, m, card);
    const int now = Number(ctx, base, movie, "_root.cardMenu.selectedCard", m.selected);
    if (now != m.selected) REXLOG_INFO("[pointer] hover card {} (was {})", now, m.selected);
  }
  return true;
}

ClickResult Click(PPCContext& ctx, uint8_t* base, float x, float y) {
  std::string path;
  const uint32_t movie = flash::NewestInteractiveMovie(&path);
  if (!movie) return ClickResult::kNoAdapter;
  // A click while a trigger prompt is held only lets it go (closes its odds or tips overlay).
  if (g_latch.button) {
    ReleaseLatch("click");
    return ClickResult::kHandled;
  }
  if (const int which = BetButtonAt(x, y)) {
    PressBetButton(which);
    REXLOG_INFO("[pointer] click bet {}", which == 1 ? "up" : "down");
    return ClickResult::kHandled;
  }
  double stage_x, stage_y;
  ToStage(x, y, stage_x, stage_y);
  const Game game = GameOf(ctx, base, movie);
  if (game != Game::kNone) {
    // An open menu overlay takes every click; nothing reaches the table under it. Tutorial
    // hints are not modal: the tutorial asks you to play the table they sit on.
    const std::string overlay = ActiveOverlay(ctx, base, movie);
    if (!overlay.empty()) {
      if (const uint32_t button = OverlayPromptAt(ctx, base, movie, overlay, stage_x, stage_y)) {
        HoldOrTap(movie, button);
        REXLOG_INFO("[pointer] click {} prompt {:05X}", overlay, button);
        return ClickResult::kHandled;
      }
    }
    if (!overlay.empty() && !IsHint(overlay)) {
      const int row = OverlayRowAt(ctx, base, movie, overlay, stage_x, stage_y);
      if (row < 0) {
        REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): outside {}", x, y, overlay);
        return ClickResult::kMissed;
      }
      const int current = OverlayCurrentRow(ctx, base, movie, overlay);
      if (row == current || current < 0) {
        vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA);
        REXLOG_INFO("[pointer] click {} row {}: A", overlay, row);
      } else {
        const Clock::duration busy = StepRows(current, row);
        g_pending = {movie, Pick::kOverlayRow, row, Clock::now() + busy + kRowStepTime, overlay};
        REXLOG_INFO("[pointer] click {} row {} (was {}): move there, then A", overlay, row,
                    current);
      }
      return ClickResult::kHandled;
    }
    if (const uint32_t button = PromptAt(ctx, base, movie, game, stage_x, stage_y)) {
      HoldOrTap(movie, button);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): game prompt {:05X}{}", x, y, button,
                  g_latch.button ? " (held until the next click)" : "");
      return ClickResult::kHandled;
    }
    if (game == Game::kKeystone) {
      const int current = KeystoneCursor(ctx, base, movie);
      const int spot = current < 0 ? -1 : SpotAt(ctx, base, movie, current, stage_x, stage_y);
      if (spot < 0) return ClickResult::kMissed;
      if (spot == current) {
        vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA);  // raise the bet on it
        REXLOG_INFO("[pointer] click spot {}: A", SpotName(spot));
      } else {
        JumpToSpot(ctx, base, movie, spot);
        g_pending = {movie, Pick::kSpot, spot, Clock::now() + kActivateDelay};
        REXLOG_INFO("[pointer] click spot {}: move there, then A", SpotName(spot));
      }
      return ClickResult::kHandled;
    }
    if (game == Game::kSpinnerbox) {
      vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA);  // the machine: spin
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): spin (A)", x, y);
      return ClickResult::kHandled;
    }
    REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): no prompt there", x, y);
    return ClickResult::kMissed;
  }
  if (IsTransferScreen(path)) return TransferClick(ctx, base, movie, stage_x, stage_y);
  CardMenu m;
  if (!ReadCardMenu(ctx, base, movie, m)) return ClickResult::kNoAdapter;
  // The gallery's "play the tutorial first?" question (GameGallery.CardActivated).
  if (Shown(ctx, base, movie, "_root.TutorialChoice")) {
    for (const char* clip : {"_root.TutorialChoice.button1", "_root.TutorialChoice.button2"}) {
      if (!HitTest(ctx, base, movie, clip, stage_x, stage_y)) continue;
      if (const uint32_t button =
              IconButton(ctx, base, movie, std::string(clip) + ".button", "choice")) {
        vpad::Tap(vpad::Lane::kPointerPrimary, button);
        REXLOG_INFO("[pointer] click tutorial choice {:05X}", button);
        return ClickResult::kHandled;
      }
    }
    return ClickResult::kMissed;
  }
  if (m.set_mode || m.selections <= 0) return ClickResult::kMissed;
  const int card = CardAt(ctx, base, movie, m, stage_x, stage_y);
  if (card < 0) {
    REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): no card", x, y);
    return ClickResult::kMissed;
  }
  if (card == m.selected) {
    vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA);
    REXLOG_INFO("[pointer] click card {}: A", card);
  } else {
    MoveSelection(ctx, base, movie, m, card);
    g_pending = {movie, Pick::kCard, card, Clock::now() + kActivateDelay};
    REXLOG_INFO("[pointer] click card {} (was {}): select, then A", card, m.selected);
  }
  return ClickResult::kHandled;
}

void PressPrompt(uint32_t button) { HoldOrTap(flash::NewestInteractiveMovie(), button); }

bool ReleaseHeldPrompt() {
  if (!g_latch.button) return false;
  ReleaseLatch("click");
  return true;
}

void Escape(PPCContext& ctx, uint8_t* base) {
  if (g_latch.button) {
    ReleaseLatch("Escape");
    return;
  }
  const uint32_t movie = flash::NewestInteractiveMovie();
  // The games open their pause menu (Resume, Help, Controls, Settings, Exit) on Start; the
  // menus go back on B.
  const bool in_game = movie && GameOf(ctx, base, movie) != Game::kNone;
  vpad::Tap(vpad::Lane::kPointerKeys, in_game ? vpad::kStart : vpad::kB);
  REXLOG_INFO("[pointer] Escape: {}", in_game ? "Start (pause)" : "B (back)");
}

void SetMenuOver(bool over) { g_menu_over = over; }

void Tick(PPCContext& ctx, uint8_t* base) {
  UpdateBetButtons(ctx, base);
  UpdateSlider(ctx, base);
  if (g_latch.button && flash::NewestInteractiveMovie() != g_latch.movie) {
    ReleaseLatch("screen changed");
  }
  if (g_pending.target < 0 || Clock::now() < g_pending.at) return;
  const PendingActivate pending = g_pending;
  g_pending.target = -1;
  if (flash::NewestInteractiveMovie() != pending.movie) return;
  int now_selected = -1;
  if (pending.kind == Pick::kCard) {
    CardMenu m;
    if (ReadCardMenu(ctx, base, pending.movie, m)) now_selected = m.selected;
  } else if (pending.kind == Pick::kSpot) {
    now_selected = KeystoneCursor(ctx, base, pending.movie);
  } else {
    now_selected = OverlayCurrentRow(ctx, base, pending.movie, pending.overlay);
  }
  if (now_selected != pending.target) {
    REXLOG_INFO("[pointer] {} not selected in time, no A", pending.target);
    return;
  }
  vpad::Tap(vpad::Lane::kPointerPrimary, vpad::kA);
}

}  // namespace fablepub::flash_pointer
