#include "viewer.hpp"

#include <cmath>
#include <numbers>

namespace openbus::actors {
namespace {
using namespace render;
constexpr float pi = std::numbers::pi_v<float>;
constexpr Point3 y_axis{0, 1, 0};

struct Geometry {
  std::shared_ptr<Mesh> mesh = std::make_shared<Mesh>();
  void material(std::uint32_t hex, float emission = 0) {
    auto c = rgb(hex);
    for (std::size_t i = 0; i < 3; ++i)
      c[i] = std::pow(c[i], 2.2f);
    Material m;
    m.double_sided = true;
    m.diffuse = {c[0] * (1 - emission), c[1] * (1 - emission),
                 c[2] * (1 - emission), 1};
    m.emissive = {c[0] * emission, c[1] * emission, c[2] * emission};
    mesh->parts.push_back({static_cast<std::uint32_t>(mesh->indices.size()), 0,
                           static_cast<std::uint32_t>(mesh->materials.size())});
    mesh->materials.push_back(std::move(m));
  }

  void quad(Point3 a, Point3 b, Point3 c, Point3 d) {
    const auto k = static_cast<std::uint32_t>(mesh->vertices.size());
    auto n = normalized(cross(b - a, c - a), y_axis);
    for (const auto &v : {a, b, c, d})
      mesh->vertices.push_back({v, n});
    mesh->indices.insert(mesh->indices.end(),
                         {k, k + 1, k + 2, k, k + 2, k + 3});
    mesh->parts.back().index_count += 6;
  }

