// fablepub - the achievements screen, in the game's own style (fable_ui.h).
//
// The main menu's Achievements button asks the console for its achievements screen
// (XShowAchievementsUI, fablepub_hooks.cpp). This is that screen, drawn like the game's own
// dialogs: a parchment sheet with scrolled gold corners, the heading flourish, each achievement on
// a card with its icon in a gold frame (a brass padlock on the locked ones), and the B prompt to
// go back. It lists the achievements the runtime keeps (TitleRuntime::GetAchievementManager) with
// their icons from the game's XDBF.
//
// Mouse, touch, keyboard and pad all work. While it is open the pad hooks hand it the pad's
// presses and the game sees an idle pad (virtual_pad.h, SetCapture).

#include "fable_ui_internal.h"

#include "virtual_pad.h"

#include <rex/filesystem/xdbf.h>
#include <rex/kernel/title_runtime.h>
#include <rex/title.h>
#include <rex/ui/ui_system.h>
#include <rex/xam/achievement_manager.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

namespace fablepub::fable_ui {
namespace {

// XINPUT_KEYSTROKE virtual keys (VK_PAD_*).
constexpr uint16_t kPadB = 0x5801;
constexpr uint16_t kPadUp = 0x5810;
constexpr uint16_t kPadDown = 0x5811;
constexpr uint16_t kPadLeft = 0x5812;
constexpr uint16_t kPadRight = 0x5813;
constexpr uint16_t kPadBack = 0x5815;
constexpr uint16_t kStickUp = 0x5820;
constexpr uint16_t kStickDown = 0x5821;
constexpr uint16_t kStickRight = 0x5822;
constexpr uint16_t kStickLeft = 0x5823;

constexpr int kColumns = 2;
constexpr float kCardMin = 64.0f;  // cards shrink down to this to fit the sheet, then scroll
constexpr float kCardMax = 84.0f;
constexpr float kFadeSeconds = 0.18f;

struct Card {
  rex::Achievement achievement;
  Image icon;
};

ImFont* Font() { return GameFont() ? GameFont() : ImGui::GetFont(); }

ImVec2 Measure(float size, std::string_view text, float wrap = 0.0f) {
  return Font()->CalcTextSizeA(size, FLT_MAX, wrap, text.data(), text.data() + text.size());
}

void Text(ImDrawList& dl, float size, ImVec2 pos, ImU32 color, std::string_view text,
          float wrap = 0.0f) {
  dl.AddText(Font(), size, pos, color, text.data(), text.data() + text.size(), wrap);
}

// The achievement icons, decoded once (they stay registered for the life of the program).
Image IconOf(rex::kernel::TitleRuntime& title, uint32_t image_id) {
  static auto* cache = new std::unordered_map<uint32_t, Image>();
  if (image_id == 0) return {};
  if (auto it = cache->find(image_id); it != cache->end()) return it->second;
  Image image;
  if (auto db = title.GetTitleXDBF(); db && db->IsValid()) {
    const rex::filesystem::XDBFBlock block =
        db->GetEntry(rex::filesystem::XDBFSection::kImage, image_id);
    if (block && block.size != 0) {
      image = MakeImage(std::as_bytes(std::span(block.buffer, block.size)));
    }
  }
  (*cache)[image_id] = image;
  return image;
}

std::string UnlockDate(uint64_t filetime) {
  if (filetime == 0) return {};
  using namespace std::chrono;
  static constexpr const char* kMonths[] = {"January", "February", "March",     "April",
                                            "May",     "June",     "July",      "August",
                                            "September", "October", "November", "December"};
  const auto unix_seconds =
      static_cast<int64_t>(filetime / 10'000'000ull) - int64_t{11'644'473'600};
  const year_month_day date{floor<days>(sys_seconds{seconds{unix_seconds}})};
  if (!date.ok()) return {};
  return std::format("{} {} {}", static_cast<unsigned>(date.day()),
                     kMonths[static_cast<unsigned>(date.month()) - 1],
                     static_cast<int>(date.year()));
}

class AchievementsScreen final : public rex::ui::DialogBase {
 public:
  void Open(rex::ui::IUISystem& ui, rex::kernel::TitleRuntime& title) {
    if (open_) return;
    title_ = &title;
    Refresh();
    focus_ = 0;
    scroll_to_focus_ = true;
    closing_ = false;
    open_ = true;
    opened_at_ = -1.0;
    SetModalOpen(true);
    guard_ = ui.AddDialog(*this);
  }

  bool Draw(ImGuiIO& io) override;

  void OnClose() override {
    open_ = false;
    SetModalOpen(false);
  }

 private:
  void Refresh() {
    rex::xam::IAchievementManager& manager = title_->GetAchievementManager();
    cards_.clear();
    for (rex::Achievement achievement : manager.ListAchievements()) {
      achievement.unlocked = manager.IsUnlocked(achievement.id);
      achievement.unlock_time = manager.GetUnlockTime(achievement.id).value_or(0);
      cards_.push_back({std::move(achievement), {}});
    }
    icons_loaded_ = false;
  }

  void Move(int dx, int dy) {
    const int count = static_cast<int>(cards_.size());
    if (count == 0) return;
    const int rows = (count + kColumns - 1) / kColumns;
    const int column = std::clamp(focus_ % kColumns + dx, 0, kColumns - 1);
    const int row = std::clamp(focus_ / kColumns + dy, 0, rows - 1);
    focus_ = std::min(row * kColumns + column, count - 1);
    scroll_to_focus_ = true;
  }

  void HandleInput(const ImVec2& sheet_min, const ImVec2& sheet_max) {
    uint16_t vk = 0;
    while (vpad::TakeCapturedKey(vk)) {
      switch (vk) {
        case kPadB:
        case kPadBack:
          closing_ = true;
          break;
        case kPadUp:
        case kStickUp:
          Move(0, -1);
          break;
        case kPadDown:
        case kStickDown:
          Move(0, 1);
          break;
        case kPadLeft:
        case kStickLeft:
          Move(-1, 0);
          break;
        case kPadRight:
        case kStickRight:
          Move(1, 0);
          break;
        default:
          break;
      }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Backspace, false) ||
        ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      closing_ = true;
    }
    // A click on the table around the sheet puts it away too.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !ImGui::IsMouseHoveringRect(sheet_min, sheet_max, false)) {
      closing_ = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) Move(0, -1);
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) Move(0, 1);
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) Move(-1, 0);
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) Move(1, 0);
  }

  void DrawCard(ImDrawList& dl, const Card& card, ImVec2 a, ImVec2 b, bool focused, float fade);

  rex::kernel::TitleRuntime* title_ = nullptr;
  std::vector<Card> cards_;
  rex::ScopeGuard guard_;
  int focus_ = 0;
  bool open_ = false;
  bool closing_ = false;
  bool scroll_to_focus_ = false;
  bool icons_loaded_ = false;
  double opened_at_ = -1.0;
};

