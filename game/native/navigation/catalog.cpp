#include "catalog.hpp"

#include "app/route.hpp"
#include "data_reader.hpp"
#include "timetable/project.hpp"
#include "tour_clock.hpp"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <numbers>
#include <span>
#include <sstream>
#include <stdexcept>

namespace openbus::navigation {
namespace {
namespace fs = std::filesystem;
using Index = std::size_t;
using Id = std::uint32_t;
using StopPair = std::pair<Id, Id>;

std::string clock_label(float seconds) {
  if (!std::isfinite(seconds) || std::abs(seconds) > 1e8f)
    return "?";
  int minutes = int(std::round(std::abs(seconds) / 60));
  std::ostringstream out;
  if (seconds < 0)
    out << '-';
  out << std::setfill('0') << std::setw(2) << minutes / 60 << ':'
      << std::setw(2) << minutes % 60;
  return out.str();
}

Point3 flat(Point3 p) { return {p.x, 0, p.z}; }
float horizontal(Point3 a, Point3 b) { return length(flat(a - b)); }

struct StartPath {
  Id object{};
  int slot{};
  Index tile{};
  float length{}, along{};
  std::vector<LegacyTrack::Path> prior;
};
struct Region {
  std::vector<world::Stop> stops;
  std::vector<world::Path> paths;
};

struct Match {
  std::optional<Index> spawn;
  float distance{};
  bool drivable{};
  std::optional<app::SavedPose> platform_start;
};

struct Locations {
  TerrainMap map;
  world::Loader loader;
  std::vector<Point3> origins;
  std::map<Id, Index> stop_tiles;
  std::map<StopPair, StartPath> starts;
  std::map<Index, Region> regions;
  std::map<StopPair, Match> matches;

  Locations(const Content &content, const fs::path &folder,
            const TimetableData &tt,
            std::optional<TimetableData::Date> service_date)
      : map(TerrainMap::load(content.require(folder, "global.cfg"))),
        loader(content, folder, map, service_date),
        origins(app::tile_origins(
            map, map.spawns.empty() ? 0 : map.spawns.front().tile)),
        stop_tiles(app::station_tiles(tt)) {
    std::string tag;
    for (const auto &links : tt.link_lists) {
      data::Reader entry(links);
      StartPath *current = nullptr;
      Index start = 0, i = 0;
      while (entry.tag(tag)) {
        if (tag == "[stnlink]") {
          entry.number();
          StopPair key{entry.integer(), entry.integer()};
          entry.number();
          entry.number();
          const float distance = entry.number();
          entry.number();
          // A deleted editor link can keep a negative path
          // ordinal. It has no usable start, but unrelated
          // services on the same map remain selectable.
          const int ordinal = entry.integer<int>();
          start = ordinal >= 0 ? Index(ordinal) : 0;
          i = 0;
          auto [at, inserted] = starts.try_emplace(key);
          current = inserted && ordinal >= 0 ? &at->second : nullptr;
          if (current)
            current->along = distance;
        } else if (tag == "[stnlink_entry]" && current && i <= start) {
          const auto object = entry.integer();
          const auto slot = entry.integer<int>();
          const auto tile = entry.integer<int>();
          const auto owner = tile < 0 ? map.tiles.size() : Index(tile);
          const auto length = entry.number();
          if (i++ == start) {
            current->object = object;
            current->slot = slot;
            current->tile = owner;
            current->length = length;
          } else if (start - i < 4)
            current->prior.push_back({object, slot, owner, length});
        }
      }
    }
  }

  const Region &region(Index index) {
    auto i = regions.find(index);
    if (i != regions.end())
      return i->second;
    auto &result = regions[index];
    if (index >= map.tiles.size() || map.tiles[index].terrain.empty())
      return result;
    auto tile = loader.load(index);
    result.paths = std::move(tile.paths);
    result.stops = std::move(tile.stops);
    return result;
  }

