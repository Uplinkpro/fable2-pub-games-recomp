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

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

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

// Diagnostics only: whether guest memory is committed, so a probe never faults on a stray value.
bool Readable(const uint8_t* base, uint32_t addr, size_t len) {
#ifdef _WIN32
  MEMORY_BASIC_INFORMATION info;
  if (!VirtualQuery(base + addr, &info, sizeof(info))) return false;
  if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
  return base + addr + len <= static_cast<const uint8_t*>(info.BaseAddress) + info.RegionSize;
#else
  (void)base, (void)addr, (void)len;
  return false;
#endif
}

// A printable UTF-16 string at a guest address, or "" (diagnostics).
std::string ProbeWide(const uint8_t* base, uint32_t addr) {
  if (addr < 0x40000000 || !Readable(base, addr, 128)) return {};
  std::string s;
  for (uint32_t i = 0; i < 64; ++i) {
    const uint16_t c = static_cast<uint16_t>(base[addr + 2 * i] << 8 | base[addr + 2 * i + 1]);
    if (!c) break;
    if (c < 0x20 || c > 0x7E) return {};
    s.push_back(static_cast<char>(c));
  }
  return s.size() >= 2 ? s : std::string();
}

uint32_t Record(const uint8_t* base, uint32_t handle);

// Logs the strings each class layer of an element points at, directly or through one more
// pointer (diagnostics: where XUI keeps a control's text).
void ProbeLayers(const uint8_t* base, uint32_t handle) {
  uint32_t record = Record(base, handle);
  for (int layer_index = 0; record && layer_index < kMaxLayers;
       ++layer_index, record = Load32(base, record + 4)) {
    const uint32_t layer = Record(base, Load32(base, record));
    const uint32_t data = layer ? Load32(base, layer + 32) : 0;
    if (!data || !Readable(base, data, 160)) continue;
    for (uint32_t i = 0; i < 40; ++i) {
      const uint32_t p = Load32(base, data + 4 * i);
      std::string s = ProbeWide(base, p);
      if (s.empty() && p >= 0x40000000 && Readable(base, p, 8)) {
        s = ProbeWide(base, Load32(base, p));
        if (!s.empty()) s = "*" + s;
      }
      if (!s.empty()) {
        REXLOG_INFO("[xui]     layer {} class {:08X} +{}: '{}'", layer_index,
                    Load32(base, record + 24), i * 4, s);
      }
    }
  }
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
    ProbeLayers(base, handle);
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

std::string ControlText(const uint8_t* base, uint32_t handle) {
  // XuiControl's class data: +8 the visual's name, +28/+32 the navigation neighbours, +44 the text.
  const uint32_t data = ClassData(base, handle, Class::kControl);
  const uint32_t text = data ? Load32(base, data + 44) : 0;
  if (!text || !Readable(base, text, 2)) return {};
  std::string out;
  for (uint32_t i = 0; i < 128 && Readable(base, text + 2 * i, 2); ++i) {
    uint32_t c = Load16(base, text + 2 * i);
    if (!c) break;
    if (c >= 0xD800 && c < 0xDC00) {  // a surrogate pair
      const uint32_t low = Load16(base, text + 2 * i + 2);
      if (low < 0xDC00 || low >= 0xE000) break;
      c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
      ++i;
    }
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
      out.push_back(static_cast<char>(0xC0 | c >> 6));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | c >> 12));
      out.push_back(static_cast<char>(0x80 | (c >> 6 & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | c >> 18));
      out.push_back(static_cast<char>(0x80 | (c >> 12 & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c >> 6 & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
  }
  return out;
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
