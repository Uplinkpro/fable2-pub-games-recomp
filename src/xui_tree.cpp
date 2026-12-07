// fablepub - read-only access to the game's live XUI element tree (see xui_tree.h).
//
// XUI internals, from the generated code:
//   handles   low 16 bits index the table at 0x82507E48 (512 entries of 12 bytes per block, block
//             pointers first, count at +544); an entry holds the generation (u16), a valid bit
//             (u16 at +2) and the object record (+4). See sub_820F85C8 / sub_820F7648.
//   records   one per class layer of an object, chained through +4; +0 the layer's handle, +24
//             the class handle, +32 the class data. sub_820F8080 + sub_820F7648 find a layer.
//   focus     the focused handle per user at 0x82513A30 + 4 * user, else the shared one at
//             0x82512260 (XuiProcessInput, sub_820E8F58).

#include "xui_tree.h"

#include <rex/logging/log_category.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

namespace fablepub::xui {
namespace {

constexpr uint32_t kHandleTable = 0x82507E48;
constexpr uint32_t kHandleCount = kHandleTable + 544;
constexpr uint32_t kFocusShared = 0x82512260;
constexpr uint32_t kFocusPerUser = 0x82513A30;
constexpr int kMaxLayers = 16;
constexpr int kMaxNodes = 600;

uint16_t Load16(const uint8_t* base, uint32_t addr) {
  return static_cast<uint16_t>(base[addr] << 8 | base[addr + 1]);
}

uint32_t Record(const uint8_t* base, uint32_t handle) {
  if (!handle) return 0;
  const uint32_t index = handle & 0xFFFF;
  if (index >= Load32(base, kHandleCount)) return 0;
  const uint32_t block = Load32(base, kHandleTable + (index >> 9) * 4);
  if (!block) return 0;
  const uint32_t entry = block + (index & 0x1FF) * 12;
  if (!(Load16(base, entry + 2) & 1) || Load16(base, entry) != (handle >> 16)) return 0;
  return Load32(base, entry + 4);
}

void DumpNode(const uint8_t* base, uint32_t data, int depth, const Transform& parent,
              int& count) {
  for (; data && count < kMaxNodes; data = Load32(base, data + elem::kNext)) {
    ++count;
    const uint32_t handle = Handle(base, data);
    const Transform world = parent * LocalTransform(base, data);
    const Rect r = ScreenRect(base, data, world);
    REXLOG_INFO("[xui] {:{}}{} '{}' h={:08X} pos ({:.0f}, {:.0f}) size {:.0f}x{:.0f} "
                "scale {:.2f},{:.2f} pivot {:.0f},{:.0f} rot {:.2f},{:.2f},{:.2f},{:.2f} "
                "f100={:.2f} flags={:08X} screen ({:.0f}, {:.0f})-({:.0f}, {:.0f})",
                "", depth * 2, ClassName(base, handle), Id(base, data), handle,
                LoadFloat(base, data + elem::kPosition), LoadFloat(base, data + elem::kPosition + 4),
                LoadFloat(base, data + elem::kWidth), LoadFloat(base, data + elem::kHeight),
                LoadFloat(base, data + elem::kScale), LoadFloat(base, data + elem::kScale + 4),
                LoadFloat(base, data + elem::kPivot), LoadFloat(base, data + elem::kPivot + 4),
                LoadFloat(base, data + 72), LoadFloat(base, data + 76), LoadFloat(base, data + 80),
                LoadFloat(base, data + 84), LoadFloat(base, data + 100),
                Load32(base, data + elem::kFlags), r.left, r.top, r.right, r.bottom);
    DumpNode(base, Load32(base, data + elem::kFirstChild), depth + 1, world, count);
  }
}

}  // namespace

uint32_t Load32(const uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, sizeof(v));
  return __builtin_bswap32(v);
}

float LoadFloat(const uint8_t* base, uint32_t addr) {
  const uint32_t bits = Load32(base, addr);
  float f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
}

Transform ViewTransform() {
  constexpr float kScale = 0.72f;  // 0.9 * 720 / 900
  return {kScale, 0.0f, 0.0f, kScale, 640.0f - kScale * 900.0f, 360.0f - kScale * 650.0f};
}

Transform LocalTransform(const uint8_t* base, uint32_t data) {
  const float x = LoadFloat(base, data + elem::kPosition);
  const float y = LoadFloat(base, data + elem::kPosition + 4);
  const float sx = LoadFloat(base, data + elem::kScale);
  const float sy = LoadFloat(base, data + elem::kScale + 4);
  const float px = LoadFloat(base, data + elem::kPivot);
  const float py = LoadFloat(base, data + elem::kPivot + 4);
  return {sx, 0.0f, 0.0f, sy, x + px - sx * px, y + py - sy * py};
}

