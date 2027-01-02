#include "traffic.hpp"
#include "following.hpp"
#include "log.hpp"
#include "platform/frame_thread.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <bit>
#include <exception>
#include <limits>
#include <map>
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
constexpr Index no_lane = std::numeric_limits<Index>::max();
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
  float speed_limit{}, distance{};
  Point3 low{max_coordinate, max_coordinate, max_coordinate},
      high{-max_coordinate, -max_coordinate, -max_coordinate};
  std::vector<Point3> points;
  std::vector<float> lengths;
  std::vector<Index> next;
  std::vector<Crossing> crossings;
  bool junction{}, seam{};
  const LaneSettings *settings{}; // owned by the source chunk until replaced
  LaneId id() const {
    return {std::get<0>(key), owner, path, std::get<2>(key)};
  }

  void include(Point3 p) {
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y),
            std::max(high.z, p.z)};
  }

  void unlink() {
    next.clear();
    if (!seam)
      return;
    // A repaired endpoint depends on neighbouring tiles. Reconsider it
    // from the exact authored endpoint even when the same tile stays loaded.
    seam = false;
    points.pop_back();
    lengths.pop_back();
    distance = lengths.back();
    low = high = points.front();
    for (const auto p : points)
      include(p);
  }

  OPENBUS_TRACE_LEAF float total() const { return distance; }
  OPENBUS_TRACE_LEAF Point3 sample(float s, Index &i) const {
    if (s <= 0)
      return points.front();
    if (s >= total())
      return points.back();
    // The position and the two tangent samples often share a segment.
    // Match upper_bound's half-open interval, including at exact vertices.
    if (s < lengths[i - 1] || s >= lengths[i]) {
      const auto it = std::upper_bound(lengths.begin(), lengths.end(), s);
      i = static_cast<Index>(it - lengths.begin());
    }
    const float t = (s - lengths[i - 1]) / (lengths[i] - lengths[i - 1]);
    return points[i - 1] + (points[i] - points[i - 1]) * t;
  }
  Point3 sample(float s) const {
    Index i = 1;
    return sample(s, i);
  }
  Point3 tangent(float s) const {
    return normalized(sample(s + 0.75f) - sample(s - 0.75f), {0, 0, 1});
  }
  Mat4 pose(float s, float sidestep = 0, Index *last = nullptr) const {
    // A stored segment is a hint only. Check its range after a lane change
    // and re-test the interval even when the position did not advance.
    Index i = last && *last && *last < lengths.size() ? *last : 1;
    const auto at = sample(s, i);
    if (last)
      *last = i;
    const auto ahead = sample(s + .75f, i);
    const auto behind = sample(s - .75f, i);
    auto forward = normalized(ahead - behind, {0, 0, 1});
    auto right = normalized(cross({0, 1, 0}, forward), {1, 0, 0});
    auto up = normalized(cross(forward, right), {0, 1, 0});
    const auto position = at + right * (lateral + sidestep);
    return {{right.x, right.y, right.z, 0, up.x, up.y, up.z, 0, forward.x,
             forward.y, forward.z, 0, position.x, position.y, position.z, 1}};
  }
};

std::optional<Lane> make_lane(const Path &p, Point3 origin, Key key,
                              const LaneSettings *settings) {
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
  if (settings) {
    lane.settings = settings;
    if (settings->closed)
      return {};
    if (settings->speed > 0)
      limit = static_cast<float>(settings->speed) / 3.6f;
    if (settings->priority >= 0)
      lane.priority = static_cast<float>(settings->priority);
  }
  lane.points.reserve(p.points.size());
  lane.lengths.reserve(p.points.size());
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
    lane.include(q);
    lane.lengths.push_back(distance);
  }
  if (lane.points.size() < 2)
    return {};
  lane.distance = distance;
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
  std::map<LaneId, LaneSettings> settings;
  bool linked = false;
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
  bool regular_axes() const {
    return std::abs(dot(forward, right)) < .2f &&
           dot(forward, forward) > .99f && dot(right, right) > .99f;
  }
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

// A distant service can still be the leader along a civilian's tangent.
// Keep an unbounded strip for that query and a separate contact radius.
struct ServiceBound {
  float x, z, contact_sq, strip;
  explicit ServiceBound(const Body &part) : x(part.centre.x), z(part.centre.z) {
    const float reach = part.half_length + part.half_width;
    // At least one regular axis sees half the horizontal separation.
    // A civilian projects under 4 m on that axis. Include 5 cm of contact
    // clearance, 3 m of motion and the parallel bus merge test (4 m aside).
    const float radius = 2 * (reach + 6);
    contact_sq = part.regular_axes() ? radius * radius
                                     : std::numeric_limits<float>::infinity();
    // A car is 0.9 m from its centreline to its side. Priority warnings
    // add 1.5 m. Leave room for rounded projections of rotated axes.
    strip = reach * 1.001f + 3;
  }
};

