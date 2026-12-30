#include "detail.hpp"

#include <algorithm>

namespace openbus::world {
namespace {

Point3 lateral(Point3 outward) { return {outward.z, 0, -outward.x}; }

float smooth(float u) { return u * u * (3 - 2 * u); }

} // namespace

float JunctionGrade::offset(Point3 p) const {
  float height = 0, weight = 1;
  for (const auto &arm : arms) {
    const auto delta = p - arm.centre;
    const float u = 1 + dot(delta, arm.outward) / arm.depth;
    if (u <= 0)
      continue;
    const auto x = dot(delta, lateral(arm.outward));
    const float outside = std::max({0.f, arm.left - x, x - arm.right});
    if (outside >= 10)
      continue;
    const float t = std::min(u, 1.f);
    const float fade = smooth(1 - outside / 10);
    const float influence = smooth(t) * fade;
    if (influence >= 1)
      return arm.rise;
    // Blend overlapping aprons without adding their rises together. An
    // isolated arm reduces exactly to the cubic with the measured end grade.
    const float lift =
        arm.rise * influence + arm.slope * arm.depth * t * t * (t - 1) * fade;
    height += lift / (1 - influence);
    weight += influence / (1 - influence);
  }
  return height / weight;
}

bool JunctionGrade::check_deck(const SurfaceIndex &original) {
  for (auto &arm : arms) {
    const auto p = arm.lane_end - .1f * arm.outward;
    const auto deck = original.sample(p.x, p.z, p.y);
    // Authored lanes may be flat even when the visible deck is already
    // graded. Keep it intact if its starting height is not confirmed.
    if (!deck || std::abs(deck->elevation - p.y) > .05f)
      arm.rise = arm.slope = arm.gap = 0;
  }
  return std::ranges::any_of(
      arms, [](const Arm &arm) { return arm.rise != 0 || arm.gap > 0; });
}

void JunctionGrade::apply(Mesh &mesh, const Mat4 &to_tile) const {
  const auto a = to_tile.vector({1, 0, 0}), b = to_tile.vector({0, 1, 0}),
             c = to_tile.vector({0, 0, 1});
  const auto det = dot(a, cross(b, c));
  if (std::abs(det) < 1e-9f || arms.empty())
    return;
  // Keep the original mesh transform, material splits, UVs and hard edges
  // even on a mirrored or scaled part.
  const auto local_vector = [&](Point3 v) {
    return Point3{dot(v, cross(b, c)), dot(v, cross(c, a)),
                  dot(v, cross(a, b))} /
           det;
  };
  const auto up = local_vector({0, 1, 0});
  for (auto &v : mesh.vertices) {
    auto p = to_tile.point(v.position);
    // Close only a measured narrow crack, never a larger gap or an
    // overlapping mouth. Keep both copies of a split edge coincident.
    for (const auto &arm : arms) {
      if (arm.gap <= 0)
        continue;
      const auto delta = p - arm.centre;
      const float d = -dot(delta, arm.outward);
      const float x = dot(delta, lateral(arm.outward));
      if (d > 0 && d <= SurfaceIndex::seam_margin &&
          std::abs(d - arm.gap) <= .005f && x >= arm.left - .01f &&
          x <= arm.right + .01f) {
        const auto shift = arm.outward * d;
        v.position += local_vector(shift);
        p += shift;
        break;
      }
    }
    v.position += up * offset(p);
    // Apply the inverse transpose of the vertical displacement to normals.
    const auto slope = [&](Point3 step) {
      return (offset(p + step) - offset(p - step)) / .1f;
    };
    const Point3 gradient{slope({.05f, 0, 0}), 0, slope({0, 0, .05f})};
    const Point3 local{dot(a, gradient), dot(b, gradient), dot(c, gradient)};
    v.normal = normalized(v.normal - dot(v.normal, up) * local, v.normal);
  }
}

namespace detail {
namespace {

// A junction can declare a separate height-deformation model while its
// text paths stay flat. Fit a ramp from the matching road endpoints.
// Read only the path geometry and the spline helpers on this tile.
void fit_approach(Tile &tile, const Instance &object, const Approach &port,
                  const JunctionSite &site) {
  const auto direction = normalized({port.outward.x, 0, port.outward.z});
  const Point3 right{direction.z, 0, -direction.x};
  const auto centre = port.position;
  float rise = 0, slope = 0;
  unsigned count = 0;
  for (std::size_t i = 0; i < site.first_path; ++i) {
    const auto &lane = tile.paths[i];
    if (!lane.spline || lane.kind != 0 || lane.points.size() < 2)
      continue;
    const auto last = lane.points.size() - 1;
    for (auto k : {std::size_t(0), last}) {
      const auto p = lane.points[k];
      if (std::abs(dot(p - centre, direction)) > .35f)
        continue;
      const auto x = dot(p - centre, right);
      if (x < port.left - .5f || x > port.right + .5f)
        continue;
      const auto delta = lane.points[k ? last - 1 : 1] - p;
      const auto run = dot(delta, direction);
      if (run <= .01f || run < .98f * length(delta))
        continue;
      for (const auto &inside : site.paths(tile)) {
        if (inside.kind != 0 || inside.points.empty())
          continue;
        auto endpoint = [&](Point3 q) {
          return std::hypot(p.x - q.x, p.z - q.z) < .35f;
        };
        Point3 q;
        if (endpoint(inside.points.front()))
          q = inside.points.front();
        else if (endpoint(inside.points.back()))
          q = inside.points.back();
        else
          continue;
        // Reject ambiguous multi-level connections. The same
        // correction must fit every matched lane on this arm.
        if (count && std::abs(p.y - q.y - rise / float(count)) > .15f)
          return;
        rise += p.y - q.y;
        slope += delta.y / run;
        ++count;
        break;
      }
    }
  }
  if (!count)
    return;
  rise /= float(count);
  slope /= float(count);
  if (std::abs(rise) < .06f || std::abs(rise) > 12)
    return;
  const float arm = dot(centre - object.transform.point({}), direction);
  const float available = std::min(120.f, .8f * arm);
  if (available < 10 || std::abs(rise) > .12f * available)
    return;
  // A parabolic transition of length 2h/g has a flat entry and the
  // measured exit grade. Bound that length by the approach arm and
  // use a cubic Hermite segment for the remaining cases.
  const auto depth = std::clamp(
      slope * rise > .001f ? 2 * rise / slope : available, 10.f, available);
  const auto grade = std::clamp(slope * depth / rise, 0.f, 3.f);
  const auto lift = [&](Point3 &p) {
    const float u =
        std::clamp(1 + dot(p - centre, direction) / depth, 0.f, 1.f);
    const auto x = dot(p - centre, right);
    const float v = std::clamp(
        std::max(port.sidewalk_left - x, x - port.sidewalk_right) / 10.f, 0.f,
        1.f);
    p.y += rise * u * u * ((3 - grade) + (grade - 2) * u) *
           (1 - v * v * (3 - 2 * v));
  };
  // A side street can join midway down this same ramp. Its apron must
  // use the same elevation field as the lanes that reach it, even if
  // its helper occurred earlier than the main road in the source.
  for (auto &approach : site.ports(tile))
    lift(approach.position);
  for (auto &lane : site.paths(tile)) {
    if (lane.kind != 0 && lane.kind != 1)
      continue;
    for (auto &p : lane.points)
      lift(p);
  }
}

// A junction can extend across a tile boundary. Use the ends of the actual
// lanes, even if a spline helper is offset or faces back into the junction.
struct Join {
  float rise{}, gap{};
  Point3 lane_end{};
};

std::optional<Join> match_lanes(const RoadEnd &end, Point3 origin,
                                std::span<const Path> inside) {
  Join join;
  float sum = 0;
  unsigned count = 0;
  for (auto target : end.lanes) {
    target += origin;
    std::optional<float> rise;
    for (const auto &path : inside) {
      if (path.kind != 0 || path.points.size() < 2)
        continue;
      const auto last = path.points.size() - 1;
      for (auto i : {std::size_t(0), last}) {
        const auto p = path.points[i];
        const float dx = p.x - target.x, dz = p.z - target.z;
        if (dx * dx + dz * dz > .35f * .35f)
          continue;
        const auto d = p - path.points[i ? last - 1 : 1];
        if (dot(d, end.outward) <= .95f * length(d))
          continue;
        const float delta = target.y - p.y;
        if (rise && std::abs(*rise - delta) > .15f)
          return {};
        const float gap = dot(target - p, end.outward);
        if (!count && !rise) {
          join.lane_end = p;
          if (gap > 0 && gap <= SurfaceIndex::seam_margin)
            join.gap = gap;
        } else if (std::abs(gap - join.gap) > .005f) {
          join.gap = 0;
        }
        rise = delta;
      }
    }
    if (!rise)
      continue;
    if (count && std::abs(*rise - sum / float(count)) > .15f)
      return {};
    sum += *rise;
    ++count;
  }
  if (!count || (end.junction && count < 2))
    return {};
  join.rise = sum / float(count);
  return join;
}

JunctionGrade measure(Point3 centre, std::span<const Path> paths,
                      std::span<const Approach> ports,
                      std::span<const GradeRegion> regions) {
  JunctionGrade result;
  for (const auto &region : regions) {
    for (const auto &road : region.roads) {
      const auto mouth = road.centre + region.origin;
      const float run = dot(mouth - centre, road.outward);
      if (run < 4)
        continue;
      if (road.junction && std::ranges::none_of(ports, [&](const Approach &p) {
            const auto delta = mouth - p.position;
            return dot(p.outward, road.outward) > .99f &&
                   std::hypot(delta.x, delta.z) < .35f;
          }))
        continue;
      const auto join = match_lanes(road, region.origin, paths);
      if (!join)
        continue;
      const float depth = std::min(run, 120.f);
      // Two decks can end at the same horizontal position. Never select
      // one by iteration order, even if only one passes the grade limit.
      for (const auto &other : result.arms) {
        const auto d = mouth - other.centre;
        if (std::hypot(d.x, d.z) < .35f &&
            dot(other.outward, road.outward) > .98f &&
            std::abs(join->rise - other.rise) > .15f)
          return {};
      }
      const float lift = std::abs(join->rise) < .06f ? 0 : join->rise;
      const float grade =
          lift == 0
              ? 0
              : std::clamp(road.slope * depth / lift, 0.f, 3.f) * lift / depth;
      result.arms.push_back({mouth, road.outward, road.left, road.right, depth,
                             lift, grade, join->gap, join->lane_end});
    }
  }
  std::erase_if(result.arms, [](const auto &arm) {
    return std::abs(arm.rise) > .1f * arm.depth;
  });
  if (std::ranges::none_of(result.arms,
                           [](const auto &arm) { return arm.rise != 0; }))
    return {};
  return result;
}

} // namespace

void collect_road_ends(std::vector<RoadEnd> &ends, const Spline &s,
                       const SplineDefinition &def) {
  if (s.length <= 0 || def.editor_only || def.heights.empty() ||
      std::abs(s.skew_start) > .01f || std::abs(s.skew_end) > .01f)
    return;
  for (bool last : {false, true}) {
    const float station = last ? s.length : 0;
    const float sign = last ? -1.f : 1.f;
    const float side = s.mirror ? -sign : sign;
    const auto tangent = s.frame(0, 0, station, false).vector({0, 0, sign});
    RoadEnd end;
    end.centre = s.point(0, 0, station);
    end.outward = normalized({tangent.x, 0, tangent.z});
    end.slope = sign * s.grade(station);
    for (const auto &strip : def.heights) {
      end.left = std::min({end.left, side * strip.left, side * strip.right});
      end.right = std::max({end.right, side * strip.left, side * strip.right});
    }
    if (end.right - end.left > 100)
      continue;
    for (const auto &path : def.paths)
      if (path.kind == 0)
        end.lanes.push_back(
            s.point(s.mirror ? -path.x : path.x, path.y, station));
    if (!end.lanes.empty())
      ends.push_back(std::move(end));
  }
}

void fit_junction(Tile &tile, const JunctionSite &site,
                  std::span<const GradeRegion> regions) {
  auto &object = tile.objects[site.placement];
  auto paths = site.paths(tile);
  auto approaches = site.ports(tile);
  if (!regions.empty()) {
    auto profile =
        measure(object.transform.point({}), paths, approaches, regions);
    if (!profile.arms.empty()) {
      for (auto &path : paths)
        if (path.kind == 0 || path.kind == 1)
          for (auto &p : path.points)
            p.y += profile.offset(p);
      for (auto &port : approaches)
        port.position.y += profile.offset(port.position);
      tile.grades.push_back(std::move(profile));
      object.grade_index = static_cast<Id>(tile.grades.size());
      return;
    }
  }
  for (const auto &port : approaches)
    fit_approach(tile, object, port, site);
}

void fit_junctions(Tile &tile, std::span<const JunctionSite> marked,
                   std::span<const JunctionSite> fixed,
                   std::vector<GradeRegion> regions) {
  // Some approaches have no spline between two junctions. Only the
  // unmarked neighbour provides a fixed reference. Require opposing
  // helpers and distinct motor lanes at the shared boundary.
  std::vector<RoadEnd> neighbours;
  for (const auto &site : fixed)
    for (const auto &port : site.ports(tile)) {
      RoadEnd end;
      end.junction = true;
      end.centre = port.position;
      end.outward = normalized({-port.outward.x, 0, -port.outward.z});
      end.left = -port.sidewalk_right;
      end.right = -port.sidewalk_left;
      for (const auto &path : site.paths(tile)) {
        if (path.kind != 0 || path.points.size() < 2)
          continue;
        const auto last = path.points.size() - 1;
        for (auto i : {std::size_t(0), last}) {
          const auto p = path.points[i];
          const auto delta = p - end.centre;
          const auto x = dot(delta, lateral(end.outward));
          if (x < end.left || x > end.right ||
              std::abs(dot(delta, end.outward)) > .35f)
            continue;
          const auto d = path.points[i ? last - 1 : 1] - p;
          if (dot(d, end.outward) > .98f * length(d) &&
              std::ranges::none_of(
                  end.lanes, [&](Point3 q) { return length(p - q) < .35f; }))
            end.lanes.push_back(p);
        }
      }
      if (end.lanes.size() >= 2)
        neighbours.push_back(std::move(end));
    }
  if (!neighbours.empty())
    regions.push_back({{}, neighbours});
  for (const auto &site : marked)
    fit_junction(tile, site, regions);
}

} // namespace detail
} // namespace openbus::world
