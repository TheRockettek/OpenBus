#include "instruments.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace openbus::assets {
namespace {
using Face = InstrumentFace;
constexpr int width = 1024;

struct Area {
  int left, top, side;
};
Area area(Face face) {
  if (face == Face::Speed)
    return {0, 0, 512};
  if (face == Face::Revs)
    return {512, 0, 512};
  if (face == Face::Grain)
    return {512, 512, 512};
  const auto index = static_cast<int>(face) - static_cast<int>(Face::Drive);
  return {16 + 160 * (index % 3), 528 + 160 * (index / 3), 160};
}

// Small vector plotter in pixel coordinates. Narrow strokes retain a
// fractional coverage rim before mip filtering at oblique viewing angles.
using Colour = unsigned;
struct XY {
  float x, y;
  XY operator+(XY a) const { return {x + a.x, y + a.y}; }
  XY operator-(XY a) const { return {x - a.x, y - a.y}; }
  XY operator*(float f) const { return {x * f, y * f}; }
};
float dot(XY a, XY b) { return a.x * b.x + a.y * b.y; }

struct Plot {
  Image &out;
  const Area region;
  void pixel(int x, int y, Colour colour, float weight = 1) const {
    const auto index =
        static_cast<std::size_t>((y + region.top) * width + x + region.left) *
        4;
    auto *p = out.rgba.data() + index;
    for (unsigned i = 0; i < 3; ++i) {
      const auto v = static_cast<float>((colour >> (16u - 8u * i)) & 255u);
      p[i] = static_cast<std::uint8_t>(
          std::lerp(static_cast<float>(p[i]), v, weight) + .5f);
    }
    p[3] = 255;
  }
  void stroke(XY a, XY b, float thickness, Colour colour) const {
    const float rad = .5f * (thickness + 1);
    const auto from = [&](float p, float q) {
      return std::max(0, static_cast<int>(std::min(p, q) - rad));
    };
    const auto to = [&](float p, float q) {
      return std::min(region.side, 1 + static_cast<int>(std::max(p, q) + rad));
    };
    const auto ab = b - a;
    const float divisor = std::max(.0001f, dot(ab, ab));
    for (int y = from(a.y, b.y); y < to(a.y, b.y); ++y)
      for (int x = from(a.x, b.x); x < to(a.x, b.x); ++x) {
        const XY p{float(x) + .5f, float(y) + .5f};
        const auto d =
            (p - a) - ab * std::clamp(dot(ab, p - a) / divisor, 0.f, 1.f);
        const float weight = rad - std::sqrt(dot(d, d));
        if (weight > 0)
          pixel(x, y, colour, std::min(1.f, weight));
      }
  }
  void glyph(char ch, XY origin, float scale, Colour colour) const {
    // Stroke coordinates on a six-by-eight grid. Spaces raise the pen.
    std::string_view paths;
    switch (ch) {
    case '0':
      paths = "021050626658180602";
      break;
    case '1':
      paths = "123038 1858";
      break;
    case '2':
      paths = "02105061630868";
      break;
    case '3':
      paths = "01105061635424 546567581807";
      break;
    case '4':
      paths = "5850 50050666";
      break;
    case '5':
      paths = "600004546567581807";
      break;
    case '6':
      paths = "6150100206185866645404";
      break;
    case '7':
      paths = "00606128";
      break;
    case '8':
      paths = "14546361501001031405071858676554";
      break;
    case '9':
      paths = "0718586662501001031464";
      break;
    case 'k':
      paths = "0008 0663 2468";
      break;
    case 'm':
      paths = "0803233438 3433536468";
      break;
    case 'h':
      paths = "0008 0413536468";
      break;
    case '/':
      paths = "0860";
      break;
    case 'r':
      paths = "0803 042363";
      break;
    case 'p':
      paths = "0802125263655606";
      break;
    case 'D':
      paths = "08004061674808";
      break;
    case 'N':
      paths = "08006860";
      break;
    case 'R':
      paths = "08005061635404 3468";
      break;
    case 'P':
      paths = "08005061635404";
      break;
    case 'E':
      paths = "60000868 0454";
      break;
    default:
      return;
    }
    bool pen = false;
    XY previous{};
    for (std::size_t i = 0; i + 1 < paths.size();) {
      if (paths[i] == ' ') {
        pen = false;
        ++i;
        continue;
      }
      const auto next =
          origin + XY{float(paths[i] - '0'), float(paths[i + 1] - '0')} * scale;
      if (pen)
        stroke(previous, next, scale * 1.28f, colour);
      previous = next;
      pen = true;
      i += 2;
    }
  }
  void text(std::string_view chars, XY center, float scale,
            Colour colour) const {
    auto pos = center - XY{float(chars.size()) * 4.2f - 1.2f, 4} * scale;
    for (const auto ch : chars) {
      glyph(ch, pos, scale, colour);
      pos.x += 8.4f * scale;
    }
  }
};

constexpr Colour paper = 0xfff9e9, warning = 0xff6142;
unsigned grain(unsigned seed) {
  seed = seed * 1664525u + 1013904223u;
  seed = (seed ^ (seed >> 9)) * 2246822519u;
  return seed >> 24;
}

void dial(const Plot &plot, bool speed) {
  const XY center{256, 256};
  for (int j = 0; j < 512; ++j)
    for (int i = 0; i < 512; ++i) {
      const auto delta = XY{float(i) + .5f, float(j) + .5f} - center;
      const auto radius = std::sqrt(dot(delta, delta));
      const auto reflect = std::clamp((240.f - radius) / 65.f, 0.f, 1.f);
      const auto value = unsigned(8.f + reflect * (12.f - delta.y * .026f)) +
                         grain(unsigned(j * 512 + i)) / 64;
      plot.pixel(i, j, value * 0x010101u + 0x000306u);
    }
  const auto unit = [](float fraction) {
    const auto angle = 4.5f * fraction - 2.25f;
    return XY{std::sin(angle), -std::cos(angle)};
  };
  for (int i = 0; i < 240; ++i) {
    const float t = float(i) / 240.f;
    const auto arc =
        t > (speed ? .88f : .81f)
            ? warning
            : (!speed && t >= .31f && t < .56f ? 0x72d59eu : 0x566168u);
    plot.stroke(center + unit(t) * 226, center + unit(t + 1.f / 240) * 226, 5,
                arc);
  }
  const int ticks = speed ? 50 : 40;
  for (int i = 0; i <= ticks; ++i) {
    const auto dir = unit(float(i) / float(ticks));
    const bool major = (i % 5) == 0;
    const auto colour = (speed ? i > 44 : i > 32) ? warning : paper;
    plot.stroke(center + dir * (major ? 180.f : 201.f), center + dir * 217.f,
                major ? 7.f : 3.f, colour);
    if (i % 10 == 0) {
      const auto number = std::to_string(i * (speed ? 2 : 80));
      plot.text(number, center + dir * (speed ? 139.f : 132.f),
                speed ? 4.1f : 3.32f, paper);
    }
  }
  plot.text(speed ? "km/h" : "rpm", center + XY{0, 125}, 3.25f, 0xc2e0d9);
  plot.stroke(center + XY{-48, 150}, center + XY{48, 150}, 2.5f, 0x6a807b);
}

void key(const Plot &plot, int index) {
  constexpr Colour palette[]{0xf0eedc, 0x284444, 0x963732, 0xaa382e, 0x166049,
                             0xefab3f, 0xefab3f, 0x365167, 0x365167};
  const bool light = index == 0 || index == 5 || index == 6;
  const auto ink = light ? 0x101d22u : paper;
  const auto colour = palette[index];
  for (int y = 0; y < 160; ++y)
    for (int x = 0; x < 160; ++x) {
      const auto rim = std::min({x, y, 159 - x, 159 - y});
      const auto brightness = .89f + .1f * std::cos(float(y) * .02f);
      plot.pixel(x, y, rim < 8 ? 0x0b1013u : colour, brightness);
    }
  if (index < 7) {
    plot.text(
        std::string_view("DNRPE12").substr(static_cast<std::size_t>(index), 1),
        {80, 67}, 8.2f, ink);
  } else if (index == 7) {
    // Headlamp shell and three dipped rays.
    for (int i = -1; i <= 1; ++i)
      plot.stroke({32, 74.f + float(i) * 23}, {60, 66.f + float(i) * 23}, 8,
                  ink);
    plot.stroke({76, 34}, {76, 101}, 8, ink);
    for (int i = 0; i < 32; ++i) {
      const auto arc = [](int j) {
        const auto a = .09817477f * float(j);
        return XY{76 + 45 * std::sin(a), 67 - 33 * std::cos(a)};
      };
      plot.stroke(arc(i), arc(i + 1), 8, ink);
    }
  } else {
    // Windscreen fan and parked wiper.
    const auto arc = [](int j, float r) {
      const auto a = .04f * float(j) - .52f;
      return XY{80 + r * std::sin(a), 136 - r * std::cos(a)};
    };
    for (int i = 0; i < 26; ++i)
      for (float r : {40.f, 103.f})
        plot.stroke(arc(i, r), arc(i + 1, r), 7, ink);
    for (int i : {0, 26})
      plot.stroke(arc(i, 40), arc(i, 103), 7, ink);
    plot.stroke({80, 113}, {99, 56}, 8, ink);
  }
  plot.stroke({44, 129}, {116, 129}, 14, 0x142422);
}

std::shared_ptr<const Image> make_image() {
  auto image = std::make_shared<Image>();
  image->width = image->height = width;
  image->rgba.assign(std::size_t(width) * width * 4, 0);
  for (std::size_t p = 3; p < image->rgba.size(); p += 4)
    image->rgba[p] = 255;
  dial({*image, area(Face::Speed)}, true);
  dial({*image, area(Face::Revs)}, false);
  for (int i = 0; i < 9; ++i) {
    const auto face = static_cast<Face>(static_cast<int>(Face::Drive) + i);
    key({*image, area(face)}, i);
  }
  Plot plot{*image, area(Face::Grain)};
  for (int y = 0; y < 512; ++y)
    for (int x = 0; x < 512; ++x) {
      const auto texture = grain(unsigned(y * 512 + x)) / 8 +
                           grain(unsigned((y / 3) * 512 + x / 3)) / 8;
      plot.pixel(x, y, (191u + texture) * 0x10101u);
    }
  return image;
}
} // namespace

const std::shared_ptr<const Image> &instrument_image() {
  static const auto result = make_image();
  return result;
}
void instrument_uv(std::span<Vertex> vertices, InstrumentFace face) {
  const auto r = area(face);
  constexpr float pad = 8;
  for (auto &v : vertices) {
    v.u = (float(r.left) + pad + v.u * (float(r.side) - 2 * pad)) / width;
    v.v = (float(r.top) + pad + v.v * (float(r.side) - 2 * pad)) / width;
  }
}
} // namespace openbus::assets