void AchievementsScreen::DrawCard(ImDrawList& dl, const Card& card, ImVec2 a, ImVec2 b,
                                  bool focused, float fade) {
  const rex::Achievement& achievement = card.achievement;
  const bool got = achievement.unlocked;
  const float icon_size = std::min(56.0f, b.y - a.y - 18.0f);

  dl.AddRectFilled(a, b, Fade(got ? IM_COL32(201, 151, 52, 46) : IM_COL32(43, 26, 14, 14), fade),
                   8.0f);
  if (focused) dl.AddRectFilled(a, b, Fade(IM_COL32(222, 170, 70, 58), fade), 8.0f);
  dl.AddRect(a, b, Fade(got ? IM_COL32(176, 122, 34, 150) : IM_COL32(92, 66, 44, 56), fade), 8.0f,
             0, 1.2f);
  if (focused) DrawFocus(dl, a, b, fade);

  // The icon in its gold frame; a padlock hangs on the locked ones.
  const ImVec2 icon_min(a.x + 12.0f, (a.y + b.y - icon_size) * 0.5f);
  const ImVec2 icon_max = icon_min + ImVec2(icon_size, icon_size);
  if (card.icon) {
    DrawImage(dl, card.icon, icon_min, icon_max,
              Fade(got ? IM_COL32_WHITE : IM_COL32(118, 104, 92, 255), fade));
  } else {
    dl.AddRectFilled(icon_min, icon_max, Fade(IM_COL32(92, 66, 44, 60), fade));
  }
  DrawIconFrame(dl, icon_min, icon_max, fade);
  if (!got) {
    const Image& lock = GetArt(Art::kLocked);
    if (lock) {
      // The padlock fills columns 44..218 of its 256x256 art.
      const float h = 30.0f, w = h * lock.width / lock.height;
      const ImVec2 lock_min(icon_max.x - w * 0.62f, icon_max.y - h * 0.8f);
      DrawImage(dl, lock, lock_min, lock_min + ImVec2(w, h), Fade(IM_COL32_WHITE, fade));
    }
  }

  // Gamerscore and unlock date on the right, name and description beside the icon.
  const float text_x = icon_max.x + 16.0f;
  const float right = b.x - 14.0f;
  const std::string score = std::format("{} G", achievement.gamerscore);
  const ImVec2 score_size = Measure(19.0f, score);
  Text(dl, 19.0f, ImVec2(right - score_size.x, a.y + 10.0f),
       Fade(got ? ink::kGoldDark : ink::kLocked, fade), score);
  float side = score_size.x;
  if (got) {
    const std::string date = UnlockDate(achievement.unlock_time);
    if (!date.empty()) {
      const ImVec2 date_size = Measure(13.0f, date);
      Text(dl, 13.0f, ImVec2(right - date_size.x, b.y - date_size.y - 12.0f),
           Fade(ink::kFaded, fade), date);
      side = std::max(side, date_size.x);
    }
  }

  dl.PushClipRect(a, ImVec2(right - score_size.x - 10.0f, b.y), true);
  Text(dl, 20.0f, ImVec2(text_x, a.y + 8.0f), Fade(got ? ink::kText : ink::kLocked, fade),
       achievement.label);
  dl.PopClipRect();
  const std::string& description = achievement.GetDescription();
  dl.PushClipRect(a, b, true);
  Text(dl, 15.0f, ImVec2(text_x, a.y + 33.0f), Fade(got ? ink::kSoft : ink::kLocked, fade),
       description, right - side - 12.0f - text_x);
  dl.PopClipRect();
}

