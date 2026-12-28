#include "traffic.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <deque>
#include <exception>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <semaphore>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <unordered_map>

namespace openbus::world {
namespace {

using Index = std::size_t;
using Id = std::uint32_t;
using Key = std::tuple<Index, Index, bool>; // tile, source path, reversed
constexpr Index no_actor = std::numeric_limits<Index>::max();
constexpr float deadlock_wait = 10.f;
constexpr float cell_size = 2;
constexpr float max_coordinate = 1e7f;
bool valid(Point3 p) {
  return std::abs(p.x) < max_coordinate && std::abs(p.y) < max_coordinate &&
         std::abs(p.z) < max_coordinate;
}

struct Crossing {
  Index lane{};
  float here{}, there{}, clearance{};
};

struct Lane {
  Key key;
  Id owner{};
  int path{}, signal{-1}, kind{}, blinker{};
  float speed{}, priority{128}, density{1}, lateral{};
  float speed_limit{};
  Point3 low{max_coordinate, max_coordinate, max_coordinate},
      high{-max_coordinate, -max_coordinate, -max_coordinate};
  std::vector<Point3> points;
  std::vector<float> lengths;
  std::vector<Index> next;
  std::vector<Crossing> crossings;
  bool junction{};

  OPENBUS_TRACE_LEAF float total() const { return lengths.back(); }
  Point3 sample(float s) const {
    if (s <= 0)
      return points.front();
    if (s >= total())
      return points.back();
    const auto it = std::upper_bound(lengths.begin(), lengths.end(), s);
    const auto i = static_cast<Index>(it - lengths.begin());
    const float t = (s - lengths[i - 1]) / (lengths[i] - lengths[i - 1]);
    return points[i - 1] + (points[i] - points[i - 1]) * t;
  }
  Point3 tangent(float s) const {
    return normalized(sample(s + 0.75f) - sample(s - 0.75f), {0, 0, 1});
  }
  Mat4 pose(float s, float sidestep = 0) const {
    auto forward = tangent(s);
    auto right = normalized(cross({0, 1, 0}, forward), {1, 0, 0});
    auto up = normalized(cross(forward, right), {0, 1, 0});
    const auto position = sample(s) + right * (lateral + sidestep);
    return {{right.x, right.y, right.z, 0, up.x, up.y, up.z, 0, forward.x,
             forward.y, forward.z, 0, position.x, position.y, position.z, 1}};
  }
};

std::optional<Lane> make_lane(const Path &p, Point3 origin, Key key) {
  Lane lane;
  lane.key = key;
  lane.owner = p.object_id;
  lane.path = p.index;
  lane.signal = p.signal;
  lane.kind = p.kind;
  lane.blinker = p.blinker;
  lane.junction = !p.spline;
  // Opposing walkers pass on the right of each two-way footpath. Retain the
  // original endpoints for linking across paths with different widths.
  if (p.kind == 1 && p.direction == 2)
    lane.lateral = std::clamp(p.width / 4, 0.36f, 0.48f);
  float limit = 50 / 3.6f;
  for (const auto &r : p.rules) {
    if (r.group != 0)
      continue;
    if (r.type == "trafficdensity")
      lane.density = std::clamp(r.value, 0.0f, 4.0f);
    if (r.type == "priority")
      lane.priority = r.value;
    if (r.type == "speedlimit" && r.value > 0)
      limit = r.value / 3.6f;
    if (r.type == "no_cars" && p.kind == 0)
      return {};
  }
  float distance = 0, curvature = 0;
  for (Index i = 0; i < p.points.size(); ++i) {
    const auto q =
        origin + p.points[std::get<2>(key) ? p.points.size() - i - 1 : i];
    if (!valid(q))
      return {};
    if (!lane.points.empty()) {
      float step = length(q - lane.points.back());
      if (step < 0.001f)
        continue;
      distance += step;
    }
    lane.points.push_back(q);
    lane.low = {std::min(lane.low.x, q.x), std::min(lane.low.y, q.y),
                std::min(lane.low.z, q.z)};
    lane.high = {std::max(lane.high.x, q.x), std::max(lane.high.y, q.y),
                 std::max(lane.high.z, q.z)};
    lane.lengths.push_back(distance);
  }
  if (lane.points.size() < 2)
    return {};
  for (Index i = 2; i < lane.points.size(); ++i) {
    Point3 a = lane.points[i - 1] - lane.points[i - 2],
           b = lane.points[i] - lane.points[i - 1];
    const float bend = length(normalized(b) - normalized(a));
    curvature = std::max(curvature, 2 * bend / (length(a) + length(b)));
  }
  // Keep lateral acceleration below approximately 2.5 m/s^2 on curves.
  lane.speed =
      lane.kind == 1
          ? 1.5f
          : std::min(limit, std::sqrt(2.5f / std::max(0.001f, curvature)));
  lane.speed_limit = limit;
  return lane;
}

// Find interior crossings of junction paths. Shared entrance/exit points
// are handled separately by car following and the footprint check.
void connect_crossing(std::vector<Lane> &lanes, Index a, Index b) {
  auto &x = lanes[a];
  auto &y = lanes[b];
  if (x.kind == 1 && y.kind == 1)
    return;
  // Reject separated paths before checking their segment pairs. Keep a
  // two-metre margin for the closest-pass rule (1.8 m), including rounding
  // at tile seams. The original tests still decide every surviving pair.
  constexpr float margin = 2.f;
  if (x.high.x + margin < y.low.x || y.high.x + margin < x.low.x ||
      x.high.y + margin < y.low.y || y.high.y + margin < x.low.y ||
      x.high.z + margin < y.low.z || y.high.z + margin < x.low.z)
    return;
  if (length(x.points.front() - y.points.front()) < 1 ||
      length(x.points.back() - y.points.back()) < 1)
    return;
  auto area = [](Point3 u, Point3 v) { return u.x * v.z - u.z * v.x; };
  // Opposing turn arcs can graze without ever crossing geometrically.
  // Measure their closest interior pass while visiting segment pairs.
  // The tangent test excludes parallel queues and separate slip roads.
  const bool turns = x.kind == 0 && y.kind == 0 && x.blinker != 0 &&
                     y.blinker != 0 && dot(x.tangent(0), y.tangent(0)) < -.85f;
  float nearest = 1.8f * 1.8f, station_x = -1, station_y = -1;
  const auto pass = [&](Point3 p, Point3 q, Point3 v, float here, float begin,
                        float span, bool swap) {
    const auto t = std::clamp(dot(p - q, v) / dot(v, v), 0.f, 1.f);
    const auto delta = p - (q + v * t);
    const float squared = dot(delta, delta);
    if (squared >= nearest || std::abs(delta.y) > 1)
      return;
    const float there = begin + span * t;
    nearest = squared;
    station_x = swap ? there : here;
    station_y = swap ? here : there;
  };
  for (Index i = 1; i < x.points.size(); ++i) {
    const auto p = x.points[i - 1], end = x.points[i], u = end - p;
    const Point3 low{std::min(p.x, end.x) - margin,
                     std::min(p.y, end.y) - margin,
                     std::min(p.z, end.z) - margin};
    const Point3 high{std::max(p.x, end.x) + margin,
                      std::max(p.y, end.y) + margin,
                      std::max(p.z, end.z) + margin};
    for (Index j = 1; j < y.points.size(); ++j) {
      const auto q = y.points[j - 1], next = y.points[j];
      if ((q.x < low.x && next.x < low.x) ||
          (q.x > high.x && next.x > high.x) ||
          (q.y < low.y && next.y < low.y) ||
          (q.y > high.y && next.y > high.y) ||
          (q.z < low.z && next.z < low.z) || (q.z > high.z && next.z > high.z))
        continue;
      const auto v = next - q;
      if (turns && dot(u, v) < -.8f * length(u) * length(v)) {
        pass(p, q, v, x.lengths[i - 1], y.lengths[j - 1],
             y.lengths[j] - y.lengths[j - 1], false);
        pass(q, p, u, y.lengths[j - 1], x.lengths[i - 1],
             x.lengths[i] - x.lengths[i - 1], true);
      }
      const float det = area(u, v);
      if (std::abs(det) < .0001f)
        continue;
      const float t = area(q - p, v) / det, s = area(q - p, u) / det;
      if (t < 0 || t > 1 || s < 0 || s > 1 ||
          std::abs(p.y + t * u.y - q.y - s * v.y) > 1)
        continue;
      const float here = std::lerp(x.lengths[i - 1], x.lengths[i], t);
      const float there = std::lerp(y.lengths[j - 1], y.lengths[j], s);
      if (std::min({here, there, x.total() - here, y.total() - there}) < .25f)
        continue;
      const float sine = std::abs(det) / (length(u) * length(v));
      const float clearance = 2.65f + 2.5f / std::max(.3f, sine);
      x.crossings.push_back({b, here, there, clearance});
      y.crossings.push_back({a, there, here, clearance});
      return;
    }
  }
  if (std::min({station_x, station_y, x.total() - station_x,
                y.total() - station_y}) > .25f) {
    // Round the shallow-angle clearance above up to eleven metres.
    x.crossings.push_back({b, station_x, station_y, 11.f});
    y.crossings.push_back({a, station_y, station_x, 11.f});
  }
}

struct Chunk {
  Point3 origin{};
  std::vector<Path> paths;
  std::vector<SignalGroup> signals;
};

struct Body {
  Point3 centre, forward, right;
  float half_length, half_width;
  Body(const Mat4 &pose, float l, float w)
      : centre(pose.point({})), forward(pose.vector({0, 0, 1})),
        right(pose.vector({1, 0, 0})), half_length(l / 2), half_width(w / 2) {
    forward.y = right.y = 0;
    forward = normalized(forward, {0, 0, 1});
    right = normalized(right, {1, 0, 0});
  }
  explicit Body(const Agent &a) : Body(a.transform, a.length, a.width) {}
  OPENBUS_TRACE_LEAF float extent(Point3 axis) const {
    return std::abs(dot(axis, forward)) * half_length +
           std::abs(dot(axis, right)) * half_width;
  }
  bool overlaps(const Body &other, float padding = 0) const {
    Point3 delta = other.centre - centre;
    if (std::abs(delta.y) > 2)
      return false;
    for (Point3 axis : {forward, right, other.forward, other.right})
      if (std::abs(dot(delta, axis)) >=
          extent(axis) + other.extent(axis) + padding)
        return false;
    return true;
  }
};

struct Moving {
  Agent agent;
  Index lane{};
  float progress{}, factor{1}, sidestep{}, stalled{}, yield_step{};
  float endpoint_wait{};
  Index blocker = no_actor;
  Id blocking_id{};
  float blocked_seconds{};
  std::deque<Index> route;

