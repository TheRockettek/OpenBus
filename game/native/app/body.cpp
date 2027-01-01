#include "body.hpp"
#include "assets/geometry.hpp"
#include "assets/instruments.hpp"

#include <algorithm>
#include <stdexcept>

namespace openbus::app {
namespace {
using namespace assets::geometry;
using assets::InstrumentFace;
constexpr Color shell = 0xe7ebe4, base = 0x17656b, accent = 0xffb651,
                band = 0x273640, rubber = 0x171e23, rail = 0xf4ad43,
                seat = 0x276572, steel = 0x99a8ae, lamp = 0xd9e3db,
                red = 0xb73830, amber = 0xff952e, indicator_left = 0xff952d,
                glass = 0x639399, front = 0x7eb4c1, trim = 0x435660,
                light = 0xe9e0c2, flooring = 0x526068, lettering = 0xffdc8b,
                button = 0x25323b, polymer = 0x414951, instrument = 0xffffff,
                steel_edge = 0x6d7a83, orange = 0xff672b;

int board_slot(const std::string &name) {
  if (name == "destination")
    return 0;
  if (name == "number")
    return 1;
  if (name == "next")
    return 2;
  return -1;
}

void style(Builder &b) {
  b.decorate = [](Material &m, Color color) {
    // Painted swatches are defined as display RGB. Shading uses linear
    // colour for both lit paint and sampled sRGB instrument textures.
    for (unsigned i = 0; i < 3; ++i)
      m.diffuse[i] = std::pow(m.diffuse[i], 2.2f);
    if (board_slot(m.name) >= 0) {
      // The opaque plate supplies depth. Keep subpixel strokes on all
      // three layers of lettering at oblique angles and long distances.
      m.blend = true;
    } else if (color == glass || color == front) {
      m.blend = m.double_sided = true;
      m.diffuse[3] = color == front ? .095f : .27f;
      m.specular = {.22f, .26f, .29f};
      m.power = 51;
    } else if (color == rubber || color == polymer || color == button) {
      m.specular = {.034f, .037f, .04f};
      m.power = 19;
    } else if (color == steel || color == shell || color == base ||
               color == steel_edge) {
      m.specular = {.26f, .26f, .26f};
      m.power = 31;
    }
  };
}
void mirror_panel(Builder &b, Point3 centre, Point3 u, Point3 v, Point3 normal,
                  Color tint) {
  const auto first = b.mesh->vertices.size();
  b.panel(centre, u, v, normal, tint);
  // Ordinary mirrors use a centred crop of their reflection texture.
  // Equal U and V scales in metres preserve the authored lens framing.
  const auto width = length(u), height = length(v);
  const auto span = std::max(width, height);
  for (std::size_t i = first; i < b.mesh->vertices.size(); ++i) {
    auto &vertex = b.mesh->vertices[i];
    vertex.u = (vertex.u - .5f) * width / span + .5f;
    vertex.v = (vertex.v - .5f) * height / span + .5f;
  }
}

// Continuous circular fillets on gauge bezels and the wheel. Populate
// analytic vertex normals so each segment blends smoothly into the next.
void ring(Builder &b, Point3 center, float radius, float wire, Color color) {
  constexpr unsigned around = 64, section = 10;
  const auto radial = [](unsigned i) {
    const float angle = turn * static_cast<float>(i) / around;
    return x * std::cos(angle) + y * std::sin(angle);
  };
  const auto normal = [](Point3 radial_dir, unsigned j) {
    const float angle = turn * static_cast<float>(j) / section;
    return radial_dir * std::cos(angle) + z * std::sin(angle);
  };
  for (unsigned i = 0; i < around; ++i) {
    const auto u = radial(i), v = radial(i + 1);
    const auto a = center + u * radius, c = center + v * radius;
    for (unsigned j = 0; j < section; ++j) {
      const std::array ns{normal(u, j), normal(v, j), normal(v, j + 1),
                          normal(u, j + 1)};
      const auto first = b.mesh->vertices.size();
      b.quad(a + ns[0] * wire, c + ns[1] * wire, c + ns[2] * wire,
             a + ns[3] * wire, ns[0], color);
      for (auto k = first; k < b.mesh->vertices.size(); ++k)
        b.mesh->vertices[k].normal = ns[k - first];
    }
  }
}

void seat_mesh(Builder &b, const Mat4 &m, float floor) {
  // Seat heading can vary on facing seats and the back bench.
  const auto right = m.vector(x), forward = m.vector(z);
  auto slab = [&](Point3 p, Point3 size, Color color) {
    const auto at = m.point(p);
    const auto u = right * (size.x * .5f), v = y * (size.y * .5f),
               w = forward * (size.z * .5f);
    for (float side : {-1.f, 1.f}) {
      b.panel(at + u * side, w, v, right * side, color);
      b.panel(at + v * side, u, w, y * side, color);
      b.panel(at + w * side, u, v, forward * side, color);
    }
  };
  slab({0, -.045f, 0}, {.425f, .085f, .40f}, seat);
  slab({0, .25f, -.17f}, {.425f, .52f, .085f}, band);
  slab({0, .27f, -.115f}, {.37f, .42f, .035f}, seat);
  slab({0, .52f, -.17f}, {.42f, .04f, .08f}, rail);
  const float drop = std::clamp(m.point({}).y - floor, .10f, 1.3f);
  b.post(m.point({0, -drop, 0}), m.point({0, -.07f, 0}), .04f, trim);
  b.box(m.point({0, -drop + .009f, 0}), {.156f, .018f, .156f}, band);
}

struct Opening {
  float center, half;
  bool entrance;
};
std::vector<Opening> doors(const passengers::Layout *layout,
                           std::size_t section, float lo, float hi) {
  const bool rear = section > 0;
  std::vector<Opening> out;
  if (layout) {
    auto append = [&](const passengers::Door &door, bool entry) {
      if (door.point >= layout->points.size() ||
          layout->section(door.point) != section)
        return;
      const auto coord = layout->points[door.point].z;
      if (!std::isfinite(coord) || coord < lo - .2f || coord > hi + .2f)
        return;
      for (auto &old : out)
        if (std::abs(old.center - coord) < 1.3f) {
          old.center = (old.center + coord) * .5f;
          old.entrance |= entry;
          return;
        }
      out.push_back({coord, .63f, entry});
    };
    for (auto &door : layout->entries)
      append(door, true);
    for (auto &door : layout->exits)
      append(door, false);
  }
  if (out.empty()) {
    if (!rear)
      out.push_back({hi - 1, .61f, true});
    if (hi - lo > 6)
      out.push_back({lo + (hi - lo) * .38f, .63f, false});
  }
  for (auto &door : out) {
    door.center = std::clamp(door.center, lo + .78f, hi - .78f);
    door.entrance = !rear && door.center > hi - 2.6f;
  }
  std::sort(out.begin(), out.end(),
            [](auto a, auto b) { return a.center < b.center; });
  return out;
}

void wheel_mesh(Builder &b, float radius, float width, float side) {
  const auto end = x * (side * width * .5f);
  b.post(-end, end, radius, rubber, 36);
  b.post(end, end + x * (side * .025f), radius * .67f, trim, 26);
  b.post(end + x * (side * .025f), end + x * (side * .032f), radius * .57f,
         steel, 26);
  b.post(end + x * (side * .032f), end + x * (side * .058f), radius * .26f,
         band, 16);
  for (int i = 0; i < 8; ++i) {
    const float a = static_cast<float>(i) * turn / 8;
    auto v = end + (y * std::sin(a) + z * std::cos(a)) * (radius * .426f);
    b.post(v + x * (side * .032f), v + x * (side * .034f), radius * .082f, band,
           8);
  }
}

void texture(Builder &b, std::size_t first, Color color, InstrumentFace tile,
             const char *name) {
  auto &mat = b.mesh->materials.at(b.material(color));
  mat.name = name;
  mat.texture = assets::instruments_texture;
  instrument_uv(std::span{b.mesh->vertices}.subspan(first), tile);
}

// Rounded face, angled lip and opaque rear. The plate's front sits at
// 'at', and its extrusion runs along the cab's positive forward axis.
std::size_t key_shape(Builder &b, Point3 at, float width, float height,
                      float depth, float corner, float lip, Color edge,
                      Color face) {
  const auto loop = [&](float inset, float offset) {
    const auto u = width * .5f - inset, v = height * .5f - inset,
               r = corner - inset * .5f;
    std::array<Point3, 8> points{{{-u + r, -v, 0},
                                  {u - r, -v, 0},
                                  {u, -v + r, 0},
                                  {u, v - r, 0},
                                  {u - r, v, 0},
                                  {-u + r, v, 0},
                                  {-u, v - r, 0},
                                  {-u, -v + r, 0}}};
    for (auto &p : points)
      p = p + at + z * offset;
    return points;
  };
  const auto rim = loop(0, lip), base_loop = loop(0, depth), top = loop(lip, 0);
  for (std::size_t i = 0; i < rim.size(); ++i) {
    const auto j = (i + 1) % rim.size();
    const auto n = normalized((rim[i] + rim[j]) * .5f - at - z * lip);
    b.quad(rim[i], rim[j], base_loop[j], base_loop[i], n, edge);
    b.quad(rim[i], top[i], top[j], rim[j], n - z, edge);
    b.polygon(at + z * depth, base_loop[i], base_loop[j], z, edge);
  }
  const auto first = b.mesh->vertices.size();
  for (std::size_t i = 0; i < top.size(); ++i)
    b.polygon(at, top[i], top[(i + 1) % top.size()], -z, face);
  for (auto &v : std::span{b.mesh->vertices}.subspan(first)) {
    v.u = (v.position.x - at.x) / (width - 2 * lip) + .5f;
    v.v = .5f - (v.position.y - at.y) / (height - 2 * lip);
  }
  if (face == polymer)
    texture(b, first, face, InstrumentFace::Grain, "dashboard");
  return first;
}

void screw(Builder &b, Point3 point) {
  b.disk(point, .0042f, rubber, 10);
  b.disk(point - z * .0005f, .0031f, steel_edge, 10);
  b.panel(point - z * .001f, x * .0024f, y * .0006f, -z, rubber);
  b.panel(point - z * .001f, y * .0024f, x * .0006f, -z, rubber);
}

void gauge(Builder &b, Point3 center, float radius, bool speed) {
  const auto face = center - z * .003f;
  b.disk(center, radius * 1.045f, rubber, 64);
  const auto first = b.mesh->vertices.size();
  b.disk(face, radius, instrument, 64);
  for (auto &v : std::span{b.mesh->vertices}.subspan(first)) {
    v.u = (v.position.x - center.x) / radius * .5f + .5f;
    v.v = .5f - (v.position.y - center.y) / radius * .5f;
  }
  texture(b, first, instrument,
          speed ? InstrumentFace::Speed : InstrumentFace::Revs, "gauge");
  ring(b, face, radius, .0044f, steel_edge);
  ring(b, face - z * .001f, radius * .943f, .0022f, rubber);
  b.post(face - z * .004f, face - z * .009f, .010f, rubber, 20);
  b.disk(face - z * .0095f, .0055f, steel_edge, 16);
}

void steering_wheel(Builder &b, float radius) {
  style(b);
  ring(b, {}, radius, .018f, rubber);
  ring(b, z * .003f, radius - .017f, .0024f, button);
  for (float side : {-1.f, 1.f}) {
    const auto lateral = x * side;
    const auto root = lateral * .05f - z * .003f;
    const auto tip = lateral * .195f + y * .014f;
    b.post(root, tip, .017f, rubber, 10);
    b.quad(root - y * .029f - z * .015f, tip - y * .015f - z * .012f,
           tip + y * .015f - z * .012f, root + y * .029f - z * .015f, -z, band);
    b.post(root + y * .011f - z * .018f, tip + y * .006f - z * .014f, .0022f,
           steel_edge, 8);
    b.post(lateral * .034f, Point3{.087f * side, -.175f, 0}, .015f, rubber);
    // Finger rests and two short raised ridges at the grip.
    b.post(tip - x * (.017f * side), tip + y * .02f, .019f, rubber, 10);
    for (float dy : {-.042f, .054f}) {
      auto point = lateral * std::sqrt(radius * radius - dy * dy) + y * dy;
      auto tangent = normalized(cross(z, point));
      b.post(point - tangent * .0018f, point + tangent * .0018f, .0188f, band,
             14);
    }
  }
  key_shape(b, -z * .029f, .165f, .112f, .056f, .041f, .011f, rubber, polymer);
  key_shape(b, -z * .033f, .103f, .061f, .015f, .022f, .004f, band, rubber);
  // Original horn pictogram.
  const auto h = -z * .035f;
  b.panel(h - x * .011f, x * .008f, y * .005f, -z, steel);
  b.quad(h - x * .003f - y * .005f, h + x * .009f - y * .012f,
         h + x * .009f + y * .012f, h - x * .003f + y * .005f, -z, steel);
  for (int i = -1; i <= 1; ++i)
    b.post(h + x * .014f + y * (.006f * float(i)),
           h + x * .022f + y * (.01f * float(i)), .0014f, steel);
}
} // namespace

void VehicleBody::add(std::shared_ptr<const Mesh> mesh, Motion motion,
                      Point3 pivot, float amount, std::string trigger) {
  if (!mesh)
    return;
  auto &p = parts.emplace_back();
  p.motion = motion;
  p.pivot = pivot;
  p.amount = amount;
  auto &i = p.instance;
  i.mesh = std::move(mesh);
  i.mouse_event = std::move(trigger);
  for (std::size_t j = 0; j < i.mesh->materials.size(); ++j) {
    const auto &m = i.mesh->materials[j];
    if (m.blend) {
      i.bindings.resize(i.mesh->materials.size());
      auto &binding = i.bindings[j];
      binding.depth_write = false;
      binding.text_index = board_slot(m.name);
    }
  }
}

void VehicleBody::instruments(Point3 cab) {
  Builder b;
  style(b);
  key_shape(b, cab + Point3{0, -.015f, -.014f}, 1.f, .253f, .181f, .034f, .012f,
            rubber, polymer);
  key_shape(b, cab + Point3{0, .016f, -.036f}, .552f, .213f, .102f, .031f, .01f,
            band, rubber);
  b.box(cab + Point3{0, .128f, .022f}, {.556f, .016f, .14f}, trim);
  b.box(cab + Point3{0, .124f, -.05f}, {.558f, .012f, .016f}, rubber);
  key_shape(b, cab + Point3{0, -.37f, -.042f}, .87f, .62f, .241f, .033f, .014f,
            band, polymer);
  b.box(cab + Point3{0, -.44f, .168f}, {.97f, .70f, .124f}, band);
  for (int n = 0; n < 18; ++n) {
    const auto dx = (static_cast<float>(n) - 8.5f) * .026f;
    b.box(cab + Point3{dx, .137f, .030f}, {.017f, .003f, .059f}, rubber);
    b.box(cab + Point3{dx - .008f, .139f, .030f}, {.002f, .002f, .059f},
          steel_edge);
  }
  constexpr std::array<Color, 4> lamps{0x70312e, 0x275844, 0x275845, 0x624d22};
  constexpr std::array<const char *, 4> names{"park_icon", "turn_l", "turn_r",
                                              "requested"};
  for (int i = 0; i < 4; ++i) {
    const auto pos = cab + Point3{0, .079f - .032f * float(i), -.060f};
    key_shape(b, pos + z * .001f, .055f, .026f, .025f, .005f, .0025f, trim,
              button);
    b.material(lamps[std::size_t(i)], names[std::size_t(i)]);
    const auto color = lamps[std::size_t(i)];
    if (i == 1 || i == 2) {
      const auto dir = x * (i == 1 ? -1.f : 1.f);
      b.panel(pos, dir * .009f, y * .003f, -z, color);
      b.polygon(pos + dir * .018f, pos + dir * .006f + y * .01f,
                pos + dir * .006f - y * .01f, -z, color);
    } else if (i == 0) {
      for (float q : {-1.f, 1.f})
        b.panel(pos + x * (.012f * q), x * .0015f, y * .007f, -z, color);
      b.panel(pos - x * .004f, x * .0015f, y * .007f, -z, color);
      b.panel(pos + x * .004f + y * .003f, x * .0015f, y * .004f, -z, color);
      for (float h : {0.f, .006f})
        b.panel(pos + y * h, x * .005f, y * .001f, -z, color);
    } else
      b.panel(pos, x * .015f, y * .006f, -z, color);
  }
  for (float side : {-1.f, 1.f}) {
    const auto center = cab + Point3{.128f * side, .023f, -.039f};
    gauge(b, center, .084f, side < 0);
    for (float h : {-.065f, .099f})
      screw(b, cab + Point3{side * .244f, h, -.037f});
    Builder needle;
    style(needle);
    needle.material(orange, "needle");
    needle.quad({-.003f, -.007f, 0}, {.003f, -.007f, 0}, {.0009f, .071f, 0},
                {-.0009f, .071f, 0}, -z, orange);
    needle.panel(y * .034f - z * .0003f, x * .0007f, y * .031f, -z, accent);
    add(needle.finish(), side < 0 ? Motion::Speed : Motion::Engine,
        center - z * .006f);
  }
  for (float side : {-1.f, 1.f}) {
    const auto center = cab + Point3{.316f * side, .036f, -.056f};
    key_shape(b, center - z * .013f, .063f, .16f, .057f, .008f, .004f, trim,
              button);
    b.panel(center - z * .014f, x * .014f, y * .072f, -z, rubber);
    for (int i = 0; i <= 10; ++i) {
      const auto at = center - z * .015f - y * (.07f - .014f * float(i));
      const auto w = i % 5 == 0 ? .005f : .0025f;
      for (float q : {-1.f, 1.f})
        b.panel(at + x * (q * .02f), x * w, y * .0009f, -z, steel);
    }
    const auto pivot = center - z * .018f - y * .07f;
    Builder indicator;
    indicator.box({0, .07f, 0}, {.023f, .14f, .005f},
                  side < 0 ? 0x6ad8ab : 0xff8a60);
    add(indicator.finish(), side < 0 ? Motion::Throttle : Motion::Brake, pivot);
  }
  const auto wheel = cab + Point3{0, -.162f, -.25f};
  wheel_mount = Mat4::translation(wheel) * Mat4::rotation(x, .49f);
  const auto axis = wheel_mount.vector(z);
  b.post(wheel + axis * .045f, wheel + axis * .26f, .048f, trim, 24);
  for (int i = 0; i < 9; ++i) {
    const auto at = wheel + axis * (.076f + .015f * float(i));
    b.post(at, at + axis * .009f, .055f, rubber, 24);
  }
  b.post(wheel + axis * .025f, wheel + axis * .076f, .06f, band, 28);
  Builder steering;
  steering_wheel(steering, steering_radius);
  add(steering.finish(), Motion::Steering, wheel);
  for (float side : {-1.f, 1.f}) {
    const auto grip = wheel + Point3{.265f * side, .027f, .074f};
    b.post(wheel + x * .04f * side + axis * .061f, grip, .009f, trim);
    b.post(grip - x * .035f, grip + x * .035f, .017f, rubber, 16);
    for (int n = 0; n < 3; ++n) {
      const auto at = grip + x * (side * (.013f + .008f * float(n)));
      b.post(at - x * .0015f, at + x * .0015f, .0175f, steel_edge, 12);
    }
  }
  auto switch_at = [&](float dx, float dy, Color color, std::string name,
                       InstrumentFace mark) {
    Builder keycap;
    style(keycap);
    const auto face = cab + Point3{dx, dy, -.080f};
    key_shape(b, face + z * .009f, .056f, .051f, .017f, .008f, .0025f, rubber,
              button);
    const auto first = key_shape(keycap, face, .048f, .044f, .015f, .006f,
                                 .0025f, color, instrument);
    texture(keycap, first, instrument, mark, "keyface");
    keycap.material(0x304344, "switch_led");
    keycap.panel(face - y * .0132f - z * .0006f, x * .010f, y * .0016f, -z,
                 0x304344);
    add(keycap.finish(), Motion::Static, {}, 0, std::move(name));
  };
  key_shape(b, cab + Point3{.425f, .015f, -.056f}, .14f, .213f, .112f, .013f,
            .005f, band, polymer);
  switch_at(.394f, .073f, red, "@parking", InstrumentFace::Parking);
  switch_at(.455f, .073f, base, "@engine", InstrumentFace::Engine);
  switch_at(.394f, .012f, amber, "@front", InstrumentFace::Front);
  switch_at(.455f, .012f, amber, "@rear", InstrumentFace::Rear);
  switch_at(.394f, -.049f, steel, "@lights", InstrumentFace::Lights);
  switch_at(.455f, -.049f, trim, "@wiper", InstrumentFace::Wiper);
  key_shape(b, cab + Point3{-.409f, .015f, -.056f}, .091f, .213f, .112f, .014f,
            .005f, band, polymer);
  switch_at(-.409f, .073f, steel, "@drive", InstrumentFace::Drive);
  switch_at(-.409f, .012f, trim, "@neutral", InstrumentFace::Neutral);
  switch_at(-.409f, -.049f, red, "@reverse", InstrumentFace::Reverse);
  for (float dx : {-.409f, .425f})
    for (float h : {-.08f, .107f})
      screw(b, cab + Point3{dx, h, -.057f});
  add(b.finish());
}

VehicleBody::Fit VehicleBody::select(const assets::ModelInfo &info, Point3 size,
                                     std::span<const assets::Instance> parts,
                                     std::size_t failed) {
  if (parts.empty())
    return Fit::Generated;
  // Do not cover working controls or replace a partial custom view just
  // because some unrelated LOD or optional attachment failed to load.
  if (parts.size() > failed / 6 || size.x < 2 || size.x > 3 || size.y < 2 ||
      size.y > 5 || size.z < 6 || size.z > 15 ||
      std::any_of(parts.begin(), parts.end(),
                  [](const auto &p) { return !p.mouse_event.empty(); }))
    return Fit::Original;
  const auto extent = assets::body_extent(parts, size);
  if (extent == assets::BodyExtent::Fragments)
    return Fit::Generated;
  if (extent != assets::BodyExtent::Full)
    return Fit::Original;
  const auto family = key(info.source.parent_path().filename().string());
  if (family.starts_with("hh109_stadtbus_") && std::abs(size.z - 11.95f) < .15f)
    return Fit::LowFloor;
  if (family == "mb_o305" && std::abs(size.z - 11.46f) < .15f)
    return Fit::HighFloor;
  return Fit::Original;
}

VehicleBody::VehicleBody(const vehicle::Spec &spec,
                         const passengers::Layout *layout, std::size_t section,
                         std::size_t count, Fit selected)
    : fit(selected) {
  if (section >= count)
    throw std::invalid_argument("invalid vehicle section");
  if (fit == Fit::Original)
    throw std::invalid_argument("original body requires no substitute");
  const bool rear = section != 0;
  const bool high = fit == Fit::HighFloor, low_floor = fit == Fit::LowFloor;
  // Insets keep the generated fittings behind the readable outer panels.
  // Dimensions in metres, local Z increasing toward the front of the bus.
  const float half = high ? 1.185f : low_floor ? 1.216f : spec.size.x * .5f;
  const float begin = high        ? -5.39f
                      : low_floor ? -5.84f
                                  : spec.centre.z - spec.size.z * .5f;
  const float end = high        ? 5.49f
                    : low_floor ? 5.74f
                                : spec.centre.z + spec.size.z * .5f;
  const float roof = high        ? 2.96f
                     : low_floor ? 2.92f
                                 : spec.centre.y + spec.size.y * .5f;
  if (!(std::abs(spec.centre.z) < 100 && half >= .7f && half <= 2.1f &&
        end - begin > 2.5f && end - begin < 35 && roof >= 1.9f && roof < 6))
    throw std::runtime_error("vehicle dimensions unavailable for a substitute");
  const float low =
      std::clamp(spec.centre.y - spec.size.y * .5f - .07f, .19f, .48f);
  const float floor = high ? .885f : low_floor ? .475f : low + .11f;
  const float window = high        ? 1.53f
                       : low_floor ? 1.18f
                                   : std::clamp(floor + .55f, .90f, 1.15f);
  const float top = high        ? 2.64f
                    : low_floor ? 2.46f
                                : std::min(roof - .37f, 2.63f);
  const float deck = roof > 3.45f ? 2.34f : 0.f;
  auto openings = doors(layout, section, begin, end);
  if (high)
    openings = {{-1.15f, .65f, false}, {4.55f, .65f, true}};
  if (low_floor)
    openings = {{-.215f, .645f, false}, {5.02f, .63f, true}};
  const auto center = (end + begin) * .5f;
  const auto length = end - begin;
  display.text_textures = {
      {"destination", "DIN", 1024, 68, false, {255, 219, 137}, 0, 1, 420},
      {"number", "DIN", 172, 68, false, {245, 245, 228}},
      {"next", "DIN", 1024, 72, false, {181, 250, 229}, 0, 1, 504}};
  Builder b;
  style(b);
  b.material(lamp, "headlamp");
  b.material(red, "tail_lamp");
  b.material(amber, "right");
  b.material(indicator_left, "left");
  b.material(lettering, "destination");
  b.material(0xf3f6ef, "number");
  b.material(0xacf6d4, "next");
  b.box({0, floor - .065f, center}, {2 * half - .15f, .13f, length - .12f},
        flooring);
  if (hybrid())
    b.box({0, roof - .14f, center}, {2 * half - .20f, .13f, length - .26f},
          trim);
  else
    b.box({0, roof - .105f, center}, {2 * half - .03f, .21f, length - .10f},
          shell);
  if (!hybrid()) {
    b.box({0, roof + .025f, center - .4f}, {half * 1.08f, .10f, length * .30f},
          steel);
    for (int i = 0; i < 9; ++i)
      b.box({0, roof + .081f, center - .78f + float(i) * .09f},
            {half, .016f, .038f}, trim);
  }
  b.box({0, roof - .223f, center}, {half * 1.8f, .03f, length - .15f}, light);
  if (deck > 0)
    b.box({0, deck, center}, {half * 1.94f, .11f, length - .14f}, flooring);

  // The skirt stops at each tire and doorway. Short panels cover the
  // space above the wheel arch without hiding the rolling sidewall.
  for (float side : {-1.f, 1.f}) {
    const float edge = side * (half - .033f);
    auto strip = [&](float lo, float hi, float bottom, float finish,
                     Color color, float offset = 0) {
      if (hi <= lo + .001f || finish <= bottom + .001f)
        return;
      b.box({edge + side * offset, (bottom + finish) * .5f, (lo + hi) * .5f},
            {.064f, finish - bottom, hi - lo}, color);
    };
    auto glazing = [&](float lo, float hi, float lower, float upper) {
      if (hi <= lo + .04f || upper <= lower + .01f)
        return;
      const auto n =
          std::max(1, static_cast<int>(std::round((hi - lo) / 1.33f)));
      const float span = (hi - lo) / static_cast<float>(n);
      for (int k = 0; k < n; ++k) {
        const float v = lo + span * static_cast<float>(k);
        strip(v, v + .069f, lower, upper, band);
        b.panel({edge, (lower + upper) * .5f, v + span * .5f}, z * (span * .5f),
                y * ((upper - lower) * .5f), x * side, glass);
        strip(v, v + span, upper - .26f, upper - .24f, trim);
      }
      strip(hi - .067f, hi, lower, upper, band);
    };
    auto side_panel = [&](float lo, float hi) {
      if (hi <= lo + .001f)
        return;
      if (hybrid()) {
        // The high-floor shell already supplies its own window posts.
        const auto sill = high ? 1.77f : 1.53f;
        const auto header = high ? 2.69f : 2.59f;
        strip(lo, hi, floor - .025f, sill - .07f, trim, -.018f);
        strip(lo, hi, sill - .07f, sill, band);
        if (high) {
          b.panel({edge, (header + sill) * .5f, (hi + lo) * .5f},
                  z * ((hi - lo) * .5f), y * ((header - sill) * .5f), x * side,
                  glass);
        } else
          glazing(lo, hi, sill, header);
        strip(lo, hi, header, roof - .18f, band, -.018f);
        return;
      }
      strip(lo, hi, window, window + .067f, band);
      const auto canopy = deck > 0 ? deck - .08f : top;
      glazing(lo, hi, window + .067f, canopy);
      float a = lo;
      std::vector<std::pair<float, float>> gaps;
      for (const auto &axle : spec.axles)
        if (axle.diameter > 0 && axle.diameter < 2) {
          const float radius = axle.diameter * .53f;
          gaps.emplace_back(axle.longitudinal - radius,
                            axle.longitudinal + radius);
        }
      std::sort(gaps.begin(), gaps.end());
      auto skirt = [&](float start, float stop) {
        strip(start, stop, low, low + .11f, band);
        strip(start, stop, low + .11f, window, shell);
        strip(start, stop, low + .13f, low + .30f, base, .007f);
        strip(start, stop, window - .10f, window - .05f, accent, .007f);
      };
      for (const auto &gap : gaps) {
        if (gap.second <= lo || gap.first >= hi)
          continue;
        skirt(a, std::min(hi, gap.first));
        a = std::max(a, gap.second);
        const auto r = (gap.second - gap.first) * .5f;
        const auto mid = (gap.first + gap.second) * .5f;
        for (int k = 0; k < 14; ++k) {
          const auto v0 = turn * static_cast<float>(k) / 28.f,
                     v1 = v0 + turn / 28.f;
          const auto p = [&](float v) {
            return Point3{edge + side * .032f, r * .95f + r * std::sin(v),
                          mid + r * std::cos(v)};
          };
          const auto p0 = p(v0), p1 = p(v1);
          b.post(p0, p1, .027f, band, 6);
          b.quad(p0, p1, {p1.x, window + .03f, p1.z},
                 {p0.x, window + .03f, p0.z}, x * side, shell);
        }
      }
      skirt(a, hi);
    };
    if (!hybrid())
      strip(begin, end, deck > 0 ? deck - .08f : top,
            deck > 0 ? deck + .2f : roof - .12f, base);
    if (deck > 0) {
      glazing(begin, end, deck + .20f, roof - .22f);
      strip(begin, end, roof - .24f, roof - .12f, base);
    }
    float a = begin;
    if (side > 0)
      for (const auto &gap : openings) {
        side_panel(a, gap.center - gap.half);
        a = gap.center + gap.half;
        const float threshold = high ? .45f : floor;
        const float header = high ? 2.51f : low_floor ? 2.54f : top;
        const float plane = hybrid() ? half + .014f : edge;
        if (high) {
          for (int i = 0; i < 2; ++i) {
            const float h =
                threshold + (floor - threshold) * .5f * static_cast<float>(i);
            b.box({half - .055f - .16f * float(i), h - .028f, gap.center},
                  {.18f, .056f, gap.half * 2}, trim);
            b.box({half + .027f - .16f * float(i), h - .012f, gap.center},
                  {.018f, .028f, gap.half * 2}, rail);
          }
        }
        for (float q : {-1.f, 1.f}) {
          Builder leaf;
          style(leaf);
          const auto u = gap.half;
          const auto v = (header + threshold) * .5f;
          const auto h = header - threshold;
          const auto at = Point3{plane, v, gap.center + q * u * .5f};
          for (float sign : {-1.f, 1.f}) {
            leaf.box(at + z * ((u - .060f) * .5f * sign), {.067f, h, .060f},
                     band);
            leaf.box(at + y * ((h - .085f) * .5f * sign), {.067f, .085f, u},
                     band);
          }
          leaf.box(at - y * (h * .27f), {.066f, .075f, u}, band);
          leaf.panel(at, z * (u * .5f), y * (h * .5f), x, glass);
          leaf.post(at - x * .09f - y * .46f, at - x * .09f + y * .24f, .015f,
                    rail);
          add(leaf.finish(),
              gap.entrance ? Motion::FrontDoor : Motion::RearDoor, {}, q * u);
        }
      }
    side_panel(a, end);
    if (side > 0 && !openings.empty() && !rear) {
      const float pos =
          high        ? 1.70f
          : low_floor ? 2.976f
                      : openings.back().center - openings.back().half - 1.02f;
      const float sy = high ? 3.017f : low_floor ? 2.795f : top - .175f;
      const float sx = high ? 1.185f : low_floor ? 1.217f : half + .006f;
      const float width = high ? 1.27f : low_floor ? 1.82f : 1.90f;
      b.box({sx, sy, pos}, {.041f, high ? .205f : .254f, width}, rubber);
      b.panel({sx + .022f, sy, pos}, z * (width * .469f),
              y * (high ? .086f : .105f), x, lettering);
    }
    for (const auto &axle : spec.axles) {
      const auto radius = std::clamp(axle.diameter * .5f, .28f, .68f);
      const auto track = std::clamp(axle.track * .5f, half - .38f, half - .10f);
      Builder wheel;
      style(wheel);
      wheel_mesh(wheel, radius, std::max(.20f, 2 * (half - track - .025f)),
                 side);
      const bool steer = !rear && &axle == &spec.axles.front();
      add(wheel.finish(), steer ? Motion::FrontWheel : Motion::Wheel,
          {side * track, radius, axle.longitudinal}, radius);
      b.box({side * (half - .20f), radius + .20f, axle.longitudinal},
            {.35f, .46f, 2 * radius + .12f}, trim);
    }
    const float rail_end = rear ? end - .22f : end - 2.08f;
    for (float dz = begin + .48f; dz < rail_end; dz += 1.37f) {
      const auto p = Point3{side * (half - .41f), top - .21f, dz};
      if (side < 0)
        b.post(p, p - y * (top - floor - .21f), .016f, rail);
      else
        b.post(p, p - y * .18f, .018f, trim);
    }
    if (rail_end > begin + .16f) {
      b.post({side * (half - .41f), top - .21f, begin + .16f},
             {side * (half - .41f), top - .21f, rail_end}, .017f, rail);
      for (float pos = begin + .73f; pos < rail_end; pos += .75f) {
        const Point3 bottom{side * (half - .41f), top - .39f, pos};
        b.post(bottom + Point3{0, .18f, 0}, bottom + z * .074f, .011f, rail);
        b.post(bottom + Point3{0, .18f, 0}, bottom - z * .074f, .011f, rail);
        b.post(bottom - z * .074f, bottom + z * .074f, .016f, rubber);
      }
    }
    if (!rear) {
      const Point3 post{side * (half - .28f), floor, end - 1.96f};
      b.post(post, post + y * (top - floor), .019f, rail);
    }
  }
  for (float pos = begin + .4f; pos < end - .8f; pos += 1.4f) {
    b.box({0, roof - .25f, pos}, {1.52f, .03f, .064f}, trim);
    for (float q : {-1.f, 1.f}) {
      b.box({q * .51f, roof - .262f, pos + .68f}, {.22f, .038f, 1.1f}, shell);
      b.box({q * .51f, roof - .286f, pos + .68f}, {.175f, .012f, 1.06f}, light);
    }
  }
  // Both end caps use the same construction. The joint stays open so the
  // passenger floor continues through the flexible connector.
  for (float side : {-1.f, 1.f}) {
    const float edge = side > 0 ? end : begin;
    if (side > 0 ? rear : section + 1 < count) {
      const auto coupling = side > 0 ? spec.coupling_front : spec.coupling_back;
      if (coupling) {
        const float len =
            std::clamp(std::abs(coupling->z - edge) + .20f, .28f, 1.5f);
        const float center_z = edge + side * len * .5f;
        for (int i = 0; i < 10; ++i) {
          const auto u =
              edge + side * len * ((static_cast<float>(i) + .5f) / 10.f);
          const auto w = half - (i % 2 ? .16f : .11f);
          for (float q : {-1.f, 1.f})
            b.box({w * q, (floor + roof) * .5f, u},
                  {.09f, roof - floor - .13f, len * .101f},
                  i % 2 ? trim : band);
          b.box({0, roof - .12f, u}, {w * 2, .08f, len * .101f},
                i % 2 ? trim : band);
        }
        b.box({0, floor - .04f, center_z}, {half * 1.73f, .09f, len}, flooring);
      }
      continue;
    }
    const auto normal = z * side;
    if (hybrid()) {
      const auto sill = side > 0 ? window : high ? 1.81f : 1.60f;
      const float header = side > 0 ? top : high ? 2.69f : 2.58f;
      const float rake = side > 0 && high ? .094f : 0;
      const auto bottom = Point3{0, sill, edge + rake};
      const auto ceiling = Point3{0, header, edge - rake};
      b.panel((ceiling + bottom) * .5f, x * half, (ceiling - bottom) * .5f,
              normal, side > 0 ? front : glass);
      for (float q : {-1.f, 1.f})
        b.post(bottom + x * q * half, ceiling + x * q * half, .042f, band);
      b.box({0, (floor + sill) * .5f, edge - side * .065f},
            {half * 2, sill - floor, .073f}, trim);
      b.box({0, (header + roof - .07f) * .5f, edge - side * .151f},
            {half * 2 - .18f, roof - header - .07f, .070f}, band);
      if (side > 0) {
        const Point3 at{0, high ? 2.80f : 2.702f, high ? 5.48f : 5.815f};
        b.box(at, {high ? 1.64f : 2.09f, high ? .25f : .32f, .046f}, rubber);
        b.panel(at + z * .025f, -x * (high ? .765f : .95f),
                y * (high ? .107f : .136f), z, lettering);
      }
      continue;
    }
    b.box({0, (window + low) * .5f, edge}, {half * 2, window - low, .085f},
          shell);
    b.box({0, low + .08f, edge + side * .05f}, {half * 2 + .015f, .16f, .12f},
          band);
    b.box({0, window - .078f, edge + side * .046f}, {half * 2, .158f, .032f},
          base);
    b.box({0, top + .11f, edge}, {half * 2, .38f, .08f}, band);
    if (deck == 0 && roof > top + .4f)
      b.box({0, (top + .29f + roof - .11f) * .5f, edge},
            {half * 2, roof - top - .4f, .08f}, base);
    b.panel({0, (top + window) * .5f, edge}, x * half,
            y * ((top - window) * .5f), normal, side > 0 ? front : glass);
    if (deck > 0)
      b.panel({0, (deck + roof) * .5f, edge}, x * half,
              y * ((roof - deck) * .5f), normal, glass);
    b.box({0, roof - .08f, edge}, {half * 2, .16f, .07f}, shell);
    for (float q : {-1.f, 1.f}) {
      b.box({(half - .045f) * q, (roof + window) * .5f, edge},
            {.079f, roof - window, .084f}, band);
      const Point3 light_at{(half - .29f) * q, low + .32f, edge + .065f * side};
      b.box(light_at, {.47f, .164f, .042f}, rubber);
      b.box(light_at + normal * .03f, {.29f, .107f, .033f},
            side > 0 ? lamp : red);
      b.box(light_at + Point3{q * .186f, 0, side * .03f}, {.06f, .106f, .033f},
            q < 0 ? indicator_left : amber);
    }
    for (float t : {.0f, .045f, .09f})
      b.box({0, low + .39f + t, edge + side * .056f},
            {half * .8f, .017f, .018f}, trim);
    b.box({0, low + .229f, edge + side * .077f}, {.56f, .14f, .023f}, band);
    b.panel({0, low + .229f, edge + side * .09f}, x * (-side * .25f), y * .063f,
            normal, 0xf3f6ef);
    b.panel({0, top + .103f, edge + side * .042f}, x * (-side * (half - .16f)),
            y * .13f, normal, lettering);
    if (side < 0) {
      b.box({0, top + .02f, edge + .058f}, {1.31f, .17f, .04f}, band);
      b.panel({0, top + .02f, edge + .081f}, -x * .62f, y * .076f, z, 0xacf6d4);
    }
  }
  if (layout) {
    const auto add_seat = [&](const passengers::Seat &seat) {
      if (seat.section != section || !seat.seated())
        return;
      seat_mesh(b, seat.transform(),
                deck > 0 && seat.position.y > deck ? deck : floor);
    };
    for (const auto &seat : layout->seats)
      add_seat(seat);
    for (const auto &seat : layout->drivers)
      add_seat(seat);
  }
  if (!rear) {
    const auto cam = spec.default_camera < spec.driver_cameras.size()
                         ? spec.driver_cameras[spec.default_camera].position
                         : Point3{-.62f, 1.78f, end - 1.14f};
    instruments({cam.x, cam.y - .377f, std::min(end - .18f, cam.z + .88f)});
    const auto counter = Point3{cam.x + .801f, cam.y - .514f, cam.z + .56f};
    b.box(counter, {.43f, .16f, .30f}, band);
    b.box(counter + Point3{0, -.365f, 0}, {.26f, .61f, .19f}, trim);
    b.box(counter + Point3{0, .17f, .058f}, {.39f, .19f, .096f}, rubber);
    b.box(counter + Point3{0, .18f, .004f}, {.344f, .131f, .026f}, base);
    for (int row = 0; row < 3; ++row)
      for (int key = 0; key < 6; ++key)
        b.box(counter + Point3{-.141f + float(key) * .056f, .09f,
                               -.018f - .042f * float(row)},
              {.041f, .018f, .03f}, key == 5 ? accent : steel);
    b.box({0, top - .04f, end - 1.99f}, {1.28f, .24f, .084f}, band);
    b.panel({0, top - .04f, end - 2.035f}, x * .604f, y * .083f, -z, 0xacf6d4);
    b.box({0, window + .036f, end - .063f}, {half * 1.94f, .125f, .153f}, trim);
    const float sweep = high                                  ? 86.f
                        : low_floor                           ? 90.f
                        : key(spec.make) == "chicago citybus" ? 75.f
                                                              : 84.f;
    for (float q : {-1.f, 1.f}) {
      const auto pivot = Point3{.16f * q, window + .021f,
                                end + (high        ? .116f
                                       : low_floor ? .037f
                                                   : .058f)};
      const auto reach = std::min({.91f, half - .22f, top - window - .11f});
      if (reach > .32f) {
        Builder blade;
        style(blade);
        const auto at = Point3{q * reach * .57f, .066f, 0};
        blade.post({}, at, .008f, rubber);
        blade.box(at, {reach * .85f, .018f, .014f}, rubber);
        blade.box(at + y * .011f, {reach * .44f, .005f, .013f}, trim);
        add(blade.finish(), Motion::Wiper, pivot, sweep * q);
      }
      Point3 mirror{q * (half + .151f), cam.y + .26f, end - .07f};
      const auto number = q < 0 ? 0u : 1u;
      if (number < spec.mirrors.size()) {
        auto at = spec.mirrors[number].position;
        if (q * at.x >= half && q * at.x < half + .6f &&
            std::abs(at.z - end) < 1 && at.y > .9f && at.y < roof)
          mirror = at;
      }
      const auto look =
          normalized(Point3{cam.x - mirror.x, 0, cam.z - mirror.z});
      const auto [width, height] = side_mirror_half_size();
      const auto u = Point3{-look.z, 0, look.x} * width;
      const auto v = y * height;
      if (!high)
        b.post(mirror + v, {q * (half - .02f), top - .02f, end - .15f}, .022f,
               band);
      b.panel(mirror - look * .014f, u * 1.1f, v * 1.07f, -look, rubber);
      b.panel(mirror - look * .013f, u * 1.1f, v * 1.07f, look, rubber);
      for (float side : {-1.f, 1.f}) {
        b.post(mirror + u * side + v, mirror + u * side - v, .009f, rubber);
        b.post(mirror + v * side + u, mirror + v * side - u, .009f, rubber);
      }
      const auto tint = q < 0 ? 0xe0e4e6u : 0xe0e4e7u;
      b.material(tint, q < 0 ? "reflexion0.bmp" : "reflexion1.bmp");
      mirror_panel(b, mirror, u, v, look, tint);
    }
    if (spec.mirrors.size() > 2) {
      const auto mirror = spec.mirrors[2].position;
      if (std::abs(mirror.x) < half - .25f && mirror.z > cam.z + .35f &&
          mirror.z < end && mirror.y > cam.y + .1f && mirror.y < roof) {
        b.post(mirror, {mirror.x, roof - .16f, mirror.z}, .012f, band);
        b.box(mirror, {.403f, .203f, .036f}, rubber);
        b.material(0xe0e4e8u, "reflexion2.bmp");
        mirror_panel(b, mirror - z * .019f, x * .189f, y * .090f, -z,
                     0xe0e4e8u);
      }
    }
  }
  add(b.finish());
  display.mesh_count = parts.size();
  display.name = "Native substitute";
}

std::vector<assets::Instance>
VehicleBody::instances(const vehicle::State &state,
                       const Numbers &channels) const {
  std::vector<assets::Instance> result;
  result.reserve(parts.size());
  const auto channel = [&](const std::string &key, float fallback = 0.f) {
    const auto it = channels.find(key);
    return it == channels.end() || !std::isfinite(it->second)
               ? fallback
               : std::clamp(it->second, 0.f, 1.f);
  };
  const auto common = channel("wiperpos");
  const auto left = channel("wiperpos_1", common),
             right = channel("wiperpos_2", common);
  for (const auto &p : parts) {
    auto &item = result.emplace_back(p.instance);
    const auto pivot = Mat4::translation(p.pivot);
    switch (p.motion) {
    case Motion::Wheel:
    case Motion::FrontWheel: {
      const auto angle =
          std::fmod(state.distance / static_cast<double>(p.amount),
                    static_cast<double>(turn));
      const float steer =
          p.motion == Motion::FrontWheel ? state.steer * .52f : 0;
      item.transform = pivot * Mat4::rotation(y, steer) *
                       Mat4::rotation(x, static_cast<float>(angle));
      break;
    }
    case Motion::FrontDoor:
    case Motion::RearDoor: {
      const auto t = std::clamp(p.motion == Motion::FrontDoor ? state.door_front
                                                              : state.door_rear,
                                0.f, 1.f);
      item.transform =
          Mat4::translation({.108f * std::min(1.f, t * 4), 0, p.amount * t});
      break;
    }
    case Motion::Steering:
      item.transform = wheel_mount * Mat4::rotation(z, -state.steer * 8.2f);
      break;
    case Motion::Speed:
    case Motion::Engine: {
      const auto fraction = p.motion == Motion::Speed
                                ? std::abs(state.speed_kmh) / 100.f
                                : state.rpm / 3200.f;
      item.transform =
          pivot *
          Mat4::rotation(z, 2.25f - 4.5f * std::clamp(fraction, 0.f, 1.f));
      break;
    }
    case Motion::Throttle:
    case Motion::Brake:
      item.transform =
          pivot * Mat4::scale({1,
                               std::max(.005f, p.motion == Motion::Brake
                                                   ? state.brake
                                                   : state.throttle),
                               1});
      break;
    case Motion::Wiper:
      item.transform =
          pivot * Mat4::rotation(x, fit == Fit::HighFloor ? -.168f : 0.f) *
          Mat4::rotation(z, p.amount * (p.amount < 0 ? left : right) * turn /
                                360.f);
      break;
    case Motion::Static:
      break;
    }
    for (std::size_t i = 0; i < item.mesh->materials.size(); ++i) {
      const auto &mat = item.mesh->materials[i];
      Point3 emission{};
      if (mat.name == "headlamp" && state.headlights)
        emission = {1.3f, 1.18f, .94f};
      else if (mat.name == "tail_lamp")
        emission = {state.brake > .1f ? 1.0f : (state.headlights ? .23f : 0.f),
                    0, 0};
      else if ((mat.name == "left" && state.indicator_left) ||
               (mat.name == "right" && state.indicator_right))
        emission = {1, .38f, .02f};
      else if (mat.name == "destination" || mat.name == "next")
        emission = {.95f, .95f, .95f};
      else if (mat.name == "gauge" || mat.name == "keyface") {
        // Backlight circuit. The same high contrast ink stays legible
        // under daylight. Avoid lighting the housing around it.
        const float level = state.headlights       ? .50f
                            : state.traction_ready ? .22f
                                                   : .075f;
        emission = {level * .85f, level, level * .78f};
      } else if (mat.name == "needle" &&
                 (state.traction_ready || state.headlights))
        emission = {.54f, .05f, .01f};
      else if (mat.name == "park_icon" && state.parking_brake)
        emission = {1.f, .07f, .02f};
      else if ((mat.name == "turn_l" && state.indicator_left) ||
               (mat.name == "turn_r" && state.indicator_right))
        emission = {.04f, .89f, .25f};
      else if (mat.name == "requested" && state.stop_requested)
        emission = {1.f, .57f, .03f};
      else if (mat.name == "switch_led") {
        const auto &event = item.mouse_event;
        if ((event == "@drive" && state.gear == vehicle::Gear::Drive) ||
            (event == "@neutral" && state.gear == vehicle::Gear::Neutral) ||
            (event == "@reverse" && state.gear == vehicle::Gear::Reverse) ||
            (event == "@front" && state.door_front > .05f) ||
            (event == "@rear" && state.door_rear > .05f) ||
            (event == "@lights" && state.headlights) ||
            (event == "@engine" && state.traction_ready) ||
            (event == "@wiper" && std::max(left, right) > .01f))
          emission = {.17f, 1.f, .49f};
        if (event == "@parking" && state.parking_brake)
          emission = {1.f, .24f, .04f};
      }
      if (length(emission) > 0) {
        if (item.materials.empty())
          item.materials = item.mesh->materials;
        item.materials[i].emissive = emission;
      }
    }
  }
  return result;
}

std::unordered_map<std::string, Text>
VehicleBody::text(const vehicle::State &state, std::string_view number) {
  auto title = from_utf8(state.line + (state.line.empty() ? "" : "   ") +
                         state.destination);
  if (title.empty())
    title = u"–";
  if (title.size() > 23)
    title = title.substr(0, 22) + u".";
  return {{"destination", std::move(title)},
          {"number", from_utf8(number).substr(0, 6)},
          {"next", from_utf8(state.stop).substr(0, 21)}};
}
} // namespace openbus::app
