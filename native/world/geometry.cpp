#include "world.hpp"

#include <algorithm>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace openbus::world {
namespace {

constexpr double radians = std::numbers::pi / 180;

// The end-height variant is a Hermite curve. Both variants use the same
// coefficients for position and derivative so attached objects follow the deck.
struct Elevation {
  double a, b, c;
  explicit Elevation(const Spline &s) : a(0), b(s.grade_start), c(0) {
    const double l = s.length;
    if (!(l > 0))
      return;
    const double diff = double(s.grade_end) - b;
    if (s.delta_height) {
      const double h = *s.delta_height - b * l;
      a = (3 * h / l - diff) / l;
      c = (diff - 2 * h / l) / (l * l);
    } else {
      a = diff / (2 * l);
    }
  }
  double at(double x) const { return x * (b + x * (a + x * c)); }
  double slope(double x) const { return b + x * (2 * a + 3 * x * c); }
};

constexpr float cell_size = 8;
constexpr float contact_margin = SurfaceIndex::seam_margin;
constexpr float limit = 1'000'000;
constexpr std::uint64_t large = std::uint64_t(1) << 63;
int cell(float x) { return static_cast<int>(std::floor(x / cell_size)); }

std::uint64_t code(int x, int z) {
  return (std::uint64_t(std::uint32_t(x)) << 32) | std::uint32_t(z);
}
bool valid(Point3 p) {
  return std::abs(p.x) <= limit && std::abs(p.y) <= limit &&
         std::abs(p.z) <= limit;
}
double determinant(Point3 a, Point3 b) {
  return double(a.x) * b.z - double(a.z) * b.x;
}

} // namespace

float Spline::grade(float distance) const {
  return static_cast<float>(Elevation(*this).slope(distance));
}
float Spline::cant(float distance) const {
  return length > 0 ? std::lerp(cant_start, cant_end, distance / length)
                    : cant_start;
}

Point3 Spline::point(float x, float y, float distance) const {
  double dx = x, dz = distance;
  if (radius != 0) {
    const double angle = double(distance) / radius;
    const double half = std::sin(angle / 2);
    // Equivalent to R + (x-R)cos(angle), stable for very large radii.
    dx += 2 * (double(radius) - x) * half * half;
    dz = (double(radius) - x) * std::sin(angle);
  }
  const double h = heading * radians;
  const float width = std::max(0.0f, half_cant_width);
  return {static_cast<float>(start.x + dx * std::cos(h) + dz * std::sin(h)),
          static_cast<float>(start.y + Elevation(*this).at(distance) + y -
                             cant(distance) * std::clamp(x, -width, width)),
          static_cast<float>(start.z + dz * std::cos(h) - dx * std::sin(h))};
}

Mat4 Spline::frame(float x, float y, float distance, bool tangential) const {
  const float yaw = static_cast<float>(
      heading * radians + (radius != 0 ? double(distance) / radius : 0));
  auto orientation = Mat4::rotation({0, 1, 0}, yaw);
  if (tangential) {
    orientation =
        orientation * Mat4::rotation({1, 0, 0}, -std::atan(grade(distance)));
    if (std::abs(x) < half_cant_width)
      orientation =
          orientation * Mat4::rotation({0, 0, 1}, -std::atan(cant(distance)));
  }
  return Mat4::translation(point(x, y, distance)) * orientation;
}