  void locate(const Lane &current) {
    agent.object_id = current.owner;
    agent.path = current.path;
    agent.blinker = current.blinker;
    agent.transform = current.pose(progress, sidestep);
    agent.stopped = agent.speed < 0.05f;
  }
};

struct SpawnRange {
  Index lane;
  float start, end, total;
};

int phase(const SignalGroup &group, int signal, double seconds,
          std::span<const RailRequest> passages) {
  if (signal < 0 || static_cast<Index>(signal) >= group.lights.size() ||
      !(group.period > 0))
    return -1;
  const auto &phases = group.lights[static_cast<Index>(signal)].phases;
  double t = group.idle ? *group.idle : std::fmod(seconds, group.period);
  if (group.idle)
    for (const auto &pass : passages) {
      if (pass.object != group.object_id || pass.signal < 0 ||
          Index(pass.signal) >= group.lights.size())
        continue;
      float start = 0;
      for (const auto &state : group.lights[Index(pass.signal)].phases) {
        if (state.aspect >= 6 && state.aspect <= 8 && state.duration > 0) {
          // Advance from the detector's idle position. If the
          // train takes longer than the permitted green window,
          // hold that phase until the last coupler has cleared.
          const auto finish = start + state.duration;
          const auto at =
              pass.exit < 0
                  ? finish - pass.exit
                  : std::min(start - pass.enter, std::nextafter(finish, start));
          if (at >= *group.idle && at < group.period)
            t = at;
          break;
        }
        start += state.duration;
      }
      if (pass.enter <= 0 && pass.exit >= 0)
        break;
    }
  if (t < 0)
    t += group.period;
  for (const auto &p : phases) {
    if (p.duration <= 0 || t < p.duration)
      return p.aspect;
    t -= p.duration;
  }
  return phases.empty() ? -1 : phases.back().aspect;
}

int cell(float x) { return int(std::floor(x / cell_size)); }
std::uint64_t bucket(int x, int z) {
  return (std::uint64_t(Id(x)) << 32) | Id(z);
}

} // namespace

bool footprints_overlap(const Agent &a, const Agent &b, float clearance) {
  return Body(a).overlaps(Body(b), clearance);
}

struct Traffic::Data {
  std::map<Index, Chunk> tiles;
  std::vector<Lane> graph;
  std::unordered_map<Id, SignalGroup> groups;
  std::vector<Moving> population;
  std::vector<Agent> public_agents, previous_agents;
  unsigned update_interval = 1;
  bool parallel_preparation = true;
  float pending_seconds = 0;
  std::vector<Agent> scheduled, rail, trailers;
  std::vector<Body> trailer_boxes;
  bool trailer_overlap(const Body &body, float padding) const {
    return std::any_of(
        trailer_boxes.begin(), trailer_boxes.end(),
        [&](const Body &trailer) { return trailer.overlaps(body, padding); });
  }
  std::vector<RailRequest> passages;
  std::minstd_rand random;
  Id next_id{1};
  TrafficStats stats;
  bool dirty{};
  double time{};
  std::optional<Body> bus;
  float bus_speed{};
  float recovery_cooldown{};
  std::vector<Index> deadlock_marks;

  // A lane contains only actors whose current or reachable planned path
  // includes it. Maintain population order as each actor commits its step.
  struct Approach {
    Index actor;
    float offset;
  };
  std::vector<std::vector<Approach>> approaches;
  std::vector<std::vector<Index>> memberships;
  std::vector<Index> refreshed_lanes;
  std::vector<Body> bodies, service_bodies, rail_bodies;
  static constexpr float traffic_cell = 16.f;
  std::unordered_map<std::uint64_t, std::vector<Index>> occupancy;
  std::vector<std::uint64_t> actor_cells;
  std::vector<Index> nearby;
  std::vector<Index> nearby_collision;

  OPENBUS_TRACE_LEAF static int traffic_bucket(float coordinate) {
    return int(std::floor(coordinate / traffic_cell));
  }
  OPENBUS_TRACE_LEAF static std::uint64_t traffic_key(Point3 point) {
    return bucket(traffic_bucket(point.x), traffic_bucket(point.z));
  }
  void index_approaches(Index actor, std::vector<Index> &lanes) {
    const auto &move = population[actor];
    const auto add = [&](Index lane, float offset) {
      if (std::find(lanes.begin(), lanes.end(), lane) != lanes.end())
        return;
      lanes.push_back(lane);
      auto &list = approaches[lane];
      const auto at = std::lower_bound(
          list.begin(), list.end(), actor,
          [](const Approach &a, Index index) { return a.actor < index; });
      if (at != list.end() && at->actor == actor)
        at->offset = offset;
      else
        list.insert(at, {actor, offset});
    };
    add(move.lane, -move.progress);
    float distance = graph[move.lane].total() - move.progress;
    for (auto next : move.route) {
      if (distance > 65 || red(graph[next]))
        break;
      add(next, distance);
      distance += graph[next].total();
    }
  }
  void refresh_approaches(Index actor) {
    // Most actors retain their planned lane prefix between ticks. Update
    // their offsets in place and retire only lanes that left the prefix.
    auto &lanes = memberships[actor];
    refreshed_lanes.clear();
    index_approaches(actor, refreshed_lanes);
    for (auto lane : lanes) {
      if (std::ranges::contains(refreshed_lanes, lane))
        continue;
      auto &list = approaches[lane];
      const auto at = std::lower_bound(
          list.begin(), list.end(), actor,
          [](const Approach &a, Index index) { return a.actor < index; });
      if (at != list.end() && at->actor == actor)
        list.erase(at);
    }
    lanes.swap(refreshed_lanes);
  }
  void prepare_approaches() {
    approaches.resize(graph.size());
    for (auto &list : approaches)
      list.clear();
    memberships.resize(population.size());
    for (Index i = 0; i < population.size(); ++i) {
      memberships[i].clear();
      index_approaches(i, memberships[i]);
    }
  }
  void prepare_bodies() {
    // Nearby actors usually remain in the same grid cells between ticks.
    // Reuse their lists and retire cells that the current population left.
    for (auto &[key, actors] : occupancy)
      actors.clear();
    actor_cells.resize(population.size());
    bodies.clear();
    bodies.reserve(population.size());
    for (Index i = 0; i < population.size(); ++i) {
      bodies.emplace_back(population[i].agent);
      actor_cells[i] = traffic_key(bodies.back().centre);
      occupancy[actor_cells[i]].push_back(i);
    }
    std::erase_if(occupancy,
                  [](const auto &cell) { return cell.second.empty(); });
    service_bodies.clear();
    for (const auto &other : scheduled)
      service_bodies.emplace_back(other);
    rail_bodies.clear();
    for (const auto &other : rail)
      rail_bodies.emplace_back(other);
  }
  // The read-only route index and body grid are independent until the
  // ordered solver starts committing moves. A persistent worker avoids
  // creating a thread for every simulation tick.
  struct ApproachWorker {
    Data &owner;
    std::binary_semaphore request{0}, complete{0};
    bool stopping = false;
    std::exception_ptr failure;
    std::jthread thread;
    explicit ApproachWorker(Data &data)
        : owner(data), thread([this] {
            for (;;) {
              request.acquire();
              if (stopping)
                return;
              try {
                owner.prepare_approaches();
              } catch (...) {
                failure = std::current_exception();
              }
              complete.release();
            }
          }) {}
    ~ApproachWorker() {
      stopping = true;
      request.release();
      thread.join();
    }
    void begin() {
      failure = {};
      request.release();
    }
    void wait() {
      complete.acquire();
      if (failure)
        std::rethrow_exception(failure);
    }
  };
  std::unique_ptr<ApproachWorker> worker;
  void prepare_occupancy() {
    if (parallel_preparation && population.size() >= 256 &&
        std::thread::hardware_concurrency() > 1) {
      if (!worker)
        try {
          worker = std::make_unique<ApproachWorker>(*this);
        } catch (const std::system_error &) {
        }
      if (worker) {
        worker->begin();
        try {
          prepare_bodies();
        } catch (...) {
          try {
            worker->wait();
          } catch (...) {
          }
          throw;
        }
        worker->wait();
        return;
      }
    }
    prepare_approaches();
    prepare_bodies();
  }
  void refresh_occupancy(Index actor) {
    refresh_approaches(actor);
    bodies[actor] = Body(population[actor].agent);
    const auto key = traffic_key(bodies[actor].centre);
    if (key == actor_cells[actor])
      return;
    auto &old = occupancy[actor_cells[actor]];
    std::erase(old, actor);
    actor_cells[actor] = key;
    occupancy[key].push_back(actor);
  }
  void candidates(Point3 centre, float radius, std::vector<Index> &result,
                  bool ordered = true) const {
    result.clear();
    // For exceptionally fast actors, scanning the compact body array is
    // cheaper than traversing a very large grid rectangle.
    if (!(radius <= 64.f)) {
      result.resize(population.size());
      std::iota(result.begin(), result.end(), Index{0});
      return;
    }
    for (int z = traffic_bucket(centre.z - radius);
         z <= traffic_bucket(centre.z + radius); ++z)
      for (int x = traffic_bucket(centre.x - radius);
           x <= traffic_bucket(centre.x + radius); ++x)
        if (const auto it = occupancy.find(bucket(x, z)); it != occupancy.end())
          result.insert(result.end(), it->second.begin(), it->second.end());
    // Obstacle decisions require population order. A yes/no footprint
    // overlap check can instead stop at the first intersecting body.
    if (ordered)
      std::sort(result.begin(), result.end());
  }

