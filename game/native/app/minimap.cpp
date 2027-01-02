#include "minimap.hpp"
#include "canvas.hpp"
#include "presentation.hpp"

#include <cmath>
#include <future>

namespace openbus::app {
namespace {
using render::rgb;
constexpr auto ink = rgb(0x10202a), white = rgb(0xf5f8f3);
constexpr std::array<unsigned, 4> colors{0xffffff, 0xfaf1d5, 0xf8d78d,
                                         0xffb969};
constexpr unsigned outline = 0xb3bec8, background = 0xe2e8ec;
constexpr unsigned water_color = 0x88cbe9, park_color = 0xb9dcae;
constexpr float tile_metres = 512;
constexpr float tile_step = 128;
constexpr int tile_size = 1024;
constexpr float pixels_per_metre = tile_size / tile_metres;
constexpr auto tile_name = ":map/roads";

float road_width(std::size_t tier) {
  return 4.f + static_cast<float>(tier) * 1.2f;
}

std::size_t road_tier(const world::Path &p) {
  float speed = 0;
  for (const auto &rule : p.rules)
    if (rule.type == "speedlimit" && rule.value > 0)
      speed = rule.value;
  // Width and spline context classify roads without an explicit limit.
  return speed >= 80    ? 3
         : speed >= 50  ? 2
         : speed >= 30  ? 1
         : speed > 0    ? 0
         : p.width >= 5 ? 2
         : p.spline     ? 1
                        : 0;
}

using Pixel = std::array<std::uint8_t, 4>;
constexpr Pixel pixel(unsigned color) {
  return {static_cast<std::uint8_t>(color >> 16),
          static_cast<std::uint8_t>(color >> 8),
          static_cast<std::uint8_t>(color), 255};
}

// Rasterize a round-ended stroke in the tile, clipped before indexing. Round
// caps close seams between short curved spline segments at oblique headings.
void stroke(Image &image, Point3 a, Point3 b, float radius, Pixel color) {
  const auto delta = b - a;
  const float square = delta.x * delta.x + delta.z * delta.z;
  if (!(square > 0))
    return;
  const auto limit = [](float edge) {
    return static_cast<int>(
        std::clamp(edge, 0.f, static_cast<float>(tile_size)));
  };
  const auto left = limit(std::min(a.x, b.x) - radius);
  const auto right = limit(std::max(a.x, b.x) + radius + 1);
  const auto top = limit(std::min(a.z, b.z) - radius);
  const auto bottom = limit(std::max(a.z, b.z) + radius + 1);
  const auto inverse = 1.f / square;
  for (int row = top; row < bottom; ++row) {
    const float z = static_cast<float>(row) + .5f - a.z;
    int first = left, last = right;
    // Limit diagonal segments to the strip that can reach this scanline.
    if (std::abs(delta.z) >= 1) {
      const float slope = delta.x / delta.z;
      const float axis = a.x + z * slope;
      const float width = radius * (1 + std::abs(slope)) + 1;
      first = std::max(first, limit(axis - width));
      last = std::min(last, limit(axis + width + 1));
    }
    for (int col = first; col < last; ++col) {
      const float x = static_cast<float>(col) + .5f - a.x;
      const float t =
          std::clamp((x * delta.x + z * delta.z) * inverse, 0.f, 1.f);
      const float dx = x - t * delta.x, dz = z - t * delta.z;
      if (dx * dx + dz * dz <= radius * radius)
        std::copy(color.begin(), color.end(),
                  image.rgba.data() + 4 * (row * tile_size + col));
    }
  }
}
} // namespace

void Minimap::prepare(const Session &sim) {
  points.clear();
  patches.clear();
  for (const auto &[id, region] : sim.landscape.loaded)
    patches.insert(patches.end(), region.patches.begin(), region.patches.end());
  for (auto &tier : roads)
    tier.clear();
  for (const auto &[id, region] : sim.landscape.loaded)
    for (const auto &p : region.tile.paths) {
      if (p.kind != 0 || p.points.size() < 2)
        continue;
      const auto start = region.origin + p.points.front();
      Path path{points.size(), p.points.size(), start.x,
                start.z,       start.x,         start.z};
      for (const auto &point : p.points) {
        const auto v = region.origin + point;
        path.include(v);
        points.push_back(v);
      }
      roads[road_tier(p)].push_back(path);
    }
  revision = sim.landscape.revision;
}

void Minimap::prepare_route(const Route &route) {
  // Long legs can cross the map several times. Adjacent stretches share
  // exactly one endpoint, so each segment is still clipped at most once.
  constexpr std::size_t stride = 32;
  stretches.clear();
  for (std::size_t i = 0; i < route.lines.size(); ++i) {
    const auto &line = route.lines[i];
    for (std::size_t first = 0; first + 1 < line.size(); first += stride) {
      const auto start = line[first];
      Path path{first,   std::min(stride + 1, line.size() - first),
                start.x, start.z,
                start.x, start.z};
      for (std::size_t j = 1; j < path.count; ++j)
        path.include(line[first + j]);
      stretches.push_back({i, path});
    }
  }
  line_revision = route.line_revision;
}

struct Minimap::Tile {
  struct Stroke {
    Point3 from, to;
    float radius;
    Pixel color;
    bool operator==(const Stroke &) const = default;
  };
  Point3 center;
  std::size_t revision;
  std::vector<Stroke> strokes;
  std::shared_ptr<const Image> image;
  std::future<std::shared_ptr<const Image>> pending;

