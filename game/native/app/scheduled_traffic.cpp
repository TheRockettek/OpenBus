#include "scheduled_traffic.hpp"

#include "editor/project.hpp"
#include "navigation/catalog.hpp"
#include "navigation/recovery.hpp"
#include "navigation/service_day.hpp"
#include "passengers/demand.hpp"
#include "route.hpp"
#include "world/origins.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace openbus::app {
namespace {
using Day = std::chrono::sys_days;
using Index = std::size_t;
using Id = std::uint32_t;
using navigation::Trip;
using world::Agent;

constexpr float vehicle_length = 11.5f, vehicle_width = 2.5f;
constexpr float front_door = 4.3f;
constexpr float dwell = 6, door_time = 1.1f;
constexpr float service_brake = 1.65f;
constexpr float deadlock_wait = 10.f, pass_timeout = 20.f;

float horizontal(Point3 a, Point3 b) {
  return std::hypot(a.x - b.x, a.z - b.z);
}
float decelerate(float target, float distance) {
  return std::sqrt(target * target +
                   2 * service_brake * std::max(0.f, distance));
}

// A shared, immutable trajectory per distinct stop sequence. World coordinates
// stay valid while visual tiles stream in and out of the player's landscape.
struct Track {
  Guide guide;
  std::vector<float> stands, speeds;
  std::vector<passengers::Call> platforms;
  Index valid_from{};
  float continuous_from{};
  float distance() const {
    return guide.distances.empty() ? 0 : guide.distances.back();
  }
  void append(Point3 point) {
    const float delta =
        guide.points.empty() ? 0 : horizontal(point, guide.points.back());
    if (!guide.points.empty() && delta < .001f)
      return;
    guide.distances.push_back(distance() + delta);
    guide.points.push_back(point);
  }
  void build(const Route &route) {
    platforms.reserve(route.stands.size());
    for (const auto &stand : route.stands) {
      const auto &s = stand.stop;
      platforms.push_back({stand.located ? s.id : 0, s.boarding_min,
                           s.boarding_max, s.alighting});
    }
    for (Index leg = 1; leg < route.guides.size(); ++leg) {
      const auto &part = route.guides[leg];
      if (!route.stands[leg - 1].located || !route.stands[leg].located ||
          part.references != route.legs[leg].size())
        valid_from = leg + 1;
      if (!part.start || !part.end || *part.end <= *part.start)
        throw std::runtime_error(
            "incomplete service path at leg " + std::to_string(leg) +
            (part.failure.empty() ? "" : ": " + part.failure));
      float begin = *part.start, end = *part.end;
      if (leg == 1)
        begin = std::max(0.f, begin - vehicle_length);
      Point3 offset{};
      float merge = 1;
      if (!guide.points.empty()) {
        // A stand can be entered on a kerbside lane and departed
        // on an adjacent through lane. Preserve the arrival pose
        // and move laterally over the first metres of departure.
        const auto at = guide.points.back();
        const auto forward =
            normalized(part.sample(begin + 3) - part.sample(begin));
        const float along = dot(at - part.sample(begin), forward);
        if (std::abs(along) < 30 && std::abs(along) > .3f)
          begin = std::clamp(begin + along, 0.f, end);
        offset = at - part.sample(begin);
        const float gap = horizontal(at, part.sample(begin));
        const auto incoming = normalized(at - guide.sample(distance() - 3));
        if (gap > 7 || std::abs(offset.y) > 2 || dot(incoming, forward) < .5f ||
            end <= begin)
          throw std::runtime_error("disconnected service path at leg " +
                                   std::to_string(leg));
        merge = std::min(end - begin, std::max(15.f, 7 * gap));
      }
      append(part.sample(begin) + offset);
      const float start = distance();
      if (leg == 1)
        stands.push_back(std::max(0.f, *part.start - begin - front_door));
      for (Index j = 0; j < part.points.size(); ++j) {
        if (part.distances[j] <= begin || part.distances[j] >= end)
          continue;
        const float u = std::min(1.f, (part.distances[j] - begin) / merge);
        append(part.points[j] + offset * (1 - u * u * (3 - 2 * u)));
      }
      append(part.sample(end));
      if (valid_from > leg || part.largest_gap > .65f)
        continuous_from =
            distance() + 4; // smooth tangents reach four metres behind
      stands.push_back(std::max(0.f, distance() - front_door));
      const float ratio = (distance() - start) / (end - begin);
      for (auto span : part.lanes) {
        if (span.end <= begin || span.begin >= end)
          continue;
        if (span.begin < begin)
          span.signal = -1;
        span.begin = start + (std::max(span.begin, begin) - begin) * ratio;
        span.end = start + (std::min(span.end, end) - begin) * ratio;
        guide.lanes.push_back(span);
      }
    }
    if (stands.size() < 2 || guide.points.size() < 2 || guide.lanes.empty())
      throw std::runtime_error("empty service path");
    // Precompute corner and lane limits at one metre resolution. A
    // backwards braking pass anticipates curves from the approach.
    if (!(distance() < 200000))
      throw std::runtime_error("excessive service path length");
    speeds.resize(Index(std::ceil(distance())) + 1);
    Index lane = 0;
    for (Index j = 0; j < speeds.size(); ++j) {
      const float s = float(j);
      while (lane + 1 < guide.lanes.size() && guide.lanes[lane].end < s)
        ++lane;
      auto u = guide.sample(s) - guide.sample(s - 3),
           v = guide.sample(s + 3) - guide.sample(s);
      float bend = 0;
      if (length(u) > .05f && length(v) > .05f)
        bend =
            2 * length(normalized(v) - normalized(u)) / (length(u) + length(v));
      speeds[j] = std::min({13.4f, guide.lanes[lane].speed_limit,
                            std::sqrt(1.35f / std::max(.001f, bend))});
    }
    for (Index j = speeds.size() - 1; j > 0; --j)
      speeds[j - 1] = std::min(speeds[j - 1], decelerate(speeds[j], 1));
  }
  float limit(float s) const {
    return speeds[std::min(Index(std::max(0.f, s)), speeds.size() - 1)];
  }
  Mat4 pose(float s) const {
    // Share the bend's lateral error between the long body's middle
    // and both overhangs. A centre point tangent to a tight bend pushes
    // the front corner into the opposing queue on narrow streets.
    const auto front = guide.sample(s + 4), rear = guide.sample(s - 4);
    const auto forward = normalized(front - rear, {0, 0, 1});
    const auto right = normalized(cross({0, 1, 0}, forward), {1, 0, 0});
    const auto up = normalized(cross(forward, right), {0, 1, 0});
    auto p = guide.sample(s);
    p += right * std::clamp(dot((front + rear) * .5f - p, right), -.8f, .8f);
    return {{right.x, right.y, right.z, 0, up.x, up.y, up.z, 0, forward.x,
             forward.y, forward.z, 0, p.x, p.y, p.z, 1}};
  }
  // Initial articulation can use only the portion already traversed.
  // Never invent a straight approach before the first road or across
  // an unresolved join. The consumer checks the actual consist length.
  std::vector<Mat4> approach(float s) const {
    std::vector<Mat4> poses;
    poses.reserve(161);
    for (int i = 0; i <= 160; ++i) {
      const auto at = s - .5f * static_cast<float>(i);
      if (i && at < continuous_from)
        break;
      const auto p = pose(at);
      if (!poses.empty()) {
        const auto &ahead = poses.back();
        const auto delta = ahead.point({}) - p.point({});
        const auto forward = p.vector({0, 0, 1});
        if (length(delta) > 1.5f || std::abs(delta.y) > .45f ||
            dot(delta, forward) < -.05f ||
            dot(forward, ahead.vector({0, 0, 1})) < .9f)
          break;
      }
      poses.push_back(p);
    }
    std::reverse(poses.begin(), poses.end());
    return poses;
  }
  float signal_room(float station, const world::Traffic &traffic,
                    float speed) const {
    const float front = station + vehicle_length / 2;
    auto first = std::lower_bound(
        guide.lanes.begin(), guide.lanes.end(), front - .5f,
        [](const LaneSpan &lane, float s) { return lane.begin < s; });
    for (auto it = first; it != guide.lanes.end() && it->begin < station + 85;
         ++it) {
      if (it->signal < 0)
        continue;
      const auto phase = traffic.aspect(it->object, it->signal);
      const float remaining = it->begin - front - .7f;
      if ((phase >= 0 && phase < 6) ||
          (phase >= 9 && phase < 12 && remaining > speed * .8f))
        return std::max(0.f, remaining);
    }
    return std::numeric_limits<float>::infinity();
  }
};

struct Pattern {
  const Track *track{};
  std::vector<std::string> names;
  std::vector<ScheduledStop> calls;
  std::vector<float> arrivals, departures;
  std::vector<bool> waypoint;
  std::vector<Index> halt;
  void load(const Schedule &timetable) {
    calls = timetable.stops;
    for (Index j = 0; j < timetable.stops.size(); ++j) {
      const auto &stop = timetable.stops[j];
      names.push_back(to_utf8(stop.name));
      const bool first = j == 0, last = j + 1 == timetable.stops.size();
      waypoint.push_back(stop.stopping == 2);
      float a = stop.arrival, b = stop.departure;
      // Single-anchor stops have no fixed dwell interval. Divide
      // a short platform window around the recorded passing time.
      if (first)
        a = std::min(a, b - 12);
      else if (last)
        b = std::max(b, a + 12);
      else if (waypoint.back())
        a = b = (a + b) * .5f;
      else if (b - a < dwell) {
        float middle = (a + b) * .5f;
        a = middle - dwell / 2;
        b = middle + dwell / 2;
      }
      if (!departures.empty())
        a = std::max(a, departures.back() + 1);
      arrivals.push_back(a);
      departures.push_back(std::max(b, a + (waypoint.back() ? 0.f : dwell)));
    }
    // Keep every timed row for display and interpolation, but only
    // brake to rest at passenger stops and the two trip boundaries.
    halt.resize(waypoint.size());
    for (Index i = halt.size(); i-- > 0;)
      halt[i] = i && i + 1 < halt.size() && waypoint[i] ? halt[i + 1] : i;
  }
};

struct Departure {
  const navigation::Line *line{};
  const navigation::Tour *tour{};
  const Trip *trip{};
  Index tour_id{}, trip_id{};
  Id id{};
  Id block{}; // first indexed departure in the same tour
  bool assigned{};
};

Agent footprint(const ScheduledBus &bus) {
  Agent a;
  a.kind = 2;
  a.id = bus.id;
  a.transform = bus.transform;
  a.speed = bus.speed;
  a.width = vehicle_width;
  a.length = vehicle_length;
  a.stopped = bus.stopped;
  return a;
}
Agent player_part(const Mat4 &transform, const vehicle::Spec &spec, float speed,
                  bool articulated) {
  Agent result;
  result.kind = 2;
  // Articulated models often use the joint or axle as their reference
  // point. Project the bounding box centre onto the local road plane.
  result.transform =
      articulated
          ? transform * Mat4::translation({spec.centre.x, 0, spec.centre.z})
          : transform;
  result.length = spec.size.z;
  result.width = spec.size.x;
  result.speed = speed;
  result.stopped = std::abs(speed) < .05f;
  return result;
}
Agent player(const vehicle::Bus &bus) {
  return player_part(bus.state().transform(), bus.spec(), bus.state().speed,
                     !bus.trailers().empty());
}
bool player_overlap(const Agent &own, const Agent &head,
                    const world::Traffic &traffic, float padding) {
  if (world::footprints_overlap(own, head, padding))
    return true;
  return std::any_of(traffic.trailers().begin(), traffic.trailers().end(),
                     [&](const auto &part) {
                       return world::footprints_overlap(own, part, padding);
                     });
}

struct Service {
  const Departure *departure{};
  const Pattern *pattern{};
  double start{};
  Day service_day{};
  float station{}, waiting{};
  bool finished{}, holding{};
  ScheduledBus bus;
  Id blocker{}, passing{};
  float blocked_seconds{}, pass_remaining{};
  bool overlapping{};