  explicit Data(Id seed) : random(seed) {}
  float unit() { return float(random() & 0xffffffu) / 16777216.0f; }

  void publish(bool advance = false) {
    if (advance)
      previous_agents.swap(public_agents);
    public_agents.clear();
    public_agents.reserve(population.size());
    for (auto &move : population)
      public_agents.push_back(move.agent);
    // Replenishment and tile changes publish membership without advancing
    // surviving actors. Retain their preceding motion snapshot.
  }

  void connect() {
    if (!dirty)
      return;
    dirty = false;
    stats = {};
    groups.clear();
    auto old = std::move(graph);
    graph.clear();
    std::map<Key, Index> lookup;
    std::unordered_map<std::uint64_t, std::vector<Index>> starts;
    for (auto &[tile, chunk] : tiles) {
      for (auto &group : chunk.signals)
        groups.emplace(group.object_id, group);
      for (Index i = 0; i < chunk.paths.size(); ++i) {
        const auto &p = chunk.paths[i];
        if (p.kind != 0 && p.kind != 1)
          continue;
        for (int direction = 0; direction < 2; ++direction) {
          if (p.direction != 2 && p.direction != direction)
            continue;
          auto lane = make_lane(p, chunk.origin, {tile, i, direction != 0});
          if (!lane)
            continue;
          auto a = lane->points.front();
          starts[bucket(cell(a.x), cell(a.z))].push_back(graph.size());
          lookup.emplace(lane->key, graph.size());
          graph.push_back(std::move(*lane));
        }
      }
    }
    stats.lanes = graph.size();
    stats.signals = groups.size();
    std::map<std::pair<Index, Id>, std::vector<Index>> junctions;
    for (Index i = 0; i < graph.size(); ++i)
      if (graph[i].junction) {
        auto &paths = junctions[{std::get<0>(graph[i].key), graph[i].owner}];
        for (auto j : paths)
          connect_crossing(graph, j, i);
        paths.push_back(i);
      }
    std::vector<bool> incoming(graph.size(), false);
    for (auto &from : graph) {
      auto end = from.points.back();
      const auto tangent = from.tangent(from.total());
      for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
          auto it = starts.find(bucket(cell(end.x) + dx, cell(end.z) + dz));
          if (it == starts.end())
            continue;
          for (Index i : it->second) {
            auto &to = graph[i];
            if (from.kind != to.kind ||
                (std::get<0>(from.key) == std::get<0>(to.key) &&
                 std::get<1>(from.key) == std::get<1>(to.key)))
              continue;
            const auto delta = to.points.front() - end;
            const float gap = from.kind == 0 ? 0.65f : 0.85f;
            if (std::abs(delta.y) > 0.45f || dot(delta, delta) > gap * gap)
              continue;
            const float alignment = dot(tangent, to.tangent(0));
            if (alignment < (from.kind == 0 ? 0.60f : -0.75f))
              continue;
            from.next.push_back(i);
            incoming[i] = true;
            ++stats.connections;
          }
        }
      if (from.next.empty() && !from.junction) {
        // Some separately placed splines have a small longitudinal seam.
        // Repair only an unambiguous, nearly straight continuation at the
        // same elevation. Do not join neighbouring lanes or invent U-turns.
        std::optional<Index> continuation;
        bool ambiguous = false;
        for (int dz = -1; dz <= 1; ++dz)
          for (int dx = -1; dx <= 1; ++dx) {
            auto it = starts.find(bucket(cell(end.x) + dx, cell(end.z) + dz));
            if (it == starts.end())
              continue;
            for (const auto i : it->second) {
              const auto &to = graph[i];
              const auto delta = to.points.front() - end;
              const float along = dot(delta, tangent);
              if (from.kind != to.kind || to.density <= 0 || &from == &to ||
                  (std::get<0>(from.key) == std::get<0>(to.key) &&
                   std::get<1>(from.key) == std::get<1>(to.key)) ||
                  along <= 0 || along > 1.2f || std::abs(delta.y) > .15f ||
                  length(delta - tangent * along) > .2f ||
                  dot(tangent, to.tangent(0)) < .98f)
                continue;
              ambiguous |= continuation.has_value();
              continuation = i;
            }
          }
        if (continuation && !ambiguous) {
          const auto next = *continuation;
          const auto point = graph[next].points.front();
          from.lengths.push_back(from.total() + length(point - end));
          from.points.push_back(point);
          from.low = {std::min(from.low.x, point.x),
                      std::min(from.low.y, point.y),
                      std::min(from.low.z, point.z)};
          from.high = {std::max(from.high.x, point.x),
                       std::max(from.high.y, point.y),
                       std::max(from.high.z, point.z)};
          from.next.push_back(next);
          incoming[next] = true;
          ++stats.connections;
        }
      }
      if (from.next.empty())
        ++stats.exits;
    }
    stats.sources =
        static_cast<Index>(std::count(incoming.begin(), incoming.end(), false));
    std::erase_if(population, [&](Moving &move) {
      const auto it = lookup.find(old[move.lane].key);
      if (it == lookup.end())
        return true;
      move.lane = it->second;
      std::deque<Index> retained;
      auto previous = move.lane;
      for (auto next : move.route) {
        const auto found = lookup.find(old[next].key);
        if (found == lookup.end() || graph[found->second].density <= 0 ||
            std::ranges::find(graph[previous].next, found->second) ==
                graph[previous].next.end())
          break;
        retained.push_back(found->second);
        previous = found->second;
      }
      move.route = std::move(retained);
      move.progress = std::min(move.progress, graph[move.lane].total());
      move.locate(graph[move.lane]);
      return false;
    });
    publish();
  }

  int aspect(Id id, int signal) const {
    const auto it = groups.find(id);
    return it == groups.end() ? -1 : phase(it->second, signal, time, passages);
  }
  bool red(const Lane &lane) const {
    if (lane.signal < 0)
      return false;
    const int value = aspect(lane.owner, lane.signal);
    return value >= 0 && value < 12 && (value < 6 || value > 8);
  }
  void plan(Moving &mover) {
    float horizon = graph[mover.lane].total() - mover.progress;
    for (auto i : mover.route)
      horizon += graph[i].total();
    while (horizon < 65 && mover.route.size() < 64) {
      const auto &lane =
          graph[mover.route.empty() ? mover.lane : mover.route.back()];
      if (lane.next.empty())
        break;
      float weight = 0;
      for (auto index : lane.next)
        weight += graph[index].density;
      // Includes temporary trafficdensity=0 rules from Chrono.
      // A closed branch never becomes the default at an exit.
      if (weight <= 0)
        break;
      float pick = unit() * weight;
      Index choice = lane.next.front();
      for (auto index : lane.next) {
        if (graph[index].density <= 0)
          continue;
        choice = index;
        pick -= graph[index].density;
        if (pick < 0)
          break;
      }
      mover.route.push_back(choice);
      horizon += graph[choice].total();
    }
  }

