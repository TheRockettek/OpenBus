#include "platform.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace openbus::passengers::detail {
namespace {
constexpr float tau = 2 * std::numbers::pi_v<float>;

// Stateless per-person variation keeps replays independent of draw rate
// and of any random values consumed by the vehicle's own scripts.
float variation(std::uint64_t id, std::uint32_t channel) {
  auto n = static_cast<std::uint32_t>(id) + 0x9e3779b9u * channel;
  n = (n ^ (n >> 16)) * 0x7feb352du;
  n = (n ^ (n >> 15)) * 0x846ca68bu;
  return static_cast<float>((n ^ (n >> 16)) & 0xffffu) / 65535.f;
}

float speed(std::uint64_t id) { return 1.08f + .37f * variation(id, 1); }

void face(Rider &rider, Point3 direction, float dt) {
  const float angle = std::atan2(direction.x, direction.z);
  const float turn = std::remainder(angle - rider.heading, tau);
  rider.heading =
      std::remainder(rider.heading + std::clamp(turn, -6 * dt, 6 * dt), tau);
}

bool walk(Rider &rider, Point3 target, float dt) {
  const auto delta = target - rider.position;
  const float remaining = length(delta);
  rider.walking = remaining > .025f;
  if (!rider.walking)
    return true;
  if (std::hypot(delta.x, delta.z) > .001f)
    face(rider, delta, dt);
  const float travel = std::min(remaining, speed(rider.id) * dt);
  rider.position += delta * (travel / remaining);
  rider.cycle = std::fmod(
      rider.cycle + travel / (1.24f + .28f * variation(rider.id, 2)), 1.f);
  return remaining <= travel;
}
} // namespace

Platform::Platform(const Layout &layout) {
  if (layout.entries.empty())
    return;
  auto entry = std::ranges::find_if(
      layout.entries, [](const auto &door) { return door.ticket_sale; });
  if (entry == layout.entries.end())
    entry = layout.entries.begin();
  gate = layout.points.at(entry->point);
  sign = gate.x < 0 ? -1.f : 1.f;
  gate.x += sign * .65f;
}

void Platform::reset() {
  line.clear();
  view.clear();
  departing.clear();
  layout = {};
  slots = {};
  active = serving = receiving = false;
  elapsed = {10, 10};
  target = leaving = 0;
}

void Platform::set_ground(
    std::function<std::optional<float>(float, float)> sample) {
  ground = std::move(sample);
  slots = {};
}

void Platform::plan(unsigned waiting, Point3 platform, float heading,
                    unsigned alighting, const WaitingLayout &places) {
  if (!std::isfinite(platform.x) || !std::isfinite(platform.y) ||
      !std::isfinite(platform.z) || !std::isfinite(heading))
    throw std::invalid_argument("expected a finite platform pose");
  const Point3 tangent{std::sin(heading), 0, std::cos(heading)};
  const bool clear = !waiting && !alighting && platform.x == 0 &&
                     platform.y == 0 && platform.z == 0;
  const auto same = [](const WaitingPlace &a, const WaitingPlace &b) {
    return a.position.x == b.position.x && a.position.y == b.position.y &&
           a.position.z == b.position.z && a.heading == b.heading &&
           a.height == b.height;
  };
  const bool changed = !active || length(platform - anchor) > 1.f ||
                       dot(tangent, forward) < .97f ||
                       layout.side != places.side ||
                       !std::ranges::equal(layout.places, places.places, same);
  if (changed) {
    layout = places;
    line.clear();
    slots = {};
    elapsed = {10, 10};
    serving = receiving = false;
  }
  active = !clear;
  anchor = platform;
  forward = tangent;
  const float side_sign = layout.side ? static_cast<float>(layout.side) : sign;
  side = {tangent.z * side_sign, 0, -tangent.x * side_sign};
  // TStationInst.AddMissingPassenger (0061bdf4) needs at least one
  // station position. A stop label by itself can mark a timing point
  // or a layover. Keep the generic queue only for map-free callers.
  target = layout.side && layout.places.empty()
               ? 0
               : std::min<std::size_t>(waiting, limit);
  leaving = alighting;
}

void Platform::vehicle(const vehicle::Bus *bus) {
  serving = receiving = false;
  if (!active || !bus || std::abs(bus->state().speed) > .35f)
    return;
  const auto pose = bus->state().transform();
  if (dot(forward, pose.vector({0, 0, 1})) < .6f)
    return;
  const auto door = pose.point(gate);
  if (std::hypot(door.x - anchor.x, door.z - anchor.z) > 16)
    return;
  serving = true;
  receiving = bus->door_opening(1) >= .6f;
  curb = {door.x, anchor.y, door.z};
}