  const Track &path() const { return *pattern->track; }
  void seed(const Departure &run, const Pattern &schedule, Day day,
            double origin, float elapsed) {
    departure = &run;
    pattern = &schedule;
    start = origin;
    service_day = day;
    bus.id = run.id;
    bus.line = run.trip->line;
    bus.destination = run.trip->destination;
    bus.group = run.tour->group;
    bus.service = run.line->name;
    bus.trip_name = run.trip->name;
    bus.tour = run.tour_id;
    bus.trip = run.trip_id;
    const auto &stops = path().stands;
    // At the exact advertised departure the vehicle is still at
    // the first platform. The next physical step releases the hold.
    // This also gives a newly selected duty its full opening call.
    if (elapsed > schedule.departures.front())
      while (bus.stop + 1 < stops.size() &&
             elapsed >= schedule.departures[bus.stop])
        ++bus.stop;
    const auto i = bus.stop;
    bus.next_stop = schedule.names[i];
    if (i == 0 || elapsed >= schedule.arrivals[i]) {
      station = stops[i];
      waiting = std::max(0.f, elapsed - schedule.arrivals[i]);
      holding = bus.stopped = true;
      bus.boarding = !schedule.waypoint[i];
      if (bus.boarding)
        bus.doors = std::clamp(
            std::min(waiting, schedule.departures[i] - elapsed) / door_time,
            0.f, 1.f);
    } else {
      const float from = schedule.departures[i - 1],
                  duration = schedule.arrivals[i] - from;
      const float t = std::clamp((elapsed - from) / duration, 0.f, 1.f);
      station = std::lerp(stops[i - 1], stops[i], t);
      bus.speed =
          std::min({path().limit(station), (stops[i] - stops[i - 1]) / duration,
                    decelerate(0, stops[schedule.halt[i]] - station)});
    }
    bus.transform = path().pose(station);
  }
};

// Retire the expensive physical actor with its tile, keeping only the
// remaining time to its next stop. While absent it follows the timetable's
// running times and minimum passenger dwells. A hold at a waypoint would
// put a phantom stopped bus on the road, so those transfers take no time.
struct Deferred {
  const Departure *run;
  const Pattern *schedule;
  Id actor_id;
  Day service_day;
  double start;
  Index stop;
  navigation::CallWindow window;

  double minimum() const {
    return stop > 0 && stop + 1 < schedule->calls.size() &&
                   schedule->waypoint[stop]
               ? 0.
               : dwell;
  }
  Deferred(const Service &service, double clock)
      : run(service.departure), schedule(service.pattern),
        actor_id(service.bus.id), service_day(service.service_day),
        start(service.start), stop(service.bus.stop) {
    double arrival = clock - service.waiting;
    if (!service.holding && stop) {
      const auto &path = schedule->track->stands;
      const auto span = path[stop] - path[stop - 1];
      const auto remaining =
          span > 0 ? std::clamp((path[stop] - service.station) / span, 0.f, 1.f)
                   : 0.f;
      arrival = clock + remaining * (schedule->arrivals[stop] -
                                     schedule->departures[stop - 1]);
    }
    window = navigation::CallWindow::at(
        arrival, start + schedule->departures[stop], minimum());
    if (service.finished)
      window.departure = clock;
  }
  void advance() {
    ++stop;
    window =
        window.next(schedule->arrivals[stop] - schedule->departures[stop - 1],
                    start + schedule->departures[stop], minimum());
  }
  std::optional<Service> resume(double clock) const {
    Service actor;
    if (!stop && clock < window.arrival) {
      // A closed terminal stand remains occupied until the ordinary
      // opening window. Waiting time is signed only for this hold.
      actor.seed(*run, *schedule, service_day, start,
                 schedule->arrivals.front());
      actor.waiting = static_cast<float>(clock - window.arrival);
      actor.bus.boarding = false;
      actor.bus.doors = 0;
    } else if (clock < window.arrival) {
      const double t = schedule->arrivals[stop] - (window.arrival - clock);
      const auto low = std::nextafter(schedule->departures[stop - 1],
                                      std::numeric_limits<float>::infinity());
      const auto high = std::nextafter(schedule->arrivals[stop],
                                       -std::numeric_limits<float>::infinity());
      if (low > high)
        return {};
      const float elapsed = std::clamp(static_cast<float>(t), low, high);
      actor.seed(*run, *schedule, service_day, start, elapsed);
      actor.bus.delay = static_cast<float>(clock - start - elapsed);
    } else {
      actor.seed(*run, *schedule, service_day, start, schedule->arrivals[stop]);
      actor.waiting = static_cast<float>(clock - window.arrival);
      actor.bus.delay = std::max(
          0.f, static_cast<float>(clock - start - schedule->departures[stop]));
      const float left = static_cast<float>(window.departure - clock);
      if (actor.bus.boarding)
        actor.bus.doors =
            std::clamp(std::min(actor.waiting, left) / door_time, 0.f, 1.f);
    }
    actor.bus.id = actor_id;
    return actor;
  }
};

// In a running session available regions can be reused. A map-wide duty
// search needs only the path and stop data, without displayed scenery.
struct RoadMap {
  const TerrainMap &map;
  world::Loader &loader;
  const std::vector<Point3> &origins;
  const Options &options;
  const std::map<Index, Region> *loaded{};
};

struct TimetableRoutes {
  std::unique_ptr<navigation::Catalog> catalog;
  std::vector<std::string> warnings;
  navigation::Calendar calendar;
  Day date{};
  std::vector<Departure> departures;
  std::map<std::pair<std::string, Index>, Pattern> patterns;
  std::map<std::string, Track> tracks;
  std::map<Id, Index> stop_tiles;
  std::map<Index, Region> regions;
  const navigation::Tour *reserved{};
  Day reserved_day{};

