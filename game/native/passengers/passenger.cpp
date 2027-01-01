#include "passenger.hpp"
#include "platform.hpp"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <numbers>
#include <numeric>
#include <queue>
#include <stdexcept>

namespace openbus::passengers {

unsigned demand(unsigned base, int percent, float map_factor,
                float short_time) {
  if (percent <= 0 || !std::isfinite(map_factor) ||
      !std::isfinite(short_time) || map_factor <= 0 || short_time <= 0)
    return 0;
  const double count = static_cast<double>(base) * std::min(percent, 500) /
                       100 * map_factor * std::min(short_time, 1.f);
  if (count >= std::numeric_limits<unsigned>::max())
    return std::numeric_limits<unsigned>::max();
  // Delphi Round uses ties to even. Do not rely on the embedding
  // application's current floating point rounding mode.
  const auto lower = static_cast<unsigned>(count);
  const auto remainder = count - lower;
  return lower + (remainder > .5 || (remainder == .5 && (lower & 1u)));
}

namespace {

constexpr float tau = 2 * std::numbers::pi_v<float>;
constexpr float interval = 0.72f;
constexpr float infinity = std::numeric_limits<float>::infinity();

struct Edge {
  std::size_t point, link;
};

struct Route {
  float length = infinity;
  std::size_t via = none, link = none;
};

// Multi-source shortest paths. Walking toward an exit searches the
// reversed graph, so the predecessor chain follows the legal travel
// direction even on the upper deck's separate up and down stairs.
struct Network {
  std::vector<std::vector<Edge>> forward, reverse;
  std::vector<float> costs;

  explicit Network(const Layout &l)
      : forward(l.points.size()), reverse(l.points.size()) {
    for (std::size_t i = 0; i < l.links.size(); ++i) {
      const auto &link = l.links[i];
      const auto a = link.from, b = link.to;
      forward[a].push_back({b, i});
      reverse[b].push_back({a, i});
      if (!link.one_way) {
        forward[b].push_back({a, i});
        reverse[a].push_back({b, i});
      }
      costs.push_back(link.distance +
                      0.4f * std::abs(l.points[a].y - l.points[b].y));
    }
  }

  std::vector<Route> routes(const std::vector<std::size_t> &doors,
                            bool leaving) const {
    const auto &adjacency = leaving ? reverse : forward;
    std::vector<Route> result(adjacency.size());
    using QueueEntry = std::pair<float, std::size_t>;
    std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<>>
        queue;
    for (const auto point : doors) {
      result[point].length = 0;
      queue.emplace(0, point);
    }
    while (!queue.empty()) {
      const auto [cost, here] = queue.top();
      queue.pop();
      if (cost > result[here].length)
        continue;
      for (const auto &edge : adjacency[here]) {
        const auto next = cost + costs[edge.link];
        if (next >= result[edge.point].length)
          continue;
        result[edge.point] = {next, here, edge.link};
        queue.emplace(next, edge.point);
      }
    }
    return result;
  }
};

struct Step {
  Point3 target;
  std::size_t link = none;
  std::size_t section = 0;
};

struct Motion {
  std::vector<Step> steps;
  std::size_t index = 0;
  std::size_t entrance_steps = 0; // leading waypoints up to the door sill
  Point3 service_position{};
  std::size_t service_node = none;
  float speed = 1.2f;
  bool outside = false, rear_exit = false, accepted_closed = false;
  std::size_t exit_door = 0;
  std::size_t footfalls = 0;
};

Point3 foot(const Seat &seat) {
  return seat.position - Point3{0, seat.height, 0};
}

Point3 sidewalk(Point3 point) {
  point.x += point.x < 0 ? -0.65f : 0.65f;
  point.y -= std::clamp(point.y - 0.12f, 0.0f, 0.32f);
  return point;
}

void start(Rider &rider, Point3 direction) {
  rider.walking = true;
  rider.seated = false;
  rider.link = none;
  if (std::hypot(direction.x, direction.z) > 0.001f)
    rider.heading = std::atan2(direction.x, direction.z);
}

void settle(Rider &rider, const Seat &seat) {
  rider.position = seat.position;
  rider.heading = seat.heading;
  rider.walking = false;
  rider.seated = seat.seated();
  rider.link = none;
  rider.trailer = seat.trailer;
  rider.section = seat.section;
}

// Inverse of the rotational part of a rigid transform.
Point3 inverse_vector(const Mat4 &m, Point3 v) {
  return {dot(m.vector({1, 0, 0}), v), dot(m.vector({0, 1, 0}), v),
          dot(m.vector({0, 0, 1}), v)};
}

void validate_time(float dt) {
  if (!std::isfinite(dt) || dt < 0 || dt > 3600)
    throw std::invalid_argument("passenger update expects 0 to 3600 seconds");
}
} // namespace

struct Cabin::Impl {
  Layout layout;
  Network network;
  detail::Platform platform{layout};
  std::array<bool, 8> exit_requests{};
  std::bitset<8> entry_lanes, exit_lanes;
  bool entry_flags_declared = false;
  std::vector<Rider> riders;
  std::vector<vehicle::PassengerLoad> loads;
  std::vector<std::string> departures;
  std::vector<std::string> footfalls;
  std::vector<Motion> motions;
  std::vector<bool> reserved;
  std::vector<float> spacing;
  const std::vector<std::size_t> door_numbers;
  std::size_t door_count = 0;
  bool individual_doors = false;
  std::array<bool, 6> open{}, last_open{};
  std::array<Mat4, 32> section_poses;
  std::uint64_t next_id = 1, last_boarded = 0, last_alighted = 0;
  unsigned onboard = 0;
  float cooldown = 0;
  bool waiting = false;
  bool entering = false;
  float release_grace = 0;