  // Intersect every sampled edge with the population circle. Choosing a
  // distance proportionally to arc length avoids a bias toward short paths.
  void spawn_kind(int kind, Index wanted, Point3 centre, float radius) {
    if (!wanted)
      return;
    std::vector<SpawnRange> candidates;
    float cumulative = 0;
    for (Index index = 0; index < graph.size(); ++index) {
      const auto &lane = graph[index];
      if (lane.kind != kind || lane.density <= 0 || red(lane))
        continue;
      for (Index i = 1; i < lane.points.size(); ++i) {
        const Point3 a = lane.points[i - 1] - centre;
        const Point3 d = lane.points[i] - lane.points[i - 1];
        const float projection = -dot(a, d) / dot(d, d);
        const auto nearest = a + d * projection;
        const float discriminant = radius * radius - dot(nearest, nearest);
        if (!(discriminant > 0))
          continue;
        const float u = std::sqrt(discriminant / dot(d, d));
        const float t0 = std::max(0.0f, projection - u),
                    t1 = std::min(1.0f, projection + u);
        if (t1 <= t0)
          continue;
        float first = std::lerp(lane.lengths[i - 1], lane.lengths[i], t0);
        float last = std::lerp(lane.lengths[i - 1], lane.lengths[i], t1);
        cumulative += (last - first) * lane.density;
        candidates.push_back({index, first, last, cumulative});
      }
    }
    if (candidates.empty())
      return;
    Index attempts = wanted * 16;
    while (wanted && attempts--) {
      float pick = unit() * cumulative;
      auto it = std::lower_bound(
          candidates.begin(), candidates.end(), pick,
          [](const SpawnRange &r, float value) { return r.total < value; });
      if (it == candidates.end())
        continue;
      const auto &lane = graph[it->lane];
      Moving next;
      next.lane = it->lane;
      next.progress = std::lerp(it->start, it->end, unit());
      if (std::any_of(lane.crossings.begin(), lane.crossings.end(),
                      [&](const Crossing &c) {
                        return std::abs(next.progress - c.here) < c.clearance;
                      }))
        continue;
      next.factor = (kind == 0 ? 0.80f : 0.70f) + unit() * 0.20f;
      next.agent.kind = kind;
      next.agent.length = kind == 0 ? 4.35f : 0.50f;
      next.agent.width = kind == 0 ? 1.8f : 0.54f;
      next.agent.speed = lane.speed * next.factor * 0.65f;
      next.locate(lane);
      const Body body(next.agent);
      if (length(body.centre - centre) < std::min(10.0f, radius * 0.25f))
        continue;
      if ((bus && body.overlaps(*bus, 2)) || trailer_overlap(body, 2))
        continue;
      if (std::any_of(scheduled.begin(), scheduled.end(),
                      [&](const Agent &other) {
                        return body.overlaps(Body(other), 2);
                      }))
        continue;
      if (std::any_of(rail.begin(), rail.end(), [&](const Agent &other) {
            return body.overlaps(Body(other), 2);
          }))
        continue;
      bool clear = true;
      for (auto &other : population) {
        if (body.overlaps(Body(other.agent), kind == 0 ? 2.5f : 0.6f)) {
          clear = false;
          break;
        }
      }
      if (!clear)
        continue;
      next.agent.id = next_id++;
      population.push_back(std::move(next));
      --wanted;
    }
  }

  void spawn(Index cars, Index people, Point3 centre, float radius) {
    if (!valid(centre) || !(radius > 0 && radius < max_coordinate) ||
        cars > 2048 || people > 2048)
      throw std::invalid_argument("invalid traffic population area or count");
    connect();
    std::erase_if(population, [&](const Moving &move) {
      auto &remaining = move.agent.kind == 0 ? cars : people;
      if (remaining == 0 ||
          length(move.agent.transform.point({}) - centre) > 1.4f * radius)
        return true;
      --remaining;
      return false;
    });
    spawn_kind(0, cars, centre, radius);
    spawn_kind(1, people, centre, radius);
    publish();
  }

  Index preview(const Moving &move, std::span<Mat4> poses,
                float spacing) const {
    float position = move.progress;
    Index lane = move.lane, branch = 0;
    for (Index i = 0; i < poses.size(); ++i) {
      while (position > graph[lane].total()) {
        if (branch >= move.route.size())
          return i;
        const auto next = move.route[branch++];
        if (red(graph[next]))
          return i;
        position -= graph[lane].total();
        lane = next;
      }
      poses[i] = graph[lane].pose(position, move.sidestep);
      position += spacing;
    }
    return poses.size();
  }

  // Cars yielding at a crossing stop before the swept area of the
  // conflicting path. Waiting until the other car is directly ahead can
  // strand two front bumpers inside each other's intended turning arcs.
  float crossing_room(const Moving &move, Index &blocker) const {
    float room = std::numeric_limits<float>::infinity();
    const auto evaluate = [&](const Lane &lane, float offset) {
      for (const auto &crossing : lane.crossings) {
        const float own = offset + crossing.here;
        const float stop = own - crossing.clearance;
        if (stop < -.15f || stop >= room || stop > move.agent.speed * 4 + 10)
          continue;
        const auto &other_lane = graph[crossing.lane];
        for (const auto &candidate : approaches[crossing.lane]) {
          const auto &other = population[candidate.actor];
          if (other.agent.kind != other_lane.kind || other.lane == move.lane)
            continue;
          const float theirs = candidate.offset + crossing.there;
          if (other_lane.kind == 1) {
            // Pedestrians already approaching an open crossing
            // need enough transverse space to clear our lane.
            // A rectangular following gap only gives headway
            // along this car's heading and can block the walker.
            if (theirs >= -2 && theirs < other.agent.speed * 3 + 1.7f) {
              room = stop;
              blocker = no_actor;
              break;
            }
            continue;
          }
          if (theirs < -crossing.clearance ||
              theirs > other.agent.speed * 4 + crossing.clearance + 3)
            continue;
          // A queue beyond the crossing can leave the last car
          // inside the conservative approach reserve for an
          // entire signal cycle. Only release a car behind
          // that tail if its full chosen arc clears the stopped
          // body. The signal and per-step SAT tests still apply.
          const auto priority = [](const Lane &l, Id id) {
            return std::tuple{l.priority, l.blinker == 0,
                              std::numeric_limits<Id>::max() - id};
          };
          const bool our_turn =
              move.stalled > 2 && priority(lane, move.agent.id) >
                                      priority(other_lane, other.agent.id);
          if ((theirs < 0 || our_turn) && other.stalled > 2) {
            const auto &stationary = bodies[candidate.actor];
            bool clear = true;
            for (float d = -crossing.clearance;
                 d <= crossing.clearance && clear; d += .25f) {
              const auto s = crossing.here + d;
              clear = !Body(lane.pose(s), move.agent.length, move.agent.width)
                           .overlaps(stationary, .22f);
            }
            if (clear)
              continue;
          }
          if (theirs < crossing.clearance - .15f ||
              priority(other_lane, other.agent.id) >
                  priority(lane, move.agent.id)) {
            room = stop;
            blocker = candidate.actor;
            break;
          }
        }
      }
    };
    evaluate(graph[move.lane], -move.progress);
    float distance = graph[move.lane].total() - move.progress;
    for (auto next : move.route) {
      if (distance > 65 || red(graph[next]))
        break;
      evaluate(graph[next], distance);
      distance += graph[next].total();
    }
    return room;
  }