  void read(const Content &content, const fs::path &map, const Options &options,
            const Selection *selection = nullptr, bool roads = true) {
    date = Day(options.date);
    const auto folder = fs::is_directory(map) ? map : map.parent_path();
    catalog = std::make_unique<navigation::Catalog>(
        content, folder, options.selection.service_date,
        options.timetable_project);
    warnings = catalog->warnings;
    try {
      calendar.load(content.find(folder, "Holidays.txt"));
    } catch (const std::runtime_error &e) {
      if (!selection)
        throw;
      warnings.emplace_back(e.what());
    }
    if (!roads)
      return;
    stop_tiles = station_tiles(*catalog->timetable);
    Id next_id = selection ? 0x80000000u : 1u;
    // User lines identify scheduled public vehicles on the supplied
    // maps. Keep the depot movements belonging to those tours, too.
    for (const auto &line : catalog->lines) {
      if (!line.user_allowed)
        continue;
      for (Index t = 0; t < line.tours.size(); ++t) {
        const auto &tour = line.tours[t];
        const auto block = static_cast<Id>(departures.size());
        for (Index i = 0; i < tour.trips.size(); ++i) {
          const auto &trip = tour.trips[i];
          if (!trip.available || trip.stops < 2 || !trip.first_stop ||
              !trip.last_stop)
            continue;
          bool assigned = false;
          if (selection && selection->vehicle.schedule == line.file &&
              options.selection.tour == t) {
            if (options.duty) {
              reserved = &tour;
              reserved_day = Day(options.duty->service_day);
            } else
              assigned = i >= options.selection.trip &&
                         i - options.selection.trip < options.trip_count;
          }
          if (selection &&
              key(selection->vehicle.schedule.extension().string()) == ".ttp" &&
              key(platform::utf8(selection->vehicle.schedule.stem())) ==
                  key(trip.name))
            assigned = true;
          departures.push_back({&line, &tour, &trip, t, i,
                                assigned ? 0u : next_id++, block, assigned});
        }
      }
    }
    // Preserve the historical IDs of every unassigned service and
    // reserve a disjoint tail for withdrawals. The index stays in
    // tour order and its addresses never change during a session.
    for (auto &run : departures)
      if (run.assigned)
        run.id = next_id++;
  }

  // Retain just path and marker data for timetable tiles. No presentation
  // assets, collision meshes or actors are requested for off-screen regions.
  void region(const RoadMap &landscape, Index tile) {
    if (regions.contains(tile) || tile >= landscape.origins.size())
      return;
    Region result;
    result.origin = landscape.origins[tile];
    if (landscape.loaded && landscape.loaded->contains(tile)) {
      const auto &source = landscape.loaded->at(tile).tile;
      result.tile.paths = source.paths;
      result.tile.stops = source.stops;
    } else {
      auto world = landscape.loader.load(tile);
      if (landscape.options.project)
        landscape.options.project->apply(world, landscape.map);
      result.tile.paths = std::move(world.paths);
      result.tile.stops = std::move(world.stops);
    }
    regions.emplace(tile, std::move(result));
  }

  const Pattern *pattern(const RoadMap &landscape, const Departure &run) {
    const auto &trip = *run.trip;
    auto [where, fresh] =
        patterns.try_emplace(std::pair{trip.name, trip.profile});
    auto &pattern = where->second;
    if (fresh) {
      try {
        const auto file = catalog->timetable->file(trip.name + ".ttp");
        ScheduleSelection selection;
        selection.profile = trip.profile;
        selection.timetable = catalog->timetable;
        auto timetable = Schedule::load(file, selection);
        auto track = tracks.find(trip.name);
        if (track == tracks.end()) {
          Route route;
          route.prepare(timetable, file);
          for (const auto &leg : route.legs)
            for (const auto &ref : leg)
              region(landscape, ref.tile);
          for (const auto &section : timetable.tracks)
            for (const auto &call : section.stations)
              region(landscape, call.tile);
          for (const auto &station : timetable.stops) {
            if (auto it = stop_tiles.find(station.object_id);
                it != stop_tiles.end())
              region(landscape, it->second);
          }
          route.bind(regions, timetable);
          Track shape;
          shape.build(route);
          track = tracks.emplace(trip.name, std::move(shape)).first;
        }
        if (track->second.stands.size() != timetable.stops.size())
          throw std::runtime_error("timetable and platform count differ");
        pattern.load(timetable);
        pattern.track = &track->second;
      } catch (const std::runtime_error &e) {
        warnings.push_back(trip.name + " " + e.what());
      }
    }
    return pattern.track ? &pattern : nullptr;
  }

  std::optional<Service> at(double clock, const RoadMap &landscape,
                            const Departure &run) {
    if (run.assigned)
      return {};
    const auto when =
        navigation::service_time(clock, run.trip->departure, run.trip->arrival);
    if (!when)
      return {};
    const Day day = date + std::chrono::days{when->day};
    if ((reserved == run.tour && day == reserved_day) ||
        !calendar.valid(run.tour->days, day))
      return {};
    const auto *schedule = pattern(landscape, run);
    if (!schedule || when->elapsed >= schedule->departures.back())
      return {};
    Service candidate;
    candidate.seed(run, *schedule, day, clock - when->elapsed,
                   static_cast<float>(when->elapsed));
    return candidate;
  }
};
} // namespace

TrafficPlayer traffic_player(const vehicle::Bus &bus) {
  TrafficPlayer snapshot;
  snapshot.head = player(bus);
  const auto &state = bus.state();
  snapshot.position = state.position;
  snapshot.date = state.date;
  snapshot.time = state.time;
  for (const auto &t : bus.trailers())
    snapshot.trailers.at(snapshot.trailer_count++) =
        player_part(t.transform(), t.spec, t.speed, true);
  return snapshot;
}
void step_traffic(world::Traffic &traffic, float dt, const vehicle::Bus &bus) {
  const auto snapshot = traffic_player(bus);
  traffic.step(dt, snapshot.head.transform, snapshot.head.length,
               snapshot.head.width, snapshot.parts());
}

struct ScheduledTraffic::Data : TimetableRoutes {
  bool tight_bounds = false;
  Index limit{};
  float radius{}, until_scan{};
  std::vector<Service> active;
  std::map<Id, Deferred> deferred;
  std::set<Id> player_stands;
  double previous_clock{};
  std::vector<ScheduledBus> published;
  std::unordered_map<std::uint32_t, Mat4> previous_poses;
  RailTimetable rail;
  bool rail_enabled = false;
  std::vector<Agent> bodies;

  void index(const Content &content, const Selection &selection,
             const Options &options, Landscape &landscape) {
    radius = std::max(80.f, options.range);
    const auto folder = fs::is_directory(selection.map)
                            ? selection.map
                            : selection.map.parent_path();
    read(content, folder, options, &selection, limit != 0);
    if (options.trains) {
      try {
        rail.load(content, folder, options, *catalog, landscape, warnings);
        rail_enabled = true;
      } catch (const std::runtime_error &e) {
        warnings.emplace_back(std::string("Rail timetable, ") + e.what());
      }
    }
  }

