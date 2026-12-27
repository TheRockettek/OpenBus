#include "menu_icons.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace openbus::app {
namespace {
using View = std::string_view;

// The length-prefixed property is a serialized common-controls image list.
// Constrain the search to the type, instance and list identifiers preceding
// the Bitmap property. Other forms in the same file have similar fields.
constexpr View marker = "TPF0\013Tform_menu3\012form_menu3";
constexpr View property = "\006Bitmap\012";
unsigned little(View bytes, std::size_t offset, int count) {
  unsigned value = 0;
  for (int i = count - 1; i >= 0; --i)
    value = value * 256 + static_cast<unsigned char>(
                              bytes[offset + static_cast<std::size_t>(i)]);
  return value;
}
View bitmap(View form, View name) {
  const auto start = form.find(name);
  if (start == View::npos)
    return {};
  const auto key = form.find(property, start + name.size());
  if (key == View::npos || key - start > 256 ||
      form.size() - key < property.size() + 4)
    return {};
  const auto at = key + property.size();
  const auto len = little(form, at, 4);
  if (len > form.size() - at - 4)
    return {};
  return form.substr(at + 4, len);
}

void submit(render::Frame &frame, const std::string &key,
            const MenuIcons::Icon &icon, float x, float y, float scale) {
  frame.images[key] = icon;
  frame.ui.picture(x, y, static_cast<float>(icon->width) * scale,
                   static_cast<float>(icon->height) * scale, key);
}
} // namespace

MenuIcons::Icon MenuIcons::tile(View stream, int width, int height, int index) {
  // Only the two known shapes are meaningful here. Never size an allocation
  // from a value read from the resource. The BMP file size in these image
  // lists counts the header, so use the surrounding property's bounds.
  const bool arrow = width == 13 && height == 20;
  if ((!arrow && (width != 68 || height != 68)) || index < 0 ||
      index >= (arrow ? 2 : 20))
    return {};
  if (stream.size() < 82 || !stream.starts_with("IL\001\001") ||
      little(stream, 4, 2) <= static_cast<unsigned>(index) ||
      little(stream, 10, 2) != static_cast<unsigned>(width) ||
      little(stream, 12, 2) != static_cast<unsigned>(height))
    return {};
  const auto bmp = stream.substr(28);
  if (!bmp.starts_with("BM") || little(bmp, 14, 4) != 40 ||
      little(bmp, 26, 2) != 1 || little(bmp, 28, 2) != 32 ||
      little(bmp, 30, 4) != 0)
    return {};
  const auto offset = little(bmp, 10, 4), w = little(bmp, 18, 4),
             h = little(bmp, 22, 4);
  if (offset < 54 || offset > bmp.size() ||
      w != 4u * static_cast<unsigned>(width) || h > 408 ||
      h % static_cast<unsigned>(height) ||
      h < static_cast<unsigned>((index / 4 + 1) * height) ||
      bmp.size() - offset < 4u * w * h)
    return {};
  auto icon = std::make_shared<Image>();
  icon->width = width;
  icon->height = height;
  icon->rgba.reserve(static_cast<std::size_t>(4 * width * height));
  bool visible = false;
  for (int y = 0; y < height; ++y) {
    const auto row = h - 1u - static_cast<unsigned>(index / 4 * height + y);
    auto pos =
        offset + 4u * (w * row + static_cast<unsigned>(index % 4 * width));
    for (int x = 0; x < width; ++x, pos += 4) {
      for (int k = 2; k >= 0; --k)
        icon->rgba.push_back(
            static_cast<std::uint8_t>(bmp[pos + static_cast<unsigned>(k)]));
      // The 13 by 20 list uses an all-zero unused high byte. Its
      // black background belongs to the opaque black menu surface.
      const auto alpha =
          arrow ? std::uint8_t{255} : static_cast<std::uint8_t>(bmp[pos + 3]);
      icon->rgba.push_back(alpha);
      visible |= alpha != 0;
    }
  }
  if (!visible) {
    // Some lists mix BGRA and XRGB entries in a single BMP. Treat
    // a whole unused high plane as opaque only for a populated cell.
    if (std::all_of(icon->rgba.begin(), icon->rgba.end(),
                    [](auto byte) { return byte == 0; }))
      return {};
    for (std::size_t a = 3; a < icon->rgba.size(); a += 4)
      icon->rgba[a] = 255;
  }
  return icon;
}

MenuIcons::MenuIcons(const Content &content) {
  auto path = content.find("Omsi.exe");
  std::error_code error;
  if (path.empty() || !std::filesystem::is_regular_file(path, error))
    return;
  const auto length = std::filesystem::file_size(path, error);
  if (error || length < marker.size() || length > 32 * 1024 * 1024)
    return;
  std::ifstream input(path, std::ios::binary);
  std::string bytes(static_cast<std::size_t>(length), '\0');
  if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
    return;
  const auto offset = bytes.find(marker);
  if (offset == View::npos)
    return;
  const View form = View(bytes).substr(offset, 2 * 1024 * 1024);
  constexpr std::array names{"ImageListStd", "ImageListHov", "ImageListAct",
                             "ImageListOff"};
  for (std::size_t i = 0; i < icons.size(); ++i) {
    const auto data = bitmap(form, names[i]);
    for (std::size_t n = 0; n < icons[i].size(); ++n)
      icons[i][n] = tile(data, 68, 68, static_cast<int>(n));
  }
  const auto data = bitmap(form, "ImageListArrow");
  arrows = {tile(data, 13, 20, 0), tile(data, 13, 20, 1)};
}

bool MenuIcons::picture(render::Frame &frame, State state, int index, float x,
                        float y, float scale) const {
  if (state >= icons.size() || index < 0 || index >= 20)
    return false;
  const auto &icon = icons[state][static_cast<std::size_t>(index)];
  if (!icon)
    return false;
  submit(frame, ":alt/" + std::to_string(state) + "/" + std::to_string(index),
         icon, x, y, scale);
  return true;
}

bool MenuIcons::arrow(render::Frame &frame, bool expanded, float x, float y,
                      float scale) const {
  const auto &icon = arrows[expanded ? 0 : 1];
  if (!icon)
    return false;
  submit(frame, expanded ? ":alt/shrink" : ":alt/expand", icon, x, y, scale);
  return true;
}

IconLayout::IconLayout(int width, int height) {
  const auto w = static_cast<float>(width), h = static_cast<float>(height);
  scale = std::min({w / 455, h / 267, std::max(1.f, std::round(h / 900))});
  x = std::floor(w - 455 * scale);
  y = std::floor(h - 267 * scale);
}
int IconLayout::hit(float px, float py) const {
  for (int i = 0; i < 15; ++i)
    if (px >= left(i) && py >= top(i) && px < left(i) + 68 * scale &&
        py < top(i) + 68 * scale)
      return i;
  return -1;
}
bool IconLayout::arrow(float px, float py) const {
  return px >= x + 424 * scale && px < x + 437 * scale &&
         py >= y + 232 * scale && py < y + 252 * scale;
}

} // namespace openbus::app