struct Moving {
  Agent agent;
  Driver driver;
  Index lane{};
  Index segment{1};
  float progress{}, factor{1}, sidestep{}, stalled{}, yield_step{};
  float endpoint_wait{};
  Index blocker = no_actor;
  Id blocking_id{};
  float blocked_seconds{};
  // Population indices can change between slices. Only the selected car
  // ignores this one body, and only until the pair separates.
  Id pass_target{}, failed_target{};
  float pass_remaining{};
  bool pass_contact{};
  // The short preview is scanned repeatedly. Most ticks retire no lanes.
  std::vector<Index> route;

  void locate(const Lane &current, const Mat4 &pose) {
    agent.object_id = current.owner;
    agent.path = current.path;
    agent.blinker = current.blinker;
    agent.transform = pose;
    agent.stopped = agent.speed < 0.05f;
  }
  void locate(const Lane &current) {
    locate(current, current.pose(progress, sidestep, &segment));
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
  TrafficModel model = TrafficModel::Vanilla;
  bool seamless_spawning = false;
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
  std::vector<std::uint8_t> signal_routes;
  bool occupancy_current{};
  std::vector<Index> refreshed_lanes;
  std::vector<Body> bodies, service_bodies;
  std::vector<ServiceBound> service_bounds;
  std::vector<Index> close_services;
  static constexpr float traffic_cell = 16.f;
  // Each actor occupies one cell and can enter one more during a slice.
  // A bounded table avoids allocating or hashing nodes for empty grid probes.
  struct Cell {
    std::uint64_t key{};
    Index list{};
  };
  std::vector<Cell> grid;
  std::vector<std::vector<Index>> occupants;
  Index occupied{};
  unsigned hash_shift{};
  std::vector<Index> actor_cells;
  std::vector<Index> nearby;
  struct Neighbours {
    double limit{};
    std::vector<Index> actors;
  };
  std::vector<Neighbours> neighbours;
  double travel_bound{};
  float slice_motion{};

  OPENBUS_TRACE_LEAF Index find_cell(std::uint64_t key) const {
    auto at = static_cast<Index>((key * 0x9e3779b97f4a7c15ull) >> hash_shift);
    while (grid[at].list && grid[at].key != key)
      at = (at + 1) & (grid.size() - 1);
    return at;
  }
  void enter(Index actor, Index at) {
    auto &cell = grid[at];
    if (!cell.list) {
      cell.key = traffic_key(bodies[actor].centre);
      cell.list = ++occupied;
      if (cell.list > occupants.size())
        occupants.emplace_back();
      occupants[cell.list - 1].clear();
    }
    occupants[cell.list - 1].push_back(actor);
    actor_cells[actor] = at;
  }

  OPENBUS_TRACE_LEAF static int traffic_bucket(float coordinate) {
    return int(std::floor(coordinate / traffic_cell));
  }
  OPENBUS_TRACE_LEAF static std::uint64_t traffic_key(Point3 point) {
    return bucket(traffic_bucket(point.x), traffic_bucket(point.z));
  }
  void index_approaches(Index actor, std::vector<Index> &lanes) {
    const auto &move = population[actor];
    signal_routes[actor] = 0;
    const auto add = [&](Index lane, float offset) {
      // Crossing edges are reciprocal. Adaptive followers additionally
      // need the actual occupants of non-crossing lanes around bends.
      const bool occupant = model == TrafficModel::Adaptive &&
                            move.agent.kind == 0 && move.lane == lane;
      if ((!occupant && graph[lane].crossings.empty()) ||
          std::ranges::contains(lanes, lane))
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
      if (distance > 65)
        break;
      if (graph[next].signal >= 0) {
        signal_routes[actor] = 1;
        if (red(graph[next]))
          break;
      }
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
    // The network can contain tens of thousands of unoccupied lanes.
    // Clear only previous memberships, including actors since removed.
    for (const auto &lanes : memberships)
      for (auto lane : lanes)
        approaches[lane].clear();
    approaches.resize(graph.size());
    memberships.resize(population.size());
    signal_routes.resize(population.size());
    for (Index i = 0; i < population.size(); ++i) {
      memberships[i].clear();
      index_approaches(i, memberships[i]);
    }
  }
  void prepare_bodies(bool reuse = false) {
    const auto slots = std::bit_ceil(std::max<Index>(8, 4 * population.size()));
    grid.assign(slots, {});
    hash_shift = 64u - static_cast<unsigned>(std::countr_zero(slots));
    occupied = 0;
    actor_cells.resize(population.size());
    if (!reuse) {
      bodies.clear();
      bodies.reserve(population.size());
      for (const auto &move : population)
        bodies.emplace_back(move.agent);
    }
    // Even when bodies are current, rebuild cells in population order. A
    // car that changed cells last tick may have a lower index than its peers.
    for (Index i = 0; i < bodies.size(); ++i)
      enter(i, find_cell(traffic_key(bodies[i].centre)));
    service_bodies.clear();
    for (const auto &other : scheduled)
      service_bodies.emplace_back(other);
    for (const auto &other : rail)
      service_bodies.emplace_back(other);
    service_bounds.clear();
    for (const auto &body : service_bodies)
      service_bounds.emplace_back(body);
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
    // Every committed move already refreshed its body and approach offsets.
    // Only a controlled route can change eligibility as the clock advances.
    if (occupancy_current) {
      occupancy_current = false;
      for (Index i = 0; i < signal_routes.size(); ++i)
        if (signal_routes[i])
          refresh_approaches(i);
      prepare_bodies(true);
      return;
    }
    // Membership, lane repair or a teleport invalidates every stored index.
    travel_bound = 0;
    neighbours.resize(population.size());
    for (auto &list : neighbours)
      list.limit = 0;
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
    const auto key = traffic_key(bodies[actor].centre);
    const auto &old = grid[actor_cells[actor]];
    if (key == old.key)
      return;
    std::erase(occupants[old.list - 1], actor);
    enter(actor, find_cell(key));
  }

  // Keep the original cell and insertion order for the first colliding
  // footprint. Obstacle decisions sort only candidates inside their horizon.
  template <class Test>
  bool any_candidate(Point3 centre, float radius, Test &&test) const {
    if (!(radius <= 64.f)) {
      for (Index i = 0; i < population.size(); ++i)
        if (test(i))
          return true;
      return false;
    }
    const int left = traffic_bucket(centre.x - radius);
    const int right = traffic_bucket(centre.x + radius);
    const int last = traffic_bucket(centre.z + radius);
    for (int z = traffic_bucket(centre.z - radius); z <= last; ++z)
      for (int x = left; x <= right; ++x)
        if (const auto list = grid[find_cell(bucket(x, z))].list)
          for (const auto actor : occupants[list - 1])
            if (test(actor))
              return true;
    return false;
  }

  bool overlaps_population(const Body &probe, float clearance,
                           bool tight = false) const {
    const auto hit = [&](const Body &body) {
      return probe.overlaps(body, clearance);
    };
    // Projecting a horizontal offset onto two nearly perpendicular unit
    // axes gives at least half its length on one of them. A civilian fits
    // within 4 m of its centre on any axis (the largest is 4.35 by 1.8).
    // Unusual external poses and large queries retain the complete scan.
    // The Gram matrix of regular axes has minimum eigenvalue above .79.
    // One projection exceeds .62 of horizontal separation. Round up.
    const float radius = (tight ? 1.65f : 2.f) * (std::abs(probe.half_length) +
                                                  std::abs(probe.half_width) +
                                                  4 + std::max(0.f, clearance));
    if (radius <= 64 && valid(probe.centre) && std::isfinite(clearance) &&
        probe.regular_axes())
      return any_candidate(probe.centre, radius,
                           [&](Index i) { return hit(bodies[i]); });
    return std::ranges::any_of(bodies, hit);
  }

  // Bound relative motion by twice the sum of the longest movement in
  // each slice. Include earlier actors in this slice before testing reuse.
  // The exact radius and all obstacle rules still run in population order.
  std::span<const Index> candidates(Index actor, float horizon) {
    auto &list = neighbours[actor];
    if (horizon + 2 * (travel_bound + slice_motion) < list.limit)
      return list.actors;
    // Offset list refreshes between actors moving at the same speed.
    const float slack = 4.f + .5f * static_cast<float>(actor % 13);
    const float radius =
        horizon < 60 ? std::min(64.f, horizon + slack) : horizon;
    const auto centre = bodies[actor].centre;
    nearby.clear();
    any_candidate(centre, radius, [&](Index i) {
      const auto delta = bodies[i].centre - centre;
      if (i != actor && dot(delta, delta) < radius * radius)
        nearby.push_back(i);
      return false;
    });
    if (nearby.size() > 1)
      std::ranges::sort(nearby);
    // Never store a quadratic number of neighbours in a dense population.
    if (nearby.size() > 128 || radius == horizon)
      return nearby;
    list.actors.assign(nearby.begin(), nearby.end());
    list.limit = 2 * travel_bound + radius - .25;
    return list.actors;
  }

  explicit Data(Id seed) : random(seed) {}
  float unit() { return float(random() & 0xffffffu) / 16777216.0f; }

  void publish(bool advance = false) {
    if (advance)
      previous_agents.swap(public_agents);
    else
      occupancy_current = false;
    public_agents.clear();
    public_agents.reserve(population.size());
    for (auto &move : population)
      public_agents.push_back(move.agent);
    // Replenishment and tile changes publish membership without advancing
    // surviving actors. Retain their preceding motion snapshot.
  }

  // Geometry and junction crossings are entirely tile-local. Keep them
  // across streaming changes, but rebuild connections between lane endpoints.
  // Both graphs are ordered by (tile, authored path, direction).
  void append_chunk(Index tile, Chunk &chunk) {
    std::map<Id, std::vector<Index>> junctions;
    for (Index i = 0; i < chunk.paths.size(); ++i) {
      const auto &p = chunk.paths[i];
      if (p.kind != 0 && p.kind != 1)
        continue;
      for (int direction = 0; direction < 2; ++direction) {
        if (p.direction != 2 && p.direction != direction)
          continue;
        const LaneSettings *settings = nullptr;
        if (p.kind == 0 && !chunk.settings.empty()) {
          auto it =
              chunk.settings.find({tile, p.object_id, p.index, direction != 0});
          if (it != chunk.settings.end())
            settings = &it->second;
        }
        auto lane =
            make_lane(p, chunk.origin, {tile, i, direction != 0}, settings);
        if (!lane)
          continue;
        const auto index = graph.size();
        graph.push_back(std::move(*lane));
        if (graph.back().junction) {
          auto &paths = junctions[graph.back().owner];
          for (auto j : paths)
            connect_crossing(graph, j, index);
          paths.push_back(index);
        }
      }
    }
    std::vector<Path>().swap(chunk.paths);
    chunk.linked = true;
  }

  std::vector<Index> rebuild_lanes() {
    groups.clear();
    auto old = std::move(graph);
    graph.clear();
    auto capacity = old.size();
    for (const auto &[tile, chunk] : tiles)
      capacity += chunk.paths.size() * 2;
    graph.reserve(capacity);
    std::vector<Index> remap(old.size(), no_lane);
    Index read = 0;
    for (auto &[tile, chunk] : tiles) {
      for (const auto &group : chunk.signals)
        groups.emplace(group.object_id, group);
      while (read < old.size() && std::get<0>(old[read].key) < tile)
        ++read;
      const auto begin = read, first = graph.size();
      while (read < old.size() && std::get<0>(old[read].key) == tile)
        ++read;
      if (!chunk.linked) {
        append_chunk(tile, chunk);
        // Replacing an edited tile can add or remove paths and directions.
        // Keep agents only on exact keys, as for an ordinary reconnect.
        auto next = first;
        for (auto i = begin; i < read; ++i) {
          while (next < graph.size() && graph[next].key < old[i].key)
            ++next;
          if (next < graph.size() && graph[next].key == old[i].key)
            remap[i] = next;
        }
        continue;
      }
      for (auto i = begin; i < read; ++i) {
        remap[i] = graph.size();
        auto &lane = graph.emplace_back(std::move(old[i]));
        lane.unlink();
        for (auto &crossing : lane.crossings)
          crossing.lane = first + (crossing.lane - begin);
      }
    }
    return remap;
  }

  void connect() {
    if (!dirty)
      return;
    dirty = false;
    stats = {};
    const auto remap = rebuild_lanes();
    stats.lanes = graph.size();
    stats.signals = groups.size();

    // Traverse each cell in graph order. The seeded turn choice depends on
    // neighbour order, so insert in reverse and keep the dz/dx traversal.
    struct Head {
      std::uint64_t key{};
      Index first = no_lane;
    };
    std::vector<Head> starts(
        std::bit_ceil(std::max<Index>(2, graph.size() * 2)));
    const auto shift = 64 - std::countr_zero(starts.size());
    const auto head = [&](std::uint64_t key) -> Head & {
      auto i = static_cast<Index>((key * 0x9e3779b97f4a7c15ull) >> shift);
      while (starts[i].first != no_lane && starts[i].key != key)
        i = (i + 1) & (starts.size() - 1);
      return starts[i];
    };
    std::vector<Index> following(graph.size());
    for (auto i = graph.size(); i-- != 0;) {
      const auto a = graph[i].points.front();
      const auto key = bucket(cell(a.x), cell(a.z));
      auto &entry = head(key);
      following[i] = entry.first;
      entry = {key, i};
    }
    std::vector<bool> incoming(graph.size(), false);
    for (auto &from : graph) {
      auto end = from.points.back();
      const auto tangent = from.tangent(from.total());
      for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
          const auto &entry = head(bucket(cell(end.x) + dx, cell(end.z) + dz));
          for (auto i = entry.first; i != no_lane; i = following[i]) {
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
            const auto &entry =
                head(bucket(cell(end.x) + dx, cell(end.z) + dz));
            for (auto i = entry.first; i != no_lane; i = following[i]) {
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
          from.distance += length(point - end);
          from.lengths.push_back(from.distance);
          from.points.push_back(point);
          from.include(point);
          from.seam = true;
          from.next.push_back(next);
          incoming[next] = true;
          ++stats.connections;
        }
      }
      // Filter only after seam repair. An unavailable chosen exit must
      // never cause a prohibited alternative to be chosen as a fallback.
      if (from.settings && !from.settings->exits.empty()) {
        const auto &allowed = from.settings->exits;
        stats.connections -= std::erase_if(from.next, [&](Index n) {
          return std::find(allowed.begin(), allowed.end(), graph[n].id()) ==
                 allowed.end();
        });
      }
      if (from.next.empty())
        ++stats.exits;
    }
    if (std::ranges::any_of(graph, [](const auto &l) {
          return l.settings && !l.settings->exits.empty();
        })) {
      std::fill(incoming.begin(), incoming.end(), false);
      for (const auto &l : graph)
        for (auto n : l.next)
          incoming[n] = true;
    }
    stats.sources =
        static_cast<Index>(std::count(incoming.begin(), incoming.end(), false));
    std::erase_if(population, [&](Moving &move) {
      move.lane = remap[move.lane];
      if (move.lane == no_lane)
        return true;
      Index retained = 0;
      auto previous = move.lane;
      for (auto &next : move.route) {
        next = remap[next];
        const auto &choices = graph[previous].next;
        if (next == no_lane || graph[next].density <= 0 ||
            std::ranges::find(choices, next) == choices.end())
          break;
        previous = next;
        ++retained;
      }
      move.route.resize(retained);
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
      const bool seamless = seamless_spawning && kind == 0;
      next.agent.speed = lane.speed * next.factor * (seamless ? 1.f : .65f);
      next.locate(lane);
      const Body body(next.agent);
      if (length(body.centre - centre) < std::min(10.0f, radius * 0.25f))
        continue;
      if (seamless) {
        // Use the outer population band and avoid the nearby forward cone.
        const auto delta = body.centre - centre;
        const float distance = length(delta);
        if (distance < std::min(radius * .9f, std::max(80.f, radius * .65f)) ||
            (bus && distance < radius * .9f &&
             dot(delta, bus->forward) > distance * .5f))
          continue;
        // Reserve stopping space on the current lane before accepting a moving
        // spawn.
        if (lane.total() - next.progress < next.agent.speed * 2.f)
          continue;
      }
      auto spawn_envelope = body;
      if (seamless)
        spawn_envelope.half_length += 3.f + next.agent.speed * 2.f;
      if ((bus && spawn_envelope.overlaps(*bus, 2)) ||
          trailer_overlap(spawn_envelope, 2))
        continue;
      if (std::any_of(scheduled.begin(), scheduled.end(),
                      [&](const Agent &other) {
                        return spawn_envelope.overlaps(Body(other), 2);
                      }))
        continue;
      if (std::any_of(rail.begin(), rail.end(), [&](const Agent &other) {
            return spawn_envelope.overlaps(Body(other), 2);
          }))
        continue;
      bool clear = true;
      for (auto &other : population) {
        const Body occupied(other.agent);
        // Predict a short moving envelope in both directions, including
        // followers.
        const float approach =
            seamless && other.agent.kind == 0
                ? 3.f + 2.f * std::max(next.agent.speed, other.agent.speed)
                : 0.f;
        auto reserved = body;
        reserved.half_length += approach;
        if (reserved.overlaps(occupied, kind == 0 ? 2.5f : 0.6f)) {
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

  // Visit in route order. A signal or the end of the route shortens the
  // preview. A rejected pose invalidates the entire clearance test, even
  // when several earlier samples were clear.
  template <class Accept>
  Index visit_preview(const Moving &move, Index count, float spacing,
                      Accept accept) const {
    // The current pose is already published, including any sidestep.
    if (!count || !accept(0, move.agent.transform))
      return 0;
    float position = move.progress;
    Index lane = move.lane, branch = 0, segment = move.segment;
    for (Index i = 1; i < count; ++i) {
      position += spacing;
      while (position > graph[lane].total()) {
        if (branch >= move.route.size())
          return i;
        const auto next = move.route[branch++];
        if (red(graph[next]))
          return i;
        position -= graph[lane].total();
        lane = next;
        segment = 1;
      }
      if (!accept(i, graph[lane].pose(position, move.sidestep, &segment)))
        return 0;
    }
    return count;
  }

  bool clear_preview(const Moving &move, const Body &target, Index samples,
                     Index required, float spacing, float padding) const {
    const auto clear = [&](Index, const Mat4 &pose) {
      return !Body(pose, move.agent.length, move.agent.width)
                  .overlaps(target, padding);
    };
    return visit_preview(move, samples, spacing, clear) >= required;
  }

  // Cars yielding at a crossing stop before the swept area of the
  // conflicting path. Waiting until the other car is directly ahead can
  // strand two front bumpers inside each other's intended turning arcs.
  float crossing_room(const Moving &move, Index &blocker, Index ignored) const {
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
          if (other.agent.kind != other_lane.kind || other.lane == move.lane ||
              candidate.actor == ignored)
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

  // Resolve the stable ID once per slice. Expire unused passes, but keep
  // checking the actual footprints until an overlapping pair separates.
  Index passing_target(Moving &move, const Body &body, float dt) const {
    if (!move.pass_target)
      return no_actor;
    const auto target =
        std::ranges::find(population, move.pass_target,
                          [](const Moving &m) { return m.agent.id; });
    if (target != population.end()) {
      const auto index = static_cast<Index>(target - population.begin());
      move.pass_remaining -= dt;
      if (body.overlaps(bodies[index], .1f)) {
        move.pass_contact = true;
        return index;
      }
      if (!move.pass_contact) {
        if (move.pass_remaining > 0)
          return index;
        move.failed_target = move.pass_target;
      }
    }
    move.pass_target = 0;
    return no_actor;
  }

  bool update(Moving &move, float dt) {
    const auto actor = static_cast<Index>(&move - population.data());
    plan(move);
    const auto &lane = graph[move.lane];
    auto &agent = move.agent;
    const bool car = agent.kind == 0;
    const bool adaptive = car && model == TrafficModel::Adaptive;
    const float brake = car ? 3.5f : 2.5f, accelerate = car ? 2.1f : 1.5f;
    const auto &body = bodies[actor];
    float desired = lane.speed * move.factor;
    move.blocker = no_actor;
    const Index ignored = passing_target(move, body, dt);
    float room = car ? crossing_room(move, move.blocker, ignored)
                     : std::numeric_limits<float>::infinity();
    float leader_speed = 0, stop_room = room;
    // Remember only the obstacle that actually limits forward motion.
    // Signals, pedestrians and externally controlled vehicles terminate
    // the wait chain because they are not eligible for civilian recovery.
    const auto constrain = [&](float limit, Index blocker = no_actor,
                               float speed = 0) {
      if (adaptive && speed <= 0)
        stop_room = std::min(stop_room, limit);
      if (limit < room || (limit == room && blocker == no_actor)) {
        room = limit;
        move.blocker = blocker;
        leader_speed = speed;
      }
    };
    // Measure bumper distance along the chosen route. A bend can hide the
    // leading car from the local tangent test, and a different branch can
    // be close in space without belonging to our queue.
    const auto follow_lane = [&](Index path, float start) {
      for (const auto &entry : approaches[path]) {
        const auto &other = population[entry.actor];
        if (entry.actor == actor || other.lane != path || !other.agent.id ||
            other.agent.kind != 0 || entry.actor == ignored)
          continue;
        const float separation = start + other.progress;
        if (separation <= 0 || separation > 65)
          continue;
        const float gap =
            separation - body.half_length - bodies[entry.actor].half_length;
        constrain(gap - 1.3f, entry.actor, other.agent.speed);
      }
    };
    if (adaptive)
      follow_lane(move.lane, -move.progress);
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
      if (adaptive && distance <= 65)
        follow_lane(i, distance);
      const float speed = next.speed * move.factor;
      const float approach_brake = adaptive ? 2.f : brake;
      desired = std::min(
          desired, std::sqrt(speed * speed + 2 * approach_brake * distance));
      distance += next.total();
      if (distance > 65)
        break;
    }
    float avoid = 0, nearest = 1.4f;
    bool passing = false;
    auto obstacle = [&](const Body &target, const Moving *other,
                        bool player = false, bool scheduled_bus = false,
                        float external_speed = 0) {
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
          if (clear_preview(move, target, 17, 3, .25f, .04f))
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
          if (clear_preview(move, target, 17, 12, .5f, .04f))
            return;
        }
        if (car && !other && gap < 1.5f &&
            dot(target.forward, body.forward) < -.5f) {
          // Opposing vehicles on a bend can project onto each
          // other's tangent even though the lanes clear both
          // bodies. Check the actual arc before holding a car
          // inside the crossing. The final SAT still applies.
          if (clear_preview(move, target, 25, 3, .5f, .08f))
            return;
        }
        // A stopped car on a curved junction can appear to overlap a
        // neighbour in the tangent frame even though its chosen lane
        // curves clear. Recover without removing either vehicle.
        if (car && move.stalled > 2 && gap < 1.5f &&
            ((other && other->agent.speed < .1f) ||
             (player && std::abs(bus_speed) < .1f))) {
          if (clear_preview(move, target, 25, 6, .5f, .08f))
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
        float ahead = 0;
        if (adaptive && (!other || other->agent.kind == 0)) {
          const float alignment = dot(body.forward, target.forward);
          if (alignment > .7f)
            ahead = std::max(
                0.f, alignment * (other ? other->agent.speed : external_speed));
        }
        constrain(gap - (car ? 1.3f : 0.3f),
                  other && other->agent.kind == 0
                      ? static_cast<Index>(other - population.data())
                      : no_actor,
                  ahead);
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
      obstacle(part, nullptr, player, source != BusPart::player, part_speed);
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
          const float lookahead = std::clamp(
              1 + agent.speed * agent.speed / (2 * brake), 1.5f, 8.f);
          const auto clear = [&](Index j, const Mat4 &pose) {
            if (!j)
              return true;
            const Body next(pose, agent.length, agent.width);
            if (side * dot(next.forward, part.right) >= -.08f)
              return true;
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
              return true;
            constrain(travel - .65f);
            return false;
          };
          visit_preview(move, 1 + Index(2 * lookahead), .5f, clear);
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
    close_services.clear();
    for (Index i = 0; i < service_bounds.size(); ++i) {
      const auto &bound = service_bounds[i];
      const float dx = bound.x - body.centre.x, dz = bound.z - body.centre.z;
      if (dx * dx + dz * dz <= bound.contact_sq)
        close_services.push_back(i);
      else if (std::abs(dx * body.right.x + dz * body.right.z) > bound.strip)
        continue;
      if (i < scheduled.size())
        bus_section(service_bodies[i], scheduled[i].speed, BusPart::service);
      else
        obstacle(service_bodies[i], nullptr);
    }
    const float horizon = 14 + agent.speed * agent.speed / (2 * brake);
    bool close = false;
    for (auto i : candidates(actor, horizon)) {
      const auto delta = bodies[i].centre - body.centre;
      const float distance_sq = dot(delta, delta);
      if (distance_sq < horizon * horizon) {
        close |= distance_sq <= 100;
        if (i != ignored)
          obstacle(bodies[i], &population[i]);
      }
    }

    // A green signal does not guarantee space beyond the junction. If the
    // tail of a queue would leave this car across a conflicting path, wait
    // outside the swept area. Cars already inside continue to clear it.
    if (adaptive && leader_speed < .8f && room > 0 && room <= 65) {
      const auto keep_clear = [&](const Lane &path, float start) {
        for (const auto &crossing : path.crossings) {
          const float centre = start + crossing.here;
          const float entry = centre - crossing.clearance;
          if (entry >= 0 && entry < room && room < centre + crossing.clearance)
            constrain(entry, move.blocker);
        }
      };
      keep_clear(lane, -move.progress);
      float start = lane.total() - move.progress;
      for (const auto next : move.route) {
        if (start > room)
          break;
        keep_clear(graph[next], start);
        start += graph[next].total();
      }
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
    Motion motion;
    if (adaptive) {
      motion = move.driver.advance(agent.speed,
                                   {desired, room, leader_speed, stop_room},
                                   move.factor, dt);
    } else {
      desired = std::min(desired, std::sqrt(2 * brake * room));
      motion.speed =
          std::clamp(desired, std::max(0.0f, agent.speed - brake * dt),
                     agent.speed + accelerate * dt);
      motion.distance = std::min(room, .5f * (motion.speed + agent.speed) * dt);
    }
    const auto [speed, travel] = motion;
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
    // A stopped actor may still sidestep. Only an identical sample can
    // reuse its last pose and footprint. Recheck contact in either case.
    const bool unchanged = index == move.lane && progress == move.progress &&
                           offset == move.sidestep;
    const auto pose = unchanged
                          ? agent.transform
                          : graph[index].pose(progress, offset, &move.segment);
    const Body next = unchanged ? body : Body(pose, agent.length, agent.width);
    bool blocked = next.overlaps(*bus, 0.05f) || trailer_overlap(next, .05f);
    const auto movement = next.centre - body.centre;
    const bool short_step = dot(movement, movement) <= 9;
    if (!blocked && !service_bodies.empty()) {
      // Long steps across a lane seam can leave the initial neighbourhood.
      if (short_step)
        blocked = std::ranges::any_of(close_services, [&](Index i) {
          return next.overlaps(service_bodies[i], .05f);
        });
      else
        blocked = std::ranges::any_of(service_bodies, [&](const Body &other) {
          return next.overlaps(other, .05f);
        });
    }
    if (blocked)
      move.blocker = no_actor;
    // No other actor moves between our two queries. The first covers at
    // least 14 m. An empty 10 m neighbourhood also clears the 6 m contact
    // query after a step of at most 3 m, with a metre to spare for rounding.
    else if (close || !short_step)
      blocked = any_candidate(next.centre, 6.f, [&](Index i) {
        const auto delta = next.centre - bodies[i].centre;
        if (i == actor || i == ignored || dot(delta, delta) > 36 ||
            !next.overlaps(bodies[i], 0.03f))
          return false;
        move.blocker = population[i].agent.kind == 0 ? i : no_actor;
        return true;
      });
    if (!blocked) {
      if (consumed)
        move.route.erase(move.route.begin(),
                         move.route.begin() +
                             static_cast<std::ptrdiff_t>(consumed));
      move.sidestep = offset;
      move.progress = progress;
      move.lane = index;
    }
    agent.speed = blocked || travel >= room ? 0 : speed;
    if (adaptive) {
      agent.braking = blocked || move.driver.brake_lights();
      if (blocked || retreat)
        move.driver = {};
    }
    move.stalled = agent.speed < .05f ? move.stalled + dt : 0;
    const Id blocking_id = move.blocker < population.size() && move.stalled > 0
                               ? population[move.blocker].agent.id
                               : 0;
    move.blocked_seconds = blocking_id && blocking_id == move.blocking_id
                               ? move.blocked_seconds + dt
                               : 0;
    move.blocking_id = blocking_id;
    if (blocking_id != move.failed_target)
      move.failed_target = 0;
    if (blocked)
      agent.stopped = true;
    else {
      // Publish exactly the pose and footprint that passed collision
      // testing. Blocked actors keep both of their previous values.
      move.locate(graph[index], pose);
      bodies[actor] = next;
      const float direction =
          car && dot(movement, agent.transform.vector({0, 0, 1})) < 0 ? -1.f
                                                                      : 1.f;
      const float moved = length(movement);
      slice_motion = std::max(slice_motion, moved);
      agent.travelled += direction * moved;
    }
    if (car) {
      // Anticipate authored turn markers before entering the junction.
      const auto &lane = graph[move.lane];
      float ahead = lane.total() - move.progress;
      agent.blinker = lane.blinker;
      // The pose stores the same 3D tangent, including its grade. Body's
      // horizontal direction would change the threshold on sloped lanes.
      const auto forward = agent.transform.vector({0, 0, 1});
      for (auto next_lane : move.route) {
        if (agent.blinker || ahead > 25)
          break;
        const auto &next_path = graph[next_lane];
        agent.blinker = next_path.blinker;
        if (agent.blinker)
          break;
        const auto turn =
            next_path.tangent(std::min(next_path.total(), 25.f - ahead));
        const float side = forward.z * turn.x - forward.x * turn.z;
        if (std::abs(side) > .45f)
          agent.blinker = side < 0 ? 1 : 2;
        ahead += next_path.total();
      }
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
    Index selected = no_actor;
    // A pass can run into a second stationary car. Only a fresh closed
    // wait involving the attempted car qualifies for last-resort removal.
    const auto priority = [](const Moving &car) {
      return std::tuple{car.pass_target || car.failed_target,
                        car.blocked_seconds,
                        std::numeric_limits<Id>::max() - car.agent.id};
    };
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
              if (selected == no_actor ||
                  priority(population[member]) > priority(population[selected]))
                selected = member;
              member = population[member].blocker;
            } while (member != actor);
          }
          break;
        }
        deadlock_marks[actor] = start;
        actor = move.blocker;
      }
    }
    if (selected == no_actor)
      return;
    recovery_cooldown = deadlock_wait;
    auto &move = population[selected];
    if (move.pass_target || move.failed_target) {
      log::write(log::Level::Warn, "traffic",
                 "Pass failed in cyclic wait, retiring car " +
                     std::to_string(move.agent.id));
      move.agent.id = 0;
    } else {
      move.pass_target = move.blocking_id;
      move.pass_remaining = deadlock_wait;
      move.pass_contact = false;
      move.blocked_seconds = 0;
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
    const auto overlaps = [&](const Body &actor) {
      return bus->overlaps(actor) || trailer_overlap(actor, 0);
    };
    if (!occupancy_current || overlaps_population(*bus, 0) ||
        std::ranges::any_of(trailer_boxes, [&](const Body &trailer) {
          return overlaps_population(trailer, 0);
        })) {
      occupancy_current = false;
      std::erase_if(population,
                    [&](const Moving &m) { return overlaps(Body(m.agent)); });
    }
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
      slice_motion = 0;
      for (Index actor = 0; actor < population.size(); ++actor) {
        auto &move = population[actor];
        if (!update(move, dt))
          move.agent.id = 0;
        refresh_occupancy(actor);
      }
      travel_bound += slice_motion;
      recover_deadlock(dt);
      const auto removed = std::erase_if(
          population, [](const Moving &move) { return move.agent.id == 0; });
      occupancy_current = removed == 0;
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
  data->tiles.insert_or_assign(
      tile.index,
      Chunk{tile_origin, tile.paths, tile.signals, tile.lane_settings});
  data->dirty = true;
}
void Traffic::remove(Index tile_index) {
  if (data->tiles.erase(tile_index))
    data->dirty = true;
}
void Traffic::connect() { data->connect(); }
TrafficStats Traffic::stats() const { return data->stats; }
std::vector<MotorLane> Traffic::motor_lanes() const {
  std::vector<MotorLane> result;
  for (const auto &lane : data->graph)
    if (lane.kind == 0) {
      auto &item = result.emplace_back();
      item.id = lane.id();
      item.points = lane.points;
      item.speed = lane.speed_limit * 3.6f;
      item.priority = lane.priority;
      item.density = lane.density;
      for (auto n : lane.next)
        item.exits.push_back(data->graph[n].id());
    }
  return result;
}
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
void Traffic::set_model(TrafficModel model) {
  if (data->model == model)
    return;
  data->model = model;
  for (auto &move : data->population) {
    move.driver = {};
    move.agent.braking = false;
  }
  data->publish();
}
void Traffic::set_seamless_spawning(bool enabled) {
  data->seamless_spawning = enabled;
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
          platform::FrameThread placement;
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
bool Traffic::overlaps_population(const Agent &agent, float clearance,
                                  bool tight) const {
  const Body probe(agent);
  // Between completed slices we already own every oriented footprint.
  // A tile change, spawn or removal may publish a different population.
  if (data->occupancy_current)
    return data->overlaps_population(probe, clearance, tight);
  return std::ranges::any_of(data->public_agents, [&](const Agent &other) {
    return probe.overlaps(Body(other), clearance);
  });
}
Index Traffic::preview(Id id, std::span<Mat4> poses, float spacing) const {
  if (!(spacing > 0 && std::isfinite(spacing)))
    throw std::invalid_argument("invalid preview spacing");
  for (const auto &move : data->population)
    if (move.agent.id == id)
      return data->visit_preview(move, poses.size(), spacing,
                                 [&](Index i, const Mat4 &pose) {
                                   poses[i] = pose;
                                   return true;
                                 });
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