  Impl(const Content &game, const std::filesystem::path &bus)
      : layout(Layout::linked(game, bus)), network(layout),
        reserved(layout.seats.size()), spacing(2 * layout.links.size()),
        door_numbers(layout.door_map()) {
    if (!door_numbers.empty())
      door_count = *std::max_element(door_numbers.begin(), door_numbers.end());
  }

  unsigned capacity() const {
    return static_cast<unsigned>(layout.seats.size());
  }

  void poses(const vehicle::Bus *bus) {
    platform.vehicle(bus);
    exit_requests = {};
    entry_lanes.reset();
    exit_lanes.reset();
    entry_flags_declared = false;
    individual_doors = bus && door_count && door_count == bus->door_count() &&
                       door_count < open.size();
    if (individual_doors) {
      for (std::size_t n = 1; n <= door_count; ++n)
        open[n] = bus->door_opening(n) >= (n == 1 ? .65f : .60f);
      if (std::ranges::any_of(open, [](bool value) { return value; }))
        last_open = open;
      // Script lanes are zero-based in cabin file order. Where two
      // routes share a doorway, allow its controller to distinguish
      // which side of a split-leaf entrance actually opened.
      static const auto names = [] {
        std::array<std::string, 16> result;
        for (std::size_t i = 0; i < 8; ++i) {
          result[i] = "pax_entry" + std::to_string(i) + "_open";
          result[8 + i] = "pax_exit" + std::to_string(i) + "_open";
        }
        return result;
      }();
      const auto &vars = bus->machine().locals;
      const auto lanes = [&](const std::vector<Door> &doors, std::size_t base,
                             std::bitset<8> &flags) {
        for (std::size_t i = 0; i < std::min<std::size_t>(doors.size(), 8);
             ++i) {
          const auto number = door_numbers[doors[i].point];
          const auto it = vars.find(names[base + i]);
          if (base == 0 && it != vars.end())
            entry_flags_declared = true;
          if (open[number] && (base != 0 || number == 1) && it != vars.end() &&
              it->second > .5f)
            flags.set(i);
        }
      };
      lanes(layout.entries, 0, entry_lanes);
      lanes(layout.exits, 8, exit_lanes);
    } else {
      open = {};
      last_open = {};
    }
    section_poses[0] = bus ? bus->state().transform() : Mat4{};
    for (std::size_t i = 1; i < layout.section_offsets.size(); ++i)
      section_poses[i] =
          bus && i <= bus->trailers().size()
              ? bus->trailers()[i - 1].transform()
              : section_poses[0] * Mat4::translation(layout.section_offsets[i]);
  }

