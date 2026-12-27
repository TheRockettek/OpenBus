#include "rail.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace openbus::world {
namespace {

constexpr float top_speed = 160.f / 3.6f;
constexpr float acceleration = .95f, braking = 1.1f;
constexpr float gap_limit = .85f;
using Index = std::size_t;

struct Choice {
  const RailEntry *entry;
  bool turn{};
  std::array<float, 2> cost{};
  std::array<int, 2> previous{};
  Point3 point(int reversed, bool tail) const {
    const auto &points = entry->path->points;
    return entry->origin +
           (tail != bool(reversed) ? points.back() : points.front());
  }
  Point3 direction(int reversed, bool tail) const {
    const auto &points = entry->path->points;
    const auto i = tail != bool(reversed) ? points.size() - 2 : 0;
    return normalized(points[i + 1] - points[i]) * (reversed ? -1.f : 1.f);
  }
};

std::vector<Choice> orient(std::span<const RailEntry> entries) {
  if (entries.empty() || entries.size() > 50000)
    throw std::runtime_error("invalid rail track size");
  std::vector<Choice> choices;
  choices.reserve(entries.size());
  for (const auto &entry : entries) {
    if (!entry.path || entry.path->kind != 2 || entry.path->points.size() < 2 ||
        !(entry.declared >= 0 && std::isfinite(entry.declared)))
      throw std::runtime_error("invalid or unavailable rail path");
  }
  for (Index i = 0; i < entries.size(); ++i) {
    const auto &entry = entries[i];
    choices.push_back({&entry});
    // A,B,A is a shunt into B and back down the same rail. The
    // return traversal of B is implicit in the supplied track.
    if (i && i + 1 < entries.size() && entry.path->direction == 2) {
      const auto &before = *entries[i - 1].path;
      const auto &after = *entries[i + 1].path;
      if (before.object_id == after.object_id && before.index == after.index &&
          (before.object_id != entry.path->object_id ||
           before.index != entry.path->index))
        choices.push_back({&entry, true});
    }
  }
  // Minimize the cost of the entire chain, including the orientation
  // of the first bidirectional piece. A nearest-end greedy rule has no
  // preceding pose from which to infer that first direction.
  for (Index i = 0; i < choices.size(); ++i) {
    auto &piece = choices[i];
    const auto direction = piece.entry->path->direction;
    for (int order : {0, 1}) {
      const auto k = Index(order);
      auto &cost = piece.cost[k];
      cost = std::numeric_limits<float>::infinity();
      if (direction != 2 && direction != order)
        continue;
      if (!i) {
        cost = 0;
        continue;
      }
      const auto &previous = choices[i - 1];
      for (int prev : {0, 1}) {
        if (piece.turn && prev == order)
          continue;
        const float gap =
            length(previous.point(prev, true) - piece.point(order, false));
        const float alignment =
            dot(previous.direction(prev, true), piece.direction(order, false));
        if (gap > gap_limit || (!piece.turn && alignment < .5f))
          continue;
        const float next = previous.cost[Index(prev)] + gap +
                           (.05f * (1 - std::abs(alignment)));
        if (next < cost) {
          cost = next;
          piece.previous[k] = prev;
        }
      }
    }
    if (!std::isfinite(std::min(piece.cost[0], piece.cost[1])))
      throw std::runtime_error("disconnected rail path at object " +
                               std::to_string(piece.entry->path->object_id));
  }
  return choices;
}

void append(RailSection &section, const Choice &piece, int order,
            float &declared, float &gap) {
  const auto &entry = *piece.entry;
  const auto &path = *entry.path;
  float speed = top_speed;
  for (const auto &rule : path.rules)
    if (!rule.group && rule.type == "speedlimit" && rule.value > 0)
      speed = std::min(top_speed, rule.value / 3.6f);
  auto &samples = section.points;
  const float start = section.length();
  const Index last = path.points.size() - 1;
  for (Index j = 0; j <= last; ++j) {
    const auto i = order ? last - j : j;
    const auto point = entry.origin + path.points[i];
    const float cant =
        (order ? -1.f : 1.f) *
        std::lerp(path.cant_start, path.cant_end, float(i) / float(last));
    if (!std::isfinite(point.x + point.y + point.z + cant))
      throw std::runtime_error("invalid rail geometry");
    float s = 0;
    if (!samples.empty()) {
      auto &prev = samples.back();
      if (!j) {
        gap = std::max(gap, length(prev.point - point));
        // The two tile boundaries can differ by a few centimetres.
        // Split the discrepancy between both sampled paths.
        prev.point = (prev.point + point) * .5f;
        prev.cant = (prev.cant + cant) * .5f;
        prev.limit = std::min(prev.limit, speed);
        continue;
      }
      const float ds = length(point - prev.point);
      if (ds < .001f)
        continue;
      s = prev.distance + ds;
    }
    if (s > 200000 || samples.size() >= 500000)
      throw std::runtime_error("excessive rail path");
    samples.push_back({point, s, cant, speed});
  }
  const float end = section.length();
  if (!(end > start))
    throw std::runtime_error("zero-length rail path");
  if (!piece.turn) {
    if (entry.declared > 0)
      section.mapping.push_back({declared, entry.declared, start, end});
    declared += entry.declared;
  }
  if (path.signal >= 0) {
    auto &gates = section.gates;
    if (!gates.empty() && gates.back().object == path.object_id &&
        gates.back().signal == path.signal && gates.back().exit == start)
      gates.back().exit = end;
    else
      gates.push_back({path.object_id, path.signal, start, end});
  }
}

struct Target {
  float station{}, limit{}, speed{}, pause{};
  const RailCall *call{};
};
using Targets = std::vector<Target>;

Targets limits(const RailSection &section, float train_length,
               std::span<const RailCall> calls, bool first, bool last) {
  const auto end = section.length();
  if (!(end > train_length + 1))
    throw std::runtime_error("rail track shorter than the formation");
  Targets result;
  for (float station = train_length; station < end; station += 2) {
    const auto at = section.sample(station);
    const auto a = at.point - section.sample(station - 9).point;
    const auto b = section.sample(station + 9).point - at.point;
    float speed = at.limit;
    if (length(a) > 1 && length(b) > 1) {
      const float curve =
          2 * length(normalized(a) - normalized(b)) / (length(a) + length(b));
      speed = std::min(speed, std::sqrt(1.4f / std::max(.0001f, curve)));
    }
    result.push_back({station, speed});
  }
  if (!first)
    result.front().limit = 0;
  result.push_back(
      {end, last ? section.points.back().limit : 0, 0, last ? 0.f : 8.f});
  const auto terminal = result.size() - 1;
  for (const auto &call : calls) {
    if (!(call.dwell > 0 && call.distance >= 0))
      continue;
    if (const auto at = section.station(call.distance)) {
      if (*at <= train_length + 1) {
        if (first)
          result.front() = {train_length, 0, 0, call.dwell, &call};
      } else if (*at >= end - 1) {
        if (last)
          result[terminal] = {end, 0, 0, call.dwell, &call};
      } else
        result.push_back({*at, 0, 0, call.dwell, &call});
    }
  }
  std::sort(result.begin(), result.end(),
            [](auto &a, auto &b) { return a.station < b.station; });
  Targets merged;
  for (const auto &node : result) {
    if (!merged.empty() && node.station - merged.back().station < .05f) {
      if (node.limit < merged.back().limit)
        merged.back() = node;
    } else
      merged.push_back(node);
  }
  return merged;
}

// Bounded acceleration in each direction. Every interval has constant
// acceleration and therefore an exact time from its endpoint velocities.
double assign(std::vector<Targets> &stages, float cruise) {
  double seconds = 0;
  for (auto &nodes : stages) {
    seconds += nodes.front().pause;
    for (Index i = 0; i < nodes.size(); ++i) {
      auto &n = nodes[i];
      n.speed = std::min(n.limit, cruise);
      if (!i)
        continue;
      const auto &p = nodes[i - 1];
      n.speed = std::min(n.speed,
                         std::sqrt(p.speed * p.speed +
                                   2 * acceleration * (n.station - p.station)));
    }
    for (Index i = nodes.size() - 1; i > 0; --i) {
      const auto &n = nodes[i];
      auto &p = nodes[i - 1];
      const float ds = n.station - p.station;
      p.speed =
          std::min(p.speed, std::sqrt(n.speed * n.speed + 2 * braking * ds));
      if (!(n.speed + p.speed > 0))
        throw std::runtime_error("overlapping rail stops");
      seconds += 2 * double(ds) / double(n.speed + p.speed) + n.pause;
    }
  }
  return seconds;
}
} // namespace