  bool clear(const Agent &own, const Agent &observer,
             const world::Traffic &traffic, float padding, Id passing = 0,
             Id *blocker = nullptr) const {
    if (player_overlap(own, observer, traffic, padding))
      return false;
    if (traffic.overlaps_population(own, padding, tight_bounds))
      return false;
    for (const auto &train : traffic.trains())
      if (world::footprints_overlap(own, train, padding))
        return false;
    for (const auto &other : active) {
      if (other.bus.id != own.id && other.bus.id != passing &&
          world::footprints_overlap(own, footprint(other.bus), padding)) {
        if (blocker)
          *blocker = other.bus.id;
        return false;
      }
    }
    return true;
  }

  // Do not turn a through platform into a parking bay. The player's
  // actual arrival can differ substantially from the timetable. Keep
  // all their calls free and check nearby scheduled terminal movements
  // on the calendar, including trips carried over from the previous day.
  bool available(const Departure &before,
                 const navigation::StandWait &wait) const {
    const auto marker = before.trip->last_stop;
    if (player_stands.contains(marker))
      return false;
    for (const auto &other : departures) {
      if (other.tour == before.tour)
        continue;
      const auto occupied = [&](float event) {
        const auto day = wait.use_day(event);
        return day &&
               calendar.valid(other.tour->days, date + std::chrono::days{*day});
      };
      if ((other.trip->first_stop == marker &&
           occupied(other.trip->departure)) ||
          (other.trip->last_stop == marker && occupied(other.trip->arrival)))
        return false;
    }
    return true;
  }

  bool transfer(Deferred &saved, const RoadMap &roads, bool visible) {
    const auto *next = saved.run + 1;
    if (next == departures.data() + departures.size() || next->assigned ||
        next->tour != saved.run->tour ||
        next->trip_id != saved.run->trip_id + 1 ||
        next->trip->first_stop != saved.run->trip->last_stop ||
        next->trip->departure < saved.run->trip->departure)
      return false;
    const double start =
        saved.start - saved.run->trip->departure + next->trip->departure;
    const navigation::StandWait wait{saved.window.departure, start};
    const bool layover = wait.closed <= start - 12;
    if (layover && (!wait.continuous(0, 1) || !available(*saved.run, wait)))
      return false;
    const auto *onward = pattern(roads, *next);
    if (!onward || onward->track->valid_from)
      return false;
    const auto &before = *saved.schedule->track;
    const auto &after = *onward->track;
    const auto a = before.pose(before.stands.back()),
               b = after.pose(after.stands.front());
    const auto facing = dot(a.vector({0, 0, 1}), b.vector({0, 0, 1}));
    const auto delta = a.point({}) - b.point({});
    if (horizontal(a.point({}), b.point({})) > 7 || std::abs(delta.y) > 2 ||
        facing < .6f)
      return false;
    // A marker can refer to several adjacent lanes. A late, dormant
    // duty can use the joined guide but a visible bus must keep the
    // same position and heading when the destination changes.
    if (!wait.continuous(length(delta), facing)) {
      if (visible || layover)
        return false;
      saved.actor_id = next->id;
    }
    const bool shared =
        !saved.schedule->waypoint.back() && !onward->waypoint.front();
    saved.run = next;
    saved.start = start;
    saved.schedule = onward;
    saved.stop = 0;
    saved.window = saved.window.transfer(start + onward->arrivals.front(),
                                         start + onward->departures.front(),
                                         dwell, shared);
    return true;
  }

  bool carry(Deferred &saved, double clock, const RoadMap &roads) {
    // Strictly increasing stop or departure index, with at most one
    // record per indexed tour. Never displace tomorrow's occurrence.
    while (clock >= saved.window.departure) {
      if (clock - saved.start >= 86400)
        return false;
      if (saved.stop + 1 < saved.schedule->calls.size()) {
        saved.advance();
        continue;
      }
      if (!transfer(saved, roads, false))
        return false;
    }
    return clock - saved.start < 86400;
  }

  void acquire(double clock, Landscape &landscape, const Agent &observer) {
    if (active.size() >= limit)
      return;
    const RoadMap roads{landscape.map, landscape.loader, landscape.origins,
                        landscape.options, &landscape.loaded};
    for (auto it = deferred.begin(); it != deferred.end();) {
      if (carry(it->second, clock, roads))
        ++it;
      else
        it = deferred.erase(it);
    }
    std::vector<std::pair<float, Service>> candidates;
    for (const auto &run : departures) {
      if (std::any_of(active.begin(), active.end(), [&](const auto &current) {
            return current.departure->tour == run.tour;
          }))
        continue;
      const auto memory = deferred.find(run.block);
      if (memory != deferred.end() && memory->second.run != &run)
        continue;
      auto candidate = memory == deferred.end() ? at(clock, roads, run)
                                                : memory->second.resume(clock);
      if (!candidate)
        continue;
      const auto position = candidate->bus.transform.point({});
      const float gap = horizontal(observer.transform.point({}), position);
      if (gap > radius || gap < 25 || !landscape.tile_at(position))
        continue;
      candidates.emplace_back(gap, std::move(*candidate));
    }
    std::stable_sort(
        candidates.begin(), candidates.end(),
        [](const auto &a, const auto &b) { return a.first < b.first; });
    for (auto &[distance, service] : candidates) {
      if (active.size() >= limit)
        break;
      if (std::any_of(active.begin(), active.end(), [&](const auto &current) {
            return current.departure->tour == service.departure->tour;
          }))
        continue;
      if (clear(footprint(service.bus), observer, landscape.traffic, 1.2f)) {
        deferred.erase(service.departure->block);
        active.push_back(std::move(service));
      }
    }
  }

  // Only closed chains qualify. A queue ending at a signal, boarding bus
  // or external obstacle has no outgoing edge at its head.
  void recover_deadlocks() {
    if (std::ranges::none_of(active, [](const Service &actor) {
          return actor.blocked_seconds >= deadlock_wait;
        }))
      return;
    std::unordered_map<Id, Service *> waiting;
    for (auto &actor : active)
      if (actor.blocked_seconds >= deadlock_wait && !actor.passing)
        waiting.emplace(actor.bus.id, &actor);
    for (auto &start : active) {
      if (start.blocked_seconds < deadlock_wait || start.passing)
        continue;
      auto *actor = &start;
      // Only the lowest ID in a cycle can complete a walk. Bound walks
      // from queues that enter a cycle without returning to their start.
      for (Index hops = 0; hops < waiting.size(); ++hops) {
        const auto next = waiting.find(actor->blocker);
        if (next == waiting.end() || next->second->bus.id < start.bus.id)
          break;
        actor = next->second;
        if (actor == &start) {
          start.passing = start.blocker;
          start.pass_remaining = pass_timeout;
          start.overlapping = false;
          break;
        }
      }
    }
  }

