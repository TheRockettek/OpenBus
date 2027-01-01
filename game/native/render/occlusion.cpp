#include "occlusion.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace openbus::render {
namespace {
constexpr int columns = 128, rows = 80;
constexpr float motion = .35f;
constexpr float margin = motion + .04f;
using Corners = std::array<Point3, 4>;

// Return a quad only for a shared edge with opposite winding. Each of
// (0,1,2) and (0,2,3) must remain a front-facing triangle at draw time.
bool pair_faces(Corners &p, std::array<Point3, 3> q) {
  for (unsigned i = 0; i < 3; ++i) {
    const auto a = p[i], b = p[(i + 1) % 3];
    for (unsigned j = 0; j < 3; ++j) {
      if (q[j] == b && q[(j + 1) % 3] == a) {
        p = {b, p[(i + 2) % 3], a, q[(j + 2) % 3]};
        return true;
      }
    }
  }
  return false;
}

struct Grid {
  Mat4 view;
  float tx, ty, step_x, step_y, ray_length;
  std::array<float, columns * rows> depths;
  explicit Grid(const Camera &camera) : view(camera.view()) {
    ty = std::tan(camera.vertical_fov * std::numbers::pi_v<float> / 360.f);
    tx = ty * camera.aspect;
    step_x = 2 * tx / columns;
    step_y = 2 * ty / rows;
    ray_length = std::sqrt(1 + tx * tx + ty * ty);
    depths.fill(std::numeric_limits<float>::infinity());
  }

  // A cell is covered only if all of its rays hit the actual opaque face
  // from anywhere in the small ball around this eye. Moving the eye by d
  // changes an edge plane cross(a,b) by at most |d| |a-b|.
  OPENBUS_TRACE_LEAF void cover(const Mat4 &local_view, const Corners &local,
                                unsigned n, bool two_sided, float minimum) {
    Corners p;
    float farthest = 0, low = ty, high = -ty;
    for (unsigned i = 0; i < n; ++i) {
      p[i] = local_view.point(local[i]);
      if (!(p[i].z > 2 && p[i].z < 180))
        return;
      farthest = std::max(farthest, p[i].z);
      const float y = p[i].y / p[i].z;
      low = std::min(low, y);
      high = std::max(high, y);
    }
    if (!(high - low > step_y))
      return;
    const auto normal = cross(p[1] - p[0], p[2] - p[0]);
    const float facing = dot(p[0], normal);
    if (facing >= 0 && !two_sided)
      return;
    const float sign = facing > 0 ? 1.f : -1.f;
    // Every triangle includes the diagonal. It also bounds the minimum
    // diameter that survives the planner's draw and section size filters.
    if (minimum > 0 &&
        !(length(p[2] - p[0]) > minimum * (length(p[0]) + margin)))
      return;
    struct Edge {
      float x, y, constant;
    };
    std::array<Edge, 4> edges;
    for (unsigned i = 0; i < n; ++i) {
      const auto a = p[i], b = p[(i + 1) % n];
      const auto plane = cross(a, b) * sign;
      // Reject concave or edge-on projections, including any topological
      // change within the range of eye positions reusing this grid.
      for (unsigned j = 2; j < n; ++j) {
        const auto c = p[(i + j) % n];
        if (!(dot(plane, c) > margin * length(cross(b - a, c - a))))
          return;
      }
      const float dx = plane.x * step_x, dy = plane.y * step_y;
      const float bias = margin * length(b - a) * ray_length;
      edges[i] = {dx, dy,
                  plane.z - plane.x * tx - plane.y * ty - bias +
                      std::min(0.f, dx) + std::min(0.f, dy)};
    }
    const int first =
        static_cast<int>(std::clamp((low + ty) / step_y, 0.f, float(rows)));
    const int last =
        static_cast<int>(std::clamp((high + ty) / step_y, 0.f, float(rows)));
    for (int y = first; y < last; ++y) {
      float left = -1, right = static_cast<float>(columns);
      for (unsigned i = 0; i < n; ++i) {
        const auto &edge = edges[i];
        const float limit = -edge.constant - static_cast<float>(y) * edge.y;
        if (edge.x > 0)
          left = std::max(left, limit / edge.x);
        else if (edge.x < 0)
          right = std::min(right, limit / edge.x);
        else if (!(limit < 0)) {
          right = -1;
          break;
        }
      }
      if (!(left < right))
        continue;
      for (int x = static_cast<int>(std::floor(left)) + 1;
           static_cast<float>(x) < right; ++x) {
        auto &z = depths[static_cast<std::size_t>(y * columns + x)];
        z = std::min(z, farthest);
      }
    }
  }