  void ring(float r, float w, float height, int count) {
    for (int i = 0; i < count; ++i) {
      const auto a = 2 * pi * static_cast<float>(i) / static_cast<float>(count),
                 b = a + 2 * pi / static_cast<float>(count);
      const Point3 u{std::cos(a), 0, std::sin(a)},
          v{std::cos(b), 0, std::sin(b)};
      const auto lift = height * y_axis;
      quad(lift + u * r, lift + v * r, lift + v * (r + w), lift + u * (r + w));
    }
  }
  void block(Point3 at, Point3 half) {
    const Point3 x{half.x, 0, 0}, y{0, half.y, 0}, z{0, 0, half.z};
    for (const float sign : {1.f, -1.f}) {
      auto p = at + y * sign;
      quad(p - x - sign * z, p - x + sign * z, p + x + sign * z,
           p + x - sign * z);
      p = at + x * sign;
      quad(p - y - sign * z, p + y - sign * z, p + y + sign * z,
           p - y + sign * z);
      p = at + z * sign;
      quad(p - x - sign * y, p + x - sign * y, p + x + sign * y,
           p - x + sign * y);
    }
  }
};

std::shared_ptr<const Mesh> platform() {
  Geometry g;
  // A matte inspection booth in metres. Grid pitch is 25 cm.
  g.material(0x24374b, 1);
  g.block({0, 0, 0}, {10, 10, 10});
  g.material(0x273b4b, .38f);
  g.quad({-9, 0, -9}, {-9, 0, 9}, {9, 0, 9}, {9, 0, -9});
  g.material(0x344b5b, .45f);
  for (int i = -20; i <= 20; ++i) {
    const float t = static_cast<float>(i) * .25f, k = .0028f;
    g.quad({t - k, .0004f, -5}, {t - k, .0004f, 5}, {t + k, .0004f, 5},
           {t + k, .0004f, -5});
    g.quad({-5, .0004f, t - k}, {-5, .0004f, t + k}, {5, .0004f, t + k},
           {5, .0004f, t - k});
  }
  g.material(0x365465, .85f);
  g.ring(.69f, .008f, .001f, 112);
  g.ring(.73f, .003f, .001f, 112);
  g.material(0x4c8793, .8f);
  g.ring(.255f, .004f, .001f, 72);
  g.quad({-.046f, .001f, .67f}, {0, .001f, .76f}, {.046f, .001f, .67f},
         {0, .001f, .69f});
  return g.mesh;
}

std::shared_ptr<const Mesh> chair() {
  Geometry g;
  g.material(0x4f687d);
  g.block({0, -.031f, -.035f}, {.233f, .031f, .195f});
  g.material(0x243847);
  g.block({0, -.26f, -.035f}, {.049f, .2f, .047f});
  return g.mesh;
}

std::shared_ptr<const Mesh> cover() {
  Geometry g;
  g.material(0x8fa5b1);
  g.block({0, .226f, 0}, {.006f, .334f, .006f});
  g.material(0x564739);
  g.block({0, 0, 0}, {.015f, .084f, .016f});
  for (int side = 0; side < 2; ++side) {
    g.material(side ? 0x248a99 : 0x247382);
    for (int i = side; i < 12; i += 2) {
      const float t = static_cast<float>(i) * pi / 6;
      const Point3 a{std::cos(t), 0, std::sin(t)},
          b{std::cos(t + pi / 6), 0, std::sin(t + pi / 6)};
      for (int r = 0; r < 5; ++r) {
        auto p = [](Point3 v, int n) {
          const float f = static_cast<float>(n) * .2f;
          return v * (.003f + f * .505f) + y_axis * (.55f - .167f * f * f);
        };
        g.quad(p(a, r), p(b, r), p(b, r + 1), p(a, r + 1));
      }
    }
  }
  return g.mesh;
}

Point3 side(Point3 p, bool right) {
  if (!right)
    p.x = -p.x;
  return p;
}

Draw draw_mesh(std::shared_ptr<const Mesh> mesh, Point3 position = {}) {
  Draw out;
  out.mesh = std::move(mesh);
  out.world = Mat4::translation(position);
  return out;
}
} // namespace

void Viewer::stage(Frame &f, float panel) {
  if (!studio)
    studio = platform();
  auto &env = f.environment;
  env.sun = normalized({.44f, .63f, .84f});
  env.light = {.69f, .68f, .66f};
  env.ambient = {.67f, .71f, .77f};
  env.overhead = {.04f, .06f, .09f};
  env.fog_density = 0;
  env.cloud = 0;
  const bool umbrella_visible = view.actions.umbrella && view.manual < .5f;
  const float margin = umbrella_visible ? .17f : 0;
  const float waist = view.rig->height() * .5f +
                      std::min(0.f, view.pose.height_offset) * .6f +
                      .5f * margin;
  env.vehicle_center = {0, waist, 0};
  auto &cam = f.camera;
  cam.vertical_fov = 30;
  cam.near_plane = .035f;
  cam.far_plane = 28;
  cam.aspect = static_cast<float>(f.width) / static_cast<float>(f.height);
  cam.forward = Mat4::rotation(y_axis, view.yaw * pi / 180)
                    .vector(Mat4::rotation({1, 0, 0}, -view.pitch * pi / 180)
                                .vector({0, 0, -1}));
  const float tan_fov = std::tan(cam.vertical_fov * pi / 360);
  const float distance =
      std::max(1.f, view.rig->height() + margin) * .68f / (tan_fov * view.zoom);
  const Point3 shift = normalized(cross(y_axis, cam.forward)) *
                       (panel * tan_fov / static_cast<float>(f.height));
  cam.position = env.vehicle_center + (shift - cam.forward) * distance;
  auto floor = draw_mesh(studio);
  floor.casts_shadow = false;
  floor.ground = true;
  f.draws.push_back(std::move(floor));
  f.contacts.push_back({{0, 0, 0}, {0, 0, 1}, .3f, .27f, .74f});
  if (view.actions.activity == Activity::Sit && view.manual < .5f) {
    if (!stool)
      stool = chair();
    f.draws.push_back(draw_mesh(stool, {0, view.actions.seat, 0}));
  }
  if (umbrella_visible) {
    if (!umbrella)
      umbrella = cover();
    const auto hand =
        view.rig->finger(view.palette, !view.actions.right_handed);
    f.draws.push_back(draw_mesh(umbrella, hand));
  }
  for (const auto &part : view.instances) {
    auto draw = draw_mesh(part.mesh);
    draw.world = part.transform;
    draw.overrides = part.materials;
    draw.bindings = part.bindings;
    f.draws.push_back(std::move(draw));
  }
}

void Viewer::bones(Frame &f, float panel) {
  const auto &cam = f.camera;
  const auto camera = cam.view();
  const float w = static_cast<float>(f.width), h = static_cast<float>(f.height);
  const auto project = [&](Point3 p) {
    auto v = camera.point(p);
    if (v.z <= cam.near_plane)
      return Point3{-10, -10, 0};
    const auto clip = cam.projection().point(v);
    return Point3{.5f * w * (1 + clip.x / v.z), .5f * h * (1 - clip.y / v.z),
                  v.z};
  };
  const auto valid = [&](Point3 p) {
    return p.z > 0 && p.x > 0 && p.x < w - panel && p.y > 0 && p.y < h;
  };
  auto dot_at = [&](Point3 p, float size, std::uint32_t color) {
    const auto u = project(p);
    if (!valid(u))
      return;
    const auto r = size * scale;
    f.ui.box(u.x - r, u.y - r, 2 * r, 2 * r, rgb(color), r);
  };
  auto line = [&](Point3 a, Point3 b, std::uint32_t color) {
    const auto v = project(a), u = project(b);
    if (!valid(v) || !valid(u))
      return;
    f.ui.line(v.x, v.y, u.x, u.y, rgb(0x03121b, .65f), 3.7f * scale);
    f.ui.line(v.x, v.y, u.x, u.y, rgb(color, .95f), 1.8f * scale);
    dot_at(a, 3.6f, color);
    dot_at(b, 3.6f, color);
  };
  const auto &rig = *view.rig;
  const auto &j = rig.joints();
  const auto &m = view.palette;
  const auto neck = m[9].point(j.neck), waist = m[9].point(j.waist);
  if (view.show_joints) {
    line(waist, neck, 0xe2f1fc);
    line(neck, m[10].point(j.neck + y_axis * .13f), 0xe2f1fc);
    for (std::size_t i = 0; i < 2; ++i) {
      const bool right = i != 0;
      const std::uint32_t color = right ? 0xffc684 : 0x4ee1d2;
      const auto shoulder = m[9].point(side(j.shoulder, right)),
                 elbow = m[4 + i].point(side(j.elbow, right));
      const auto wrist = m[6 + i].point(side(j.wrist, right));
      line(neck, shoulder, color);
      line(shoulder, elbow, color);
      line(elbow, wrist, color);
      line(wrist, rig.finger(m, right), color);
      const auto hip = m[8].point(side(j.hip, right)),
                 knee = m[i].point(side(j.knee, right));
      line(waist, hip, color);
      line(hip, knee, color);
      line(knee, m[2 + i].point(side({j.knee.x, .085f, j.hip.z}, right)),
           color);
    }
  }
  if (view.show_panel && (view.actions.reach || view.actions.look)) {
    const auto t = view.actions.target;
    if (view.actions.look)
      line(neck, t, 0xef9dca);
    dot_at(t, 7, 0xf593bd);
    dot_at(t, 4, 0x171f29);
  }
}
} // namespace openbus::actors