  void move(Service &actor, float dt, double clock,
            const world::Traffic &traffic, const Agent &observer) {
    auto &bus = actor.bus;
    const auto &path = actor.path();
    const auto &pattern = *actor.pattern;
    const auto i = bus.stop;
    const auto future = path.pose(actor.station + 18).vector({0, 0, 1});
    const float side = dot(future, bus.transform.vector({1, 0, 0}));
    bus.blinker = side < -.4f ? 1 : side > .4f ? 2 : 0;
    const float elapsed = float(clock - actor.start);
    if (actor.holding) {
      actor.blocker = actor.passing = 0;
      actor.blocked_seconds = 0;
      bus.speed = 0;
      bus.stopped = true;
      bus.braking = false;
      actor.waiting += dt;
      if (actor.waiting < 0)
        return;
      bus.boarding = !pattern.waypoint[i];
      const float remaining =
          std::max(dwell - actor.waiting, pattern.departures[i] - elapsed);
      bus.doors =
          bus.boarding
              ? std::clamp(std::min(actor.waiting, remaining) / door_time, 0.f,
                           1.f)
              : 0;
      bus.delay = std::max(0.f, elapsed - pattern.departures[i]);
      if (remaining > 0)
        return;
      if (i + 1 == path.stands.size()) {
        actor.finished = true;
        return;
      }
      bus.next_stop = pattern.names[++bus.stop];
      actor.holding = bus.boarding = false;
      actor.waiting = 0;
      return;
    }

    const float distance = path.stands[i] - actor.station;
    const float leg = path.stands[i] - path.stands[i - 1];
    const float from = pattern.departures[i - 1], to = pattern.arrivals[i];
    const float t = leg > 0 ? std::clamp(1 - distance / leg, 0.f, 1.f) : 1;
    bus.delay = elapsed - std::lerp(from, to, t);
    float desired = path.limit(actor.station);
    // Budget for the time spent braking to zero at the next platform.
    if (to - elapsed > 4)
      desired = std::min(desired, std::max(2.f, distance / (to - elapsed - 3)));
    float room = std::min(path.stands[pattern.halt[i]] - actor.station,
                          path.signal_room(actor.station, traffic, bus.speed));

    const auto position = bus.transform.point({});
    const auto forward = bus.transform.vector({0, 0, 1}),
               right = bus.transform.vector({1, 0, 0});
    auto yield = [&](const Agent &target) {
      const auto delta = target.transform.point({}) - position;
      const float ahead = dot(delta, forward);
      if (std::abs(delta.y) > 2.5f || ahead <= 0 || ahead > 70)
        return;
      const auto facing = target.transform.vector({0, 0, 1});
      if (dot(facing, forward) < -.5f) {
        if (target.kind == 1) {
          // A platform crossing can meet a turning bus almost
          // head-on. Keep space in front of the nose for the
          // pedestrian before the bus closes the walking lane.
          if (ahead > 22 || target.speed < .25f ||
              std::abs(dot(delta, right)) > 10)
            return;
          std::array<Mat4, 11> poses;
          const auto count = traffic.preview(target.id, poses, .5f);
          auto walker = target, probe = footprint(bus);
          for (float d = 0; d < std::min(room, 14.f); d += .5f) {
            probe.transform = path.pose(actor.station + d);
            for (Index j = 0; j < count; ++j) {
              walker.transform = poses[j];
              if (!world::footprints_overlap(probe, walker, .20f))
                continue;
              if (d > 0)
                room = std::min(room, d - 1);
              return;
            }
          }
          return;
        }
        // A left turn can sweep the nose into an oncoming through
        // lane. Wait before entering that lane so a car does not
        // become trapped against the side of the approaching bus.
        if (target.kind != 0 || ahead > 45)
          return;
        const auto turn = path.pose(actor.station + 14).vector({0, 0, 1});
        const bool bus_turn =
            dot(turn, right) <= -.28f && dot(facing, forward) <= -.85f;
        // An opposing car committed to a signalled left turn
        // can cross a through bus's path. Leave it space to
        // finish, including the last part of its turning arc.
        const bool car_turn =
            target.blinker == 2 && ahead < 30 && target.speed > .25f;
        if (!bus_turn && !car_turn)
          return;
        // Use the car's selected lane, including its bend and
        // signal. A straight extrapolation across a paired curve
        // would stop both vehicles while their lanes diverge.
        std::array<Mat4, 46> poses;
        const auto count = traffic.preview(
            target.id, std::span(poses).first(std::size_t(
                           std::clamp(1 + target.speed * 3.5f, 13.f, 46.f))));
        if (!bus_turn &&
            (!count || dot(poses[count - 1].vector({0, 0, 1}), right) < .45f))
          return;
        Agent car = target, probe = footprint(bus);
        for (float d = 0; d < std::min(room, 22.f); d += 1.f) {
          probe.transform = path.pose(actor.station + d);
          for (Index j = 0; j < count; ++j) {
            car.transform = poses[j];
            if (!world::footprints_overlap(probe, car, .15f))
              continue;
            // Once committed, let the bus leave the crossing.
            // clear() still checks every physical body at the
            // next pose before any forward motion is applied.
            if (d > 0)
              room = std::min(room, d - (bus_turn ? 1.f : 2.f));
            return;
          }
        }
        return;
      }
      const float projected = std::abs(dot(facing, right));
      const float width =
          (vehicle_width + target.width + projected * target.length) * .5f;
      if (std::abs(dot(delta, right)) > width + .1f)
        return;
      // A car turning alongside can be ahead of our centre point
      // while its front is still behind our bumper. Its lateral
      // projection can touch the 10 cm preview allowance and
      // create a mutual wait. Let the leading bus clear the turn
      // if the full oriented-body test below accepts each pose.
      if (target.kind == 0 && target.speed < .5f &&
          dot(facing, forward) > .9f &&
          ahead + .5f * target.length < .5f * vehicle_length &&
          std::abs(dot(delta, right)) >= width - .05f)
        return;
      float gap = ahead - (vehicle_length + target.length) * .5f - 1.3f;
      if (bus.stopped && target.speed < .1f && gap < 1.5f) {
        // On a junction a stationary adjacent car can appear to occupy
        // our tangent even when the timetable's curved path clears it.
        // Verify the complete short sweep before releasing the hold.
        Agent probe = footprint(bus);
        const float horizon =
            std::min(12.f, path.stands[pattern.halt[i]] - actor.station);
        float safe_distance = 0;
        for (float d = 0; d <= horizon; d += .5f) {
          probe.transform = path.pose(actor.station + d);
          if (world::footprints_overlap(probe, target, .15f))
            break;
          safe_distance = d;
        }
        if (safe_distance >= horizon - .5f)
          return;
        // Approach the actual swept conflict at low speed instead of
        // remaining indefinitely at an exaggerated tangent clearance.
        gap = std::max(gap, safe_distance - 1.f);
      }
      const float follow = std::max(0.f, dot(facing, forward) * target.speed);
      desired = std::min(desired, decelerate(follow, gap - bus.speed * .9f));
      if (follow < .4f || gap < 1.f)
        room = std::min(room, gap);
    };
    yield(observer);
    for (const auto &trailer : traffic.trailers())
      yield(trailer);
    for (const auto &agent : traffic.agents())
      yield(agent);
    for (const auto &car : traffic.trains())
      yield(car);
    Id blocker = 0;
    actor.pass_remaining = std::max(0.f, actor.pass_remaining - dt);
    bool passing = false;
    for (const auto &other : active) {
      if (other.bus.id == bus.id)
        continue;
      const auto target = footprint(other.bus);
      if (other.bus.id == actor.passing) {
        // Expire an unused pass, but never restore collision mid-overlap.
        const bool contact =
            world::footprints_overlap(footprint(bus), target, .15f);
        if (contact || (!actor.overlapping && actor.pass_remaining > 0)) {
          actor.overlapping = contact;
          passing = true;
          continue;
        }
      }
      const bool can_move = room > 0 && desired > 0;
      yield(target);
      if (can_move && (room <= 0 || desired <= 0))
        blocker = target.id;
    }
    if (!passing)
      actor.passing = 0;
    room = std::max(0.f, room);
    desired = std::min(desired, decelerate(0, room));
    const float next_speed = std::clamp(
        desired, std::max(0.f, bus.speed - 2.25f * dt), bus.speed + 1.25f * dt);
    const float travel = std::min(room, (next_speed + bus.speed) * .5f * dt);
    Agent next = footprint(bus);
    next.transform = path.pose(actor.station + travel);
    Id contact = 0;
    const bool free =
        clear(next, observer, traffic, .04f, actor.passing, &contact);
    if (!free)
      blocker = contact;
    if (actor.passing || (free && travel > 0))
      blocker = 0;
    if (!blocker || actor.blocker != blocker)
      actor.blocked_seconds = 0;
    if (blocker)
      actor.blocked_seconds += dt;
    actor.blocker = blocker;
    if (free) {
      actor.station += travel;
      bus.transform = next.transform;
    }
    bus.braking = !free || next_speed + .01f < bus.speed;
    bus.speed = free && travel < room ? next_speed : 0;
    bus.stopped = bus.speed < .05f;
    while (bus.stop < pattern.halt[i] && path.stands[bus.stop] <= actor.station)
      bus.next_stop = pattern.names[++bus.stop];
    if (bus.stop == pattern.halt[i] &&
        path.stands[bus.stop] - actor.station < .02f && bus.speed < .3f) {
      bus.speed = 0;
      actor.holding = bus.stopped = true;
      bus.boarding = !pattern.waypoint[bus.stop];
      actor.waiting = 0;
      // A short approach can end before our tail clears the waiting bus.
      // Let it finish the separation while we serve this platform.
      if (actor.passing) {
        for (auto &other : active)
          if (other.bus.id == actor.passing && !other.passing &&
              world::footprints_overlap(footprint(bus), footprint(other.bus),
                                        .04f)) {
            other.passing = bus.id;
            other.overlapping = true;
          }
        actor.passing = 0;
      }
    }
  }