  void cross_gangway(Rider &rider, std::size_t section) const {
    const auto &from = section_poses[rider.section];
    const auto &to = section_poses[section];
    const auto world = from.point(rider.position);
    const auto look =
        from.vector({std::sin(rider.heading), 0, std::cos(rider.heading)});
    rider.position = inverse_vector(to, world - to.point({}));
    const auto forward = inverse_vector(to, look);
    rider.heading = std::atan2(forward.x, forward.z);
    rider.section = section;
    rider.trailer = section != 0;
  }

  Step step(std::size_t point, std::size_t link = none) const {
    return {layout.points[point], link, layout.section(point)};
  }

  void reserve(Rider &rider, std::size_t seat) {
    reserved[seat] = true;
    ++onboard;
    rider.seat = seat;
    rider.buying = false;
  }

  Rider &add(std::size_t seat, std::optional<Rider> source = {}) {
    auto &motion = motions.emplace_back();
    auto &rider = riders.emplace_back();
    rider.id = source ? source->id : next_id++;
    if (source)
      rider.cycle = source->cycle;
    motion.speed = 1.15f + static_cast<float>((rider.id * 17) % 13) * 0.015f;
    if (seat != none)
      reserve(rider, seat);
    return rider;
  }

  void enter(Rider &rider, Motion &motion, std::size_t lane,
             const std::optional<Rider> &source) {
    const auto entry = layout.points[lane];
    motion.entrance_steps = 1;
    rider.position = layout.next_vehicle == lane ? entry : sidewalk(entry);
    if (source && layout.next_vehicle != lane) {
      const auto &pose = section_poses[rider.section];
      const auto local =
          inverse_vector(pose, source->position - pose.point({}));
      // Normal short approaches start at the exact visible world point.
      // A service host can also accept transfers several bus lengths
      // away. Keep these off the moving road and use the sill instead.
      if (length(local - rider.position) < 6 &&
          std::abs(local.y - rider.position.y) < 1.5f &&
          local.x * entry.x > 0) {
        motion.steps.insert(motion.steps.begin(),
                            {rider.position, none, rider.section});
        rider.position = local;
        motion.entrance_steps = 2;
      }
    }
    start(rider, motion.steps.front().target - rider.position);
  }

  void reset(unsigned count, std::uint64_t boarded, std::uint64_t alighted,
             std::optional<unsigned> restore_seed = {}) {
    riders.clear();
    platform.reset();
    departures.clear();
    footfalls.clear();
    motions.clear();
    std::fill(reserved.begin(), reserved.end(), false);
    onboard = 0;
    cooldown = 0;
    last_open = {};
    waiting = false;
    entering = false;
    release_grace = 0;
    last_boarded = boarded;
    last_alighted = alighted;
    // A transferred load has already crossed the threshold. Distribute
    // seats across sections using a private, repeatable integer sequence.
    // Preserve the normal reset order for existing caller-owned seating.
    std::vector<std::size_t> order;
    if (restore_seed && count) {
      order.resize(layout.seats.size());
      std::iota(order.begin(), order.end(), std::size_t{});
      std::uint32_t pick = *restore_seed;
      for (auto i = order.size(); i > 1; --i) {
        pick = 1664525u * pick + 1013904223u;
        std::swap(order[i - 1],
                  order[(static_cast<std::uint64_t>(pick) * i) >> 32]);
      }
    }
    for (const bool seated : {true, false}) {
      for (std::size_t n = 0; n < layout.seats.size() && onboard < count; ++n) {
        const auto i = order.empty() ? n : order[n];
        if (layout.seats[i].seated() == seated)
          settle(add(i), layout.seats[i]);
      }
    }
  }

  bool exit_available(const vehicle::Bus &bus) const {
    if (layout.exits.empty())
      return bus.state().door_front >= .65f;
    const bool individual = door_count == bus.door_count();
    for (std::size_t i = 0; i < layout.exits.size(); ++i) {
      const auto &exit = layout.exits[i];
      const auto door = door_numbers[exit.point];
      const float opening = individual  ? bus.door_opening(door)
                            : door == 1 ? bus.state().door_front
                                        : bus.state().door_rear;
      const auto &vars = bus.machine().locals;
      const auto flag = vars.find("pax_exit" + std::to_string(i) + "_open");
      if (opening >= (door == 1 ? .65f : .60f) &&
          (flag == vars.end() || flag->second > .5f))
        return true;
    }
    return false;
  }

