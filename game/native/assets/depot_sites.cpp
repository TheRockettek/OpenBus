#include "depot_sites.hpp"
#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace openbus::assets {
namespace {
bool finite(Point3 p) {
  return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
bool dimensions(Point3 p) {
  return finite(p) && p.x > 0 && p.z > 0 && p.y >= 0;
}
std::optional<Point3> canopy_light(const Model &model) {
  for (const auto &lamp : model.lights()) {
    const auto p = lamp.position;
    if (lamp.kind == LightKind::Map && finite(p) && p.y >= 3 && p.y <= 10)
      return p;
  }
  return {};
}
struct Envelope {
  static constexpr auto max = std::numeric_limits<float>::max();
  Point3 low{max, max, max}, high{-max, -max, -max};
  void include(const Mesh &mesh, const Mat4 &transform) {
    for (const auto &v : mesh.vertices) {
      const auto p = transform.point(v.position);
      if (!finite(p))
        continue;
      low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
      high = {std::max(high.x, p.x), std::max(high.y, p.y),
              std::max(high.z, p.z)};
    }
  }
  bool valid() const { return low.x <= high.x && dimensions(high - low); }
  SiteBox box(bool approximate) const {
    return {high - low, (high + low) * .5f, approximate};
  }
};
using Axes = std::array<Point3, 3>;
Axes axes(const Mat4 &m) {
  return {m.vector({1, 0, 0}), m.vector({0, 1, 0}), m.vector({0, 0, 1})};
}
float radius(const Axes &basis, Point3 half, Point3 axis) {
  return std::abs(dot(basis[0], axis)) * half.x +
         std::abs(dot(basis[1], axis)) * half.y +
         std::abs(dot(basis[2], axis)) * half.z;
}
} // namespace

SiteBox service_box(Point3 size, Point3 centre, const Model *model,
                    Library &library, const std::filesystem::path &collision) {
  if (dimensions(size) && finite(centre))
    return {size, centre, false};
  Envelope bounds;
  if (model) {
    for (const auto &part : model->instances())
      bounds.include(*part.mesh, part.transform);
    if (bounds.valid())
      return bounds.box(model->failed_mesh_count() != 0);
  }
  if (!collision.empty()) {
    try {
      bounds.include(*library.mesh(collision), {});
    } catch (
        const std::runtime_error &) { /* same eligibility as visual geometry */
    }
    if (bounds.valid())
      return bounds.box(true);
  }
  // Some forecourts expose only a pair of co-located lamps. Keep the
  // approximate fuel area directly underneath the installed canopy light.
  if (model)
    if (const auto p = canopy_light(*model))
      return {{24, p->y + 1, 22}, {p->x, (p->y + 1) * .5f, p->z}, true};
  return {{14, 8, 14}, {0, 4, 0}, true};
}

std::shared_ptr<const Mesh> service_canopy(const Model &model) {
  const auto lamp = canopy_light(model);
  if (!lamp || !model.failed_mesh_count())
    return {};
  // A small independent two-island forecourt. Local +X follows the
  // straight-through lane alongside the curved road at Grundorf.
  using namespace geometry;
  Builder b;
  constexpr Color teal = 0x117770, trim = 0xe1e9e7, metal = 0x9cacae,
                  lit = 0xfff7da, dark = 0x283136, yellow = 0xf2ba35;
  b.material(lit, "lamp");
  const float h = lamp->y + .1f;
  const Point3 base{lamp->x, 0, lamp->z};
  b.box(base + y * (h + .30f), {14, .36f, 12}, teal);
  b.box(base + y * (h + .065f), {14.04f, .13f, 12.04f}, trim);
  b.box(base + y * (h + .52f), {14.1f, .08f, 12.1f}, metal);
  b.box(base + y * (h + .35f), {14.06f, .045f, 12.06f}, yellow);
  b.box(base - y * .11f, {21, .24f, 12.6f}, 0x747879);
  for (float side : {-1.f, 1.f}) {
    const auto island = base + z * (side * 3.25f);
    b.box(island + y * .105f, {9, .19f, 1.15f}, metal);
    b.box(island + y * .16f, {9.02f, .055f, 1.17f}, yellow);
    b.panel(island - z * (side * .93f) + y * .024f, x * 5.6f, z * .052f, y,
            trim);
    for (float end : {-1.f, 1.f}) {
      const auto pillar = island + x * (end * 2.95f);
      b.box(pillar + y * (h * .5f), {.3f, h, .36f}, trim);
      b.box(pillar + y * .63f, {.34f, .88f, .4f}, dark);
      b.box(pillar + y * 1.12f, {.34f, .12f, .4f}, yellow);
      b.box(pillar - z * (side * 1.8f) + y * (h - .026f), {2.4f, .055f, .45f},
            lit);
      b.box(pillar + z * (side * 1.8f) + y * (h - .026f), {2.4f, .055f, .45f},
            lit);
      const auto pump = island + x * (end * 1.31f);
      b.box(pump + y * .68f, {.96f, .96f, .62f}, teal);
      b.box(pump + y * 1.48f, {1.08f, .64f, .71f}, trim);
      b.box(pump + y * 1.85f, {1.16f, .10f, .78f}, teal);
      for (float face : {-1.f, 1.f}) {
        const auto panel = pump + z * (face * .36f);
        b.panel(panel + y * 1.47f, x * .34f, y * .19f, z * face, dark);
        b.panel(panel + y * 1.51f + z * (face * .005f), x * .22f, y * .051f,
                z * face, lit);
        b.panel(panel + y * 1.35f + z * (face * .005f), x * .09f, y * .016f,
                z * face, yellow);
      }
      const auto hose = pump + x * (end * .5f);
      const auto top = hose + y * 1.69f,
                 elbow = hose + x * (end * .33f) + y * 1.26f;
      const auto bottom = hose + x * (end * .28f) + y * .46f,
                 hook = hose + y * .82f;
      b.post(top, elbow, .037f, dark, 5);
      b.post(elbow, bottom, .037f, dark, 5);
      b.post(bottom, hook, .037f, dark, 5);
      b.post(hook, hose + y * 1.12f, .055f, yellow, 5);
    }
  }
  // Neither the apron nor canopy is added to the physics surface.
  return b.finish();
}

bool boxes_overlap(const Mat4 &a, Point3 size, Point3 centre, const Mat4 &b,
                   Point3 size_b, Point3 centre_b) {
  if (!dimensions(size) || !dimensions(size_b))
    return false;
  const auto aa = axes(a), bb = axes(b);
  const auto delta = b.point(centre_b) - a.point(centre);
  if (!finite(delta))
    return false;
  for (const auto &v : aa)
    if (!(dot(v, v) > 1e-12f && finite(v)))
      return false;
  for (const auto &v : bb)
    if (!(dot(v, v) > 1e-12f && finite(v)))
      return false;
  const auto separated = [&](Point3 axis) {
    // Projection lengths scale together. Normalization is unnecessary,
    // and parallel cross products contribute zero on both sides.
    const auto extent =
        radius(aa, size * .5f, axis) + radius(bb, size_b * .5f, axis);
    return std::abs(dot(delta, axis)) > extent;
  };
  for (auto axis : aa)
    if (separated(axis))
      return false;
  for (auto axis : bb)
    if (separated(axis))
      return false;
  for (auto va : aa)
    for (auto vb : bb)
      if (separated(cross(va, vb)))
        return false;
  return true;
}
} // namespace openbus::assets