RailLine RailLine::build(std::span<const RailEntry> entries) {
  const auto choices = orient(entries);
  std::vector<int> orders(choices.size());
  int order = choices.back().cost[0] <= choices.back().cost[1] ? 0 : 1;
  for (Index i = choices.size(); i-- > 0;) {
    orders[i] = order;
    order = choices[i].previous[Index(order)];
  }
  RailLine line;
  float declared = 0;
  for (Index i = 0; i < choices.size(); ++i) {
    if (!i || choices[i].turn)
      line.sections.emplace_back();
    append(line.sections.back(), choices[i], orders[i], declared,
           line.largest_gap);
  }
  return line;
}

float RailSection::length() const {
  return points.empty() ? 0 : points.back().distance;
}

RailSection::Sample RailSection::sample(float distance) const {
  if (points.empty())
    throw std::logic_error("empty rail section");
  if (!(distance > 0))
    return points.front();
  if (distance >= length())
    return points.back();
  const auto it =
      std::upper_bound(points.begin(), points.end(), distance,
                       [](float d, const Sample &s) { return d < s.distance; });
  const auto &a = *(it - 1);
  const auto &b = *it;
  const float u = (distance - a.distance) / (b.distance - a.distance);
  return {a.point + (b.point - a.point) * u, distance,
          std::lerp(a.cant, b.cant, u), std::min(a.limit, b.limit)};
}