  // A timetable can start at a platform with no authored vehicle entry.
  // Only the directed motor lane explicitly named in the first link can
  // supply a fallback. Keep the saved pose relative to its owning tile.
  std::optional<app::SavedPose> platform(const StartPath &ref,
                                         const app::Guide &lane, float nominal,
                                         Point3 stand, float heading) const {
    if (lane.points.size() < 2 || !(nominal >= 0) || lane.distances.back() < 6)
      return {};
    const float station =
        lane.station(stand, std::min(nominal, lane.distances.back()));
    const auto door = lane.sample(station);
    const float yaw = heading * std::numbers::pi_v<float> / 180;
    const Point3 marker{std::sin(yaw), 0, std::cos(yaw)};
    const auto forward =
        normalized(flat(lane.sample(station + 1) - lane.sample(station - 1)));
    if (station < 6 || horizontal(door, stand) > 8 ||
        std::abs(door.y - stand.y) > 1.5f ||
        std::abs(dot(door - stand, marker)) > 2 || dot(marker, forward) < .85f)
      return {};
    // Leave a short approach to the first stop. Preserve as much of
    // the rear overhang on the declared lane as its length permits.
    const float at = station - std::clamp(station - 5.5f, 6.f, 10.f);
    const auto p = lane.sample(at), ahead = lane.sample(at + 3),
               behind = lane.sample(at - 3);
    const auto direction = normalized(flat(ahead - behind));
    if (dot(direction, forward) < .85f || std::abs(door.y - p.y) > 1.5f)
      return {};
    const auto &owner = map.tiles.at(ref.tile);
    const float half = std::atan2(direction.x, direction.z) * .5f;
    return app::SavedPose{owner.x,
                          owner.z,
                          p - origins[ref.tile],
                          {0, std::sin(half), 0, std::cos(half)}};
  }

  // A platform can start just after a lane boundary. A short stand
  // offset alone does not establish where the rear of a bus can fit.
  // Walk backwards on the authored approach, or require a unique
  // directed continuation when the timetable begins at the boundary.
  std::optional<app::SavedPose> approach(const StartPath &ref, Index stop_tile,
                                         app::Guide &lane, float target,
                                         Point3 stand, float heading) {
    if (target < 0 || target >= 6 || lane.points.size() < 2 ||
        horizontal(stand, lane.sample(target)) > 8)
      return {};
    Index owner = ref.tile;
    auto prior = std::span(ref.prior);
    std::set<std::pair<Id, int>> used{{ref.object, ref.slot}};
    for (int count = 0; target < 6 && count < 4; ++count) {
      const auto start = lane.points.front();
      const auto direction = normalized(flat(lane.points[1] - start));
      const world::Path *match = nullptr;
      Index tile = owner;
      const auto search = [&](Index id) {
        for (const auto &p : region(id).paths) {
          if (p.kind != 0 || (p.direction != 0 && p.direction != 1) ||
              p.points.size() < 2 || used.contains({p.object_id, p.index}))
            continue;
          if (!prior.empty() && (p.object_id != prior.back().object ||
                                 p.index != prior.back().slot))
            continue;
          const auto last = p.direction == 1 ? 0 : p.points.size() - 1;
          const auto point = p.points[last] + origins.at(id);
          if (horizontal(point, start) > .65f ||
              std::abs(point.y - start.y) > .45f)
            continue;
          const auto tangent =
              flat(p.points[last] - p.points[last ? last - 1 : 1]);
          if (dot(normalized(tangent), direction) < .9f)
            continue;
          if (match)
            return false;
          match = &p;
          tile = id;
        }
        return true;
      };
      if (prior.empty()) {
        if (!search(owner) || (stop_tile != owner && !search(stop_tile)))
          return {};
      } else {
        if (!search(prior.back().tile))
          return {};
        prior = prior.first(prior.size() - 1);
      }
      if (!match)
        return {};
      used.emplace(match->object_id, match->index);
      owner = tile;
      std::vector<Point3> points;
      float added = 0;
      Point3 previous = start;
      for (Index j = 0; j < match->points.size(); ++j) {
        const auto k = match->direction == 1 ? j : match->points.size() - j - 1;
        const auto point = match->points[k] + origins[owner];
        const float delta = horizontal(point, previous);
        if (delta < .001f)
          continue;
        points.push_back(point);
        previous = point;
        added += delta;
      }
      if (points.empty())
        return {};
      lane.points.insert(lane.points.begin(), points.rbegin(), points.rend());
      lane.distances.assign(1, 0);
      for (Index i = 1; i < lane.points.size(); ++i)
        lane.distances.push_back(
            lane.distances.back() +
            horizontal(lane.points[i - 1], lane.points[i]));
      target += added;
      if (target < 6 && match->signal >= 0)
        return {};
    }
    return platform(ref, lane, target, stand, heading);
  }

