// fablepub - read-only access to the game's live XUI element tree.
//
// XUI is statically linked without names; the addresses below were worked out from the generated
// code (docs/POINT_AND_CLICK.md, "XUI internals"). Everything here only reads guest memory and is
// meant for the guest thread, between XUI calls (in the input hooks), so the tree is consistent.
#pragma once

#include <cstdint>
#include <string>

namespace fablepub::xui {

/** Globals that hold the class handles XuiRegisterClass hands out at startup. */
enum class Class : uint32_t {
  kText = 0x825121BC,
  kLabel = 0x825121C0,
  kElement = 0x825121C4,
  kFigure = 0x825121CC,
  kControl = 0x825121D0,
  kVisual = 0x825121D4,
  kScene = 0x825121D8,
  kButton = 0x825121DC,
  kNavButton = 0x825121E0,
  kBackButton = 0x825121E4,
  kCheckbox = 0x825121E8,
  kGroup = 0x825121F8,
  kListItem = 0x82512204,
  kList = 0x82512210,
  kCommonList = 0x82512214,
  kEdit = 0x82512220,
  kImage = 0x82512230,
  kTabScene = 0x82512234,
};

/** Element data block offsets (the XuiElement class data). */
namespace elem {
inline constexpr uint32_t kHandle = 0;   // the element's own handle
inline constexpr uint32_t kId = 4;       // LPCWSTR
inline constexpr uint32_t kWidth = 12;   // float
inline constexpr uint32_t kHeight = 16;  // float
inline constexpr uint32_t kFirstChild = 24;
inline constexpr uint32_t kLastChild = 28;
inline constexpr uint32_t kNext = 32;
inline constexpr uint32_t kPrev = 36;
inline constexpr uint32_t kParent = 40;
inline constexpr uint32_t kPosition = 48;  // float x, y, z
inline constexpr uint32_t kScale = 60;     // float x, y, z
inline constexpr uint32_t kPivot = 88;     // float x, y, z
inline constexpr uint32_t kFlags = 240;
inline constexpr uint32_t kFlagShown = 0x1;
inline constexpr uint32_t kFlagDisabled = 0x4;
}  // namespace elem

/** A 2D affine transform: x' = a x + c y + tx, y' = b x + d y + ty. */
struct Transform {
  float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, tx = 0.0f, ty = 0.0f;

  /** This after `inner`: (this * inner)(p) = this(inner(p)). */
  Transform operator*(const Transform& inner) const {
    return {a * inner.a + c * inner.b,           b * inner.a + d * inner.b,
            a * inner.c + c * inner.d,           b * inner.c + d * inner.d,
            a * inner.tx + c * inner.ty + tx,    b * inner.tx + d * inner.ty + ty};
  }
  void Apply(float x, float y, float& out_x, float& out_y) const {
    out_x = a * x + c * y + tx;
    out_y = b * x + d * y + ty;
  }
};

struct Rect {
  float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
  bool Contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
  float Area() const { return (right - left) * (bottom - top); }
};

/**
 * XUI's view transform, from the scene space (scenes are 1400x900 at (200, 200)) to the 1280x720
 * layout: the game fits the scene into the 90% title-safe height, centred (scale 0.72).
 */
Transform ViewTransform();

/** An element's own transform: position, then scale about its pivot (rotation ignored). */
Transform LocalTransform(const uint8_t* base, uint32_t data);

/** The element's bounds in layout coordinates under its full transform `world` (view included). */
Rect ScreenRect(const uint8_t* base, uint32_t data, const Transform& world);

/** The object handle of an element data block (the one focus and the API use). */
uint32_t Handle(const uint8_t* base, uint32_t data);

/** Returns the data block of a handle for a class, 0 when the handle is stale or not that class. */
uint32_t ClassData(const uint8_t* base, uint32_t handle, Class cls);

/** Returns the element data block of a handle, 0 when stale. */
inline uint32_t ElementData(const uint8_t* base, uint32_t handle) {
  return ClassData(base, handle, Class::kElement);
}

bool IsA(const uint8_t* base, uint32_t handle, Class cls);

/** The element with focus for a user (0-3), falling back to the shared focus. 0 when none. */
uint32_t FocusHandle(const uint8_t* base, uint32_t user);

/** The element's id, ASCII only. */
std::string Id(const uint8_t* base, uint32_t data);

/** A control's text, the label a button or prompt shows (localized), as UTF-8. "" when none. */
std::string ControlText(const uint8_t* base, uint32_t handle);

/** The short name of the most derived known class, for logs. */
const char* ClassName(const uint8_t* base, uint32_t handle);

/** Logs the whole tree that holds the focused element (diagnostics). */
void DumpTree(const uint8_t* base);

uint32_t Load32(const uint8_t* base, uint32_t addr);
float LoadFloat(const uint8_t* base, uint32_t addr);

}  // namespace fablepub::xui