float Platform::floor(Point3 position) const {
  if (ground) {
    const auto y = ground(position.x, position.z);
    if (y && std::isfinite(*y) && std::abs(*y - position.y) < 2.f)
      return *y;
  }
  return position.y;
}

Point3 Platform::goal(std::size_t index, std::uint64_t id, bool lead) {
  // The stop cube can sit just inside the road. Leave a clear strip
  // along that edge and room for the pole at the head of the queue.
  const float column = static_cast<float>(index % 2);
  const float row = static_cast<float>(index / 2);
  const float lateral =
      1.45f + 1.01f * column + .28f * (variation(id, 3) - .5f);
  const float longitudinal =
      .62f + .51f * column + 1.10f * row + .3f * (variation(id, 4) - .5f);
  const auto base = receiving && index < 6 ? curb : anchor;
  auto p = lead ? curb + side * .12f
                : base + side * lateral - forward * longitudinal;
  auto &slot = slots[index];
  if (!slot.sampled ||
      std::hypot(slot.position.x - p.x, slot.position.z - p.z) > .12f) {
    slot.position = p;
    slot.position.y = floor(p);
    slot.sampled = true;
  }
  p.y = slot.position.y;
  return p;
}

std::size_t Platform::available(std::uint64_t id) const {
  // A scenery cabin can overlap a second marker. Reserve the physical
  // location as well as the slot until the rider actually transfers.
  const auto n = layout.places.size();
  if (!n)
    return none;
  const auto first =
      static_cast<std::size_t>(variation(id, 10) * static_cast<float>(n)) % n;
  for (std::size_t i = 0; i < n; ++i) {
    const auto index = (first + i) % n;
    const auto &p = layout.places[index];
    const auto occupied = [&](const Rider &other) {
      const auto &q = layout.places[other.waiting_place];
      const auto delta = p.position - q.position;
      return std::abs(delta.y - p.height + q.height) < 1.f &&
             std::hypot(delta.x, delta.z) < .45f;
    };
    if (std::ranges::none_of(line, occupied))
      return index;
  }
  return none;
}

void Platform::reconcile(std::uint64_t &next_id, bool buyer) {
  // The desk includes its pending buyer in the number still to board.
  const auto wanted = target - static_cast<std::size_t>(target != 0 && buyer);
  if (line.size() > wanted)
    line.resize(wanted);
  if (line.empty())
    first_id = next_id;
  while (line.size() < wanted) {
    Rider rider;
    rider.waiting_place = available(next_id);
    // Demand is independent of visual capacity. A person waiting for
    // a free place must not be drawn in the road or consume an ID.
    if (!layout.places.empty() && rider.waiting_place == none)
      break;
    rider.id = next_id++;
    if (rider.waiting_place != none) {
      const auto &place = layout.places[rider.waiting_place];
      rider.position = place.position;
      rider.heading = place.heading;
      rider.waiting_height = place.height;
      rider.seated = place.height > 0;
    } else {
      rider.position = goal(line.size(), rider.id);
      rider.heading =
          std::atan2(-side.x, -side.z) + (variation(rider.id, 5) - .5f) * 1.35f;
    }
    rider.cycle = variation(rider.id, 6) * .999f;
    line.push_back(rider);
  }
}

