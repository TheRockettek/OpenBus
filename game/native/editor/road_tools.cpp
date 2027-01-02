#include "platform/platform.hpp"
#include "workspace.hpp"
#include "world/detail.hpp"
#include "world/origins.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <ostream>

namespace openbus::editor {
namespace {
struct End {
  TileId tile;
  uint32_t id;
  int lane;
  Point3 point;
  float outward;
  bool front, spline, entry, exit;
};
void ends(std::vector<End> &out, const world::Tile &t, TileId id,
          Point3 offset = {}) {
  for (const auto &p : t.paths) {
    if (p.kind != 0 || p.points.size() < 2)
      continue;
    for (bool front : {true, false}) {
      auto a = front ? p.points.front() : p.points.back();
      auto b = front ? p.points[1] : p.points[p.points.size() - 2];
      if (std::hypot(a.x - b.x, a.z - b.z) < .0001f)
        continue;
      float angle = std::atan2(a.x - b.x, a.z - b.z) / world::detail::rad;
      if (p.spline)
        for (const auto &s : t.splines)
          if (s.id == p.object_id && s.skew_start == 0 && s.skew_end == 0) {
            angle = s.heading + (front ? 180.f
                                 : s.radius != 0
                                     ? s.length / s.radius / world::detail::rad
                                     : 0.f);
            break;
          }
      a.x += offset.x;
      a.z += offset.z;
      out.push_back({id, p.object_id, p.index, a, angle, front, p.spline,
                     p.direction != (front ? 1 : 0),
                     p.direction != (front ? 0 : 1)});
    }
  }
}
std::vector<End> nearby(Workspace &w, TileId id) {
  std::vector<End> result;
  auto offsets = world::tile_origins(w.map(), w.index(id));
  for (size_t i = 0; i < offsets.size(); ++i) {
    auto t = w.tile_id(i);
    if (std::abs(double(t.x) - id.x) > 1 || std::abs(double(t.z) - id.z) > 1 ||
        !w.map().tiles[i].available())
      continue;
    ends(result, w.load(i), t, offsets[i]);
  }
  return result;
}
float distance(Point3 a, Point3 b) {
  return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}
} // namespace
const Workspace::MotorGraph &Workspace::motor_graph(TileId id) {
  if (network_tile_ == id)
    return network_;
  world::Traffic network;
  const auto origins = world::tile_origins(map(), index(id));
  for (size_t i = 0; i < origins.size(); ++i) {
    auto t = tile_id(i);
    if (std::abs(double(t.x) - id.x) > 1 || std::abs(double(t.z) - id.z) > 1 ||
        !map().tiles[i].available() || map().find(t.x, t.z) != i)
      continue;
    try {
      auto region = load(i);
      // Retain the full candidate graph even when an exit has been disabled.
      region.lane_settings.clear();
      network.add(region, origins[i]);
    } catch (const std::runtime_error &) {
      if (t == id)
        throw;
    }
  }
  network.connect();
  MotorGraph result;
  std::set<world::LaneId> ambiguous;
  for (auto &lane : network.motor_lanes()) {
    if (!lane.id.object)
      continue;
    if (!result.emplace(lane.id, std::move(lane)).second)
      ambiguous.insert(lane.id);
  }
  for (auto key : ambiguous)
    result.erase(key);
  for (auto &[k, lane] : result)
    std::erase_if(lane.exits, [&](auto target) {
      return !result.contains(target) || result.at(target).density <= 0;
    });
  network_ = std::move(result);
  network_tile_ = id;
  return network_;
}
world::LaneSettings Workspace::settings(world::LaneId id) const {
  const auto &rules = history().active.lanes;
  auto it = rules.find(id);
  return it == rules.end() ? world::LaneSettings{} : it->second;
}
void Workspace::configure(world::LaneId id, world::LaneSettings rule) {
  if (rule != world::LaneSettings{}) {
    const auto &graph = motor_graph(tile_id(id.tile));
    if (!graph.contains(id))
      throw std::runtime_error("Missing or ambiguous motor lane");
    const auto &available = graph.at(id).exits;
    for (auto target : rule.exits)
      if (std::find(available.begin(), available.end(), target) ==
          available.end())
        throw std::runtime_error(
            "Exit is disconnected. Reset turns or edit the road geometry.");
    std::sort(rule.exits.begin(), rule.exits.end());
  }
  if (rule == settings(id))
    return;
  detail::Step step;
  step.title =
      "Edit lane " + std::to_string(id.object) + "/" + std::to_string(id.path);
  step.lanes.emplace(id, std::move(rule));
  commit(std::move(step));
}
// Equal tangent distances give a pair of arcs meeting at a shared tangent.
// Work in plan view, then distribute the rise over the total arc length.
std::vector<world::Spline> Workspace::lane_curve(const MotorGraph &graph,
                                                 world::LaneId from,
                                                 world::LaneId to) {
  if (from.tile != to.tile || from == to || !graph.contains(from) ||
      !graph.contains(to))
    return {};
  const auto &a = graph.at(from).points, &b = graph.at(to).points;
  auto flat = [](Point3 p) {
    p.y = 0;
    return p;
  };
  auto q = flat(b.front() - a.back());
  float c = dot(q, q);
  if (c < 4 || c > 3600)
    return {};
  for (auto i : graph.at(from).exits) {
    if (i == to)
      return {};
    for (auto j : graph.at(i).exits)
      if (j == to ||
          std::ranges::find(graph.at(j).exits, to) != graph.at(j).exits.end())
        return {};
  }
  auto u = flat(a.back() - a[a.size() - 2]), v = flat(b[1] - b.front());
  if (length(u) < .001f || length(v) < .001f)
    return {};
  u = u * (1.f / length(u));
  v = v * (1.f / length(v));
  float B = dot(q, u + v), D = 2 * std::max(0.f, 1 - dot(u, v));
  float denom = B + std::sqrt(B * B + D * c);
  if (denom < .001f)
    return {};
  auto mid = (a.back() + b.front() + (u - v) * (c / denom)) * .5f;
  float h = std::atan2(u.x, u.z);
  constexpr float tau = 2 * std::numbers::pi_v<float>;
  std::vector<world::Spline> arcs;
  auto start = a.back();
  float total = 0;
  for (auto end : {mid, b.front()}) {
    auto d = flat(end - start);
    float angle = 2 * std::remainder(std::atan2(d.x, d.z) - h, tau);
    if (length(d) < .25f || std::abs(angle) > 2.36f)
      return {};
    auto &s = arcs.emplace_back();
    s.start = start;
    s.heading = h / world::detail::rad;
    s.length = length(d);
    if (std::abs(angle) > .0001f) {
      s.radius = s.length / (2 * std::sin(angle * .5f));
      if (std::abs(s.radius) < 3)
        return {};
      s.length = s.radius * angle;
    }
    total += s.length;
    start = end;
    h += angle;
  }
  float slope = (b.front().y - a.back().y) / total;
  if (std::abs(slope) > .2f ||
      std::abs(std::remainder(h - std::atan2(v.x, v.z), tau)) > .01f)
    return {};
  float y = a.back().y;
  for (auto &s : arcs) {
    s.start.y = y;
    s.grade_start = s.grade_end = slope;
    s.delta_height = slope * s.length;
    y += *s.delta_height;
  }
  return arcs;
}
void Workspace::connect_lanes(world::LaneId from, world::LaneId to) {
  auto tile = tile_id(from.tile);
  auto arcs = lane_curve(motor_graph(tile), from, to);
  auto rule = settings(from);
  if (rule.closed || settings(to).closed || arcs.empty())
    throw std::runtime_error(
        "Choose unconnected open lanes on this tile with room to turn");
  const fs::path file = "Splines/Marcel/invis_street.sli";
  auto profile = world::detail::read_spline(content_, content_.require(file));
  if (!profile.editor_only || profile.paths.size() != 1 ||
      profile.paths.front().kind != 0 || profile.paths.front().direction != 0 ||
      profile.paths.front().x != 0)
    throw std::runtime_error("Expected stock Marcel invisible street profile");
  auto surface = load(from.tile);
  auto width = map().tiles.at(from.tile).width;
  for (const auto &s : arcs) {
    int samples = static_cast<int>(std::ceil(s.length * 2));
    for (int i = 0; i <= samples; ++i) {
      auto p = s.point(
          0, 0, s.length * static_cast<float>(i) / static_cast<float>(samples));
      auto y = surface.road_height(p.x, p.z, p.y);
      if (p.x < 0 || p.z < 0 || p.x > width || p.z > width || !y ||
          std::abs(*y - p.y) > .4f)
        throw std::runtime_error(
            "Keep the link over a road surface on this tile");
    }
  }
  if (!next_road_)
    next_road_ = detail::next_road_id(content_, history().folder, map());
  if (next_road_ >= detail::first_added - 2)
    throw std::runtime_error("road ID range exhausted");
  detail::Step step;
  step.title = "Draw lane link";
  for (auto &s : arcs) {
    auto &r = step.roads.emplace_back();
    r.tile = tile;
    r.file = file;
    r.id = next_road_ + static_cast<uint32_t>(step.roads.size() - 1);
    r.start = s.start;
    r.start.y -= profile.paths.front().y;
    r.heading = s.heading;
    r.length = s.length;
    r.radius = s.radius;
    r.rise = *s.delta_height;
    r.grade_in = r.grade_out = s.grade_start * 100;
  }
  step.roads.front().next = step.roads.back().id;
  step.roads.back().previous = next_road_;
  if (!rule.exits.empty()) {
    rule.exits.push_back({from.tile, next_road_, 0, false});
    step.lanes.emplace(from, std::move(rule));
  }
  commit(std::move(step));
  next_road_ += 2;
}
void Workspace::reset_lanes(TileId tile) {
  auto ordinal = index(tile);
  detail::Step step;
  step.title = "Reset tile lane rules";
  for (const auto &[id, policy] : history().active.lanes)
    if (id.tile == ordinal)
      step.lanes.try_emplace(id);
  if (!step.lanes.empty())
    commit(std::move(step));
}
void Workspace::lanes(TileId id, std::ostream &out) {
  const auto &graph = motor_graph(id);
  const auto origin = index(id);
  size_t count = 0;
  for (const auto &[k, lane] : graph)
    if (k.tile == origin) {
      auto rule = settings(k);
      auto end = lane.points.back();
      out << k.object << '/' << k.path << (k.reverse ? " rev" : " fwd")
          << " end XZY " << end.x << " " << end.z << " " << end.y << " km/h="
          << (rule.speed ? static_cast<float>(rule.speed) : lane.speed)
          << " priority="
          << (rule.priority < 0 ? lane.priority
                                : static_cast<float>(rule.priority))
          << (rule.closed          ? " closed"
              : rule.exits.empty() ? " auto"
                                   : " custom")
          << '\n';
      if (rule.closed)
        continue;
      for (auto target : lane.exits) {
        if (settings(target).closed ||
            (!rule.exits.empty() &&
             std::find(rule.exits.begin(), rule.exits.end(), target) ==
                 rule.exits.end()))
          continue;
        out << k.object << '/' << k.path << (k.reverse ? " rev" : " fwd")
            << " -> " << target.object << '/' << target.path
            << (target.reverse ? " rev" : " fwd") << '\n';
        ++count;
      }
    }
  out << count << " matching lane connections\n";
}
detail::Road Workspace::segment(TileId id, uint32_t number) {
  auto t = load(index(id));
  for (const auto &s : t.splines)
    if (s.id == number && !s.file.empty()) {
      return {id,
              s.id,
              s.previous,
              s.next,
              s.file.lexically_relative(content_.root()),
              s.start,
              s.heading,
              s.length,
              s.radius,
              s.point(0, 0, s.length).y - s.start.y,
              s.grade_start * 100,
              s.grade_end * 100,
              true,
              false};
    }
  throw std::runtime_error(
      "no resolved spline with this ID on the active tile");
}
uint32_t Workspace::road(detail::Road r, float snap, std::optional<Join> join) {
  if (join && snap <= 0)
    throw std::runtime_error("set a positive snap distance to connect lanes");
  if (!(snap >= 0 && snap <= 50))
    throw std::runtime_error("snap distance must be 0 to 50 metres");
  auto i = index(r.tile);
  if (r.file.empty() || r.file.is_absolute() ||
      std::find(r.file.begin(), r.file.end(), "..") != r.file.end() ||
      key(platform::utf8(r.file.extension())) != (r.junction ? ".sco" : ".sli"))
    throw std::runtime_error("choose a relative SLI profile or junction SCO");
  auto file = content_.require(r.file);
  if (!platform::within(
          content_.require(r.junction ? "Sceneryobjects" : "Splines"), file))
    throw std::runtime_error("choose an installed road asset");
  r.file = file.lexically_relative(content_.root());
  if (!r.replace) {
    if (!next_road_)
      next_road_ = detail::next_road_id(content_, history().folder, map());
    if (next_road_ >= detail::first_added)
      throw std::runtime_error("map road ID range exhausted");
    r.id = next_road_;
  }
  detail::Step step;
  step.title = r.junction  ? "Place road junction"
               : r.replace ? "Reshape spline"
                           : "Lay spline";
  world::Tile probe;
  bool relative = false;
  if (r.junction) {
    auto def = world::detail::read_object(content_, file);
    relative = !def.absolute_height;
    world::Instance obj;
    obj.surface = def.surface;
    world::detail::append_paths(probe, obj, def, {});
  } else {
    auto def = world::detail::read_spline(content_, file);
    world::Spline s;
    s.editor_only = true;
    if (r.replace) {
      auto tile = load(i);
      for (const auto &old : tile.splines)
        if (old.id == r.id) {
          s = old;
          s.heading = 0;
          s.start = {};
          s.editor_only = true;
          break;
        }
    }
    s.length = r.length;
    s.radius = r.radius;
    s.grade_start = r.grade_in / 100;
    s.grade_end = r.grade_out / 100;
    s.delta_height = r.rise;
    if (!(s.length >= .1f && s.length <= 10000 &&
          (s.radius == 0 || std::abs(s.length / s.radius) <= 12.567f)))
      throw std::runtime_error("invalid spline length or curvature");
    s.half_cant_width = def.half_cant_width;
    probe.splines.push_back(s);
    world::detail::append_spline(probe, s, def, {});
  }
  if (snap > 0) {
    std::vector<End> local;
    ends(local, probe, r.tile);
    auto targets = nearby(*this, r.tile);
    float best = 1e9f, heading = r.heading;
    Point3 origin = r.start;
    const End *match = nullptr;
    for (auto &a : targets)
      for (auto &b : local) {
        if (join && (join->object != a.id || join->target_lane != a.lane ||
                     join->local_lane != b.lane))
          continue;
        if (a.id == r.id || (!r.junction && !b.front) ||
            !((a.exit && b.entry) || (a.entry && b.exit)))
          continue;
        float angle = std::remainder(a.outward + 180 - b.outward, 360.f);
        auto delta = world::detail::pose(angle, 0, 0).vector(b.point);
        Point3 p{a.point.x - delta.x, a.point.y - delta.y, a.point.z - delta.z};
        float d = distance(r.start, p);
        if (r.junction)
          d = std::min(d, distance(r.start, a.point));
        float score =
            d + .005f * std::abs(std::remainder(angle - r.heading, 360.f));
        if (d <= snap && score < best) {
          best = score;
          match = &a;
          origin = p;
          heading = angle;
        }
      }
    if (join && !match)
      throw std::runtime_error("no compatible lane end in snap range");
    if (match) {
      r.start = origin;
      r.heading = heading;
      if (!r.replace && !r.junction && match->spline && !match->front) {
        auto other = segment(match->tile, match->id);
        if (!other.next) {
          other.next = r.id;
          r.previous = other.id;
          step.roads.push_back(other);
        }
      }
    }
  }
  if (relative) {
    auto width = map().tiles.at(i).width;
    r.start.y -= map()
                     .sample(i, std::clamp(r.start.x, 0.f, width),
                             std::clamp(r.start.z, 0.f, width))
                     .elevation;
  }
  step.roads.push_back(r);
  commit(std::move(step));
  if (!r.replace)
    ++next_road_;
  return r.id;
}
} // namespace openbus::editor
