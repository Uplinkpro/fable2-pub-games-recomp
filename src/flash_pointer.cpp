// fablepub - point and click inside the Flash screens (see flash_pointer.h).

#include "flash_pointer.h"

#include "generated/default/fablepub_funcs.h"

#include "flash_movie.h"
#include "virtual_pad.h"

#include <rex/logging/log_category.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <deque>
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

// CardMenu's own Left/Right/Up/Down rules, to plan a path of D-pad steps.
enum Dir { kLeft, kRight, kUp, kDown };
constexpr std::array<const char*, 4> kDirCalls = {"_root.cardMenu.Left", "_root.cardMenu.Right",
                                                  "_root.cardMenu.Up", "_root.cardMenu.Down"};

int Step(const CardMenu& m, int sel, Dir dir) {
  const int r = m.per_row, n = m.selections;
  switch (dir) {
    case kLeft: {
      if (r <= 1) return sel;
      int v = sel / r * r + (sel - 1 + r) % r;
      for (int guard = 0; v >= n && guard < r; ++guard) v = v / r * r + (v - 1 + r) % r;
      return v;
    }
    case kRight: {
      if (r <= 1) return sel;
      int v = sel / r * r + (sel + 1) % r;
      if (v >= n) v = v / r * r;
      return v;
    }
    case kUp: {
      if (m.per_column <= 1) return sel;
      int v = sel - r;
      if (v < 0) v = r * m.per_column + v;
      for (int guard = 0; v >= n && guard < m.per_column; ++guard) v -= r;
      return v;
    }
    case kDown: {
      if (m.per_column <= 1) return sel;
      int v = sel + r;
      if (v >= n) v %= r;
      return v;
    }
  }
  return sel;
}

std::vector<Dir> PathTo(const CardMenu& m, int from, int to) {
  std::vector<int> previous(m.selections, -1);
  std::vector<Dir> how(m.selections, kLeft);
  std::deque<int> queue{from};
  previous[from] = from;
  while (!queue.empty() && previous[to] < 0) {
    const int at = queue.front();
    queue.pop_front();
    for (Dir d : {kRight, kLeft, kDown, kUp}) {
      const int next = Step(m, at, d);
      if (next < 0 || next >= m.selections || previous[next] >= 0) continue;
      previous[next] = at;
      how[next] = d;
      queue.push_back(next);
    }
  }
  std::vector<Dir> path;
  if (previous[to] < 0) return path;
  for (int at = to; at != from; at = previous[at]) path.insert(path.begin(), how[at]);
  return path;
}

void MoveSelection(PPCContext& ctx, uint8_t* base, uint32_t movie, const CardMenu& m, int target) {
  if (target == m.selected || m.selected < 0 || m.selected >= m.selections) return;
  for (Dir d : PathTo(m, m.selected, target)) flash::Invoke(ctx, base, movie, kDirCalls[d]);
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

// --- Overlay menus (OverlayManager: banking, pause and the other in-game dialogs) --------------
// Each is a clip under _root.overlays with rows line<N>, a highlight select<N> on the current
// row, and prompts button1..3. The current row only changes through the D-pad (the menu redraws
// its highlight when its own navigation moves), so hover steps there with real D-pad presses.

constexpr const char* kOverlayNames[] = {
    "overlay_banksub",    "overlay_bank",       "overlay_cashout",      "overlay_shim_settings",
    "overlay_shim_merge", "overlay_shim_pause", "overlay_shim",         "overlay_help",
    "overlay_quicktips",  "overlay_starrating", "overlay_tournamentwin", "overlay_alert1",
    "overlay_alert2",     "overlay_controller", "overlay_tutorial",      "overlay_tutorial2"};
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
  for (int n = 1; n <= 3; ++n) {
    const std::string clip = overlay + ".button" + std::to_string(n);
    if (!Shown(ctx, base, movie, clip) || !HitTest(ctx, base, movie, clip, x, y)) continue;
    if (const uint32_t button = IconButton(ctx, base, movie, clip + ".button", "overlay")) {
      return button;
    }
  }
  return 0;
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
    // Legends _root.button1..5: an icon ("button") and a label.
    for (int n = 1; n <= 6; ++n) {
      const std::string clip = "_root.button" + std::to_string(n);
      if (!Shown(ctx, base, movie, clip) || !HitTest(ctx, base, movie, clip, x, y)) continue;
      if (const uint32_t button = IconButton(ctx, base, movie, clip + ".button", "legend")) {
        return button;
      }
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

}  // namespace

bool Hover(PPCContext& ctx, uint8_t* base, float x, float y) {
  std::string path;
  const uint32_t movie = flash::NewestInteractiveMovie(&path);
  if (!movie) return false;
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
  double stage_x, stage_y;
  ToStage(x, y, stage_x, stage_y);
  const Game game = GameOf(ctx, base, movie);
  if (game != Game::kNone) {
    // An open menu overlay takes every click; nothing reaches the table under it. Tutorial
    // hints are not modal: the tutorial asks you to play the table they sit on.
    const std::string overlay = ActiveOverlay(ctx, base, movie);
    if (!overlay.empty()) {
      if (const uint32_t button = OverlayPromptAt(ctx, base, movie, overlay, stage_x, stage_y)) {
        vpad::Tap(vpad::Lane::kPointerPrimary, button);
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
      vpad::Tap(vpad::Lane::kPointerPrimary, button);
      REXLOG_INFO("[pointer] click at ({:.0f}, {:.0f}): game prompt {:05X}", x, y, button);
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

void Tick(PPCContext& ctx, uint8_t* base) {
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