  bool update(Moving &move, float dt) {
    const auto actor = static_cast<Index>(&move - population.data());
    plan(move);
    const auto &lane = graph[move.lane];
    auto &agent = move.agent;
    const bool car = agent.kind == 0;
    const float brake = car ? 3.5f : 2.5f, accelerate = car ? 2.1f : 1.5f;
    const auto &body = bodies[actor];
    float desired = lane.speed * move.factor;
    move.blocker = no_actor;
    float room = car ? crossing_room(move, move.blocker)
                     : std::numeric_limits<float>::infinity();
    // Remember only the obstacle that actually limits forward motion.
    // Signals, pedestrians and externally controlled vehicles terminate
    // the wait chain because they are not eligible for civilian recovery.
    const auto constrain = [&](float limit, Index blocker = no_actor) {
      if (limit < room || (limit == room && blocker == no_actor)) {
        room = limit;
        move.blocker = blocker;
      }
    };
    float horn_room = std::numeric_limits<float>::infinity();
    agent.horn_distance = -1;
    agent.priority_warning = false;
    const auto warning = [&](const Lane &ahead, float offset) {
      if (!car || offset > 30 || agent.priority_warning)
        return;
      if (ahead.signal >= 0 || ahead.blinker ||
          (ahead.next.size() > 1 && offset + ahead.total() < 30))
        agent.priority_warning = true;
      for (const auto &conflict : ahead.crossings)
        if (offset + conflict.here >= -5 && offset + conflict.here <= 30)
          agent.priority_warning = true;
    };
    warning(lane, -move.progress);
    const auto &last_lane =
        graph[move.route.empty() ? move.lane : move.route.back()];
    const bool dead_end = std::ranges::none_of(
        last_lane.next, [&](Index next) { return graph[next].density > 0; });
    const auto player_delta = body.centre - bus->centre;
    const bool near_player = dot(player_delta, player_delta) < 80 * 80;
    if (car && !last_lane.junction && dead_end && near_player) {
      float terminal = lane.total() - move.progress;
      for (auto next : move.route)
        terminal += graph[next].total();
      const float remaining = terminal - body.half_length - .35f;
      constrain(remaining);
      if (remaining < .2f && agent.speed < .05f) {
        move.endpoint_wait += dt;
        if (move.endpoint_wait >= 8)
          return false;
      } else
        move.endpoint_wait = 0;
    } else
      move.endpoint_wait = 0;
    // Preview the chosen branch. Signal controls apply at lane entry.
    float distance = lane.total() - move.progress;
    for (auto i : move.route) {
      const auto &next = graph[i];
      warning(next, distance);
      if (red(next)) {
        constrain(distance - body.half_length - (car ? 0.75f : 0.15f));
        break;
      }
      float speed = next.speed * move.factor;
      desired =
          std::min(desired, std::sqrt(speed * speed + 2 * brake * distance));
      distance += next.total();
      if (distance > 65)
        break;
    }
    float avoid = 0, nearest = 1.4f;
    bool passing = false;
    auto obstacle = [&](const Body &target, const Moving *other,
                        bool player = false, bool scheduled_bus = false) {
      const Point3 delta = target.centre - body.centre;
      if (std::abs(delta.y) > 2)
        return;
      const float forward = dot(delta, body.forward),
                  across = dot(delta, body.right);
      const float reach = body.half_width + target.extent(body.right);
      if (car && forward > 0 && forward < 22 && std::abs(across) < reach + 1.5f)
        agent.priority_warning = true;
      // A scheduled bus sweeping into a corner can leave a walker
      // pinned alongside its flank. Step away from the body before
      // moving forward. Keep the offset while beside the same bus.
      if (!car && scheduled_bus && std::abs(across) > .1f &&
          std::abs(forward) < target.extent(body.forward) + 1 &&
          std::abs(across) < reach + 1) {
        if (move.sidestep != 0)
          passing = true;
        if (move.stalled > 1.5f && std::abs(move.sidestep) < .82f &&
            body.overlaps(target, .2f)) {
          avoid = across < 0 ? 1.f : -1.f;
          room = 0;
        }
      }
      // Retain the shift until both shoulders have cleared. An
      // immediate return as the two centres pass can pin the pair
      // side by side, each blocking the other's return step.
      if (!car && move.sidestep != 0 && other && other->agent.kind == 1 &&
          dot(target.forward, body.forward) < .45f &&
          std::abs(forward) < 1.4f && std::abs(across) < reach + .3f)
        passing = true;
      // A stopped driver's front corner can meet a crossing walker
      // obliquely. Leave space for the pedestrian to finish passing
      // the bumper even after moving beyond its leading plane.
      const bool nose = !car && other && other->agent.kind == 0 &&
                        other->stalled > 1.5f &&
                        dot(body.forward, target.forward) < .75f &&
                        dot(delta, target.forward) < 0;
      if (nose && move.sidestep != 0 && std::abs(forward) < 4 &&
          std::abs(across) < reach + .7f)
        passing = true;
      if (forward > 0 && std::abs(across) < reach + 0.10f) {
        const float gap =
            forward - body.half_length - target.extent(body.forward);
        // At a footpath fork two facing walkers can each wait
        // forever for the other to pass. Sidestep slowly away
        // from the nearest walker, keeping right on an exact tie.
        // This does not grant any extra forward stopping room.
        if (nose && move.stalled > 1.5f && forward < 4 && avoid == 0)
          avoid = across < 0 ? 1.f : -1.f;
        if (nose && move.stalled > 1.5f && gap < .5f) {
          // At a perpendicular crossing the stationary bumper and the
          // walker's tangent can overlap without intersecting either body.
          // Let the person clear the lane if their actual path is clear.
          std::array<Mat4, 17> poses;
          const auto count = preview(move, poses, .25f);
          bool clear = count >= 3;
          for (Index i = 0; i < count && clear; ++i)
            clear = !Body(poses[i], agent.length, agent.width)
                         .overlaps(target, .04f);
          if (clear)
            return;
          // If the bumper physically obstructs the path, step back
          // along the authored walk to let the stopped car clear.
          // The normal footprint check also guards the backward step.
          if (move.stalled > 5 && move.progress > .5f && move.yield_step <= 0)
            move.yield_step = 3.25f;
        }
        if (!car && other && other->agent.kind == 1 && move.stalled > 1.5f &&
            dot(target.forward, body.forward) < .45f && forward < nearest) {
          avoid = across < .05f ? 1.f : -1.f;
          nearest = forward;
          // On angled forks, sidestepping simultaneously can
          // just move the intersection along both paths. Let
          // one walker yield a single pace while the other
          // passes. Stay on this segment and keep all body
          // checks, including against any queue behind us.
          if (other->stalled > .25f && other->agent.id < agent.id &&
              dot(target.forward, body.forward) > -.96f && move.yield_step <= 0)
            move.yield_step = 2.35f;
        }
        if (car && other && other->agent.kind == 0 && move.stalled > 1 &&
            other->agent.speed < .1f && forward < 1 &&
            dot(target.forward, body.forward) > .9f &&
            dot(delta, target.forward) < 0 && agent.id < other->agent.id) {
          // Converging tangents can put each stopped centre in
          // front of the other. Let the first vehicle proceed
          // only when its chosen arc clears the stationary one.
          std::array<Mat4, 17> poses;
          auto count = preview(move, poses, .5f);
          bool clear = count >= 12;
          for (Index i = 0; i < count && clear; ++i)
            clear = !Body(poses[i], agent.length, agent.width)
                         .overlaps(target, .04f);
          if (clear)
            return;
        }
        if (car && !other && gap < 1.5f &&
            dot(target.forward, body.forward) < -.5f) {
          // Opposing vehicles on a bend can project onto each
          // other's tangent even though the lanes clear both
          // bodies. Check the actual arc before holding a car
          // inside the crossing. The final SAT still applies.
          std::array<Mat4, 25> poses;
          auto count = preview(move, poses, .5f);
          bool clear = count >= 3;
          for (Index i = 0; i < count && clear; ++i)
            clear = !Body(poses[i], agent.length, agent.width)
                         .overlaps(target, .08f);
          if (clear)
            return;
        }
        // A stopped car on a curved junction can appear to overlap a
        // neighbour in the tangent frame even though its chosen lane
        // curves clear. Recover without removing either vehicle.
        if (car && move.stalled > 2 && gap < 1.5f &&
            ((other && other->agent.speed < .1f) ||
             (player && std::abs(bus_speed) < .1f))) {
          std::array<Mat4, 25> poses;
          const auto count = preview(move, poses, .5f);
          bool clear = count >= 6;
          for (Index i = 0; i < count && clear; ++i)
            clear = !Body(poses[i], agent.length, agent.width)
                         .overlaps(target, .08f);
          if (clear)
            return;
        }
        if (car && scheduled_bus && move.stalled > 5 && gap < .5f &&
            dot(target.forward, body.forward) < .85f && move.progress > .5f &&
            move.yield_step <= 0)
          move.yield_step = 3.25f;
        // A queue behind a bus travelling in the same direction
        // is ordinary traffic. Only a crossing or oncoming player
        // blocking this car more closely than another obstacle
        // can trigger a civilian horn. Report physical clearance,
        // keeping the extra following margin out of the reading.
        if (player && car && gap < 32 && gap - 1.3f < room &&
            std::abs(across) < reach - .1f &&
            dot(body.forward, target.forward) < .70f)
          horn_room = gap - 1.3f;
        constrain(gap - (car ? 1.3f : 0.3f),
                  other && other->agent.kind == 0
                      ? static_cast<Index>(other - population.data())
                      : no_actor);
        return;
      }
      if (!other || !car || other->agent.speed < 0.5f)
        return;
      const float cross_speed =
          dot(target.forward, body.right) * other->agent.speed;
      if (std::abs(cross_speed) < 0.1f)
        return;
      const float arrival = -across / cross_speed;
      if (arrival <= 0 || arrival > 3.5f)
        return;
      const float crossing = forward + dot(target.forward, body.forward) *
                                           arrival * other->agent.speed;
      if (crossing <= body.half_length ||
          crossing > agent.speed * (arrival + 1.4f) + 3)
        return;
      auto priority = graph[other->lane].priority;
      if (other->agent.kind == 1 || priority > lane.priority ||
          (priority == lane.priority && across > 0))
        constrain(crossing - body.half_length - target.half_width - 1.0f,
                  other->agent.kind == 0
                      ? static_cast<Index>(other - population.data())
                      : no_actor);
    };
    enum class BusPart { player, trailer, service };
    const auto bus_section = [&](const Body &part, float part_speed,
                                 BusPart source) {
      const bool player = source != BusPart::service;
      obstacle(part, nullptr, player, source != BusPart::player);
      // Give a moving bus time to clear a crossing. Waiting until the
      // bus is directly on our centreline can leave a bumper in the
      // adjacent lane as the bus enters the junction.
      if (car && part_speed > 1 &&
          std::abs(body.centre.y - part.centre.y) < 2) {
        const auto delta = body.centre - part.centre;
        const float side = dot(delta, part.right);
        const float crossing = dot(body.forward, part.right);
        // A car overtaking beside a long bus must finish passing
        // before its lane merges. The car centre may keep a clear
        // tangent while its nose is already turning into the flank.
        // Check the selected path against the moving bus for the
        // current braking distance, without blocking parallel lanes.
        if (dot(body.forward, part.forward) > .93f && std::abs(side) > 1.5f &&
            std::abs(side) < 4 &&
            std::abs(dot(delta, part.forward)) < part.half_length + 1) {
          std::array<Mat4, 17> poses;
          const float lookahead = std::clamp(
              1 + agent.speed * agent.speed / (2 * brake), 1.5f, 8.f);
          const auto count = preview(
              move, std::span(poses).first(1 + Index(2 * lookahead)), .5f);
          for (Index j = 1; j < count; ++j) {
            const Body next(poses[j], agent.length, agent.width);
            if (side * dot(next.forward, part.right) >= -.08f)
              continue;
            const float travel = float(j) * .5f;
            const auto proposed = next.centre - part.centre;
            const float along =
                dot(proposed, part.forward) -
                travel * part_speed / std::max(1.5f, agent.speed);
            // Leave the bus's full swept strip clear if the car
            // must stop, including its inner front corner.
            if (std::abs(along) >
                    part.half_length + next.extent(part.forward) + .6f ||
                std::abs(dot(proposed, part.right)) >
                    part.half_width + next.extent(part.right) + .22f)
              continue;
            constrain(travel - .65f);
            break;
          }
        }
        // A scheduled service already previews crossing cars
        // itself. At a transverse encounter only one actor
        // should yield. Both retain the immediate footprint test.
        if (player && side * crossing < 0 && std::abs(crossing) > .55f) {
          const float distance =
              (std::abs(side) - part.half_width - body.extent(part.right)) /
              std::abs(crossing);
          const float t = distance / std::max(2.f, agent.speed);
          if (t >= 0 && t < 2.5f) {
            const float ahead =
                dot(delta + body.forward * distance, part.forward) -
                part_speed * t;
            const float reach = part.half_length + body.extent(part.forward);
            if (ahead >= -reach && ahead < reach + part_speed * .8f)
              constrain(distance - .7f);
          }
        }
      }
    };
    bus_section(*bus, bus_speed, BusPart::player);
    for (Index n = 0; n < trailer_boxes.size(); ++n)
      bus_section(trailer_boxes[n], trailers[n].speed, BusPart::trailer);
    for (Index i = 0; i < scheduled.size(); ++i)
      bus_section(service_bodies[i], scheduled[i].speed, BusPart::service);
    for (const auto &other : rail_bodies)
      obstacle(other, nullptr);
    const float horizon = 14 + agent.speed * agent.speed / (2 * brake);
    candidates(body.centre, horizon, nearby);
    for (auto i : nearby) {
      if (i == actor)
        continue;
      const auto delta = bodies[i].centre - body.centre;
      if (dot(delta, delta) < horizon * horizon)
        obstacle(bodies[i], &population[i]);
    }

    if (std::isfinite(horn_room) && horn_room == room)
      agent.horn_distance = std::max(0.f, horn_room + 1.3f);
    const bool retreat = move.yield_step > 0;
    if (retreat) {
      move.blocker = no_actor;
      room = 0;
      avoid = 0;
      move.yield_step -= dt;
    }
    room = std::max(0.0f, room);
    desired = std::min(desired, std::sqrt(2 * brake * room));
    const float speed =
        std::clamp(desired, std::max(0.0f, agent.speed - brake * dt),
                   agent.speed + accelerate * dt);
    const float travel = std::min(room, 0.5f * (speed + agent.speed) * dt);
    Index index = move.lane;
    float progress = move.progress + travel;
    if (retreat && move.yield_step > 1.25f)
      progress = std::max(0.f, progress - dt * .85f);
    Index consumed = 0;
    while (progress >= graph[index].total()) {
      if (consumed == move.route.size())
        return false;
      progress -= graph[index].total();
      index = move.route[consumed++];
    }

    // A turning car's corners can reach a neighbour before its centre
    // line does. Test both oriented footprints before committing motion.
    float offset = move.sidestep;
    if (!car) {
      // On oblique forks a normal shoulder-width step may still
      // leave both walkers waiting. Allow one wider step then
      // retain the offset until they can ease back onto the path.
      // The same footprint check applies throughout.
      if (avoid != 0) {
        const float room_side =
            std::max(std::abs(offset), move.stalled > 5 ? .82f : .48f);
        offset = std::clamp(offset + avoid * .6f * dt, -room_side, room_side);
      } else if (!passing && travel > 0)
        offset -= std::clamp(offset, -travel * .24f, travel * .24f);
    }
    Body next(graph[index].pose(progress, offset), agent.length, agent.width);
    bool blocked = next.overlaps(*bus, 0.05f) || trailer_overlap(next, .05f);
    for (const auto &other : service_bodies)
      if (next.overlaps(other, 0.05f)) {
        blocked = true;
        break;
      }
    for (const auto &other : rail_bodies)
      if (next.overlaps(other, .05f)) {
        blocked = true;
        break;
      }
    const auto old_position = agent.transform.point({});
    if (blocked)
      move.blocker = no_actor;
    if (!blocked) {
      candidates(next.centre, 6.f, nearby_collision, false);
      for (auto i : nearby_collision) {
        if (i == actor)
          continue;
        const auto delta = next.centre - bodies[i].centre;
        if (dot(delta, delta) > 36)
          continue;
        if (next.overlaps(bodies[i], 0.03f)) {
          blocked = true;
          move.blocker = population[i].agent.kind == 0 ? i : no_actor;
          break;
        }
      }
    }
    if (!blocked) {
      while (consumed > 0) {
        move.route.pop_front();
        --consumed;
      }
      move.sidestep = offset;
      move.progress = progress;
      move.lane = index;
    }
    agent.speed = blocked || travel >= room ? 0 : speed;
    move.stalled = agent.speed < .05f ? move.stalled + dt : 0;
    const Id blocking_id = move.blocker < population.size() && move.stalled > 0
                               ? population[move.blocker].agent.id
                               : 0;
    move.blocked_seconds = blocking_id && blocking_id == move.blocking_id
                               ? move.blocked_seconds + dt
                               : 0;
    move.blocking_id = blocking_id;
    move.locate(graph[move.lane]);
    if (!blocked) {
      const auto movement = agent.transform.point({}) - old_position;
      const float direction =
          car && dot(movement, agent.transform.vector({0, 0, 1})) < 0 ? -1.f
                                                                      : 1.f;
      agent.travelled += direction * length(movement);
    }
    return true;
  }