std::optional<float> RailSection::station(float declared) const {
  for (const auto &range : mapping)
    if (declared >= range.offset && declared <= range.offset + range.declared)
      return std::lerp(range.from, range.to,
                       (declared - range.offset) / range.declared);
  return {};
}

Mat4 RailSection::pose(float station, float bogie) const {
  const auto lead = sample(station + bogie), trail = sample(station - bogie);
  const auto centre = (lead.point + trail.point) * .5f;
  const auto forward = normalized(lead.point - trail.point, {0, 0, 1});
  const auto flat_right = normalized(cross({0, 1, 0}, forward), {1, 0, 0});
  const auto right =
      normalized(flat_right -
                 cross(forward, flat_right) * (.5f * (lead.cant + trail.cant)));
  const auto up = cross(forward, right);
  return {{right.x, right.y, right.z, 0, up.x, up.y, up.z, 0, forward.x,
           forward.y, forward.z, 0, centre.x, centre.y, centre.z, 1}};
}

RailMotion RailMotion::plan(const RailLine &line, float train_length,
                            float duration, std::span<const RailCall> calls) {
  if (line.sections.empty() || !(train_length > 0 && train_length <= 2000) ||
      !(duration > 0 && duration <= 86400))
    throw std::invalid_argument("invalid rail movement");
  std::vector<Targets> targets;
  for (Index i = 0; i < line.sections.size(); ++i) {
    const auto &section = line.sections[i];
    if (i) {
      const auto &before = line.sections[i - 1];
      for (float d = 0; d <= train_length; d += 2)
        if (length(before.sample(before.length() - d).point -
                   section.sample(d).point) > gap_limit)
          throw std::runtime_error(
              "rail reversal cannot fit the full formation");
    }
    targets.push_back(limits(section, train_length, calls, !i,
                             i + 1 == line.sections.size()));
  }
  float low = .1f, high = top_speed;
  for (int i = 0; i < 23; ++i) {
    const float mid = (low + high) * .5f;
    if (assign(targets, mid) > duration)
      low = mid;
    else
      high = mid;
  }
  assign(targets, high);
  RailMotion result;
  double clock = 0;
  for (Index i = 0; i < targets.size(); ++i) {
    const auto &nodes = targets[i];
    auto &stage = result.stages.emplace_back();
    for (Index j = 0; j < nodes.size(); ++j) {
      const auto &n = nodes[j];
      if (j) {
        const auto &p = nodes[j - 1];
        clock += 2 * double(n.station - p.station) / double(n.speed + p.speed);
      }
      stage.knots.push_back({n.station, n.speed, float(clock)});
      if (n.pause > 0) {
        const float arrival = float(clock);
        clock += n.pause;
        if (n.call)
          result.visits.push_back(
              {arrival, float(clock), n.call->name, n.call->side});
        stage.knots.push_back({n.station, n.speed, float(clock)});
      }
    }
    for (const auto &g : line.sections[i].gates)
      result.gates.push_back({g.object, g.signal, stage.time_at(g.enter),
                              stage.time_at(g.exit + train_length)});
  }
  result.duration = float(clock);
  return result;
}

float RailMotion::Stage::time_at(float distance) const {
  if (distance <= knots.front().distance)
    return knots.front().time;
  if (distance >= knots.back().distance)
    return knots.back().time;
  const auto it =
      std::lower_bound(knots.begin(), knots.end(), distance,
                       [](const Knot &k, float d) { return k.distance < d; });
  const auto &a = *(it - 1);
  if (it->distance == distance)
    return it->time;
  const float d = distance - a.distance;
  const float v = std::sqrt(std::lerp(a.speed * a.speed, it->speed * it->speed,
                                      d / (it->distance - a.distance)));
  return a.time + 2 * d / (a.speed + v);
}

RailMotion::State RailMotion::at(float elapsed) const {
  if (stages.empty() || !std::isfinite(elapsed))
    throw std::invalid_argument("invalid rail clock");
  elapsed = std::clamp(elapsed, 0.f, duration);
  State result;
  while (result.section + 1 < stages.size() &&
         stages[result.section].knots.back().time < elapsed)
    ++result.section;
  const auto &knots = stages[result.section].knots;
  auto it = std::upper_bound(knots.begin(), knots.end(), elapsed,
                             [](float t, const Knot &k) { return t < k.time; });
  if (it == knots.end()) {
    result.distance = knots.back().distance;
    result.speed = knots.back().speed;
  } else {
    const auto &a = *(it - 1);
    const float t = elapsed - a.time;
    result.speed = std::lerp(a.speed, it->speed, t / (it->time - a.time));
    result.distance =
        std::min(it->distance, a.distance + .5f * (a.speed + result.speed) * t);
    result.braking = it->speed + .001f < a.speed;
  }
  while (result.stop < visits.size() && visits[result.stop].departure < elapsed)
    ++result.stop;
  if (result.stop < visits.size()) {
    const auto &visit = visits[result.stop];
    const float open =
        std::min(elapsed - visit.arrival, visit.departure - elapsed);
    result.doors = std::clamp(open / 1.3f, 0.f, 1.f);
  }
  return result;
}

} // namespace openbus::world