  void step(float dt, Landscape &landscape, const TrafficPlayer &state) {
    tight_bounds = landscape.options.traffic_bounds;
    const auto &observer = state.head;
    if (dt == 0) {
      active.clear();
      deferred.clear();
      until_scan = 0;
    }
    const double clock =
        static_cast<double>((Day(state.date) - date).count()) * 86400. +
        state.time;
    if (rail_enabled)
      rail.step(calendar, clock, state.position, landscape);
    if (!limit)
      return;
    std::erase_if(active, [&](const Service &service) {
      auto p = service.bus.transform.point({});
      const bool retire = service.finished ||
                          horizontal(p, state.position) > radius * 1.25f ||
                          !landscape.tile_at(p) ||
                          player_overlap(footprint(service.bus), observer,
                                         landscape.traffic, 0);
      if (retire)
        deferred.insert_or_assign(service.departure->block,
                                  Deferred(service, previous_clock));
      return retire;
    });
    previous_clock = clock;
    until_scan -= dt;
    if (until_scan <= 0) {
      acquire(clock, landscape, observer);
      until_scan = 1;
    }
    previous_poses.clear();
    if (dt > 0)
      for (const auto &bus : published)
        previous_poses.emplace(bus.id, bus.transform);
    published.clear();
    bodies.clear();
    for (auto &service : active) {
      if (dt > 0)
        move(service, dt, clock, landscape.traffic, observer);
      if (service.finished) {
        const RoadMap roads{landscape.map, landscape.loader, landscape.origins,
                            landscape.options, &landscape.loaded};
        Deferred terminal(service, clock);
        if (!transfer(terminal, roads, true))
          continue;
        auto next = terminal.resume(clock);
        if (!next || !landscape.tile_at(next->bus.transform.point({})) ||
            !clear(footprint(next->bus), observer, landscape.traffic, .04f))
          continue;
        service = std::move(*next);
      }
      published.push_back(service.bus);
      bodies.push_back(footprint(service.bus));
    }
    recover_deadlocks();
    landscape.traffic.set_buses(bodies);
  }
};

ScheduledTraffic::ScheduledTraffic() : data(std::make_unique<Data>()) {}
ScheduledTraffic::~ScheduledTraffic() = default;
ScheduledTraffic::ScheduledTraffic(ScheduledTraffic &&) noexcept = default;
ScheduledTraffic &
ScheduledTraffic::operator=(ScheduledTraffic &&) noexcept = default;

void ScheduledTraffic::start(const Content &content, const Selection &selection,
                             const Options &options, Landscape &landscape,
                             const vehicle::Bus &vehicle, Index limit) {
  data = std::make_unique<Data>();
  landscape.traffic.set_buses({});
  landscape.traffic.set_rail({}, {});
  if (!limit && !options.trains)
    return;
  data->limit = std::min<Index>(limit, 128);
  if (const auto &schedule = vehicle.host().schedule)
    for (const auto &call : schedule->stops)
      data->player_stands.insert(call.object_id);
  try {
    data->index(content, selection, options, landscape);
    data->step(0, landscape, traffic_player(vehicle));
  } catch (const std::runtime_error &error) {
    data->warnings.emplace_back(error.what());
    data->limit = 0;
  }
}
void ScheduledTraffic::step(float dt, Landscape &landscape,
                            const vehicle::Bus &bus) {
  step(dt, landscape, traffic_player(bus));
}
void ScheduledTraffic::step(float dt, Landscape &landscape,
                            const TrafficPlayer &snapshot) {
  if (!(dt >= 0 && dt <= 1))
    throw std::invalid_argument("invalid scheduled traffic step");
  if (data->limit || data->rail_enabled)
    data->step(dt, landscape, snapshot);
}
void ScheduledTraffic::reserve_trip(const fs::path &file,
                                    const ScheduleSelection &choice,
                                    const Schedule &schedule,
                                    Landscape &landscape) {
  data->player_stands.clear();
  for (const auto &call : schedule.stops)
    data->player_stands.insert(call.object_id);
  for (auto &run : data->departures) {
    if (run.line->file != file || run.tour_id != choice.tour ||
        run.trip_id != choice.trip)
      continue;
    run.assigned = true;
    data->deferred.erase(run.block);
    // A transferred bus can still have its previous trip's actor ID.
    for (auto it = data->active.begin(); it != data->active.end();) {
      if (it->departure != &run) {
        ++it;
        continue;
      }
      const auto id = it->bus.id;
      std::erase_if(data->published,
                    [id](const auto &bus) { return bus.id == id; });
      std::erase_if(data->bodies,
                    [id](const auto &body) { return body.id == id; });
      data->previous_poses.erase(id);
      it = data->active.erase(it);
      landscape.traffic.set_buses(data->bodies);
    }
    break;
  }
  data->until_scan = 0;
}

void ScheduledTraffic::release_duty() noexcept {
  data->reserved = nullptr;
  for (auto &run : data->departures)
    run.assigned = false;
  data->player_stands.clear();
  data->until_scan = 0;
}
Mat4 ScheduledTraffic::pose(const ScheduledBus &bus, float fraction) const {
  if (fraction >= 1)
    return bus.transform;
  const auto previous = data->previous_poses.find(bus.id);
  if (previous == data->previous_poses.end() ||
      length(previous->second.point({}) - bus.transform.point({})) > 5.f)
    return bus.transform;
  return world::interpolate_pose(previous->second, bus.transform, fraction);
}
const std::vector<ScheduledBus> &ScheduledTraffic::buses() const {
  return data->published;
}
const std::vector<ScheduledTrain> &ScheduledTraffic::trains() const {
  return data->rail.trains();
}
std::vector<RailModelFile>
ScheduledTraffic::approaching_rail(Point3 observer) const {
  return data->rail.approaching(observer);
}
const std::vector<std::string> &ScheduledTraffic::warnings() const {
  return data->warnings;
}

std::string DutyState::serialize() const {
  if (!service_day.ok() || int(service_day.year()) < 1 ||
      int(service_day.year()) > 9999 || !stop_id ||
      !(station >= 0 && station < 200000) || !(speed >= 0 && speed <= 13.4f) ||
      std::signbit(station) || std::signbit(speed))
    throw std::invalid_argument("invalid scheduled duty state");
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "D1 " << date_string(service_day) << ' ' << stop_id << ' ' << reference
      << ' ' << std::setprecision(std::numeric_limits<float>::max_digits10)
      << station << ' ' << speed << ' ' << identity;
  return out.str();
}

DutyState DutyState::parse(std::string_view text) {
  if (text.size() > 128)
    throw std::invalid_argument("oversized scheduled duty state");
  std::istringstream in{std::string(text)};
  in.imbue(std::locale::classic());
  std::string tag, date;
  DutyState d;
  if (!(in >> tag >> date >> d.stop_id >> d.reference >> d.station >> d.speed >>
        d.identity) ||
      tag != "D1")
    throw std::invalid_argument("invalid scheduled duty fields");
  d.service_day = parse_date(date);
  if (d.serialize() != text)
    throw std::invalid_argument("noncanonical scheduled duty state");
  return d;
}