  // A closed wait chain of stationary cars is a deadlock. A queue
  // ending at a signal, moving actor or player is ordinary traffic.
  // Keep indices valid until all actors have completed this slice.
  void recover_deadlock(float dt) {
    recovery_cooldown = std::max(0.f, recovery_cooldown - dt);
    if (recovery_cooldown > 0)
      return;
    deadlock_marks.assign(population.size(), no_actor);
    Index victim = no_actor;
    for (Index start = 0; start < population.size(); ++start) {
      Index actor = start;
      while (actor < population.size()) {
        const auto &move = population[actor];
        if (!move.agent.id || move.agent.kind != 0 ||
            move.blocked_seconds < deadlock_wait || move.blocker == no_actor)
          break;
        if (deadlock_marks[actor] != no_actor) {
          if (deadlock_marks[actor] == start) {
            // Oldest wait wins; stable IDs break simultaneous ties.
            Index member = actor;
            do {
              const auto &candidate = population[member];
              if (victim == no_actor ||
                  candidate.blocked_seconds >
                      population[victim].blocked_seconds ||
                  (candidate.blocked_seconds ==
                       population[victim].blocked_seconds &&
                   candidate.agent.id < population[victim].agent.id))
                victim = member;
              member = candidate.blocker;
            } while (member != actor);
          }
          break;
        }
        deadlock_marks[actor] = start;
        actor = move.blocker;
      }
    }
    if (victim != no_actor) {
      population[victim].agent.id = 0;
      recovery_cooldown = deadlock_wait;
    }
  }