bool AchievementsScreen::Draw(ImGuiIO& io) {
  if (closing_) return false;
  const double now = ImGui::GetTime();
  if (opened_at_ < 0.0) opened_at_ = now;
  const float fade = std::clamp(static_cast<float>(now - opened_at_) / kFadeSeconds, 0.0f, 1.0f);
  if (!icons_loaded_) {
    for (Card& card : cards_) card.icon = IconOf(*title_, card.achievement.image_id);
    icons_loaded_ = true;
  }

  const ImVec2 size(std::min(io.DisplaySize.x - 110.0f, 1000.0f),
                    std::min(io.DisplaySize.y - 24.0f, 690.0f));
  const ImVec2 pos = (io.DisplaySize - size) * 0.5f;
  HandleInput(pos, pos + size);

  // The game dims behind the sheet.
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                                                IM_COL32(10, 5, 2, static_cast<int>(150 * fade)));

  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
  ImGui::Begin("Achievements##fable", nullptr, kFlags);
  ImDrawList& dl = *ImGui::GetWindowDrawList();
  dl.PushClipRectFullScreen();
  DrawPaper(dl, pos, pos + size, Paper::kWide, fade);
  dl.PopClipRect();

  const float centre = pos.x + size.x * 0.5f;
  const float left = pos.x + 80.0f, right = pos.x + size.x - 80.0f;
  float y = pos.y + 30.0f;

  // Heading and flourish.
  constexpr std::string_view kHeading = "Achievements";
  const ImVec2 heading = Measure(kHeadingSize, kHeading);
  Text(dl, kHeadingSize, ImVec2(centre - heading.x * 0.5f, y), Fade(ink::kText, fade), kHeading);
  y += heading.y + 8.0f;
  DrawOrnament(dl, ImVec2(centre, y), 320.0f, fade);
  y += 20.0f;

  // How far along: count, gamerscore and a gold bar.
  int unlocked = 0;
  uint32_t earned = 0, total = 0;
  for (const Card& card : cards_) {
    total += card.achievement.gamerscore;
    if (card.achievement.unlocked) {
      ++unlocked;
      earned += card.achievement.gamerscore;
    }
  }
  const std::string count = std::format("{} of {} unlocked", unlocked, cards_.size());
  Text(dl, 20.0f, ImVec2(left, y), Fade(ink::kSoft, fade), count);
  const std::string score = std::format("{} / {} G", earned, total);
  const ImVec2 score_size = Measure(20.0f, score);
  Text(dl, 20.0f, ImVec2(right - score_size.x, y), Fade(ink::kGoldDark, fade), score);
  y += 28.0f;
  const ImVec2 bar_min(left, y), bar_max(right, y + 10.0f);
  dl.AddRectFilled(bar_min, bar_max, Fade(IM_COL32(43, 26, 14, 34), fade), 5.0f);
  const float done = cards_.empty() ? 0.0f : static_cast<float>(unlocked) / cards_.size();
  if (done > 0.0f) {
    const float fill = bar_min.x + (bar_max.x - bar_min.x) * done;
    dl.AddRectFilled(bar_min, ImVec2(fill, bar_max.y), Fade(ink::kGold, fade), 5.0f);
    dl.AddRectFilled(ImVec2(bar_min.x + 3.0f, bar_min.y + 2.0f), ImVec2(fill - 3.0f, bar_min.y + 4.0f),
                     Fade(IM_COL32(255, 240, 190, 255), fade * 0.55f), 2.0f);
  }
  dl.AddRect(bar_min, bar_max, Fade(IM_COL32(92, 66, 44, 255), fade * 0.45f), 5.0f);
  y += 24.0f;

  // The B prompt to go back, bottom right; it answers clicks too.
  const float footer = pos.y + size.y - 50.0f;
  {
    const Image& b_icon = GetArt(Art::kButtonB);
    constexpr std::string_view kBack = "Back";
    const ImVec2 back = Measure(21.0f, kBack);
    const float icon_h = 34.0f;
    const float icon_w = b_icon ? icon_h * b_icon.width / b_icon.height : 0.0f;
    const ImVec2 text_pos(right - back.x, footer - back.y * 0.5f);
    const ImVec2 icon_min(text_pos.x - icon_w - 8.0f, footer - icon_h * 0.5f);
    const ImVec2 hit_min(icon_min.x - 6.0f, footer - 22.0f), hit_max(right + 6.0f, footer + 22.0f);
    const bool hovered = ImGui::IsMouseHoveringRect(hit_min, hit_max);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) closing_ = true;
    if (b_icon) DrawImage(dl, b_icon, icon_min, icon_min + ImVec2(icon_w, icon_h), Fade(IM_COL32_WHITE, fade));
    Text(dl, 21.0f, text_pos, Fade(hovered ? ink::kCrimson : ink::kText, fade), kBack);
  }

  // The cards, two to a row, in a scrolling region between the bar and the prompt.
  const float pad = 12.0f;
  const ImVec2 area_min(left - pad, y), area_max(right + pad, footer - 30.0f);
  ImGui::SetCursorScreenPos(area_min);
  ImGui::BeginChild("##cards", area_max - area_min, ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
  ImDrawList& cards = *ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetCursorScreenPos() + ImVec2(pad, 8.0f);
  const float gap_x = 18.0f, gap_y = 10.0f;
  const float card_w = (right - left - gap_x) / kColumns;
  const int rows = (static_cast<int>(cards_.size()) + kColumns - 1) / kColumns;
  // As tall as fits all the rows on the sheet, within limits; past that the cards scroll.
  const float view = area_max.y - area_min.y;
  const float card_h =
      rows > 0 ? std::clamp((view - 18.0f - (rows - 1) * gap_y) / rows, kCardMin, kCardMax)
               : kCardMax;
  const bool mouse_moved = io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f;
  for (int i = 0; i < static_cast<int>(cards_.size()); ++i) {
    const int row = i / kColumns, column = i % kColumns;
    const ImVec2 a = origin + ImVec2(column * (card_w + gap_x), row * (card_h + gap_y));
    const ImVec2 b = a + ImVec2(card_w, card_h);
    if (mouse_moved && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(a, b)) focus_ = i;
    DrawCard(cards, cards_[i], a, b, i == focus_, fade);
  }
  const float content = rows * card_h + std::max(rows - 1, 0) * gap_y + 18.0f;
  ImGui::Dummy(ImVec2(area_max.x - area_min.x, content));
  if (scroll_to_focus_ && !cards_.empty()) {
    const float top = (focus_ / kColumns) * (card_h + gap_y);
    const float scroll = ImGui::GetScrollY();
    if (top < scroll) ImGui::SetScrollY(top);
    if (top + card_h + 18.0f > scroll + view) ImGui::SetScrollY(top + card_h + 18.0f - view);
    scroll_to_focus_ = false;
  }
  // More below or above: a soft hint at the edge.
  const float scroll_y = ImGui::GetScrollY(), scroll_max = ImGui::GetScrollMaxY();
  ImGui::EndChild();
  if (scroll_max > 0.0f) {
    const ImU32 hint = Fade(ink::kGoldDark, fade * 0.8f);
    if (scroll_y < scroll_max - 1.0f) {
      dl.AddTriangleFilled(ImVec2(centre - 8.0f, area_max.y + 4.0f), ImVec2(centre + 8.0f, area_max.y + 4.0f),
                           ImVec2(centre, area_max.y + 12.0f), hint);
    }
    if (scroll_y > 1.0f) {
      dl.AddTriangleFilled(ImVec2(centre - 8.0f, area_min.y - 2.0f), ImVec2(centre + 8.0f, area_min.y - 2.0f),
                           ImVec2(centre, area_min.y - 10.0f), hint);
    }
  }

  ImGui::End();
  ImGui::PopStyleVar(2);
  return !closing_;
}

AchievementsScreen& Screen() {
  static auto* screen = new AchievementsScreen();  // kept for the life of the program
  return *screen;
}

}  // namespace

void OpenAchievements(rex::ui::IUISystem& ui, rex::hid::IInputSystem&,
                      rex::kernel::TitleRuntime& title) {
  Screen().Open(ui, title);
}

}  // namespace fablepub::fable_ui