  OPENBUS_TRACE_BOUNDARY static std::shared_ptr<const Image>
  bake(std::span<const Stroke> lines) {
    auto bitmap = std::make_shared<Image>();
    bitmap->width = bitmap->height = tile_size;
    bitmap->rgba.resize(tile_size * tile_size * 4);
    const auto fill = pixel(background);
    for (std::size_t i = 0; i < bitmap->rgba.size(); i += 4)
      std::copy(fill.begin(), fill.end(), bitmap->rgba.data() + i);
    for (const auto &s : lines) {
      if (s.radius > 0) {
        stroke(*bitmap, s.from, s.to, s.radius, s.color);
        continue;
      }
      // Zero-radius entries fill north-up land strips below the roads.
      for (int y = std::max(0, int(s.to.z));
           y < std::min(tile_size, int(s.from.z)); ++y)
        for (int x = std::max(0, int(s.from.x));
             x < std::min(tile_size, int(s.to.x)); ++x)
          std::copy(s.color.begin(), s.color.end(),
                    bitmap->rgba.data() + 4 * (y * tile_size + x));
    }
    return bitmap;
  }
};

std::shared_ptr<Minimap::Tile> Minimap::make_tile(Point3 center,
                                                  bool prepare_next) const {
  auto result = std::make_shared<Tile>();
  result->center = center;
  result->revision = *revision;
  const auto project = [center](Point3 point) {
    const auto d = (point - center) * pixels_per_metre;
    return Point3{tile_size * .5f + d.x, 0, tile_size * .5f - d.z};
  };
  for (const auto &patch : patches) {
    const auto a = project(patch.lo), b = project(patch.hi);
    if (b.x > 0 && a.x < tile_size && a.z > 0 && b.z < tile_size)
      result->strokes.push_back(
          {a, b, 0, pixel(patch.water ? water_color : park_color)});
  }
  for (std::size_t tier = 0; tier < roads.size(); ++tier)
    for (bool border : {true, false}) {
      const float width = road_width(tier) + (border ? 1.2f : 0);
      const float radius = width * pixels_per_metre / (2.f * .74f);
      const auto color = pixel(border ? outline : colors[tier]);
      for (const auto &path : roads[tier]) {
        if (path.outside(center, tile_metres * .5f + radius / pixels_per_metre))
          continue;
        auto previous = project(points[path.first]);
        for (std::size_t i = 1; i < path.count; ++i) {
          const auto next = project(points[path.first + i]);
          result->strokes.push_back({previous, next, radius, color});
          previous = next;
        }
      }
    }
  if (prepare_next) {
    // The worker owns its stroke list, independent of the live landscape.
    try {
      result->pending =
          std::async(std::launch::async, Tile::bake, result->strokes);
    } catch (const std::system_error &) {
      // A host without spare workers can bake the tile on demand.
    }
  }
  return result;
}

void Minimap::select_tile(Point3 position) {
  // Fixed centres make rasterization independent of frame rate and heading.
  // A 64 m offset plus the complete projected map fits inside the 256 m half.
  const auto snap = [](float v) {
    return std::round(v / tile_step) * tile_step;
  };
  const Point3 center{snap(position.x), 0, snap(position.z)};
  if (next_tile && next_tile->center == center)
    tile.swap(next_tile);
  if (!tile || tile->center != center || tile->revision != *revision) {
    auto candidate = make_tile(center, false);
    if (tile && tile->center == center && tile->strokes == candidate->strokes)
      tile->revision = *revision;
    else
      tile = std::move(candidate);
  }
  if (tile->pending.valid())
    tile->image = tile->pending.get();
  if (!tile->image)
    tile->image = Tile::bake(tile->strokes);

  // Prepare the adjacent tile while there are still 16 metres to the edge.
  const auto delta = position - center;
  const auto ax = std::abs(delta.x), az = std::abs(delta.z);
  if (std::max(ax, az) < 48)
    return;
  auto next = center;
  if (ax >= az)
    next.x += std::copysign(tile_step, delta.x);
  else
    next.z += std::copysign(tile_step, delta.z);
  if (next_tile && (next_tile->center == next ||
                    (next_tile->pending.valid() &&
                     next_tile->pending.wait_for(std::chrono::seconds(0)) !=
                         std::future_status::ready)))
    return;
  next_tile = make_tile(next, true);
}

std::string Minimap::pick(float x, float y) const {
  float closest = 14;
  std::string result;
  for (const auto &hit : hits) {
    const float distance = std::hypot(x - hit.x, y - hit.y);
    if (distance < closest) {
      closest = distance;
      result = hit.id;
    }
  }
  return result;
}

void Minimap::draw(render::Frame &frame, const Session &sim,
                   const Presentation &scene, float width, float height) {
  Canvas c(frame, true);
  hits.clear();
  if (revision != sim.landscape.revision)
    prepare(sim);
  const auto &state = sim.state();
  const float m = width / 2, n = height / 2;
  const float rx = m - 10, rz = n - 10;
  const bool perspective = sim.options.minimap_3d;
  const float shift = std::min(18.f, height * .10f);
  const float horizon = -.60f * n, player_y = .32f * n;
  constexpr float setback = 92, focal = 96, near_depth = 5,
                  near_plane = setback - near_depth;
  constexpr auto ground = rgb(background);
  c.box(0, 0, width, height, perspective ? rgb(0xb2d5ed) : ground, 12);
  if (perspective) {
    c.box(0, n + horizon, width, n - horizon, ground, 12);
    c.box(0, n + horizon, width, 20, ground);
  }
  const auto forward = state.transform().vector({0, 0, 1});
  const auto direction = [&](Point3 v) OPENBUS_TRACE_LEAF {
    return Point3{v.x * forward.z - v.z * forward.x, 0,
                  -(v.z * forward.z + v.x * forward.x)};
  };
  const auto project = [&](Point3 p) OPENBUS_TRACE_LEAF {
    const auto local = direction(p - state.position);
    if (!perspective)
      return local * .74f + Point3{0, 0, shift};
    // Virtual camera behind the bus, pitched towards the road.
    const float depth = std::max(near_depth, setback - local.z);
    return Point3{local.x * focal / depth, 0,
                  horizon + ((player_y - horizon) * setback -
                             (p.y - state.position.y) * focal) /
                                depth};
  };
  const auto inside = [&](Point3 p) OPENBUS_TRACE_LEAF {
    return std::abs(p.x) < rx - 11 && std::abs(p.z) < rz - 11;
  };
  // The rotated viewport fits within its half-diagonal at every heading.
  const float extent =
      std::hypot(rx, rz + shift) /
      (.74f * std::max(.000001f, std::hypot(forward.x, forward.z)));
  // Clip segments at the map border, including roads crossing the entire view.
  const auto clip_path =
      [&](std::span<const Point3> line,
          std::vector<Segment> &segments) OPENBUS_TRACE_LEAF {
        if (line.size() < 2)
          return;
        // Only the perspective near plane can move a shared endpoint
        // differently for each adjoining segment.
        auto previous = perspective ? Point3{} : project(line.front());
        for (std::size_t i = 1; i < line.size(); ++i) {
          auto start = line[i - 1], end = line[i];
          if (perspective) {
            const float near = near_plane;
            const float da = direction(start - state.position).z;
            const float db = direction(end - state.position).z;
            if (da >= near && db >= near)
              continue;
            if (da >= near)
              start += (end - start) * ((da - near) / (da - db));
            else if (db >= near)
              end = start + (end - start) * ((near - da) / (db - da));
          }
          const auto a = perspective ? project(start) : previous;
          const auto b = project(end);
          previous = b;
          const auto d = b - a;
          float lo = 0, hi = 1;
          const auto clip = [&](float p, float q) OPENBUS_TRACE_LEAF {
            if (std::abs(p) < 1e-6f)
              return q >= 0;
            if (p < 0)
              lo = std::max(lo, q / p);
            else
              hi = std::min(hi, q / p);
            return lo <= hi;
          };
          // Interior segments keep the original interpolation arithmetic.
          // Skip four clipping divisions, without replacing a + d by b.
          const bool inside_view = std::abs(a.x) <= rx && std::abs(a.z) <= rz &&
                                   std::abs(b.x) <= rx && std::abs(b.z) <= rz;
          if (inside_view || (clip(-d.x, a.x + rx) && clip(d.x, rx - a.x) &&
                              clip(-d.z, a.z + rz) && clip(d.z, rz - a.z))) {
            const auto from = a + d * lo, to = a + d * hi;
            const float scale =
                perspective
                    ? std::clamp(
                          setback /
                              std::max(5.f,
                                       setback - direction((start + end) * .5f -
                                                           state.position)
                                                     .z),
                          .15f, 1.3f)
                    : 1.f;
            segments.push_back({from, to, scale});
          }
        }
      };
  const auto draw_segments = [&](std::span<const Segment> segments,
                                 render::Color color, float thickness) {
    for (const auto &segment : segments)
      c.line(m + segment.from.x, n + segment.from.z, m + segment.to.x,
             n + segment.to.z, color, thickness * segment.scale);
  };
  std::vector<Point3> polygon, clipped;
  const auto fill_polygon = [&](render::Color color) {
    // Clip the projected face to the map rectangle, preserving buildings
    // that intersect the edge of the view.
    // Reuse scratch space for dense city blocks and water strips.
    for (const auto axis : {Point3{1, 0, 0}, Point3{-1, 0, 0}, Point3{0, 0, 1},
                            Point3{0, 0, -1}}) {
      if (polygon.empty())
        break;
      clipped.clear();
      const float edge = axis.x != 0 ? rx : rz;
      auto a = polygon.back();
      for (const auto b : polygon) {
        const float da = dot(a, axis) - edge, db = dot(b, axis) - edge;
        if ((da <= 0) != (db <= 0))
          clipped.push_back(a + (b - a) * (da / (da - db)));
        if (db <= 0)
          clipped.push_back(b);
        a = b;
      }
      polygon.swap(clipped);
    }
    for (auto &point : polygon)
      point = (point + Point3{m, 0, n}) * c.scale;
    for (std::size_t i = 2; i < polygon.size(); ++i)
      c.out.triangle(polygon[0], polygon[i - 1], polygon[i], color);
  };
  const auto paint = [&](const std::array<Point3, 4> &quad,
                         render::Color color) {
    polygon.assign(quad.begin(), quad.end());
    fill_polygon(color);
  };
  // Wide views and near-vertical poses can exceed the cached tile.
  // In that case the original clipped geometry still covers the full view.
  if (!perspective && sim.options.baked_minimap && extent <= 190.f) {
    select_tile(state.position);
    // Translate the sampled window by the same screen offset as live roads.
    const auto offset =
        state.position - tile->center +
        Point3{forward.x, 0, forward.z} *
            (shift / (.74f * (forward.x * forward.x + forward.z * forward.z)));
    const float factor =
        (2 * rx) /
        (tile_metres * .74f * (forward.x * forward.x + forward.z * forward.z));
    frame.images[tile_name] = tile->image;
    c.out.tile(10 * c.scale, 10 * c.scale, 2 * rx * c.scale, 2 * rz * c.scale,
               tile_name,
               {.5f + offset.x / tile_metres, .5f - offset.z / tile_metres,
                forward.z * factor, forward.x * factor});
  } else {
    for (const auto &patch : patches) {
      const auto a = patch.lo, b = patch.hi;
      if (!perspective &&
          (b.x < state.position.x - extent || a.x > state.position.x + extent ||
           b.z < state.position.z - extent || a.z > state.position.z + extent))
        continue;
      std::array<Point3, 4> corners{a, Point3{a.x, a.y, b.z}, b,
                                    Point3{b.x, b.y, a.z}};
      if (perspective && std::ranges::all_of(corners, [&](Point3 p) {
            return direction(p - state.position).z >= near_plane;
          }))
        continue;
      for (auto &p : corners)
        p = project(p);
      if (std::ranges::all_of(corners, [&](Point3 p) { return p.x < -rx; }) ||
          std::ranges::all_of(corners, [&](Point3 p) { return p.x > rx; }))
        continue;
      paint(corners, rgb(patch.water ? water_color : park_color));
    }
    for (std::size_t tier = 0; tier < roads.size(); ++tier) {
      projected.clear();
      for (const auto &path : roads[tier])
        if (perspective || !path.outside(state.position, extent))
          clip_path(std::span(points).subspan(path.first, path.count),
                    projected);
      // Preserve layer order. Each clipped segment is used for both strokes.
      draw_segments(projected, rgb(outline), road_width(tier) + 1.2f);
      draw_segments(projected, rgb(colors[tier]), road_width(tier));
    }
  }
  if (perspective && sim.options.minimap_buildings) {
    struct Block {
      // Horizontal numerator, camera depth, vertical numerator.
      std::array<Point3, 8> corners;
      float depth;
    };
    std::vector<Block> blocks;
    constexpr std::array<std::array<unsigned, 4>, 5> sides{
        {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 1, 3, 2}, {4, 6, 7, 5}, {2, 3, 7, 6}}};
    for (const auto &[id, region] : sim.landscape.loaded)
      for (const auto &building : region.buildings) {
        const auto lo = building.minimum, hi = building.maximum;
        Block block;
        bool in_front = false;
        float left = rx, right = -rx, top = rz, bottom = -rz;
        for (unsigned i = 0; i < block.corners.size(); ++i) {
          const auto world = building.pose.point(
              {i & 1 ? hi.x : lo.x, i & 2 ? std::min(hi.y, lo.y + 24.f) : lo.y,
               i & 4 ? hi.z : lo.z});
          const auto local = direction(world - state.position);
          const float depth = setback - local.z;
          in_front |= depth >= near_depth;
          // Test homogeneous viewport planes before dividing by depth.
          const float x = local.x * focal;
          const float z = (player_y - horizon) * setback -
                          (world.y - state.position.y) * focal;
          block.corners[i] = {x, depth, z};
          left = std::min(left, x - rx * depth);
          right = std::max(right, x + rx * depth);
          top = std::min(top, z + (horizon - rz) * depth);
          bottom = std::max(bottom, z + (horizon + rz) * depth);
        }
        if (!in_front || left >= 0 || right <= 0 || top >= 0 || bottom <= 0)
          continue;
        block.depth = (block.corners[0].y + block.corners[7].y) * .5f;
        blocks.push_back(block);
      }
    std::stable_sort(
        blocks.begin(), blocks.end(),
        [](const auto &a, const auto &b) { return a.depth > b.depth; });
    for (const auto &block : blocks)
      for (std::size_t i = 0; i < sides.size(); ++i) {
        // Clip before the perspective divide so a single corner crossing
        // the camera plane cannot make the whole street disappear.
        polygon.clear();
        const auto emit = [&](Point3 p) {
          polygon.push_back({p.x / p.y, 0, horizon + p.z / p.y});
        };
        auto a = block.corners[sides[i].back()];
        for (auto index : sides[i]) {
          const auto b = block.corners[index];
          const float da = a.y - near_depth, db = b.y - near_depth;
          if ((da < 0) != (db < 0))
            emit(a + (b - a) * (da / (da - db)));
          if (db >= 0)
            emit(b);
          a = b;
        }
        // The faces wind clockwise in map space when facing away. Hidden
        // walls otherwise paint across the nearer wall at oblique angles.
        float area = 0;
        for (std::size_t j = 2; j < polygon.size(); ++j) {
          const auto u = polygon[j - 1] - polygon[0],
                     v = polygon[j] - polygon[0];
          area += u.x * v.z - u.z * v.x;
        }
        if (area < 0)
          fill_polygon(i == 4  ? rgb(0xc4c9ce)
                       : i < 2 ? rgb(0x9daab4)
                               : rgb(0xb0bbc4));
      }
  }
  projected.clear();
  if (perspective) {
    for (std::size_t i = 0; i < sim.route.lines.size(); ++i)
      if (sim.route.active_line(i))
        clip_path(sim.route.lines[i], projected);
  } else {
    if (line_revision != sim.route.line_revision)
      prepare_route(sim.route);
    for (const auto &[line, path] : stretches)
      if (sim.route.active_line(line) && !path.outside(state.position, extent))
        clip_path(
            std::span(sim.route.lines[line]).subspan(path.first, path.count),
            projected);
  }
  if (perspective) {
    // Distant roads taper, but the route needs a legible core and casing.
    for (auto &segment : projected)
      segment.scale = std::max(.75f, segment.scale);
    draw_segments(projected, white, 6.f);
  }
  draw_segments(projected, rgb(0x356cf3), 3.2f);
  for (std::size_t i = 0; i < sim.route.stands.size(); ++i) {
    const auto &stop = sim.route.stands[i];
    if (!sim.route.active_stop(i) || sim.route.waypoint(i) || !stop.located ||
        (perspective &&
         direction(stop.position - state.position).z >= near_plane))
      continue;
    auto p = project(stop.position);
    if (!inside(p))
      continue;
    const float size = &stop == sim.route.current() ? 5.f : 3.f;
    c.box(m + p.x - size, n + p.z - size, size * 2, size * 2, rgb(0x3266d8),
          size);
    c.box(m + p.x - 2, n + p.z - 2, 4, 4, white, 2);
  }
  std::vector<Point3> labels;
  const auto marker = [&](const Mat4 &pose, const std::string &line,
                          render::Color color, bool player) {
    const auto p = project(pose.point({}));
    if ((perspective &&
         direction(pose.point({}) - state.position).z >= near_plane) ||
        !inside(p))
      return;
    if (perspective) {
      // Project a small bus in world space. Keep the route plate upright,
      // regardless of heading, and reserve the foreground for our bus.
      const float depth =
          setback - direction(pose.point({}) - state.position).z;
      if (!player && (depth > 360 || length(p - Point3{0, 0, player_y}) < 19))
        return;
      const float size = player ? 1.f : .78f;
      const auto corner = [&](float x, float y, float z) {
        return project(pose.point(Point3{x, y, z} * size));
      };
      const auto a = corner(-6, 0, -10), b = corner(6, 0, -10),
                 d = corner(-6, 0, 10), e = corner(6, 0, 10);
      const Point3 lift{0, 0, -8 * size * std::min(1.3f, setback / depth)};
      const auto side = [&](Point3 l, Point3 r) {
        paint({l, r, r + lift, l + lift}, ink);
        const Point3 stripe = lift * .35f;
        paint({l, r, r + stripe, l + stripe}, color);
      };
      side(a, d);
      side(b, e);
      side(a, b);
      side(d, e);
      paint({a + lift, b + lift, e + lift, d + lift}, white);
      paint({corner(-5, 0, -9) + lift, corner(5, 0, -9) + lift,
             corner(5, 0, 9) + lift, corner(-5, 0, 9) + lift},
            color);
      const auto nose = (d + e) * .5f + lift;
      const auto aim = normalized(nose - (p + lift), {0, 0, -1});
      const Point3 wing{-aim.z, 0, aim.x};
      const auto arrow = [&](float span, render::Color fill) {
        const auto base = nose - aim * span;
        paint({nose + aim * span, base + wing * span, nose - aim * (span * .4f),
               base - wing * span},
              fill);
      };
      arrow(4.5f, ink);
      arrow(3.f, white);
      if (line.empty())
        return;
      const float px = std::clamp(m + p.x, 18.f, width - 18);
      const float py =
          std::clamp(n + p.z + (player ? 17.f : -22.f), 10.f, height - 10);
      if (!player && (depth > 235 || std::ranges::any_of(labels, [&](Point3 l) {
                        return std::abs(px - l.x) < 32 &&
                               std::abs(py - l.z) < 15;
                      })))
        return;
      labels.push_back({px, 0, py});
      c.box(px - 15, py - 7, 30, 14, player ? rgb(0x1354a2) : ink, 4);
      c.text(px - 13, py - 6, 10, line, white, 26,
             render::Overlay::Align::Center);
      return;
    }
    const auto forward_point = project(pose.point({0, 0, 5}));
    const auto facing = normalized(forward_point - p, {0, 0, -1});
    const float w = 14, h = 24;
    const float px = m + p.x, py = n + p.z;
    const auto end = facing * (h * .5f);
    const auto side = Point3{-facing.z, 0, facing.x} * 3;
    c.line(px - end.x, py - end.z, px + end.x, py + end.z, ink, w);
    c.line(px - end.x + facing.x, py - end.z + facing.z, px + end.x - facing.x,
           py + end.z - facing.z, color, w - 2);
    const auto tip = end + facing * 5;
    for (float sign : {-1.f, 1.f}) {
      c.line(px + end.x + sign * side.x, py + end.z + sign * side.z, px + tip.x,
             py + tip.z, ink, 3);
      c.line(px + end.x + sign * side.x, py + end.z + sign * side.z, px + tip.x,
             py + tip.z, white, 1.8f);
    }
    if (!line.empty()) {
      const float rotation = std::atan2(facing.z, facing.x);
      for (auto shift : {Point3{-1, 0, 0}, Point3{1, 0, 0}, Point3{0, 0, -1},
                         Point3{0, 0, 1}})
        c.out.text((px - h / 2 + shift.x) * c.scale,
                   (py - 6 + shift.z) * c.scale, 10 * c.scale, line, white,
                   h * c.scale, render::Overlay::Align::Center, rotation);
      c.out.text((px - h / 2) * c.scale, (py - 6) * c.scale, 10 * c.scale, line,
                 ink, h * c.scale, render::Overlay::Align::Center, rotation);
    }
  };
  for (const auto &bus : sim.scheduled.buses())
    if (inside(project(bus.transform.point({}))))
      marker(bus.transform, bus.line, scene.service_color(bus.id), false);
  for (const auto &peer : sim.peers) {
    const auto p = project(peer.position);
    if (!inside(p) ||
        (perspective &&
         direction(peer.position - state.position).z >= near_plane))
      continue;
    const auto color = peer.horn ? rgb(0xffbd32) : rgb(0x009b86);
    marker(peer.pose(), peer.line, color, false);
    const float x = m + p.x, y = n + p.z;
    c.box(x - 5, y - 5, 10, 10, ink, 5);
    c.box(x - 4, y - 4, 8, 8, color, 4);
    hits.push_back({x / width, y / height, peer.id});
  }
  marker(state.transform(), state.line, scene.player_color(), true);
  if (perspective)
    return;
  const float bar = width < 156 ? 37.f : 74.f;
  const float left = std::max(8.f, width - 168);
  c.box(left, height - 34, width - left - 8, 25, ground, 4);
  c.text(left + 5, height - 28, 11, bar == 37 ? "50 m" : "100 m",
         rgb(0x455768));
  c.line(width - 19 - bar, height - 20, width - 19, height - 20, rgb(0x455768),
         1.5f);
}
} // namespace openbus::app