void Platform::advance(float dt) {
  for (auto &seconds : elapsed)
    seconds = std::min(10.f, seconds + dt);
  std::array<std::size_t, 2> rows{};
  std::array<const Rider *, 2> ahead{};
  for (auto &rider : line) {
    // Keep a rider in the same column when the person ahead boards.
    const auto column = static_cast<std::size_t>((rider.id - first_id) % 2);
    const auto row = rows[column]++;
    const auto index = 2 * row + column;
    const bool lead = &rider == &line.front() && receiving;
    const bool staging = lead || (receiving && index < 6 && line.size() > 2);
    if (rider.waiting_place != none) {
      const auto &place = layout.places[rider.waiting_place];
      if (!staging && !rider.walking &&
          length(rider.position - place.position) < .001f)
        continue;
      if (rider.seated) {
        rider.position.y -= rider.waiting_height;
        rider.waiting_height = 0;
        rider.seated = false;
      }
      const auto feet = place.position - Point3{0, place.height, 0};
      const auto target =
          staging ? goal(lead ? 0 : index, rider.id, lead) : feet;
      const bool close = ahead[column] && length(ahead[column]->position -
                                                 rider.position) < .76f;
      if ((!lead && staging && close) || walk(rider, target, dt)) {
        rider.walking = false;
        if (!staging) {
          rider.position = place.position;
          rider.heading = place.heading;
          rider.waiting_height = place.height;
          rider.seated = place.height > 0;
        }
      }
      ahead[column] = &rider;
      continue;
    }
    const auto p = goal(std::min(index, limit - 1), rider.id, lead);
    // A pair of columns advances one person at a time. A short
    // reaction delay and minimum separation avoid a marching rank.
    const float delay =
        .08f + .24f * variation(rider.id, 7) +
        .055f * static_cast<float>(std::min<std::size_t>(6, row));
    const bool close = ahead[column] &&
                       length(ahead[column]->position - rider.position) < .76f;
    const bool hold = !lead && (close || elapsed[column] < delay);
    if (hold || walk(rider, p, dt)) {
      rider.walking = false;
      const auto angle =
          std::atan2(-side.x, -side.z) + (variation(rider.id, 5) - .5f) * 1.35f;
      face(rider, {std::sin(angle), 0, std::cos(angle)}, dt);
    }
    ahead[column] = &rider;
  }
  std::erase_if(departing, [&](Walker &p) {
    if (!walk(p.rider, p.goal, dt))
      return false;
    if (!p.crossing)
      return true;
    p.goal = p.departure;
    p.rider.walking = true;
    p.crossing = false;
    return false;
  });
}

void Platform::publish(vehicle::Bus &bus, const Layout &layout,
                       const std::vector<std::size_t> &door_numbers) const {
  if (!serving)
    return;
  const auto pose = bus.state().transform();
  for (std::size_t i = 0; i < std::min<std::size_t>(8, layout.entries.size());
       ++i) {
    const auto point = layout.entries[i].point;
    if (door_numbers[point] != 1)
      continue;
    const auto threshold = pose.point(layout.points[point]);
    for (std::size_t j = 0; j < std::min<std::size_t>(line.size(), 2); ++j) {
      if (j != i % 2)
        continue;
      const auto p = line[j].position - threshold;
      if (std::hypot(p.x, p.z) < 4.75f)
        bus.request_entry(i);
    }
  }
  auto remaining = leaving;
  for (std::size_t i = 0;
       remaining && i < std::min<std::size_t>(8, layout.exits.size()); ++i) {
    // Request the authored exit even before its controller opens it.
    bus.request_exit(i);
    --remaining;
  }
}

void Platform::finish() {
  view = line;
  for (const auto &walker : departing)
    view.push_back(walker.rider);
}

std::uint64_t Platform::first(std::uint64_t fallback) const {
  return line.empty() ? fallback : line.front().id;
}

bool Platform::entrance_ready() const {
  // Maps without authored waiting places still have timetable demand.
  // A visible lead passenger, however, must reach the actual doorway.
  return line.empty() ||
         (receiving && !line.front().seated &&
          length(line.front().position - (curb + side * .12f)) <= 1.f);
}

std::optional<Rider> Platform::take() {
  if (line.empty())
    return std::nullopt;
  auto rider = line.front();
  if (rider.seated) {
    rider.position.y -= rider.waiting_height;
    rider.seated = false;
    rider.waiting_height = 0;
  }
  elapsed[static_cast<std::size_t>((rider.id - first_id) % 2)] = 0;
  line.erase(line.begin());
  return rider;
}

void Platform::alight(const Rider &local, const Mat4 &pose) {
  if (!active || departing.size() >= limit)
    return;
  auto rider = local;
  rider.position = pose.point(local.position);
  rider.position.y = floor(rider.position);
  const auto look =
      pose.vector({std::sin(local.heading), 0, std::cos(local.heading)});
  rider.heading = std::atan2(look.x, look.z);
  rider.section = 0;
  rider.trailer = false;
  rider.link = none;
  rider.walking = true;
  const auto clearance =
      std::clamp(dot(anchor - rider.position, side) + 1.4f, 1.2f, 4.5f);
  auto crossing = rider.position + side * clearance -
                  forward * (.15f + .6f * variation(rider.id, 8));
  crossing.y = floor(crossing);
  auto destination =
      crossing - forward * (1.8f + 1.3f * variation(rider.id, 9));
  destination.y = floor(destination);
  departing.push_back({rider, crossing, destination});
}
} // namespace openbus::passengers::detail