  std::vector<std::size_t> portals(bool leaving, bool front, bool rear,
                                   bool accepted = false) const {
    std::vector<std::size_t> result;
    if (leaving && !layout.exits.empty()) {
      for (std::size_t i = 0; i < layout.exits.size(); ++i) {
        const auto point = layout.exits[i].point;
        const auto door = door_numbers[point];
        const bool available = individual_doors ? open[door]
                               : door == 1      ? front
                                                : rear;
        if (available && (exit_lanes.none() || (i < 8 && exit_lanes[i])))
          result.push_back(point);
      }
      // Saved or already accepted transfers may arrive after the door shut.
      // Retain an authored exit instead of sending riders through an entry.
      if (result.empty() && accepted) {
        for (const auto &exit : layout.exits)
          if (!individual_doors || last_open[door_numbers[exit.point]])
            result.push_back(exit.point);
        if (result.empty())
          for (const auto &exit : layout.exits)
            result.push_back(exit.point);
      }
      return result;
    }
    if (front || accepted) {
      for (std::size_t i = 0; i < layout.entries.size(); ++i) {
        const auto point = layout.entries[i].point;
        if (door_numbers[point] != 1)
          continue;
        if (entry_lanes.none() || (i < 8 && entry_lanes[i]))
          result.push_back(point);
      }
      if (result.empty() && layout.next_vehicle)
        result.push_back(*layout.next_vehicle);
    }
    return result;
  }

  std::size_t buyer_index() const {
    for (std::size_t i = 0; i < riders.size(); ++i)
      if (riders[i].buying)
        return i;
    return none;
  }

  bool approach_service(const ServicePoint &service,
                        const std::vector<std::size_t> &gates) {
    if (gates.empty() || onboard >= capacity() || buyer_index() != none)
      return false;
    const auto routes = network.routes(gates, false);
    auto node = service.point;
    if (!std::isfinite(routes[node].length))
      return false;
    const auto source = platform.take();
    auto &rider = add(none, source);
    rider.buying = true;
    auto &motion = motions.back();
    motion.service_position = service.position;
    motion.service_node = service.point;
    while (routes[node].via != none) {
      motion.steps.push_back(step(node, routes[node].link));
      node = routes[node].via;
    }
    motion.steps.push_back(step(node));
    std::reverse(motion.steps.begin(), motion.steps.end());
    enter(rider, motion, node, source);
    release_grace = 2; // allow the service clock to commit the transfer
    return true;
  }

  void buyer(bool active) {
    waiting = active || entering;
    if (!active || !layout.ticket_sale)
      return;
    if (const auto buyer = buyer_index(); buyer != none) {
      // A validating passenger can discover that a cash sale is needed.
      // If the counter is on a different path node, walk there before
      // completing admission rather than moving the person instantly.
      auto &rider = riders[buyer];
      auto &motion = motions[buyer];
      if (!entering || rider.walking ||
          motion.service_node == layout.ticket_sale->point)
        return;
      const auto from = near_walker(rider);
      const auto routes = network.routes({from}, false);
      auto node = layout.ticket_sale->point;
      if (!std::isfinite(routes[node].length))
        return;
      motion.steps.clear();
      motion.index = motion.entrance_steps = 0;
      motion.service_node = node;
      motion.service_position = layout.ticket_sale->position;
      while (routes[node].via != none) {
        motion.steps.push_back(step(node, routes[node].link));
        node = routes[node].via;
      }
      std::reverse(motion.steps.begin(), motion.steps.end());
      if (!motion.steps.empty())
        start(rider, motion.steps.front().target - rider.position);
      return;
    }
    std::vector<std::size_t> gates;
    for (const auto &entry : layout.entries)
      if (entry.ticket_sale && door_numbers[entry.point] == 1)
        gates.push_back(entry.point);
    approach_service(*layout.ticket_sale, gates);
  }