  // Match an entry in the first lane's travel frame. A nearby entry on
  // the return carriageway can face exactly the wrong direction.
  Match match(const Schedule &timetable) {
    if (timetable.stops.size() < 2)
      return {};
    const auto pair =
        StopPair{timetable.stops[0].object_id, timetable.stops[1].object_id};
    if (!timetable.tracks.empty()) {
      // Equal legacy stop pairs can take different tracks or start
      // in different lanes. Do not cache these by marker pair.
      const auto &track = timetable.tracks.front();
      if (track.stations.empty())
        return {};
      const auto &station = track.stations.front();
      if (station.entry >= track.paths.size())
        return {};
      const auto &path = track.paths[station.entry];
      StartPath lane{path.object, path.slot,     path.tile,
                     path.length, station.along, {}};
      const auto approach = std::span(track.paths).first(station.entry);
      const auto tail = approach.last(std::min<Index>(approach.size(), 4));
      lane.prior.assign(tail.begin(), tail.end());
      return match(pair.first, station.tile, &lane);
    }
    if (auto it = matches.find(pair); it != matches.end())
      return it->second;
    auto &result = matches[pair];
    const auto tile = stop_tiles.find(pair.first);
    const auto start = starts.find(pair);
    if (tile == stop_tiles.end() && start == starts.end())
      return result;
    const auto stop_tile =
        tile != stop_tiles.end() ? tile->second : start->second.tile;
    result = match(pair.first, stop_tile,
                   start != starts.end() ? &start->second : nullptr);
    return result;
  }