namespace {
using Date = TimetableData::Date;

void require_duty(bool ok, std::string_view error) {
  if (!ok)
    throw std::invalid_argument("Scheduled duty: " + std::string(error));
}

struct Atlas {
  TerrainMap map;
  std::vector<Point3> origins;
  world::Loader loader;
  Atlas(const Content &content, const fs::path &folder, const Options &o,
        Index reference)
      : map(TerrainMap::load(folder)),
        loader(content, folder, map, o.selection.service_date,
               o.junction_grades) {
    if (o.project)
      o.project->apply(map, folder);
    require_duty(reference < map.tiles.size(), "unknown route reference tile");
    origins = world::tile_origins(map, reference);
  }
};

// Detect changed inputs between the search, takeover and replay. Only
// logical names, timetable data and the resolved transfer enter this key.
// Neither an installation path nor the scheduler's ephemeral ID belongs in it.
std::uint64_t identity(const TimetableRoutes &routes, const Departure &run,
                       const Pattern &pattern, const DutyState &state,
                       Index row, Date date, float time,
                       const SavedPose &pose) {
  std::uint64_t value = 14695981039346656037ULL;
  auto number = [&](std::uint64_t v) {
    for (unsigned j = 0; j < 8; ++j)
      value = (value ^ ((v >> (8 * j)) & 255)) * 1099511628211ULL;
  };
  auto real = [&](float v) { number(std::bit_cast<std::uint32_t>(v)); };
  auto text = [&](std::string_view s) {
    number(s.size());
    for (char c : s)
      value = (value ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
  };
  text(platform::utf8(routes.catalog->timetable->map_folder.filename()));
  text(routes.catalog->timetable->project_id);
  text(platform::utf8(run.line->file.filename()));
  text(run.tour->name);
  text(run.tour->group);
  number(run.tour_id);
  number(static_cast<unsigned>(run.tour->days));
  number(run.trip_id);
  number(run.trip->profile);
  text(run.trip->name);
  text(run.trip->line);
  text(run.trip->destination);
  real(run.trip->departure);
  real(run.trip->arrival);
  number(pattern.calls.size());
  for (const auto &stop : pattern.calls) {
    number(stop.object_id);
    number(stop.stopping);
    text(to_utf8(stop.name));
    real(stop.distance);
    real(stop.arrival);
    real(stop.departure);
  }
  number(state.stop_id);
  number(state.reference);
  number(row);
  text(date_string(state.service_day));
  text(date_string(date));
  real(time);
  real(state.speed);
  real(state.station);
  number(static_cast<unsigned>(pose.tile_x));
  number(static_cast<unsigned>(pose.tile_z));
  real(pose.position.x);
  real(pose.position.y);
  real(pose.position.z);
  for (float q : pose.rotation)
    real(q);
  return value;
}

SavedPose pose_at(const TerrainMap &map, const std::vector<Point3> &origins,
                  const Mat4 &location) {
  const auto p = location.point({}), f = location.vector({0, 0, 1});
  const float half = .5f * std::atan2(f.x, f.z);
  require_duty(std::isfinite(p.x + p.y + p.z + half),
               "non-finite path transform");
  for (Index i = 0; i < map.tiles.size(); ++i) {
    const auto &tile = map.tiles[i];
    const auto q = p - origins[i];
    if (!tile.available() || q.x < 0 || q.z < 0 || q.x > tile.width ||
        q.z > tile.width || map.find(tile.x, tile.z) != i)
      continue;
    return {tile.x, tile.z, q, {0, std::sin(half), 0, std::cos(half)}};
  }
  throw std::invalid_argument("Scheduled duty: no terrain under the bus");
}

void check_station(const Pattern &schedule, Index stop,
                   const DutyState &state) {
  const auto &path = *schedule.track;
  require_duty(stop < schedule.calls.size() &&
                   schedule.calls[stop].object_id == state.stop_id,
               "the timetable stop has changed");
  require_duty(stop >= path.valid_from,
               "missing platform or unresolved road ahead");
  const float from = path.stands[stop ? stop - 1 : 0], to = path.stands[stop];
  require_duty(state.station >= from - .025f && state.station <= to + .025f,
               "bus outside its assigned leg");
  require_duty(stop || state.speed == 0,
               "departure at the first stop must start at rest");
}

Duty snapshot(const TimetableRoutes &routes, const Service &actor,
              const TerrainMap &map, const std::vector<Point3> &origins,
              Id reference, Date date, float time) {
  const auto &run = *actor.departure;
  const auto &pattern = *actor.pattern;
  Duty d;
  static_cast<ScheduledBus &>(d) = actor.bus;
  d.date = date;
  d.time = time;
  d.service_day = Date(actor.service_day);
  d.file = platform::utf8(run.line->file.filename());
  d.tour_name = run.tour->name;
  d.profile = run.trip->profile;
  d.stops = pattern.calls.size();
  d.stop_id = pattern.calls.at(d.stop).object_id;
  d.pose = pose_at(map, origins, d.transform);
  for (Index i = 0; i < d.stops; ++i) {
    const auto &call = pattern.calls[i];
    d.platforms.push_back(
        {call.object_id, pattern.names[i], run.trip->departure + call.arrival,
         run.trip->departure + call.departure, pattern.waypoint[i]});
  }
  d.state = {d.service_day, d.stop_id, reference, actor.station, d.speed, 0};
  check_station(pattern, d.stop, d.state);
  d.state.identity =
      identity(routes, run, pattern, d.state, d.stop, date, time, d.pose);
  (void)d.state.serialize();
  return d;
}

struct Match {
  const Departure &run;
  const Pattern &pattern;
  double elapsed;
};

// Live services can be late beyond the timetable's 15 s acquisition tail.
// Revalidate their actual progress against the trajectory and eligible
// operating day. Never advance a late bus to its expected clock position.
Match resolve(TimetableRoutes &routes, const RoadMap &roads,
              const fs::path &file, const Options &o,
              bool future_relief = false) {
  require_duty(o.duty && o.pose && o.stop && !o.spawn && o.date.ok() &&
                   !o.selection.profile && o.time >= 0 && o.time < 86400 &&
                   !o.cold && !o.selection.start_seconds,
               "inconsistent clock, position or service selection");
  const auto &d = *o.duty;
  (void)d.serialize();
  require_duty(future_relief || !o.manual || d.speed == 0,
               "a moving handoff requires an automatic gearbox");
  require_duty(o.timetable_revision.empty() ||
                   o.timetable_revision ==
                       routes.catalog->timetable->project_id,
               "timetable project revision has changed");
  const auto item = std::find_if(
      routes.departures.begin(), routes.departures.end(), [&](const auto &run) {
        return run.line->file == file && run.tour_id == o.selection.tour &&
               run.trip_id == o.selection.trip;
      });
  require_duty(item != routes.departures.end(),
               "missing, restricted or inactive departure");
  const auto &run = *item;
  require_duty(routes.calendar.valid(run.tour->days, Day(d.service_day)),
               "tour does not run on this day");
  const double elapsed =
      static_cast<double>((Day(o.date) - Day(d.service_day)).count()) * 86400 +
      o.time - run.trip->departure;
  require_duty(elapsed >= -12.01 && elapsed < 86400,
               "operating day is inconsistent with the clock");
  const auto *schedule = routes.pattern(roads, run);
  require_duty(schedule, "cannot resolve the selected road trajectory");
  check_station(*schedule, *o.stop, d);
  require_duty(d.identity == identity(routes, run, *schedule, d, *o.stop,
                                      o.date, o.time, *o.pose),
               "timetable or saved handover has changed");
  const auto expected =
      pose_at(roads.map, roads.origins, schedule->track->pose(d.station));
  const auto &pose = *o.pose;
  require_duty(expected.tile_x == pose.tile_x &&
                   expected.tile_z == pose.tile_z &&
                   length(expected.position - pose.position) < .1f,
               "handover position has left its lane");
  for (Index i = 0; i < 4; ++i)
    require_duty(std::abs(expected.rotation[i] - pose.rotation[i]) < .005f,
                 "incorrect direction at handover");
  require_duty(o.trip_count &&
                   o.trip_count <= run.tour->trips.size() - run.trip_id,
               "not enough onward trips in this tour");
  for (Index i = 1; i < o.trip_count; ++i) {
    const auto &next = run.tour->trips[run.trip_id + i];
    const Departure continuation{run.line,    run.tour,        &next,
                                 run.tour_id, run.trip_id + i, 0};
    const auto *path =
        next.available ? routes.pattern(roads, continuation) : nullptr;
    require_duty(path && !path->track->valid_from,
                 "cannot drive a requested onward leg");
  }
  return {run, *schedule, elapsed};
}

} // namespace

std::vector<Duty> ScheduledTraffic::duties(const Landscape &l,
                                           const vehicle::Bus &player) const {
  std::vector<Duty> result;
  const auto &state = player.state();
  for (const auto &actor : data->active) {
    if (actor.finished || actor.waiting < 0 ||
        actor.bus.stop < actor.path().valid_from)
      continue;
    result.push_back(snapshot(*data, actor, l.map, l.origins,
                              l.map.spawns.at(l.start).tile, state.date,
                              state.time));
  }
  return result;
}

std::vector<Duty> find_duties(const Content &content, const Options &o,
                              std::vector<std::string> *warnings) {
  require_duty(o.date.ok() && o.time >= 0 && o.time < 86400,
               "invalid search date or time");
  const auto folder = map_folder(content, o.map);
  TimetableRoutes routes;
  routes.read(content, folder, o);
  Atlas atlas(content, folder, o, 0);
  const RoadMap roads{atlas.map, atlas.loader, atlas.origins, o};
  std::vector<Duty> results;
  std::map<const navigation::Tour *, Index> selected;
  for (const auto &run : routes.departures) {
    auto service = routes.at(o.time, roads, run);
    if (!service)
      continue;
    try {
      auto candidate = snapshot(routes, *service, atlas.map, atlas.origins, 0,
                                o.date, o.time);
      // Adjacent trips have overlapping terminal approach windows.
      // Prefer the outgoing service once its departure time arrives.
      const auto [at, fresh] = selected.emplace(run.tour, results.size());
      if (fresh)
        results.push_back(std::move(candidate));
      else if (service->start <= o.time)
        results[at->second] = std::move(candidate);
    } catch (const std::invalid_argument &e) {
      routes.warnings.push_back(run.trip->name + " " + e.what());
    }
  }
  if (warnings)
    *warnings = std::move(routes.warnings);
  return results;
}

void validate_duty(const Content &content, const Options &o, Selection &s,
                   Landscape &l) {
  if (!o.duty)
    return;
  TimetableRoutes routes;
  routes.read(content, s.map, o);
  require_duty(o.duty->reference < l.map.tiles.size(),
               "unknown route reference tile");
  const auto origins = world::tile_origins(l.map, o.duty->reference);
  const RoadMap roads{l.map, l.loader, origins, o, &l.loaded};
  const auto match = resolve(routes, roads, s.vehicle.schedule, o);
  s.prior_calls.clear();
  if (o.estimate_load) {
    // A call under the doors is still pending. Include only already
    // crossed passenger rows of the selected departure, retaining
    // repeated visits and the timetable's operating-day clock.
    const auto &pattern = match.pattern;
    auto last = pattern.calls.size();
    while (last && pattern.waypoint[last - 1])
      --last;
    for (Index i = 0; i < *o.stop; ++i) {
      if (pattern.waypoint[i])
        continue;
      auto call = pattern.track->platforms.at(i);
      require_duty(call.id && call.id == pattern.calls[i].object_id,
                   "prior passenger stop missing for load estimation");
      call.arrival = match.run.trip->departure + pattern.calls[i].arrival;
      call.final = i + 1 == last;
      s.prior_calls.push_back(call);
    }
  }
  if (o.duty->speed > 0)
    s.vehicle.approach = match.pattern.track->approach(o.duty->station);
  else
    s.vehicle.approach.clear();
}

std::optional<float> next_duty_time(const Content &content, const Options &o) {
  require_duty(o.date.ok() && o.time >= 0 && o.time < 86400,
               "invalid search date or time");
  const auto folder = map_folder(content, o.map);
  TimetableRoutes routes;
  routes.read(content, folder, o);
  std::vector<std::pair<float, const Departure *>> clocks;
  for (const auto &run : routes.departures) {
    float time = std::fmod(run.trip->departure, 86400.f);
    if (time < 0)
      time += 86400;
    const auto when =
        navigation::service_time(time, run.trip->departure, run.trip->arrival);
    if (when && routes.calendar.valid(
                    run.tour->days, routes.date + std::chrono::days{when->day}))
      clocks.emplace_back(time, &run);
  }
  if (clocks.empty())
    return {};
  auto order = [&](float t) { return std::pair{t <= o.time, t}; };
  std::stable_sort(clocks.begin(), clocks.end(),
                   [&](const auto &a, const auto &b) {
                     return order(a.first) < order(b.first);
                   });
  Atlas atlas(content, folder, o, 0);
  const RoadMap roads{atlas.map, atlas.loader, atlas.origins, o};
  for (const auto &[time, run] : clocks) {
    const auto actor = routes.at(time, roads, *run);
    if (!actor || actor->path().valid_from)
      continue;
    try {
      (void)snapshot(routes, *actor, atlas.map, atlas.origins, 0, o.date, time);
      return time;
    } catch (const std::invalid_argument &) {
      // Unusable placement at this departure. Try the next route.
    }
  }
  return {};
}

void take_duty(const Content &content, Options &current, const Duty &d,
               std::optional<Index> future) {
  Options o = current;
  require_duty(d.state.speed == d.speed && d.state.stop_id == d.stop_id &&
                   d.service_day == d.state.service_day &&
                   fs::path(d.file).filename() == d.file,
               "inconsistent search result");
  o.selection = {};
  if (current.selection.service_date)
    o.selection.service_date = d.date;
  o.selection.tour = d.tour;
  o.selection.trip = d.trip;
  o.schedule = d.file;
  o.date = d.date;
  o.time = d.time;
  o.duty = d.state;
  o.pose = d.pose;
  o.stop = d.stop;
  o.spawn.reset();
  o.workshop.reset();
  o.sign = {};
  o.explicit_time = o.explicit_trip = true;
  o.cold = o.match_trip = false;
  const auto folder = map_folder(content, o.map);
  TimetableRoutes routes;
  routes.read(content, folder, o);
  Atlas atlas(content, folder, o, d.state.reference);
  const RoadMap roads{atlas.map, atlas.loader, atlas.origins, o};
  const auto file = routes.catalog->timetable->file(o.schedule);
  const auto [run, pattern, elapsed] =
      resolve(routes, roads, file, o, future.has_value());
  require_duty(run.trip->profile == d.profile,
               "the selected departure now uses a different profile");
  if (future) {
    const auto row = *future;
    require_duty(row >= d.stop && row < pattern.calls.size(),
                 "stop is outside the remaining trip");
    require_duty(!pattern.waypoint[row],
                 "a timing point cannot be used for relief");
    const auto &path = *pattern.track;
    const auto from = d.stop ? d.stop - 1 : 0;
    const float span = path.stands[d.stop] - path.stands[from];
    const float t =
        span > 0
            ? std::clamp((d.state.station - path.stands[from]) / span, 0.f, 1.f)
            : 1;
    const double expected =
        std::lerp(pattern.departures[from], pattern.arrivals[d.stop], t);
    const bool already_here = row == d.stop &&
                              path.stands[row] - d.state.station < .025f &&
                              d.speed == 0;
    const double delay = std::max(0., elapsed - expected);
    const double at =
        run.trip->departure +
        (already_here ? elapsed
                      : std::max(elapsed, pattern.calls[row].arrival + delay));
    const auto day = static_cast<int>(std::floor(at / 86400));
    const Date date{Day(d.service_day) + std::chrono::days{day}};
    require_duty(date.ok() && int(date.year()) >= 1 && int(date.year()) <= 9999,
                 "relief outside the calendar");
    o.time = std::min(std::nextafter(86400.f, 0.f),
                      static_cast<float>(at - day * 86400.));
    o.date = date;
    o.stop = row;
    const auto station = path.stands[row];
    o.pose = pose_at(atlas.map, atlas.origins, path.pose(station));
    o.duty = DutyState{d.service_day,
                       pattern.calls[row].object_id,
                       d.state.reference,
                       station,
                       0,
                       0};
    o.duty->identity =
        identity(routes, run, pattern, *o.duty, row, date, o.time, *o.pose);
    check_station(pattern, row, *o.duty);
    (void)o.duty->serialize();
    if (o.selection.service_date && o.selection.service_date != date) {
      // Re-open the actual Chrono layer after a midnight relief.
      o.selection.service_date = date;
      TimetableRoutes after;
      after.read(content, folder, o);
      Atlas midnight(content, folder, o, d.state.reference);
      (void)resolve(after, {midnight.map, midnight.loader, midnight.origins, o},
                    after.catalog->timetable->file(o.schedule), o);
    }
  }
  if (o.trip_count > 1) {
    Route route;
    auto choice = o.selection;
    choice.timetable = routes.catalog->timetable;
    (void)route.join(content, file, choice, o.trip_count, o.date);
  }
  current = std::move(o);
}

} // namespace openbus::app