  bool prepare_boarding(const vehicle::Bus &bus) {
    if (const auto i = buyer_index(); i != none)
      return !riders[i].walking;
    poses(&bus);
    if (!platform.entrance_ready() ||
        (entry_flags_declared && entry_lanes.none()))
      return false;
    const auto gates = portals(false, bus.state().door_front >= .65f, false);
    if (gates.empty() || onboard >= capacity())
      return false;
    const auto &service =
        layout.validator ? layout.validator : layout.ticket_sale;
    ServicePoint fallback;
    fallback.position = layout.points[gates.front()];
    fallback.point = gates.front();
    const auto point = service.value_or(fallback);
    // Wait for the preceding rider to clear the fare position and door.
    for (std::size_t i = 0; i < riders.size(); ++i) {
      const auto &rider = riders[i];
      if (rider.walking && !rider.alighting &&
          (motions[i].index < motions[i].entrance_steps ||
           (rider.section == layout.section(point.point) &&
            length(rider.position - point.position) < .7f)))
        return false;
    }
    entering = approach_service(point, gates);
    if (!entering && point.point != fallback.point)
      entering = approach_service(fallback, gates);
    waiting = entering;
    return false;
  }

  bool board() {
    if (onboard >= capacity())
      return false;
    const auto buyer = buyer_index();
    const auto entries =
        buyer == none ? portals(false, true, false)
                      : std::vector<std::size_t>{near_walker(riders[buyer])};
    if (entries.empty())
      return false;
    const auto point =
        entries[static_cast<std::size_t>(platform.first(next_id) - 1) %
                entries.size()];
    auto routes = network.routes({point}, false);
    std::size_t best = none;
    float cost = infinity;
    auto choose = [&] {
      for (std::size_t i = 0; i < layout.seats.size(); ++i) {
        if (reserved[i])
          continue;
        const auto &seat = layout.seats[i];
        const float score = routes[seat.point].length +
                            length(foot(seat) - layout.points[seat.point]) +
                            (seat.seated() ? 0 : 30.0f);
        if (score < cost) {
          cost = score;
          best = i;
        }
      }
    };
    choose();
    if (best == none && entries.size() > 1) {
      routes = network.routes(entries, false);
      choose();
    }
    if (best == none)
      return false;
    const auto &seat = layout.seats[best];
    const auto source =
        buyer == none ? platform.take() : std::optional<Rider>{};
    auto &rider = buyer == none ? add(best, source) : riders[buyer];
    auto &motion = buyer == none ? motions.back() : motions[buyer];
    if (buyer != none) {
      reserve(rider, best);
      motion.steps.clear();
      motion.index = 0;
      motion.entrance_steps = 0;
      waiting = false;
      entering = false;
    }
    std::size_t current = seat.point;
    while (routes[current].via != none) {
      motion.steps.push_back(step(current, routes[current].link));
      current = routes[current].via;
    }
    const auto entrance = layout.points[current];
    motion.steps.push_back(step(current));
    std::reverse(motion.steps.begin(), motion.steps.end());
    motion.steps.push_back({foot(seat), none, seat.section});
    rider.section = layout.section(current);
    rider.trailer = rider.section != 0;
    if (buyer == none)
      enter(rider, motion, current, source);
    else
      start(rider, entrance - rider.position);
    return true;
  }

  std::size_t near_walker(const Rider &rider) const {
    std::size_t point = none;
    float shortest = infinity;
    for (std::size_t i = 0; i < layout.points.size(); ++i) {
      if (layout.section(i) != rider.section)
        continue;
      const auto d = length(layout.points[i] - rider.position);
      if (d < shortest) {
        point = i;
        shortest = d;
      }
    }
    return point;
  }