  Match match(Id id, Index stop_tile, const StartPath *start) {
    Match result;
    const auto &stations = region(stop_tile).stops;
    auto marker = std::find_if(stations.begin(), stations.end(),
                               [&](auto &s) { return s.id == id; });
    if (marker == stations.end())
      return result;
    const Point3 stand = origins.at(stop_tile) + marker->position;
    app::Guide guide;
    auto &lane = guide.points;
    bool directed = false;
    bool unsignalled = false;
    float target = 0;
    if (start) {
      const auto &ref = *start;
      auto &paths = region(ref.tile).paths;
      auto item = std::find_if(paths.begin(), paths.end(), [&](auto &p) {
        return p.object_id == ref.object && p.index == ref.slot && p.kind == 0;
      });
      if (item != paths.end()) {
        directed = item->direction == 0 || item->direction == 1;
        unsignalled = item->signal < 0;
        lane = item->points;
        if (item->direction == 1)
          std::reverse(lane.begin(), lane.end());
        float distance = 0;
        for (Index i = 0; i < lane.size(); ++i) {
          lane[i] += origins.at(ref.tile);
          if (i)
            distance += horizontal(lane[i], lane[i - 1]);
          guide.distances.push_back(distance);
        }
        target = ref.length > 0 ? distance * ref.along / ref.length : ref.along;
      }
    }
    float best = std::numeric_limits<float>::infinity();
    for (Index idx = 0; idx < map.spawns.size(); ++idx) {
      const auto &entry = map.spawns[idx];
      if (map.tiles.at(entry.tile).terrain.empty())
        continue;
      const auto point = origins.at(entry.tile) + entry.position;
      const float distance = horizontal(point, stand);
      if (distance > 90 || std::abs(point.y - stand.y) > 8)
        continue;
      const auto forward =
          normalized(flat(entry.transform({0, 0, 1}) - entry.position));
      float along = 0, position = 0, alignment = -1;
      float miss = std::numeric_limits<float>::infinity();
      for (Index j = 1; j < lane.size(); ++j) {
        auto direction = normalized(flat(lane[j] - lane[j - 1]));
        const float segment = horizontal(lane[j], lane[j - 1]);
        const float u = std::clamp(dot(direction, point - lane[j - 1]),
                                   j == 1 ? -30.f : 0.f, segment);
        const auto projected = lane[j - 1] + direction * u;
        const float error = horizontal(projected, point);
        if (error < miss) {
          miss = error;
          position = along + u;
          alignment = dot(forward, direction);
        }
        along += segment;
      }
      const bool suitable =
          miss <= 6 && alignment >= 0.5f && position <= target + 10;
      const float score = suitable ? distance + 3 * miss + 15 * (1 - alignment)
                                   : 200 + distance;
      if (score < best) {
        result = {idx, distance, suitable, {}};
        best = score;
      }
    }
    if (!result.drivable && directed) {
      result.platform_start =
          platform(*start, guide, target, stand, marker->heading);
      if (!result.platform_start && unsignalled)
        result.platform_start =
            approach(*start, stop_tile, guide, target, stand, marker->heading);
    }
    return result;
  }
};

struct Pattern {
  Trip common;
  float duration{};
};

Pattern pattern(const fs::path &file, Index profile,
                std::optional<Locations> &locations,
                std::vector<std::string> &warnings,
                const std::shared_ptr<const TimetableData> &timetable) {
  ScheduleSelection selection;
  selection.profile = profile;
  selection.timetable = timetable;
  const auto schedule = Schedule::load(file, selection);
  Pattern result;
  Trip &trip = result.common;
  trip.available = true;
  trip.profile = profile;
  trip.line = to_utf8(schedule.line);
  trip.destination = to_utf8(schedule.target);
  trip.stops = schedule.stops.size();
  if (!schedule.stops.empty()) {
    const auto &first = schedule.stops.front();
    const auto &last = schedule.stops.back();
    trip.first_stop = first.object_id;
    trip.last_stop = last.object_id;
    trip.origin = to_utf8(first.name);
    if (trip.destination.empty())
      trip.destination = to_utf8(last.name);
    result.duration = std::max(last.arrival, last.departure);
    if (locations) {
      try {
        const auto match = locations->match(schedule);
        trip.spawn = match.spawn;
        trip.spawn_distance = match.distance;
        trip.drivable = match.drivable;
        trip.platform_start = match.platform_start;
      } catch (const std::runtime_error &error) {
        warnings.push_back(file.filename().string() + " entry lookup failed, " +
                           error.what());
      }
    }
  }
  return result;
}

std::string describe(const Trip &trip) {
  std::string title = clock_label(trip.departure);
  if (!trip.available)
    return title + "  " + trip.name + " (unavailable)";
  if (trip.arrival > trip.departure)
    title += " – " + clock_label(trip.arrival);
  if (!trip.origin.empty())
    title += "  " + trip.origin + " →";
  title += " " + (trip.destination.empty() ? trip.name : trip.destination);
  if (trip.stops)
    title += "  ·  " + std::to_string(trip.stops) +
             (trip.stops == 1 ? " stop" : " stops");
  return title;
}

} // namespace

Catalog::Catalog(const Content &content, const fs::path &map_folder,
                 std::optional<TimetableData::Date> service_date,
                 const fs::path &project) {
  auto folder = content.require(map_folder);
  if (!fs::is_directory(folder))
    folder = folder.parent_path();
  timetable = timetable::load(content, folder, service_date, project);
  if (timetable->lines.empty())
    return;
  std::optional<Locations> locations;
  try {
    locations.emplace(content, folder, *timetable, service_date);
  } catch (const std::runtime_error &error) {
    warnings.push_back("Entry lookup unavailable, " +
                       std::string(error.what()));
  }
  std::map<std::pair<std::string, Index>, Pattern> patterns;
  auto load_line = [&](const fs::path &file) {
    Line line;
    line.file = file;
    line.name = platform::utf8(file.stem());
    data::Reader in(file);
    TourClock clock;
    std::string tag;
    while (in.tag(tag)) {
      if (tag == "[userallowed]")
        line.user_allowed = true;
      else if (tag == "[newtour]") {
        clock = {};
        line.tours.push_back({in.text(), in.text(), in.integer<int>(), {}});
      } else if (tag == "[addtrip]" && !line.tours.empty()) {
        const auto name = in.text();
        const auto profile = in.integer();
        const float departure = clock.next(in.seconds());
        auto [it, fresh] = patterns.try_emplace(std::pair{name, profile});
        if (fresh) {
          try {
            const auto trip = timetable->file(name + ".ttp");
            it->second = pattern(trip, profile, locations, warnings, timetable);
          } catch (const std::runtime_error &e) {
            warnings.push_back(name + " (" + std::to_string(profile) + ") " +
                               e.what());
          }
        }
        auto &trip = line.tours.back().trips.emplace_back(it->second.common);
        trip.name = name;
        trip.profile = profile;
        trip.departure = departure;
        trip.arrival = departure + it->second.duration;
        trip.description = describe(trip);
      }
    }
    lines.push_back(std::move(line));
  };
  for (const auto &file : timetable->lines) {
    try {
      load_line(file);
    } catch (const std::runtime_error &error) {
      warnings.emplace_back(error.what());
    }
  }
}

const Trip &Catalog::at(Index line, Index tour, Index trip) const {
  return lines.at(line).tours.at(tour).trips.at(trip);
}
std::optional<Index> Catalog::find(std::string_view line_name) const {
  std::string value(line_name);
  std::replace(value.begin(), value.end(), '\\', '/');
  const auto file = platform::path(value);
  auto name = key(platform::utf8(file.filename()));
  if (name.ends_with(".ttl"))
    name.resize(name.size() - 4);
  for (Index i = 0; i < lines.size(); ++i)
    if (key(lines[i].name) == name)
      return i;
  return {};
}

} // namespace openbus::navigation