  // Refresh the player collision envelope, advance traffic in bounded time
  // slices, and publish agent poses only after the population is consistent.
  void step(float seconds, const Mat4 &transform, float bus_length,
            float bus_width, std::span<const Agent> sections) {
    if (!(seconds >= 0 && seconds <= 60 && bus_length > 0 && bus_width > 0 &&
          std::isfinite(bus_length) && std::isfinite(bus_width)) ||
        !valid(transform.point({})))
      throw std::invalid_argument("invalid traffic step or vehicle bounds");
    if (sections.size() > 32)
      throw std::invalid_argument("too many player trailers");
    for (const auto &section : sections)
      if (section.kind != 2 || !valid(section.transform.point({})) ||
          !valid(section.transform.vector({1, 0, 0})) ||
          !valid(section.transform.vector({0, 0, 1})) ||
          !(section.length > 0 && section.width > 0 &&
            std::isfinite(section.length + section.width + section.speed)))
        throw std::invalid_argument("invalid player trailer footprint");
    connect();
    trailers.assign(sections.begin(), sections.end());
    trailer_boxes.clear();
    for (const auto &section : trailers)
      trailer_boxes.emplace_back(section);
    const auto prior = bus;
    bus.emplace(transform, bus_length, bus_width);
    bus_speed = prior && seconds > 0
                    ? dot(bus->centre - prior->centre, bus->forward) / seconds
                    : 0.f;
    if (bus_speed > 60)
      bus_speed = 0; // reset or external teleport
    // A teleport or externally controlled bus may have moved into a
    // previously clear space. Drop affected followers before respawning.
    const auto before = population.size();
    std::erase_if(population, [&](const Moving &m) {
      const Body actor(m.agent);
      return bus->overlaps(actor) || trailer_overlap(actor, 0);
    });
    if (seconds == 0) {
      pending_seconds = 0;
      publish();
      previous_agents = public_agents;
      return;
    }
    // Player envelopes and the signal clock still update every host tick.
    // The optional half-rate solver advances a full 40 ms at its fixed
    // boundary rather than dropping simulation time under load.
    if (update_interval == 2 && seconds <= .020001f &&
        pending_seconds + seconds < .039999f) {
      pending_seconds += seconds;
      time += seconds;
      if (population.size() != before)
        publish();
      return;
    }
    time -= pending_seconds;
    seconds += pending_seconds;
    pending_seconds = 0;
    const int slices = std::max(1, int(std::ceil(seconds * 20)));
    const float dt = seconds / float(slices);
    for (int i = 0; i < slices && seconds > 0; ++i) {
      time += dt;
      prepare_occupancy();
      for (Index actor = 0; actor < population.size(); ++actor) {
        auto &move = population[actor];
        if (!update(move, dt))
          move.agent.id = 0;
        refresh_occupancy(actor);
      }
      recover_deadlock(dt);
      std::erase_if(population,
                    [](const Moving &move) { return move.agent.id == 0; });
    }
    publish(true);
  }
};

Traffic::Traffic(Id seed) : data(std::make_unique<Data>(seed)) {}
Traffic::~Traffic() = default;
Traffic::Traffic(Traffic &&) noexcept = default;
Traffic &Traffic::operator=(Traffic &&) noexcept = default;

void Traffic::add(const Tile &tile, Point3 tile_origin) {
  if (!valid(tile_origin))
    throw std::invalid_argument("invalid traffic tile origin");
  data->tiles.insert_or_assign(tile.index,
                               Chunk{tile_origin, tile.paths, tile.signals});
  data->dirty = true;
}
void Traffic::remove(Index tile_index) {
  if (data->tiles.erase(tile_index))
    data->dirty = true;
}
void Traffic::connect() { data->connect(); }
TrafficStats Traffic::stats() const { return data->stats; }
void Traffic::spawn(Index cars, Index people, Point3 near, float radius) {
  data->spawn(cars, people, near, radius);
}
void Traffic::step(float seconds, const Mat4 &bus, float bus_length,
                   float bus_width) {
  data->step(seconds, bus, bus_length, bus_width, {});
}
void Traffic::step(float seconds, const Mat4 &bus, float bus_length,
                   float bus_width, std::span<const Agent> trailers) {
  data->step(seconds, bus, bus_length, bus_width, trailers);
}
void Traffic::set_update_interval(unsigned ticks) {
  if (ticks != 1 && ticks != 2)
    throw std::invalid_argument(
        "traffic update interval must be one or two ticks");
  data->update_interval = ticks;
}
void Traffic::set_parallel_preparation(bool enabled) {
  data->parallel_preparation = enabled;
}
struct TrafficWorker::Data {
  std::binary_semaphore request{0}, complete{0};
  Traffic *traffic{};
  Agent player;
  std::vector<Agent> trailers;
  std::optional<Spawn> spawn;
  float seconds{};
  bool enabled, stopping = false, pending = false;
  std::exception_ptr failure;
  std::jthread thread;

  explicit Data(bool requested)
      : enabled(requested && std::thread::hardware_concurrency() > 1) {}
  void start() {
    if (enabled && !thread.joinable())
      try {
        thread = std::jthread([this] {
          for (;;) {
            request.acquire();
            if (stopping)
              return;
            try {
              run();
            } catch (...) {
              failure = std::current_exception();
            }
            complete.release();
          }
        });
      } catch (const std::system_error &) {
        // A constrained host can still run the same authoritative solver.
        enabled = false;
      }
  }
  void run() {
    traffic->step(seconds, player.transform, player.length, player.width,
                  trailers);
    if (spawn)
      traffic->spawn(spawn->cars, spawn->people, spawn->near, spawn->radius);
  }
  void finish() {
    if (pending) {
      complete.acquire();
      pending = false;
      if (failure)
        std::rethrow_exception(failure);
    }
  }
  ~Data() {
    if (thread.joinable()) {
      if (pending)
        complete.acquire();
      stopping = true;
      request.release();
      thread.join();
    }
  }
};

TrafficWorker::TrafficWorker(bool enabled)
    : data(std::make_unique<Data>(enabled)) {}
TrafficWorker::~TrafficWorker() = default;
void TrafficWorker::begin(Traffic &traffic, float seconds, const Agent &player,
                          std::span<const Agent> trailers,
                          std::optional<Spawn> spawn) {
  auto &d = *data;
  if (d.pending)
    throw std::logic_error("traffic tick still pending");
  // Small populations finish faster locally than a worker handoff. A
  // replenishment of a busy scene can qualify even before actors exist.
  constexpr std::size_t worker_population = 64;
  const bool busy =
      traffic.agents().size() >= worker_population ||
      (spawn && (spawn->cars >= worker_population ||
                 spawn->people >= worker_population - spawn->cars));
  if (busy)
    d.start();
  if (!busy || !d.thread.joinable()) {
    traffic.step(seconds, player.transform, player.length, player.width,
                 trailers);
    if (spawn)
      traffic.spawn(spawn->cars, spawn->people, spawn->near, spawn->radius);
    return;
  }
  d.traffic = &traffic;
  d.seconds = seconds;
  d.player = player;
  d.trailers.assign(trailers.begin(), trailers.end());
  d.spawn = spawn;
  d.failure = {};
  d.pending = true;
  d.request.release();
}
void TrafficWorker::finish() { data->finish(); }