  bool leave(bool front, bool rear, bool accepted = false) {
    const auto exits = portals(true, front, rear, accepted);
    if (!onboard || exits.empty())
      return false;
    const auto routes = network.routes(exits, true);
    std::size_t best = none, first = none;
    float cost = infinity;
    for (std::size_t i = 0; i < riders.size(); ++i) {
      const auto &rider = riders[i];
      if (rider.alighting || rider.buying)
        continue;
      const auto &seat = layout.seats[rider.seat];
      const auto point = rider.walking ? near_walker(rider) : seat.point;
      const float score = routes[point].length +
                          (rider.walking ? 40.0f : 0.0f) +
                          length((rider.walking ? rider.position : foot(seat)) -
                                 layout.points[point]);
      if (score < cost) {
        best = i;
        first = point;
        cost = score;
      }
    }
    if (best == none)
      return false;
    auto &rider = riders[best];
    auto &motion = motions[best];
    reserved[rider.seat] = false;
    --onboard;
    if (rider.seated)
      rider.position = foot(layout.seats[rider.seat]);
    rider.alighting = true;
    rider.seat = none;
    motion.steps.clear();
    motion.index = 0;
    motion.steps.push_back(step(first));
    auto current = first;
    while (routes[current].via != none) {
      motion.steps.push_back(step(routes[current].via, routes[current].link));
      current = routes[current].via;
    }
    motion.outside = layout.next_vehicle != current;
    motion.rear_exit = door_numbers[current] > 1;
    motion.exit_door = door_numbers[current];
    const bool available = individual_doors   ? open[motion.exit_door]
                           : motion.rear_exit ? rear
                                              : front;
    motion.accepted_closed = accepted && !available;
    // A late counter change records an already accepted crossing. A
    // second request here would reopen the last stop's closed door.
    if (individual_doors && open[motion.exit_door]) {
      for (std::size_t i = 0;
           i < std::min(layout.exits.size(), exit_requests.size()); ++i)
        if (layout.exits[i].point == current)
          exit_requests[i] = true;
    }
    if (motion.outside)
      motion.steps.push_back(
          {sidewalk(layout.points[current]), none, layout.section(current)});
    start(rider, layout.points[first] - rider.position);
    return true;
  }

  bool walk(Rider &rider, Motion &motion, float dt, bool door_open) {
    float remaining = dt * motion.speed;
    while (motion.index < motion.steps.size()) {
      const auto &step = motion.steps[motion.index];
      if (rider.section != step.section)
        cross_gangway(rider, step.section);
      rider.link = step.link;
      const auto delta = step.target - rider.position;
      const float distance = length(delta);
      if (distance < 0.0001f) {
        ++motion.index;
        continue;
      }
      // A live passenger waits for the exit to reopen. Only a late
      // already-committed counter transfer may retire at a closed sill.
      if (motion.outside && !door_open &&
          motion.index + 1 == motion.steps.size())
        return motion.accepted_closed;
      const auto direction = delta / distance;
      float travel =
          std::min(distance, remaining / (1 + std::abs(direction.y) * 0.55f));
      if (step.link != none) {
        const auto &link = layout.links[step.link];
        const bool reverse =
            length(step.target - layout.points[link.from]) < 0.001f;
        auto &ahead =
            spacing[step.link * 2 + static_cast<std::size_t>(reverse)];
        if (ahead < distance)
          travel = std::min(travel, std::max(0.0f, distance - ahead - 0.44f));
        ahead = std::max(ahead, distance - travel);
      }
      if (std::hypot(delta.x, delta.z) > 0.001f) {
        const auto turn =
            std::remainder(std::atan2(delta.x, delta.z) - rider.heading, tau);
        rider.heading = std::remainder(
            rider.heading + std::clamp(turn, -6 * dt, 6 * dt), tau);
      }
      rider.position += direction * travel;
      const auto previous = rider.cycle;
      rider.cycle = std::fmod(previous + travel / 1.38f, 1.0f);
      if (step.link != none && (previous < .5f) != (rider.cycle < .5f))
        footstep(rider, motion);
      if (travel < distance)
        return false;
      remaining -= travel * (1 + std::abs(direction.y) * 0.55f);
      remaining = std::max(0.0f, remaining);
      ++motion.index;
    }
    if (rider.alighting)
      return true;
    if (rider.buying) {
      const auto counter = motion.service_position - rider.position;
      rider.heading = std::atan2(counter.x, counter.z);
      rider.walking = false;
      rider.link = none;
      motion.steps.clear();
      return false;
    }
    settle(rider, layout.seats[rider.seat]);
    motion.steps.clear();
    return false;
  }

  static std::string point_event(const Rider &rider, float height) {
    const auto p = rider.position;
    return std::to_string(rider.section) + " " + std::to_string(p.x) + " " +
           std::to_string(p.y + height) + " " + std::to_string(p.z) + " ";
  }

  void footstep(const Rider &rider, Motion &motion) {
    const auto index = layout.links[rider.link].step_sound;
    if (index < 0 || footfalls.size() >= 32)
      return;
    const auto &pack = layout.step_sounds[static_cast<std::size_t>(index)];
    if (pack.empty())
      return;
    const auto &sample = pack[(rider.id + motion.footfalls++) % pack.size()];
    if (sample.empty() || sample.size() > 128)
      return;
    footfalls.push_back(point_event(rider, 0) + sample);
  }