void SurfaceIndex::add(Point3 a, Point3 b, Point3 c) {
  if (!valid(a) || !valid(b) || !valid(c))
    return;
  const Point3 n = cross(b - a, c - a);
  if (std::abs(n.y) <= 1e-8f || n.y * n.y < 0.16f * dot(n, n))
    return;
  if (triangles.size() >= 4'000'000)
    throw std::length_error("too many surface triangles");
  const auto id = static_cast<std::uint32_t>(triangles.size());
  triangles.push_back({a, b, c});
  int x0 = cell(std::min({a.x, b.x, c.x}) - contact_margin),
      x1 = cell(std::max({a.x, b.x, c.x}) + contact_margin);
  int z0 = cell(std::min({a.z, b.z, c.z}) - contact_margin),
      z1 = cell(std::max({a.z, b.z, c.z}) + contact_margin);
  if (std::int64_t(x1 - x0 + 1) * (z1 - z0 + 1) > 256) {
    cells[large].push_back(id);
    return;
  }
  for (int z = z0; z <= z1; ++z)
    for (int x = x0; x <= x1; ++x)
      cells[code(x, z)].push_back(id);
}

void SurfaceIndex::add(const Mesh &mesh, const Mat4 &transform) {
  if (mesh.indices.size() % 3)
    throw std::invalid_argument("surface indices must be triangle lists");
  auto vertex = [&](std::size_t i) {
    return transform.point(mesh.vertices.at(mesh.indices[i]).position);
  };
  for (std::size_t i = 0; i < mesh.indices.size(); i += 3)
    add(vertex(i), vertex(i + 1), vertex(i + 2));
}

std::optional<Surface> SurfaceIndex::sample(float x, float z,
                                            float near_y) const {
  if (!valid({x, near_y, z}))
    return {};
  std::optional<Surface> result;
  float best = std::numeric_limits<float>::infinity();
  for (auto bucket : {code(cell(x), cell(z)), large}) {
    const auto it = cells.find(bucket);
    if (it == cells.end())
      continue;
    for (auto i : it->second) {
      const auto &[a, b, c] = triangles[i];
      const Point3 p{x - a.x, 0, z - a.z}, u = b - a, v = c - a;
      const double d = determinant(u, v);
      if (std::abs(d) < 1e-10)
        continue;
      const double s = determinant(p, v) / d, t = determinant(u, p) / d;
      float h;
      const bool outside = s < -1e-6 || t < -1e-6 || s + t > 1.000001;
      if (outside) {
        // Adjacent tiles can leave a centimetre-scale crack in an
        // elevated deck. Accept the closest point on a triangle
        // edge inside the tyre contact patch, without extending its
        // plane beyond a corner or bridging larger openings.
        if (x < std::min({a.x, b.x, c.x}) - contact_margin ||
            x > std::max({a.x, b.x, c.x}) + contact_margin ||
            z < std::min({a.z, b.z, c.z}) - contact_margin ||
            z > std::max({a.z, b.z, c.z}) + contact_margin)
          continue;
        h = 0;
        float nearest = contact_margin * contact_margin;
        bool found = false;
        auto edge = [&](Point3 from, Point3 to) {
          const auto line = to - from;
          const float n = line.x * line.x + line.z * line.z;
          if (n < 1e-12f)
            return;
          const float f = std::clamp(
              ((x - from.x) * line.x + (z - from.z) * line.z) / n, 0.f, 1.f);
          const auto point = from + line * f;
          const float dx = point.x - x, dz = point.z - z;
          const float gap = dx * dx + dz * dz;
          if (gap < nearest) {
            nearest = gap;
            h = point.y;
            found = true;
          }
        };
        edge(a, b);
        edge(b, c);
        edge(c, a);
        if (!found)
          continue;
      } else
        h = static_cast<float>(a.y + s * u.y + t * v.y);
      const float distance = std::abs(h - near_y) + (outside ? .05f : 0.f);
      if (distance > best ||
          (distance == best && result && h <= result->elevation))
        continue;
      Point3 n = normalized(cross(u, v), {0, 1, 0});
      result = Surface{h, n.y < 0 ? -n : n,
                       outside ? SurfaceSource::Edge : SurfaceSource::Road};
      best = distance;
    }
  }
  return result;
}

std::optional<float> Tile::road_height(float x, float z, float near_y) const {
  auto result = surfaces.sample(x, z, near_y);
  if (result)
    return result->elevation;
  return {};
}

} // namespace openbus::world
