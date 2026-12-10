// fablepub - the game's own menu art and typeface for the runtime screens (fable_ui.h).
//
// Everything comes from the player's copy of the game, through the title's file system: the menu
// typeface (media\Font_EN.ttf, Maiandra GD, the font the game registers with XUI), the padlocks
// (media\Locked.png, media\Unlocked.png) and the menu art packed in media\FablePub.xzp. Nothing is
// shipped with the program.

#include "fable_ui_internal.h"

#include <rex/filesystem/file.h>
#include <rex/filesystem/file_open.h>
#include <rex/filesystem/file_stat.h>
#include <rex/filesystem/file_system.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <string>

// The SDK has its own stb_image; this copy stays private to this file.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_NO_FAILURE_STRINGS
#include <stb_image.h>

namespace fablepub::fable_ui {
namespace {

constexpr std::string_view kXzpPath = "game:\\media\\FablePub.xzp";
constexpr std::string_view kFontPath = "game:\\media\\Font_EN.ttf";
constexpr size_t kMaxFileSize = 64u << 20;

struct Source {
  Art art;
  std::string_view name;  // a file in FablePub.xzp, or a path under game:\ when it has a ':'
};

constexpr std::array<Source, static_cast<size_t>(Art::kCount)> kSources = {{
    {Art::kPaperPlain, "Overlay_Paper_Medium_Half.png"},
    {Art::kPaperScrolled, "Overlay_Paper_Medium_Accents.png"},
    {Art::kPaperWide, "Overlay_Paper_Large_Accents.png"},
    {Art::kMenuBar, "Menu_backframe.png"},
    {Art::kMenuBarLit, "Menu_backframe_over.png"},
    {Art::kLineBreak, "Line_Break.png"},
    {Art::kTitleOrnament, "title_ornament.png"},
    {Art::kRowFocus, "bar_focus.png"},
    {Art::kButtonA, "A_overlay.png"},
    {Art::kButtonB, "B_Overlay.png"},
    {Art::kButtonX, "X_overlay.png"},
    {Art::kButtonY, "Y_overlay.png"},
    {Art::kArrow, "arrow.png"},
    {Art::kLocked, "game:\\media\\Locked.png"},
    {Art::kUnlocked, "game:\\media\\Unlocked.png"},
}};

std::array<Image, static_cast<size_t>(Art::kCount)> g_art;  // UI thread
ImFont* g_font = nullptr;

uint32_t Be32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
         static_cast<uint32_t>(p[2]) << 8 | p[3];
}

bool SameName(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}

// An XUI package ('XUIZ', tools/xzp.py): a header whose u32 at 0x10 is the directory size, a u16
// entry count at 0x14, then per entry u32 size, u32 offset, u8 name length and a UTF-16BE name.
// Offsets count from the end of the directory.
std::span<const uint8_t> FindInXzp(std::span<const uint8_t> xzp, std::string_view wanted) {
  if (xzp.size() < 0x16 || std::memcmp(xzp.data(), "XUIZ", 4) != 0) return {};
  const size_t base = 0x16 + Be32(xzp.data() + 0x10);
  const size_t count = static_cast<size_t>(xzp[0x14]) << 8 | xzp[0x15];
  size_t p = 0x16;
  for (size_t i = 0; i < count; ++i) {
    if (p + 9 > xzp.size()) return {};
    const uint32_t size = Be32(xzp.data() + p);
    const uint32_t offset = Be32(xzp.data() + p + 4);
    const size_t length = xzp[p + 8];
    p += 9;
    if (p + length * 2 > xzp.size()) return {};
    std::string name;
    for (size_t c = 0; c < length; ++c) {
      const uint16_t ch = static_cast<uint16_t>(xzp[p + c * 2] << 8 | xzp[p + c * 2 + 1]);
      name.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
    }
    p += length * 2;
    if (SameName(name, wanted) && base + offset + size <= xzp.size()) {
      return xzp.subspan(base + offset, size);
    }
  }
  return {};
}

}  // namespace

std::vector<uint8_t> ReadGameFile(rex::kernel::TitleRuntime& title, std::string_view path) {
  auto opened = title.GetFileSystem().Open(path, rex::filesystem::OpenOptions{});
  if (!opened || !opened->file) return {};
  rex::filesystem::IFile& file = *opened->file;
  const uint64_t size = file.GetInfo().size;
  if (size == 0 || size > kMaxFileSize) return {};
  std::vector<uint8_t> data(static_cast<size_t>(size));
  size_t done = 0;
  while (done < data.size()) {
    auto read = file.Read(std::span<uint8_t>(data.data() + done, data.size() - done), done);
    if (!read || *read == 0) return {};
    done += *read;
  }
  return data;
}

Image MakeImage(std::span<const std::byte> png) {
  int width = 0, height = 0, channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png.data()),
                                          static_cast<int>(png.size()), &width, &height, &channels,
                                          4);
  if (!pixels) return {};
  auto* texture = IM_NEW(ImTextureData)();
  texture->Create(ImTextureFormat_RGBA32, width, height);
  std::memcpy(texture->GetPixels(), pixels, static_cast<size_t>(width) * height * 4);
  stbi_image_free(pixels);
  texture->UseColors = true;
  ImGui::RegisterUserTexture(texture);
  return Image{texture, static_cast<float>(width), static_cast<float>(height)};
}

bool LoadArt(rex::kernel::TitleRuntime& title) {
  if (g_art[0]) return true;  // already loaded (the title restarted)
  const std::vector<uint8_t> xzp = ReadGameFile(title, kXzpPath);
  if (xzp.empty()) {
    REXLOG_WARN("[fable_ui] {} not readable: the runtime screens keep their own look", kXzpPath);
    return false;
  }
  size_t loaded = 0;
  for (const Source& source : kSources) {
    std::vector<uint8_t> loose;
    std::span<const uint8_t> png;
    if (source.name.find(':') != std::string_view::npos) {
      loose = ReadGameFile(title, source.name);
      png = loose;
    } else {
      png = FindInXzp(xzp, source.name);
    }
    Image image = png.empty() ? Image{} : MakeImage(std::as_bytes(png));
    if (!image) {
      REXLOG_WARN("[fable_ui] missing art {}", source.name);
      continue;
    }
    g_art[static_cast<size_t>(source.art)] = image;
    ++loaded;
  }

  // The game's menu typeface. ImGui keeps the data (FontDataOwnedByAtlas) and bakes glyphs on
  // demand at whatever size and density they are drawn.
  const std::vector<uint8_t> ttf = ReadGameFile(title, kFontPath);
  if (!ttf.empty()) {
    void* owned = IM_ALLOC(ttf.size());
    std::memcpy(owned, ttf.data(), ttf.size());
    ImFontConfig config;
    config.FontDataOwnedByAtlas = true;
    ImFormatString(config.Name, IM_ARRAYSIZE(config.Name), "Maiandra GD (game)");
    g_font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(owned, static_cast<int>(ttf.size()),
                                                        kTextSize, &config);
  }
  REXLOG_INFO("[fable_ui] loaded {} of {} images from the game, font {}", loaded, kSources.size(),
              g_font ? "Maiandra GD" : "missing");
  return loaded == kSources.size();
}

const Image& GetArt(Art art) { return g_art[static_cast<size_t>(art)]; }

bool IsArtTexture(const ImTextureData* texture) {
  return texture && std::ranges::any_of(g_art, [&](const Image& i) { return i.texture == texture; });
}

ImFont* GameFont() { return g_font; }

}  // namespace fablepub::fable_ui