  void advance(float seconds, unsigned target, float front, float rear) {
    departures.clear();
    footfalls.clear();
    target = std::min(target, capacity());
    const bool in = front >= 0.65f;
    const bool out = rear >= 0.60f;
    if (entering && !in) {
      entering = false;
      waiting = false;
    }
    platform.reconcile(next_id, buyer_index() != none);
    double remaining = seconds;
    while (remaining > 0) {
      const auto dt = static_cast<float>(std::min(remaining, 1.0 / 30));
      remaining -= dt;
      platform.advance(dt);
      if (cooldown <= 0 && target != onboard) {
        if (target > onboard && in) {
          if (board())
            cooldown = interval;
        } else if (target < onboard && (in || out)) {
          if (leave(in, out))
            cooldown = interval;
        }
      }
      cooldown = std::max(0.0f, cooldown - dt);
      if (!waiting)
        release_grace = std::max(0.0f, release_grace - dt);
      std::fill(spacing.begin(), spacing.end(), -infinity);
      for (std::size_t i = 0; i < riders.size();) {
        const auto exit = motions[i].exit_door;
        const bool door_open = individual_doors && exit ? open[exit]
                               : motions[i].rear_exit   ? out
                                                        : in;
        const bool cancelled =
            riders[i].buying && !waiting && release_grace <= 0;
        if (cancelled ||
            (riders[i].walking && walk(riders[i], motions[i], dt, door_open))) {
          if (riders[i].alighting && motions[i].outside) {
            departures.push_back(point_event(riders[i], 1.55f) +
                                 std::to_string(riders[i].id) + " goodbye");
            if (door_open)
              platform.alight(riders[i], section_poses[riders[i].section]);
          }
          riders.erase(riders.begin() + static_cast<std::ptrdiff_t>(i));
          motions.erase(motions.begin() + static_cast<std::ptrdiff_t>(i));
        } else
          ++i;
      }
    }
    platform.finish();
  }

  void transfers(unsigned target, float front, float rear,
                 std::uint64_t boarded, std::uint64_t alighted) {
    if (boarded < last_boarded || alighted < last_alighted) {
      reset(target, boarded, alighted);
      return;
    }
    const auto entering = boarded - last_boarded,
               leaving = alighted - last_alighted;
    last_boarded = boarded;
    last_alighted = alighted;
    if (!entering && !leaving)
      return;
    // Service counters already describe accepted crossings. Commit the
    // corresponding seats even if a closing door changed this same tick.
    target = std::min(target, capacity());
    const auto swaps =
        std::min({entering, leaving,
                  static_cast<std::uint64_t>(std::min(target, onboard))});
    const auto remove = (onboard > target ? onboard - target : 0) + swaps;
    for (std::uint64_t i = 0; i < remove; ++i)
      if (!leave(front >= .65f, rear >= .60f, true))
        break;
    while (onboard < target && board()) {
    }
    cooldown = interval;
  }