Mat4 interpolate_pose(const Mat4 &previous, const Mat4 &current, float alpha) {
  if (alpha >= 1)
    return current;
  if (alpha <= 0)
    return previous;
  const auto direction = [&](Point3 axis) {
    return previous.vector(axis) * (1 - alpha) + current.vector(axis) * alpha;
  };
  const auto forward =
      normalized(direction({0, 0, 1}), current.vector({0, 0, 1}));
  const auto right = normalized(cross(direction({0, 1, 0}), forward),
                                current.vector({1, 0, 0}));
  const auto up = normalized(cross(forward, right), current.vector({0, 1, 0}));
  const auto position =
      previous.point({}) * (1 - alpha) + current.point({}) * alpha;
  return {{right.x, right.y, right.z, 0, up.x, up.y, up.z, 0, forward.x,
           forward.y, forward.z, 0, position.x, position.y, position.z, 1}};
}
void Traffic::interpolate(float fraction, std::vector<Agent> &out) const {
  out = data->public_agents;
  if (fraction >= 1)
    return;
  const float alpha = std::clamp((data->pending_seconds + .02f * fraction) /
                                     (.02f * float(data->update_interval)),
                                 0.f, 1.f);
  const auto &previous = data->previous_agents;
  // Spawn IDs increase monotonically and erasure preserves their order.
  auto prior = previous.begin();
  for (auto &agent : out) {
    while (prior != previous.end() && prior->id < agent.id)
      ++prior;
    if (prior != previous.end() && prior->id == agent.id) {
      agent.transform =
          interpolate_pose(prior->transform, agent.transform, alpha);
      agent.speed = std::lerp(prior->speed, agent.speed, alpha);
      if (agent.kind == 1)
        agent.speed = std::max(
            agent.speed,
            static_cast<float>(std::abs(agent.travelled - prior->travelled) /
                               (.02 * data->update_interval)));
      agent.travelled = std::lerp(prior->travelled, agent.travelled,
                                  static_cast<double>(alpha));
    }
  }
}
const std::vector<Agent> &Traffic::trailers() const { return data->trailers; }
const std::vector<Agent> &Traffic::agents() const {
  return data->public_agents;
}
Index Traffic::preview(Id id, std::span<Mat4> poses, float spacing) const {
  if (!(spacing > 0 && std::isfinite(spacing)))
    throw std::invalid_argument("invalid preview spacing");
  for (const auto &move : data->population)
    if (move.agent.id == id)
      return data->preview(move, poses, spacing);
  return 0;
}
void Traffic::set_buses(const std::vector<Agent> &buses) {
  if (buses.size() > 2048)
    throw std::invalid_argument("too many service buses");
  for (const auto &bus : buses)
    if (!(bus.length > 0 && bus.width > 0 &&
          std::isfinite(bus.length + bus.width)) ||
        !valid(bus.transform.point({})))
      throw std::invalid_argument("invalid bus footprint");
  data->scheduled = buses;
}
const std::vector<Agent> &Traffic::buses() const { return data->scheduled; }
void Traffic::set_rail(std::span<const Agent> cars,
                       std::span<const RailRequest> requests) {
  if (cars.size() > 4096 || requests.size() > 4096)
    throw std::invalid_argument("excessive rail population");
  for (const auto &car : cars)
    if (car.kind != 3 ||
        !(car.length > 0 && car.width > 0 &&
          std::isfinite(car.length + car.width)) ||
        !valid(car.transform.point({})))
      throw std::invalid_argument("invalid train footprint");
  for (const auto &pass : requests)
    if (!(pass.enter <= pass.exit && std::isfinite(pass.enter + pass.exit)))
      throw std::invalid_argument("invalid crossing passage");
  data->rail.assign(cars.begin(), cars.end());
  data->passages.assign(requests.begin(), requests.end());
}
const std::vector<Agent> &Traffic::trains() const { return data->rail; }
void Traffic::set_time(double seconds) {
  if (!std::isfinite(seconds))
    throw std::invalid_argument("invalid traffic time");
  data->time = seconds;
  data->pending_seconds = 0;
  data->previous_agents = data->public_agents;
}
int Traffic::aspect(Id object_id, int signal) const {
  return data->aspect(object_id, signal);
}
std::optional<float> Traffic::direct_red(Id object_id, int signal) const {
  const auto found = data->groups.find(object_id);
  if (found == data->groups.end())
    return {};
  const auto &group = found->second;
  if (signal < 0 || Index(signal) >= group.lights.size() ||
      !(group.period > 0) || group.idle)
    return {};
  const auto &phases = group.lights[Index(signal)].phases;
  const double period = group.period;
  double current = std::fmod(data->time, period);
  if (current < 0)
    current += period;
  double end = 0;
  for (Index i = 0; i < phases.size(); ++i) {
    const auto &state = phases[i];
    // A zero duration or the last record fills the cycle.
    end = state.duration > 0 && i + 1 < phases.size()
              ? std::min(period, end + state.duration)
              : period;
    if (current >= end)
      continue;
    if (state.aspect < 6 || state.aspect >= 9)
      return {};
    // A release can straddle the cycle boundary or switch between
    // green arrows before an immediate red. Follow the uninterrupted
    // green run for at most one period, including a truncated cycle.
    double remaining = end - current;
    for (Index count = 0; count < phases.size(); ++count) {
      if (end >= period) {
        i = 0;
        end = 0;
      } else
        ++i;
      const auto &next = phases[i];
      if (next.aspect >= 0 && next.aspect < 6)
        return float(remaining);
      if (next.aspect < 6 || next.aspect >= 9)
        return {};
      const double begin = end;
      end = next.duration > 0 && i + 1 < phases.size()
                ? std::min(period, end + next.duration)
                : period;
      remaining += end - begin;
    }
    break;
  }
  return {};
}

RoadReading Traffic::road(Point3 nose, Point3 forward) const {
  RoadReading result;
  if (!valid(nose) || !valid(forward) || data->dirty)
    return result;
  forward = normalized({forward.x, 0, forward.z});
  float best = std::numeric_limits<float>::infinity(), station = 0;
  const Lane *chosen = nullptr;
  for (const auto &lane : data->graph) {
    if (lane.kind != 0 || nose.x < lane.low.x - 2.5f ||
        nose.x > lane.high.x + 2.5f || nose.z < lane.low.z - 2.5f ||
        nose.z > lane.high.z + 2.5f || nose.y < lane.low.y - 2 ||
        nose.y > lane.high.y + 2)
      continue;
    for (Index j = 1; j < lane.points.size(); ++j) {
      const auto a = lane.points[j - 1], v = lane.points[j] - a;
      const auto run = std::hypot(v.x, v.z);
      if (run < .001f)
        continue;
      const float alignment = dot(forward, v) / run;
      if (alignment < .72f)
        continue;
      const float t = std::clamp(((nose.x - a.x) * v.x + (nose.z - a.z) * v.z) /
                                     (run * run),
                                 0.f, 1.f);
      const auto relative = nose - (a + v * t);
      const float offset = std::hypot(relative.x, relative.z);
      if (offset > 2.5f || std::abs(relative.y) > 2)
        continue;
      const float cost = dot(relative, relative) + 4 * (1 - alignment);
      if (cost >= best)
        continue;
      best = cost;
      chosen = &lane;
      station = std::lerp(lane.lengths[j - 1], lane.lengths[j], t);
      result.offset = offset;
      result.speed_limit = lane.speed_limit;
    }
  }
  if (!chosen)
    return result;
  float ahead = chosen->total() - station;
  // Without a selected itinerary do not guess which turning signal
  // applies. A fan-out is usable when all branches share that lamp.
  for (int depth = 0; depth < 48 && ahead <= 100 && !chosen->next.empty();
       ++depth) {
    const auto &next = data->graph[chosen->next.front()];
    if (chosen->next.size() > 1) {
      if (next.signal < 0)
        break;
      for (auto k : chosen->next) {
        const auto &branch = data->graph[k];
        if (branch.owner != next.owner || branch.signal != next.signal)
          return result;
      }
    }
    if (next.signal >= 0 &&
        (chosen->owner != next.owner || chosen->signal != next.signal)) {
      result.signal_object = next.owner;
      result.signal_index = next.signal;
      result.signal_distance = ahead;
      result.stop_line = next.points.front();
      result.direction = next.tangent(0);
      break;
    }
    ahead += next.total();
    chosen = &next;
  }
  return result;
}

void RoadMonitor::step(const Traffic &traffic, Point3 nose, Point3 forward,
                       float speed, float dt, RoadReading guided) {
  if (!valid(nose) || !valid(forward) || !std::isfinite(speed + dt) || dt < 0)
    throw std::invalid_argument("invalid road observer input");
  const auto delta = nose - previous;
  const bool continuous = dt > 0 && dt <= .25f && dot(delta, delta) < 9;
  if (continuous && pending.signal_index >= 0 && speed > 0) {
    const auto direction =
        normalized({pending.direction.x, 0, pending.direction.z});
    const auto from = previous - pending.stop_line,
               to = nose - pending.stop_line;
    // Count a forward crossing of the physical stop plane once.
    // The nearest lane can already have changed at this tick.
    if (dot(from, direction) < 0 && dot(to, direction) >= 0 &&
        dot(direction, forward) > .6f && std::abs(to.y) < 2 &&
        std::abs(to.x * direction.z - to.z * direction.x) < 2.8f) {
      const auto aspect =
          traffic.aspect(pending.signal_object, pending.signal_index);
      if (aspect >= 0) {
        ++result.signals_passed;
        if (aspect < 6)
          ++result.red_entries;
      }
    }
  }
  previous = nose;
  result.guided = guided.speed_limit > 0;
  const auto here = result.guided ? guided : traffic.road(nose, forward);
  result.located = here.speed_limit > 0;
  result.speed_limit = here.speed_limit;
  result.offset = here.offset;
  const float excess =
      result.located ? std::max(0.f, speed - here.speed_limit) : 0.f;
  result.peak_excess = std::max(result.peak_excess, excess);
  if (excess > .5f && dt > 0) {
    if (!result.speeding)
      ++result.overspeed_events;
    result.speeding = true;
    result.overspeed_seconds += dt;
  } else if (excess <= .2f)
    result.speeding = false;
  // Preserve an approaching gate across a sub-metre seam where
  // nearest-lane selection can change just before the actual line.
  const auto previous_line = pending.stop_line - nose;
  const float remaining = dot(previous_line, pending.direction);
  if (continuous && result.located && pending.signal_index >= 0 &&
      remaining > 0 && remaining < 1 && dot(previous_line, previous_line) < 9 &&
      (here.signal_index < 0 || here.signal_distance > 1)) {
    pending.signal_distance = remaining;
  } else
    pending = here;
  result.signal_aspect =
      traffic.aspect(pending.signal_object, pending.signal_index);
  result.signal_object = result.signal_aspect >= 0 ? pending.signal_object : 0;
  result.signal_index = result.signal_aspect >= 0 ? pending.signal_index : -1;
  result.signal_distance =
      result.signal_aspect >= 0 ? pending.signal_distance : -1;
}

} // namespace openbus::world
