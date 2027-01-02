#include "detail.hpp"
#include "geometry.hpp"
#include "platform/platform.hpp"

namespace openbus::assets::detail {
namespace {
using namespace geometry;
constexpr Color lacquer = 0x557291, plastic = 0x151b20, applique = 0xffffff;
constexpr int size = 512;
struct Rect {
  int x, y, w, h;
};
constexpr Rect wheel{2, 2, 252, 252}, screen{260, 4, 248, 248},
    head{4, 260, 504, 119}, tail{4, 389, 504, 86}, plate{6, 484, 123, 24},
    taxi{256, 487, 120, 14};
Point3 rgb(unsigned v) {
  return {float((v >> 16) & 255), float((v >> 8) & 255), float(v & 255)};
}
Point3 steel(float value) { return {value * .96f, value * .98f, value}; }

Point3 wheel_colour(float u, float v) {
  const auto r = std::hypot(u, v);
  const auto a = std::atan2(v, u);
  if (r > 79) {
    const auto bevel = r < 84 || (r > 108 && r < 114) ? 15.f : 0.f;
    return steel(21 + bevel + 11 * std::cos(a + 1.15f) + 2 * std::cos(3 * r));
  }
  if (r > 74)
    return steel(96 + 44 * std::cos(a - 1.57f));
  const auto cap =
      steel(155 + 43 * std::cos(a + 1.57f) + 14 * std::sin(r * .35f));
  if (r > 47 && r < 65 && std::cos(a * 12) > .2f)
    return steel(22 + 4 * std::cos(a));
  if (r > 24 && r < 35 && std::cos(a * 4) > .74f)
    return steel(61);
  if (r < 15)
    return steel(104);
  return cap;
}

Point3 windshield(int x, int y) {
  const int inset = std::min({x, 255 - x, y, 255 - y});
  if (inset < 11)
    return steel(19);
  if (inset < 14)
    return steel(101);
  const auto t = static_cast<float>(y) / 255.f;
  const auto y_at = 135 + ((x / 24) * 53 + 31) % 31;
  const bool silhouette =
      y > y_at ||
      (y > 125 && (std::abs(x - 60) < 23 || std::abs(x - 196) < 23));
  const auto tint = silhouette ? rgb(0x151d22) : rgb(0x395366);
  const auto streak = x + y / 2;
  const auto shine = streak > 180 && streak < 216   ? 18.f
                     : streak > 220 && streak < 229 ? 9.f
                                                    : 0.f;
  return tint + steel(shine + 38 * t);
}

Point3 trim_at(int x, int y) {
  if (y < 256) {
    if (x < 256)
      return wheel_colour(float(x) - 127.5f, float(y) - 127.5f);
    return windshield(x - 256, y);
  }
  const auto edge = std::min(x, 511 - x);
  if (y < 384) {
    if (y < 272 || y > 371 || edge < 15)
      return steel(25);
    if (edge < 46)
      return rgb(0xe5862d) * (x % 5 == 0 ? .72f : 1.f);
    if (edge < 139) {
      const auto light =
          std::clamp(1.f - std::abs(float(y) - 319.f) * .008f, .60f, 1.f);
      return rgb(0xeae8db) * (x % 7 == 0 ? .78f : 1.f) * light;
    }
    if (edge < 145)
      return steel(53);
    return steel(y % 14 < 3 ? 103.f : 25.f);
  }
  if (y < 480) {
    if (y < 394 || y > 469 || edge < 16)
      return steel(24);
    if (edge < 145) {
      auto tint = edge < 53 ? 0xf19126u : edge > 121 ? 0xdfe6eeu : 0xb62423u;
      return rgb(tint) * (x % 7 == 0 || y % 6 == 0 ? .8f : 1.f);
    }
    return steel(y % 22 == 0 ? 50.f : 27.f);
  }
  // Light registration panel without identifying text and a taxi lamp.
  if (x < 170)
    return x < 8 || x > 125 || y < 487 || y > 505 ? steel(27) : rgb(0xe0dfcb);
  return rgb(0xeeb43e);
}

std::shared_ptr<const Image> atlas() {
  auto image = std::make_shared<Image>();
  image->width = image->height = size;
  image->rgba.resize(size * size * 4);
  auto *p = image->rgba.data();
  for (int j = 0; j < size; ++j)
    for (int i = 0; i < size; ++i) {
      auto c = trim_at(i, j);
      for (const auto v : {c.x, c.y, c.z})
        *p++ = static_cast<std::uint8_t>(std::clamp(v + .5f, 0.f, 255.f));
      *p++ = 255;
    }
  return image;
}

struct Car : Builder {
  explicit Car(bool is_taxi) {
    auto &paint =
        mesh->materials.at(material(lacquer, is_taxi ? "taxi" : "car_paint"));
    paint.specular = {.30f, .29f, .27f};
    paint.power = 31;
    if (is_taxi)
      paint.diffuse = {.87f, .744f, .402f, 1};
    auto &rubber = mesh->materials.at(material(plastic, "car_trim"));
    rubber.diffuse = {.009f, .013f, .016f, 1};
    auto &detail = mesh->materials.at(material(applique, "car_details"));
    detail.texture = parking_texture;
  }
  void map(std::size_t first, Rect tile) {
    for (auto &v : std::span{mesh->vertices}.subspan(first)) {
      v.u = (float(tile.x) + v.u * float(tile.w)) / size;
      v.v = (float(tile.y) + v.v * float(tile.h)) / size;
    }
  }
  void panel_image(Point3 center, Point3 h, Point3 v, Point3 n, Rect tile) {
    const auto first = mesh->vertices.size();
    panel(center, h, v, n, applique);
    map(first, tile);
  }
  void tire(Point3 axis, float radius, Point3 normal) {
    const auto outer = axis + normal * .035f;
    const auto inner = axis - normal * .16f;
    const auto xy = [](int i) {
      const auto angle = turn * float(i) / 12;
      return z * std::cos(angle) + y * std::sin(angle);
    };
    for (int i = 0; i < 12; ++i) {
      const auto a = xy(i), b = xy(i + 1);
      const auto start = a * radius, finish = b * radius;
      if (i < 6) {
        const auto arch = axis + normal * .009f;
        polygon(arch, arch + start * 1.115f, arch + finish * 1.115f, normal,
                plastic);
      }
      quad(inner + start, outer + start, outer + finish, inner + finish, a + b,
           plastic);
      const auto first = mesh->vertices.size();
      polygon(outer, outer + start, outer + finish, normal, applique);
      for (auto &v : std::span{mesh->vertices}.subspan(first)) {
        const auto delta = (v.position - outer) / radius;
        v.u = .5f + .5f * delta.z;
        v.v = .5f - .5f * delta.y;
      }
      map(first, wheel);
    }
  }
};
} // namespace

const std::shared_ptr<const Image> &parking_image() {
  static const auto result = atlas();
  return result;
}

std::shared_ptr<const Mesh> parking_standin(const ModelInfo &info) {
  // A compact, original curbside mesh in three material batches. Only
  // dimensional metadata and general vehicle class influence the shape.
  if (!info.bounds)
    return {};
  const auto name = key(platform::utf8(info.source.stem()));
  const bool is_taxi = name.ends_with("_cab") || name.find("taxi") != name.npos;
  const auto span = info.bounds->maximum - info.bounds->minimum;
  if (!(span.x > 1.2f && span.x < 2.6f && span.z > 2.5f && span.z < 6))
    return {};
  const bool van = name.find("kasten") != name.npos ||
                   name.find("van") != name.npos || span.y > 1.95f;
  const auto w = span.x * .5f, l = span.z * .5f;
  const bool hatch = span.z < 4.1f;
  const float h = van ? std::clamp(info.bounds->maximum.y, 1.94f, 2.38f)
                      : std::clamp(info.bounds->maximum.y, 1.32f, 1.68f);
  const float belt = van ? 1.04f : .61f * h;
  // Preserve the parked-body envelope used for collisions and shadows.
  const float roof = h + .0025f;
  const float rear = std::max(-l + .23f, -l * (van     ? .93f
                                               : hatch ? .87f
                                                       : .72f));
  const float front = std::min(l - .23f, l * (van ? .83f : .5f));
  const float rear_top = rear + (van ? .045f : hatch ? .26f : .56f);
  const float front_top = front - (van ? .39f : .60f);
  const float side = w - .068f, top = w - (van ? .084f : .175f);
  Car car(is_taxi);
  const auto outline = [](float width, float height, float depth) {
    std::array<Point3, 8> loop{};
    for (int i = 0; i < 4; ++i) {
      const auto a = i == 0 || i == 3 ? 1.f : -1.f, b = i < 2 ? 1.f : -1.f;
      loop[std::size_t(i) * 2] = {a * (width - .10f), height, b * depth};
      loop[std::size_t(i) * 2 + 1] = {a * width, height, b * (depth - .12f)};
    }
    std::swap(loop[0], loop[1]);
    std::swap(loop[4], loop[5]);
    return loop;
  };
  const std::array rings{outline(w - .077f, .218f, l - .072f),
                         outline(w, .413f, l),
                         outline(w - .018f, belt - .10f, l - .026f),
                         outline(side, belt, l - .086f)};
  for (std::size_t i = 0; i < 8; ++i) {
    const auto j = (i + 1) % 8;
    car.polygon(y * .218f, rings[0][i], rings[0][j], -y, plastic);
    for (std::size_t r = 1; r < rings.size(); ++r) {
      const auto n = rings[r][i] + rings[r][j];
      car.quad(rings[r - 1][i], rings[r - 1][j], rings[r][j], rings[r][i],
               {n.x, 0, n.z}, lacquer);
    }
  }
  for (float q : {-1.f, 1.f}) {
    const auto n = z * q, right = x * (-q);
    const auto a = q > 0 ? front : rear, b = q > 0 ? front_top : rear_top;
    const auto sill = y * belt + z * a;
    const auto lintel = y * (h - .038f) + z * b;
    const auto shoulder = y * belt + n * (l - .206f);
    const auto tip = y * belt + n * (l - .086f);
    car.quad(sill - x * side, sill + x * side, shoulder + x * side,
             shoulder - x * side, y, lacquer);
    car.quad(shoulder - x * side, shoulder + x * side, tip + x * (side - .10f),
             tip - x * (side - .10f), y, lacquer);
    const auto first = car.mesh->vertices.size();
    car.quad(sill - right * side, lintel - right * top, lintel + right * top,
             sill + right * side, n, applique);
    car.map(first, screen);
    car.quad(lintel - right * top, lintel + right * top,
             lintel + right * (top - .093f) + y * (roof - lintel.y),
             lintel - right * (top - .093f) + y * (roof - lintel.y), n,
             lacquer);
    car.panel_image(y * (belt - .176f) + n * (l - .006f), right * (w - .114f),
                    y * .085f, n, q > 0 ? head : tail);
    car.box(y * .377f + n * l, {span.x - .055f, .125f, .116f}, plastic);
    car.panel_image(y * .38f + n * (l + .060f), right * .22f, y * .052f, n,
                    plate);

    const auto lower = [&](float t) {
      return Point3{q * side, belt, std::lerp(rear, front, t)};
    };
    const auto upper = [&](float t) {
      return Point3{q * top, h - .038f, std::lerp(rear_top, front_top, t)};
    };
    const auto panel = [&](float from, float to, Color colour) {
      const auto start = car.mesh->vertices.size();
      car.quad(lower(from), upper(from), upper(to), lower(to), q * x, colour);
      if (colour == applique)
        car.map(start, screen);
    };
    const float divider = van ? .68f : .49f;
    panel(0, .048f, lacquer);
    panel(.048f, divider - .018f, van ? lacquer : applique);
    panel(divider - .018f, divider + .018f, plastic);
    panel(divider + .018f, .969f, applique);
    panel(.969f, 1, lacquer);
    const auto crown = y * roof + x * (q * (top - .093f));
    car.quad(upper(0), crown + z * rear_top, crown + z * front_top, upper(1),
             y + x * q, lacquer);
    car.panel({q * (w + .002f), .46f, 0}, z * (l - .123f), y * .019f, x * q,
              plastic);
    for (float t : {.13f, divider + .095f}) {
      if (van && t < divider)
        continue;
      car.panel({q * (w - .008f), belt - .126f, std::lerp(rear, front, t)},
                z * .073f, y * .016f, x * q, plastic);
    }
    car.panel({q * w, .5f * (belt + .451f), std::lerp(rear, front, divider)},
              z * .004f, y * (.5f * (belt - .45f)), x * q, plastic);
    car.box({q * (w + .010f), belt + .057f, front - .16f}, {.10f, .085f, .126f},
            plastic);
    const float radius = van ? .345f : std::clamp(l * .145f, .256f, .321f);
    for (float end : {-1.f, 1.f})
      car.tire({q * w, radius, end * l * .637f}, radius, x * q);
  }
  car.panel({0, roof, .5f * (front_top + rear_top)}, x * (top - .093f),
            z * (.5f * (front_top - rear_top)), y, lacquer);
  if (is_taxi) {
    const auto first = car.mesh->vertices.size();
    car.box({0, h + .080f, 0}, {.395f, .160f, .153f}, applique);
    car.map(first, taxi);
  }
  return car.finish();
}
} // namespace openbus::assets::detail