Rect ScreenRect(const uint8_t* base, uint32_t data, const Transform& world) {
  const float w = LoadFloat(base, data + elem::kWidth);
  const float h = LoadFloat(base, data + elem::kHeight);
  Rect r{1e9f, 1e9f, -1e9f, -1e9f};
  for (const auto& [cx, cy] : {std::pair{0.0f, 0.0f}, {w, 0.0f}, {0.0f, h}, {w, h}}) {
    float x, y;
    world.Apply(cx, cy, x, y);
    r.left = std::min(r.left, x);
    r.top = std::min(r.top, y);
    r.right = std::max(r.right, x);
    r.bottom = std::max(r.bottom, y);
  }
  return r;
}

uint32_t Handle(const uint8_t* base, uint32_t data) {
  const uint32_t record = data ? Record(base, Load32(base, data + elem::kHandle)) : 0;
  const uint32_t object = record ? Load32(base, record + 12) : 0;
  return object ? Load32(base, object) : 0;
}

uint32_t ClassData(const uint8_t* base, uint32_t handle, Class cls) {
  const uint32_t class_handle = Load32(base, static_cast<uint32_t>(cls));
  if (!class_handle) return 0;
  uint32_t record = Record(base, handle);
  for (int i = 0; record && i < kMaxLayers; ++i, record = Load32(base, record + 4)) {
    if (Load32(base, record + 24) == class_handle) {
      const uint32_t layer = Record(base, Load32(base, record));
      return layer ? Load32(base, layer + 32) : 0;
    }
  }
  return 0;
}

bool IsA(const uint8_t* base, uint32_t handle, Class cls) {
  return ClassData(base, handle, cls) != 0;
}

uint32_t FocusHandle(const uint8_t* base, uint32_t user) {
  const uint32_t handle = user < 4 ? Load32(base, kFocusPerUser + 4 * user) : 0;
  return handle ? handle : Load32(base, kFocusShared);
}

std::string Id(const uint8_t* base, uint32_t data) {
  std::string id;
  const uint32_t text = data ? Load32(base, data + elem::kId) : 0;
  for (uint32_t i = 0; text && i < 64; ++i) {
    const uint16_t c = Load16(base, text + 2 * i);
    if (!c) break;
    id.push_back(c < 0x80 ? static_cast<char>(c) : '?');
  }
  return id;
}

const char* ClassName(const uint8_t* base, uint32_t handle) {
  static constexpr std::pair<Class, const char*> kNames[] = {
      {Class::kNavButton, "NavButton"}, {Class::kBackButton, "BackButton"},
      {Class::kButton, "Button"},       {Class::kCheckbox, "Checkbox"},
      {Class::kListItem, "ListItem"},   {Class::kCommonList, "CommonList"},
      {Class::kList, "List"},           {Class::kEdit, "Edit"},
      {Class::kTabScene, "TabScene"},   {Class::kScene, "Scene"},
      {Class::kLabel, "Label"},         {Class::kControl, "Control"},
      {Class::kText, "Text"},           {Class::kImage, "Image"},
      {Class::kGroup, "Group"},         {Class::kFigure, "Figure"},
      {Class::kVisual, "Visual"},       {Class::kElement, "Element"}};
  for (const auto& [cls, name] : kNames) {
    if (IsA(base, handle, cls)) return name;
  }
  return "?";
}

void DumpTree(const uint8_t* base) {
  for (uint32_t user = 0; user < 4; ++user) {
    REXLOG_INFO("[xui] focus user {}: {:08X}", user, Load32(base, kFocusPerUser + 4 * user));
  }
  REXLOG_INFO("[xui] focus shared: {:08X}", Load32(base, kFocusShared));
  const uint32_t focus = FocusHandle(base, 0);
  uint32_t data = ElementData(base, focus);
  if (!data) {
    REXLOG_INFO("[xui] no focused element");
    return;
  }
  REXLOG_INFO("[xui] focused: {} '{}'", ClassName(base, focus), Id(base, data));
  // The class layers of the focused element's scene: the game's own scene class is one of them.
  for (uint32_t d = data; d; d = Load32(base, d + elem::kParent)) {
    const uint32_t h = Handle(base, d);
    if (!IsA(base, h, Class::kScene)) continue;
    REXLOG_INFO("[xui] scene '{}' layers:", Id(base, d));
    uint32_t record = Record(base, h);
    for (int i = 0; record && i < kMaxLayers; ++i, record = Load32(base, record + 4)) {
      const uint32_t layer = Record(base, Load32(base, record));
      const uint32_t layer_data = layer ? Load32(base, layer + 32) : 0;
      const uint32_t at92 = layer_data ? Load32(base, layer_data + 92) : 0;
      const bool plausible = at92 >= 0x40000000 && at92 < 0x50000000;
      REXLOG_INFO("[xui]   class {:08X} data {:08X} +92 {:08X} -> +20 {:08X}",
                  Load32(base, record + 24), layer_data, at92,
                  plausible ? Load32(base, at92 + 20) : 0);
    }
    break;
  }
  for (int i = 0; i < 64; ++i) {
    const uint32_t parent = Load32(base, data + elem::kParent);
    if (!parent) break;
    data = parent;
  }
  int count = 0;
  DumpNode(base, data, 0, ViewTransform(), count);
  REXLOG_INFO("[xui] {} elements", count);
}

}  // namespace fablepub::xui
