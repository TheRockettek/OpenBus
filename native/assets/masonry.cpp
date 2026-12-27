#include "masonry.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace openbus::assets::detail {
namespace {
using Art = SurfaceArt;
namespace fs = std::filesystem;
constexpr std::size_t count = static_cast<std::size_t>(Art::Entrance) + 1;
const std::array<fs::path, count> names{
    ":standin/plaster",   ":standin/brick",      ":standin/concrete",
    ":standin/red-roof",  ":standin/umber-roof", ":standin/slate-roof",
    ":standin/snow-roof", ":standin/windows",    ":standin/entrance"};

// Repeatable variation for an individual tile, brick or group of texels.
OPENBUS_TRACE_LEAF float noise(int x, int y) {
  auto n = static_cast<unsigned>(x) * 1140071479u +
           static_cast<unsigned>(y) * 374761393u + 194u;
  n = (n ^ (n >> 13)) * 1274126177u;
  return static_cast<float>((n ^ (n >> 16)) >> 16) * (2.f / 65535.f) - 1.f;
}
OPENBUS_TRACE_LEAF float ease(int p, int period) {
  const auto t = float(p % period) / float(period);
  return t * t * (3 - 2 * t);
}
OPENBUS_TRACE_LEAF float cloud(int x, int y, int period) {
  const auto n = 512 / period;
  const auto a = x / period, b = y / period;
  const float u = ease(x, period), v = ease(y, period);
  const auto top = std::lerp(noise(a, b), noise((a + 1) % n, b), u);
  const auto bottom = std::lerp(noise(a, (b + 1) % n),
                                noise((a + 1) % n, (b + 1) % n), u);
  return std::lerp(top, bottom, v);
}
OPENBUS_TRACE_LEAF Point3 rgb(unsigned v) {
  return {float((v >> 16) & 255), float((v >> 8) & 255), float(v & 255)};
}
OPENBUS_TRACE_LEAF Point3 gray(float v) { return {v, v, v}; }
OPENBUS_TRACE_LEAF Point3 mix(Point3 a, Point3 b, float t) {
  return a + (b - a) * std::clamp(t, 0.f, 1.f);
}

OPENBUS_TRACE_LEAF Point3 masonry(Art art, int x, int y) {
  const auto rough = cloud(x, y, 8) * 6 + noise(x, y) * 11;
  const auto stain = cloud(x, y, 128) * 8 + cloud(x, y, 32) * 4;
  if (art == Art::Plaster) {
    const auto streak = cloud(x, y / 4, 16) * 2.6f;
    return gray(236 + rough + stain + streak);
  }
  if (art == Art::Concrete) {
    const float groove = (y % 128 == 0 || x % 256 == 0)   ? -54.f
                         : (y % 128 == 1 || x % 256 == 1) ? 11.f
                                                          : 0.f;
    return gray(208 + stain * 1.6f + rough + groove);
  }
  // Staggered stretcher bond. The mortar carries a cool colour cast
  // to remain distinct when the base material has a warm tint.
  const auto row = y / 16;
  const int u = (x + 16 * (row % 2)) % 512;
  if (y % 16 == 0 || u % 32 == 0)
    return rgb(0xbbbfc4) + gray(rough * .5f);
  const float edge =
      (y % 16 == 1 || u % 32 == 1) ? -41.f : (y % 16 == 15 ? 13.f : 0.f);
  return gray(220 + stain + rough + noise(u / 32, row) * 19 + edge);
}

OPENBUS_TRACE_LEAF Point3 roofing(Art art, int x, int y) {
  const auto colour = art == Art::Roof    ? 0xa64f34u
                      : art == Art::Umber ? 0x835342u
                                          : 0x54606bu;
  const int row = y / 16;
  const auto u = (x + ((row & 1) != 0 ? 8 : 0)) % 256;
  const auto coarse = noise(u / 16, row);
  const auto v = float(y % 16) / 16;
  const auto wave = std::cos(float(u % 16) * .3926990817f);
  float value =
      .84f + .14f * wave + .07f * coarse + .03f * noise(x, y) + .09f * v;
  if (y % 16 == 0)
    value *= .38f;
  if (y % 16 == 1 || u % 16 == 0)
    value *= .69f;
  if (y % 16 == 15)
    value += .12f;
  auto tile = rgb(colour) * value;
  if (art == Art::Snow) {
    const float depth = .86f + .2f * cloud(2 * x, 2 * y, 32) + .16f * coarse;
    tile = mix(tile, Point3{228, 235, 240} * (.77f + .25f * value), depth);
  }
  return tile;
}

OPENBUS_TRACE_LEAF Point3 window(int x, int y) {
  // Four by four variants. Four padding texels on all sides keep
  // neighbouring panes out of the first levels of the mip chain.
  const auto style = x / 128 + 4 * (y / 128);
  x = std::clamp(x % 128, 4, 123) - 4;
  y = std::clamp(y % 128, 4, 123) - 4;
  const int edge = std::min({x, y, 119 - x, 119 - y});
  if (edge < 3)
    return rgb(0x353638);
  if (edge < 7)
    return rgb(0xcac9c1) * (x < 7 || y < 7 ? .75f : 1.f);
  const int middle = style % 3 == 1 ? 40 : 60;
  const int bar = style % 4 == 2 ? 84 : 36;
  if (std::abs(x - middle) < 3 || std::abs(y - bar) < 3)
    return rgb(0xb6b5ad);
  if (std::abs(x - middle) == 3 || std::abs(y - bar) == 3 || edge == 7)
    return rgb(0x222426);
  const auto row = y > bar ? y - bar : y - 7;
  const auto col = x > middle ? x - middle : x - 7;
  const auto gradient = float(y) / 120;
  auto tint = mix(rgb(0x4e6c85), rgb(0x99acb7), gradient);
  // Reflection of the opposite skyline and a fine band of distant trees.
  const float horizon = 64.f + 9 * noise((x + style * 23) / 14, style);
  if (float(y) > horizon)
    tint = tint * .65f;
  if (float(y) > 88 + noise(x / 4, style) * 5)
    tint = mix(tint, rgb(0x353c33), .45f);
  const float fall = std::min(float(row) * .115f, float(col) * .21f);
  if (style % 5 == 0 && y < bar + 23) {
    const float stripe = y % 5 == 0 ? .72f : .97f;
    tint = mix(tint, rgb(0xb3ae9f) * stripe, .93f);
  } else {
    const float folds = std::sin(float(x + style * 11) * .44f);
    const int left = 16 + style % 5 * 4, right = 101 - style % 7 * 3;
    if (x < left || x > right || style % 5 == 3) {
      const auto linen = rgb(style % 2 ? 0xc7c0ac : 0x99aab2) *
                         (.87f + .1f * folds + .04f * noise(x / 2, style));
      tint = mix(tint, linen, style % 3 == 0 ? .73f : .54f);
    }
  }
  return tint * (.58f + .42f * std::clamp(fall, 0.f, 1.f));
}

OPENBUS_TRACE_LEAF Point3 door(int x, int y) {
  const int edge = std::min({x, y, 127 - x, 255 - y});
  if (edge < 5)
    return rgb(0x373432);
  if (edge < 12)
    return rgb(0xc8b9a0);
  if (edge < 16)
    return rgb(0x29221d);
  if (x > 21 && x < 106 && y > 21 && y < 140) {
    const auto inset = std::min({x - 21, 106 - x, y - 21, 140 - y});
    if (inset < 3 || std::abs(x - 64) < 2 || std::abs(y - 61) < 2)
      return rgb(0x402514);
    return mix(rgb(0x475969), rgb(0xa4b5ad), float(y) / 148) +
           gray(6 * std::sin(float(x) * .8f));
  }
  if (y > 225)
    return rgb(0x887559);
  if (x > 24 && x < 102 && y > 150 && y < 212) {
    const auto inset = std::min({x - 24, 102 - x, y - 150, 212 - y});
    if (inset < 4 || std::abs(x - 63) < 2)
      return rgb(0x452b20);
  }
  return rgb(0x794831) + gray(noise(x, y / 32) * 10 + 2 * noise(x, y));
}

std::shared_ptr<const Image> make_surface(Art art) {
  auto image = std::make_shared<Image>();
  const bool is_wall = art <= Art::Concrete, is_window = art == Art::Panes,
             is_door = art == Art::Entrance;
  image->width = is_door ? 128 : is_wall || is_window ? 512 : 256;
  image->height = is_door ? 256 : image->width;
  image->rgba.resize(static_cast<std::size_t>(image->width * image->height) *
                     4);
  auto *out = image->rgba.data();
  for (int y = 0; y < image->height; ++y)
    for (int x = 0; x < image->width; ++x) {
      const auto colour = is_wall     ? masonry(art, x, y)
                          : is_window ? window(x, y)
                          : is_door   ? door(x, y)
                                      : roofing(art, x, y);
      for (const auto c : {colour.x, colour.y, colour.z})
        *out++ = static_cast<std::uint8_t>(std::clamp(c + .5f, 0.f, 255.f));
      *out++ = 255;
    }
  return image;
}
} // namespace

const std::filesystem::path &surface_key(SurfaceArt art) {
  return names.at(static_cast<std::size_t>(art));
}
std::shared_ptr<const Image> surface_image(const std::filesystem::path &key) {
  static std::array<std::shared_ptr<const Image>, count> images;
  static std::array<std::once_flag, count> once;
  for (std::size_t i = 0; i < names.size(); ++i)
    if (key == names[i]) {
      std::call_once(once[i],
                     [i] { images[i] = make_surface(static_cast<Art>(i)); });
      return images[i];
    }
  return {};
}
std::filesystem::path surface_variant(const std::filesystem::path &key,
                                      bool snow) {
  for (std::size_t i = 0; i < names.size(); ++i)
    if (key == names[i]) {
      const auto art = static_cast<Art>(i);
      if (snow && art >= Art::Roof && art <= Art::Slate)
        return surface_key(Art::Snow);
      return names[i];
    }
  return {};
}
} // namespace openbus::assets::detail