  OPENBUS_TRACE_LEAF bool hidden(Bounds b) const {
    const auto p = view.point(b.center);
    const float r = b.radius + margin;
    const float near_z = p.z - r, far_z = p.z + r;
    if (!(near_z > 2 && std::abs(p.x) + r < tx * near_z &&
          std::abs(p.y) + r < ty * near_z))
      return false;
    const auto low = [&](float a) { return a / (a < 0 ? near_z : far_z); };
    const auto high = [&](float a) { return a / (a > 0 ? near_z : far_z); };
    const int x0 = static_cast<int>((low(p.x - r) + tx) / step_x);
    const int x1 = static_cast<int>((high(p.x + r) + tx) / step_x);
    const int y0 = static_cast<int>((low(p.y - r) + ty) / step_y);
    const int y1 = static_cast<int>((high(p.y + r) + ty) / step_y);
    if (x0 < 0 || x1 >= columns || y0 < 0 || y1 >= rows)
      return false;
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x)
        if (!(depths[static_cast<std::size_t>(y * columns + x)] + .1f < near_z))
          return false;
    return true;
  }
};
} // namespace

Occlusion::Walls::Walls(const Mesh &mesh, float local_radius) {
  // Avoid scanning decorative detail when filling the grid. A small local
  // model can be instanced at a large scale, so retain its major faces too.
  const float twice_area = std::min(8.f, .5f * local_radius * local_radius);
  const auto point = [&](std::size_t j) {
    return mesh.vertices[mesh.indices[j]].position;
  };
  for (const auto &part : mesh.parts) {
    const auto start = faces.size();
    const auto end = std::size_t(part.first_index) + part.index_count;
    for (auto j = std::size_t(part.first_index); j < end && faces.size() < 8192;
         j += 3) {
      Corners p{point(j), point(j + 1), point(j + 2)};
      const auto normal = cross(p[1] - p[0], p[2] - p[0]);
      if (!(dot(normal, normal) >= twice_area * twice_area))
        continue;
      const bool quad =
          j + 5 < end &&
          pair_faces(p, {point(j + 3), point(j + 4), point(j + 5)});
      faces.push_back({p, quad ? 4u : 3u});
      if (quad)
        j += 3;
    }
    if (faces.size() != start)
      parts.push_back({part.material, start, faces.size() - start});
  }
}

void Occlusion::add(const Draw &draw, Bounds b, float local_radius,
                    std::unique_ptr<const Walls> &walls) {
  auto &target = targets.emplace_back(b);
  const auto layer = draw.source.layer;
  if ((layer != Layer::Scenery && layer != Layer::Roads &&
       layer != Layer::Parked) ||
      draw.world.m[3] != 0 || draw.world.m[7] != 0 || draw.world.m[11] != 0 ||
      draw.world.m[15] != 1 || !(b.radius < 10000.f) ||
      !(dot(b.center, b.center) < 1e10f) ||
      std::ranges::any_of(draw.material_bindings(),
                          [](const auto &m) { return !m.depth_test; })) {
    target.radius = -1;
    return;
  }
  if (layer != Layer::Scenery || b.radius < 2)
    return;
  if (!walls)
    walls = std::make_unique<const Walls>(*draw.mesh, local_radius);
  if (!walls->parts.empty())
    groups.push_back({b, &draw, walls.get()});
}

OPENBUS_TRACE_BOUNDARY std::span<const std::uint8_t>
Occlusion::test(const Camera &camera, float minimum, Mask &mask) const {
  if (!(dot(camera.position, camera.position) < 1e10f) ||
      camera.near_plane < .025f || camera.near_plane > .5f ||
      camera.vertical_fov < 10 || camera.vertical_fov > 125 ||
      camera.aspect < .25f || camera.aspect > 5)
    return {};
  if (mask.prefix == prefix && mask.minimum == minimum &&
      dot(normalized(camera.forward), normalized(mask.eye.forward)) > .999f &&
      length(camera.position - mask.eye.position) < motion)
    return mask.hidden;
  mask.prefix.reset();
  Grid grid(camera);
  auto near = camera;
  near.far_plane = std::min(camera.far_plane, 180.f);
  const Frustum frustum(near);
  std::size_t remaining = 32768;
  for (const auto &item : groups) {
    if (!remaining)
      break;
    if (!frustum.visible(item.bounds.center, item.bounds.radius))
      continue;
    const auto &draw = *item.draw;
    const auto &bindings = draw.material_bindings();
    const auto local_view = grid.view * draw.world;
    for (const auto &part : item.walls->parts) {
      const auto &m = draw.material(part.material);
      if (m.alpha_test || m.blend || m.diffuse[3] < .999f ||
          (!m.texture.empty() && m.texture.native().front() == ':') ||
          (!bindings.empty() && !bindings[part.material].depth_write))
        continue;
      const auto count = std::min(remaining, part.count);
      remaining -= count;
      for (const auto &face :
           std::span(item.walls->faces).subspan(part.first, count))
        grid.cover(local_view, face.corners, face.count, m.double_sided,
                   minimum);
      if (!remaining)
        break;
    }
  }
  mask.hidden.resize(targets.size());
  for (std::size_t i = 0; i < targets.size(); ++i)
    mask.hidden[i] = targets[i].radius >= 0 && grid.hidden(targets[i]);
  mask.minimum = minimum;
  mask.eye = camera;
  mask.prefix = prefix;
  return mask.hidden;
}
} // namespace openbus::render