  void publish(vehicle::Bus &bus) {
    platform.publish(bus, layout, door_numbers);
    for (std::size_t i = 0; i < exit_requests.size(); ++i)
      if (exit_requests[i])
        bus.request_exit(i);
    for (std::size_t n = 0; n < riders.size(); ++n)
      if (riders[n].alighting && !motions[n].accepted_closed)
        for (std::size_t i = 0;
             i < std::min(layout.exits.size(), exit_requests.size()); ++i)
          if (door_numbers[layout.exits[i].point] == motions[n].exit_door)
            bus.request_exit(i);
    for (const auto &event : footfalls)
      bus.machine().notify("step", event);
    for (const auto &line : departures)
      bus.machine().notify("voice_at", line);
    auto &host = bus.host();
    host.path_occupants.clear();
    host.seat_occupants.clear();
    const bool balance = onboard && bus.uses_passenger_balance();
    if (balance)
      loads.assign(1 + bus.trailers().size(), {});
    for (const auto &rider : riders) {
      // Admission and discharge are authoritative, even while the person
      // is still visible at the fare desk or walking through an exit.
      if (balance && !rider.alighting && !rider.buying &&
          rider.section < loads.size())
        loads[rider.section].add(rider.position);
      if (rider.link != none) {
        const auto &gaps = layout.gangways;
        const auto next =
            std::lower_bound(gaps.begin(), gaps.end(), rider.link);
        if (next == gaps.end() || *next != rider.link) {
          const auto extra = static_cast<std::size_t>(next - gaps.begin());
          ++host.path_occupants[static_cast<int>(rider.link - extra)];
        }
      }
      if (!rider.walking && rider.seat != none) {
        const auto original = layout.seats[rider.seat].script_index;
        ++host.seat_occupants[static_cast<int>(original)];
      }
    }
    if (balance)
      bus.set_passengers(onboard, loads);
    else
      bus.set_passengers(onboard);
  }
};

Cabin::Cabin(const Content &c, const std::filesystem::path &bus)
    : impl_(std::make_unique<Impl>(c, bus)) {}
Cabin::~Cabin() = default;
Cabin::Cabin(Cabin &&) noexcept = default;
Cabin &Cabin::operator=(Cabin &&) noexcept = default;
const Layout &Cabin::layout() const { return impl_->layout; }
const std::vector<Rider> &Cabin::riders() const { return impl_->riders; }
const std::vector<Rider> &Cabin::outside() const {
  return impl_->platform.view;
}
void Cabin::set_ground(
    std::function<std::optional<float>(float, float)> sample) {
  impl_->platform.set_ground(std::move(sample));
}
void Cabin::queue(unsigned waiting, Point3 platform, float heading,
                  unsigned leaving, const WaitingLayout &layout) {
  impl_->platform.plan(waiting, platform, heading, leaving, layout);
}
unsigned Cabin::capacity() const { return impl_->capacity(); }
bool Cabin::crossing_doors() const {
  for (std::size_t i = 0; i < impl_->riders.size(); ++i) {
    const auto &rider = impl_->riders[i];
    const auto &motion = impl_->motions[i];
    if (rider.alighting ||
        (rider.walking && motion.index < motion.entrance_steps))
      return true;
  }
  return false;
}
bool Cabin::exit_available(const vehicle::Bus &bus) const {
  return impl_->exit_available(bus);
}
bool Cabin::prepare_boarding(const vehicle::Bus &bus) {
  return impl_->prepare_boarding(bus);
}
bool Cabin::rear_crossing() const {
  for (std::size_t i = 0; i < impl_->riders.size(); ++i)
    if (impl_->riders[i].alighting && impl_->motions[i].rear_exit)
      return true;
  return false;
}
unsigned Cabin::onboard() const { return impl_->onboard; }
void Cabin::buyer(bool waiting) { impl_->buyer(waiting); }

void Cabin::reset(unsigned count, std::uint64_t boarded,
                  std::uint64_t alighted) {
  impl_->reset(count, boarded, alighted);
}

void Cabin::restore(unsigned count, vehicle::Bus &bus, unsigned seed) {
  if (count > capacity())
    throw std::out_of_range("initial passenger load exceeds cabin capacity");
  impl_->reset(count, 0, 0, seed);
  impl_->poses(&bus);
  impl_->publish(bus);
}

void Cabin::update(float dt, unsigned target, float front, float rear) {
  validate_time(dt);
  impl_->poses(nullptr);
  impl_->advance(dt, target, front, rear);
}
void Cabin::update(float dt, unsigned target, vehicle::Bus &bus) {
  validate_time(dt);
  impl_->poses(&bus);
  impl_->advance(dt, target, bus.state().door_front, bus.state().door_rear);
  impl_->publish(bus);
}
// Reconcile cumulative route transfers with the animated cabin population.
// Publish the completed seat and standing distribution back to vehicle physics.
void Cabin::update(float dt, unsigned target, vehicle::Bus &bus,
                   std::uint64_t boarded, std::uint64_t alighted) {
  validate_time(dt);
  const auto &state = bus.state();
  impl_->poses(&bus);
  impl_->transfers(target, state.door_front, state.door_rear, boarded,
                   alighted);
  impl_->advance(dt, target, state.door_front, state.door_rear);
  impl_->publish(bus);
}

} // namespace openbus::passengers
