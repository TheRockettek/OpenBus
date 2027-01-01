#include "project.hpp"

#include "data_reader.hpp"
#include "world/origins.hpp"
#include "world/world.hpp"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <numbers>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>

namespace openbus::timetable {
namespace {
using Index = std::size_t;
using Lane = LegacyTrack::Path;
using Key = std::pair<Id, int>;
using Pair = std::pair<Id, Id>;
constexpr Index path_limit = 100000;

void require(bool good, const std::string &message) {
  if (!good)
    throw std::invalid_argument(message);
}

std::string label(const Lane &path) {
  return "tile " + std::to_string(path.tile) + " object " +
         std::to_string(path.object) + " path " + std::to_string(path.slot);
}

bool same(const Lane &a, const Lane &b) {
  return a.object == b.object && a.tile == b.tile && a.slot == b.slot;
}

Point3 flat(Point3 p) { return {p.x, 0, p.z}; }
float horizontal(Point3 a, Point3 b) { return length(flat(a - b)); }

struct Road {
  TrackPath entry;
  std::vector<Point3> points;
  std::vector<float> metres;
  bool two_way{}, spline{};
};

struct Region {
  std::map<Key, Road> lanes;
  std::vector<Marker> markers;
};

struct Span {
  const Road *road{};
  bool reverse{};
  float start{}, length{};
  Point3 end(bool at_start = false) const {
    return reverse == at_start ? road->points.back() : road->points.front();
  }
  Point3 tangent(bool at_start = false) const {
    const auto &p = road->points;
    const auto segment =
        reverse == at_start ? p.back() - p[p.size() - 2] : p[1] - p.front();
    return normalized(flat(reverse ? -segment : segment));
  }
};

// Route::bind recognises groups of parallel slots on one spline as a
// lateral transition. A standalone track lists those slots in lane order.
bool parallel(const Span &a, const Span &b) {
  const auto &x = a.road->entry.lane;
  const auto &y = b.road->entry.lane;
  return a.road->spline && b.road->spline && x.object == y.object &&
         x.tile == y.tile && x.slot != y.slot &&
         a.road->points.size() == b.road->points.size() &&
         horizontal(a.end(), b.end()) <= 6 &&
         horizontal(a.end(true), b.end(true)) <= 6 &&
         dot(a.tangent(), b.tangent()) > .92f;
}

bool connected(const Span &a, const Span &b) {
  return horizontal(a.end(), b.end(true)) <= 3 &&
         std::abs(a.end().y - b.end(true).y) <= 1.5f &&
         dot(a.tangent(), b.tangent(true)) > -.5f;
}

struct Hit {
  Station stop;
  float score{};
};

std::optional<Hit> project(const Marker &marker, Point3 origin,
                           const Span &path, Index entry) {
  const auto position = origin + marker.position;
  const auto yaw = marker.heading * std::numbers::pi_v<float> / 180;
  const Point3 forward{std::sin(yaw), 0, std::cos(yaw)};
  const auto &road = *path.road;
  std::optional<Hit> best;
  for (Index i = 1; i < road.points.size(); ++i) {
    const auto a = road.points[i - 1], d = road.points[i] - a;
    const float squared = dot(flat(d), d);
    if (squared < 1e-8f)
      continue;
    const float u = std::clamp(dot(flat(d), position - a) / squared, 0.f, 1.f);
    const auto error = position - (a + d * u);
    const auto heading = normalized(flat(path.reverse ? -d : d));
    const auto cosine = dot(heading, forward);
    const float side = dot(error, {heading.z, 0, -heading.x});
    const float offset = dot(error, heading);
    if (std::abs(side) > 8 || std::abs(offset) > 2 ||
        std::abs(error.y) > 1.5f || cosine < .70f)
      continue;
    const float cost = dot(error, error) + 8 * (1 - cosine);
    if (best && best->score <= cost)
      continue;
    float fraction =
        std::lerp(road.metres[i - 1], road.metres[i], u) / road.metres.back();
    if (path.reverse)
      fraction = 1 - fraction;
    const auto along = fraction * path.length;
    Station stop{marker.id, marker.name,        entry, marker.tile,
                 side,      path.start + along, along};
    best = Hit{std::move(stop), cost};
  }
  return best;
}

struct Link {
  std::vector<Lane> paths;
  Index first{}, last{};
};
std::map<Pair, Link> read_links(const TimetableData &source, const Trip &trip) {
  std::map<Pair, Link> links;
  std::set<Pair> wanted;
  for (Index i = 1; i < trip.stops.size(); ++i)
    wanted.emplace(trip.stops[i - 1].id, trip.stops[i].id);
  for (const auto &file : source.link_lists) {
    data::Reader reader(file);
    Link *current = nullptr;
    for (std::string tag; reader.tag(tag);) {
      if (tag == "[stnlink]") {
        reader.number();
        const auto a = reader.integer(), b = reader.integer();
        current = wanted.erase({a, b}) ? &links[{a, b}] : nullptr;
        if (current) {
          for (unsigned i = 0; i < 4; ++i)
            reader.number();
          current->first = reader.integer();
          current->last = reader.integer();
        }
      } else if (tag == "[stnlink_entry]" && current) {
        if (current->paths.size() >= path_limit)
          reader.fail("excessive station paths");
        current->paths.push_back({reader.integer(), reader.integer<int>(),
                                  reader.integer(), reader.number()});
      }
    }
    if (wanted.empty())
      break;
  }
  if (!wanted.empty())
    throw std::invalid_argument("missing path records between stops " +
                                std::to_string(wanted.begin()->first) +
                                " and " +
                                std::to_string(wanted.begin()->second));
  return links;
}
} // namespace

Track Track::read(const fs::path &file) {
  Track result;
  result.name = file.stem().string();
  data::Reader in(file);
  for (std::string tag; in.tag(tag);) {
    if (tag != "[track_entry]")
      in.fail("unsupported track tag " + tag);
    if (result.paths.size() >= path_limit)
      in.fail("excessive track paths");
    auto &p = result.paths.emplace_back();
    p.lane.object = in.integer();
    p.lane.slot = in.integer<int>();
    p.lane.tile = in.integer();
    p.ordinal = in.integer<int>();
    p.lane.length = in.number();
    const auto count = in.integer();
    if (count > 4096)
      in.fail("excessive allowed lane count");
    for (unsigned i = 0; i < count; ++i)
      p.allowed.push_back(in.integer<int>());
  }
  return result;
}

std::string Track::encode() const {
  std::ostringstream out;
  out << std::setprecision(std::numeric_limits<float>::max_digits10);
  for (const auto &item : paths) {
    const auto &p = item.lane;
    out << "[track_entry]\n"
        << p.object << '\n'
        << p.slot << '\n'
        << p.tile << '\n'
        << item.ordinal << '\n'
        << p.length << '\n'
        << item.allowed.size() << '\n';
    for (const auto slot : item.allowed)
      out << slot << '\n';
    out << '\n';
  }
  return out.str();
}

float Track::apply(LegacyTrack &data) const {
  data.paths.clear();
  float total = 0;
  for (const auto &item : paths) {
    data.paths.push_back(item.lane);
    total += item.lane.length;
  }
  require(std::isfinite(total), "invalid track distance");
  return total;
}

class TrackNetwork {
  TerrainMap map;
  world::Loader loader;
  std::vector<Point3> origins;
  std::map<Index, Region> loaded;
  std::map<Index, std::set<Index>> neighbors;
  std::map<std::pair<double, double>, std::vector<Span>> starts;

  struct Arc {
    Index tile;
    Id object;
    int slot;
    bool reverse;
    auto operator<=>(const Arc &) const = default;
  };
  static Arc key_of(const Span &p) {
    const auto &lane = p.road->entry.lane;
    return {lane.tile, lane.object, lane.slot, p.reverse};
  }
  using Anchors = std::map<Arc, Hit>;

  std::vector<Span> successors(const Span &prior) {
    const auto end = prior.end();
    const auto tile = prior.road->entry.lane.tile;
    for (const auto next : nearby(tile))
      region(next);
    // Some long splines end outside the owner's 3×3 neighborhood.
    // Consider foreign tiles only when the endpoint is beyond the edge.
    const auto local = end - origins[tile];
    const auto width = map.tiles[tile].width;
    if (local.x < -width || local.x > 2 * width || local.z < -width ||
        local.z > 2 * width) {
      for (Index i = 0; i < map.tiles.size(); ++i) {
        const auto &item = map.tiles[i];
        const auto q = end - origins[i];
        if (!item.terrain.empty() && q.x >= -2 && q.z >= -2 &&
            q.x <= item.width + 2 && q.z <= item.width + 2 &&
            map.find(item.x, item.z) == i)
          region(i);
      }
    }
    std::vector<Span> result;
    for (int dx = -1; dx <= 1; ++dx)
      for (int dz = -1; dz <= 1; ++dz) {
        const auto it = starts.find(
            {std::floor(double(end.x)) + dx, std::floor(double(end.z)) + dz});
        if (it == starts.end())
          continue;
        for (const auto &candidate : it->second) {
          if (candidate.road == prior.road)
            continue;
          const auto delta = candidate.end(true) - end;
          if (std::abs(delta.y) > .45f || dot(delta, delta) > .65f * .65f ||
              dot(prior.tangent(), candidate.tangent(true)) < .60f)
            continue;
          result.push_back(candidate);
        }
      }
    std::sort(result.begin(), result.end(), [](const Span &a, const Span &b) {
      return key_of(a) < key_of(b);
    });
    return result;
  }

  Anchors anchor(Index tile, Id id) {
    const auto &markers = region(tile).markers;
    const auto at =
        std::find_if(markers.begin(), markers.end(),
                     [&](const auto &stop) { return stop.id == id; });
    require(at != markers.end(), "missing marker " + std::to_string(id) +
                                     " on tile " + std::to_string(tile));
    Anchors result;
    for (const auto nearby_tile : nearby(tile))
      for (const auto &[key, road] : region(nearby_tile).lanes) {
        for (bool reverse : {false, true}) {
          if (reverse && !road.two_way)
            continue;
          Span path{&road, reverse, 0, road.entry.lane.length};
          if (auto found = project(*at, origins[tile], path, 0))
            result.emplace(key_of(path), std::move(*found));
        }
      }
    require(!result.empty(),
            "no directed road near marker " + std::to_string(id));
    return result;
  }

  Region build(Index tile) {
    require(tile < map.tiles.size() && !map.tiles[tile].terrain.empty(),
            "unavailable track tile " + std::to_string(tile));
    require(map.find(map.tiles[tile].x, map.tiles[tile].z) == tile,
            "duplicate map tile");
    const auto base = origins[tile];
    auto source = loader.load(tile);
    Region result;
    for (const auto &stop : source.stops)
      result.markers.push_back(
          {stop.id, tile, stop.name, stop.position, stop.heading});
    for (Index i = 0; i < source.paths.size(); ++i) {
      auto &path = source.paths[i];
      if (path.kind != 0 || path.points.size() < 2 || path.index < 0)
        continue;
      Road road;
      road.spline = path.spline;
      road.two_way = path.direction == 2;
      if (path.direction == 1)
        std::reverse(path.points.begin(), path.points.end());
      float total = 0;
      for (const auto p : path.points) {
        const auto next = base + p;
        if (!road.points.empty()) {
          const auto distance = horizontal(next, road.points.back());
          if (distance < .0001f)
            continue;
          total += distance;
        }
        road.points.push_back(next);
        road.metres.push_back(total);
      }
      if (!(total > .001f && std::isfinite(total)))
        continue;
      road.entry = {
          {path.object_id, path.index, tile, total}, static_cast<int>(i), {}};
      result.lanes.try_emplace({path.object_id, path.index}, std::move(road));
    }
    return result;
  }

  const std::set<Index> &nearby(Index tile) {
    if (auto it = neighbors.find(tile); it != neighbors.end())
      return it->second;
    std::set<Index> result{tile};
    const auto &here = map.tiles.at(tile);
    for (Index i = 0; i < map.tiles.size(); ++i) {
      const auto &next = map.tiles[i];
      if (std::abs(double(here.x) - next.x) > 1 ||
          std::abs(double(here.z) - next.z) > 1 || next.terrain.empty() ||
          map.find(next.x, next.z) != i)
        continue;
      result.insert(i);
    }
    return neighbors.emplace(tile, std::move(result)).first->second;
  }

public:
  TrackNetwork(const Content &content, const fs::path &folder,
               std::optional<Date> date)
      : map(TerrainMap::load(content.require(folder, "global.cfg"))),
        loader(content, folder, map, date),
        origins(world::tile_origins(
            map, map.spawns.empty() ? 0 : map.spawns.front().tile)) {}

  const Region &region(Index tile) {
    if (auto it = loaded.find(tile); it != loaded.end())
      return it->second;
    const auto &result = loaded.emplace(tile, build(tile)).first->second;
    for (const auto &[key, road] : result.lanes) {
      for (bool reverse : {false, true}) {
        if (reverse && !road.two_way)
          continue;
        Span span{&road, reverse, 0, road.entry.lane.length};
        const auto p = span.end(true);
        starts[{std::floor(double(p.x)), std::floor(double(p.z))}].push_back(
            span);
      }
    }
    return result;
  }

  const Road &lane(const Lane &path) {
    const auto &lanes = region(path.tile).lanes;
    const auto it = lanes.find({path.object, path.slot});
    require(it != lanes.end(), "missing motor lane at " + label(path));
    return it->second;
  }

  std::vector<Span> route(const Track &track) {
    require(!track.paths.empty() && track.paths.size() <= path_limit,
            "track needs 1..100000 entries");
    std::vector<Span> result;
    result.reserve(track.paths.size());
    float total = 0;
    for (Index i = 0; i < track.paths.size(); ++i) {
      const auto &p = track.paths[i];
      const auto &road = lane(p.lane);
      const auto metres = road.entry.lane.length;
      const auto where =
          "entry " + std::to_string(i) + " (" + label(p.lane) + ")";
      require(p.lane.length > 0 && std::abs(p.lane.length - metres) <=
                                       std::max(2.f, .2f * metres),
              where + " distance differs from active path");
      require(p.allowed.size() <= 4096, where + " excessive lane list");
      Span next{&road, false, total, p.lane.length};
      if (i) {
        const auto &prior = result.back();
        if (road.two_way && horizontal(next.end(), prior.end()) <
                                horizontal(next.end(true), prior.end()))
          next.reverse = true;
        if (!connected(prior, next) && !parallel(prior, next)) {
          const auto gap = horizontal(prior.end(), next.end(true));
          throw std::invalid_argument(where +
                                      " disconnected from previous lane, gap " +
                                      std::to_string(gap) + " m");
        }
      } else if (road.two_way && track.paths.size() > 1) {
        const auto &after = lane(track.paths[1].lane);
        const auto distance = [&](Point3 p) {
          const auto first = horizontal(p, after.points.front());
          return after.two_way
                     ? std::min(first, horizontal(p, after.points.back()))
                     : first;
        };
        next.reverse = distance(next.end(true)) < distance(next.end());
      }
      total += p.lane.length;
      result.push_back(next);
    }
    return result;
  }

  std::vector<TrackPath> following(const Track &track) {
    const auto end = route(track).back();
    std::vector<TrackPath> paths;
    for (const auto &span : successors(end))
      if (paths.empty() || !same(paths.back().lane, span.road->entry.lane))
        paths.push_back(span.road->entry);
    return paths;
  }

  std::vector<Station> candidates(const Track &track) {
    auto spans = route(track);
    std::map<Id, std::vector<Hit>> hits;
    for (Index i = 0; i < spans.size(); ++i) {
      const auto &span = spans[i];
      const auto here = span.road->entry.lane.tile;
      for (const auto tile : nearby(here))
        for (const auto &marker : region(tile).markers) {
          auto hit = project(marker, origins[tile], span, i);
          if (!hit || hit->stop.name.empty())
            continue;
          auto &visits = hits[marker.id];
          if (!visits.empty() &&
              hit->stop.distance - visits.back().stop.distance < 12) {
            if (hit->score < visits.back().score)
              visits.back() = std::move(*hit);
          } else
            visits.push_back(std::move(*hit));
        }
    }
    std::vector<Station> result;
    for (auto &[id, visits] : hits)
      for (auto &hit : visits)
        result.push_back(std::move(hit.stop));
    std::sort(result.begin(), result.end(),
              [](const Station &a, const Station &b) {
                return std::tie(a.distance, a.id) < std::tie(b.distance, b.id);
              });
    return result;
  }

  Station locate(std::span<const Span> spans, Index tile, Id id,
                 std::optional<Index> entry, float after) {
    const auto &stops = region(tile).markers;
    const auto marker =
        std::find_if(stops.begin(), stops.end(),
                     [&](const auto &stop) { return stop.id == id; });
    require(marker != stops.end(), "missing marker " + std::to_string(id) +
                                       " on tile " + std::to_string(tile));
    require(!entry || *entry < spans.size(), "track entry outside path list");
    std::optional<Hit> chosen;
    const auto first =
        entry ? *entry
              : Index(std::upper_bound(spans.begin(), spans.end(), after,
                                       [](float s, const Span &span) {
                                         return s < span.start + span.length;
                                       }) -
                      spans.begin());
    for (Index i = first; i < (entry ? *entry + 1 : spans.size()); ++i) {
      if (chosen && spans[i].start > chosen->stop.distance + 12)
        break;
      if (spans[i].start + spans[i].length <= after)
        continue;
      auto hit = project(*marker, origins[tile], spans[i], i);
      if (!hit || hit->stop.distance <= after)
        continue;
      if (chosen && hit->stop.distance > chosen->stop.distance + 12)
        break;
      if (!chosen || chosen->score > hit->score)
        chosen = std::move(hit);
    }
    require(bool(chosen), "marker " + std::to_string(id) +
                              " is off the directed track or out of order");
    return chosen->stop;
  }

  TrackPreview preview(const Track &track) {
    TrackPreview result;
    const auto spans = route(track);
    require(spans.size() <= 12000,
            "track exceeds the preview limit of 12,000 lanes");
    const auto limit = std::max<Index>(1, 12000 / spans.size());
    for (const auto &span : spans) {
      const auto &points = span.road->points;
      auto &view = result.lanes.emplace_back();
      const auto step = (points.size() - 1) / limit + 1;
      for (Index i = 0; i + 1 < points.size(); i += step)
        view.push_back(points[i]);
      view.push_back(points.back());
      if (span.reverse)
        std::reverse(view.begin(), view.end());
    }
    result.stops = candidates(track);
    for (const auto &stop : result.stops) {
      const auto &markers = region(stop.tile).markers;
      const auto it =
          std::find_if(markers.begin(), markers.end(),
                       [&](const auto &m) { return m.id == stop.id; });
      if (it == markers.end())
        throw std::logic_error("missing preview marker");
      result.positions.push_back(origins.at(stop.tile) + it->position);
    }
    result.next = following(track);
    return result;
  }

  // Each settled state is either at a lane entrance or at the exact
  // projection of the last required marker. Keeping these distinct lets
  // the search return along a loop to a marker earlier on the same lane.
  Track trace(std::string_view name,
              std::span<const Project::Waypoint> waypoints,
              std::vector<Station> *calls) {
    require(waypoints.size() >= 2 && waypoints.size() <= 2048,
            "route-track needs 2..2048 markers");
    std::vector<Anchors> goals;
    for (const auto &[tile, id] : waypoints)
      goals.push_back(anchor(tile, id));
    struct State {
      Index next;
      Arc arc;
      bool at_marker;
      auto operator<=>(const State &) const = default;
    };
    struct Visit {
      double cost;
      std::optional<State> prior;
    };
    using Entry = std::pair<double, State>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> active;
    std::map<State, Visit> labels;
    const auto enqueue = [&](State state, double cost,
                             std::optional<State> prior) {
      if (const auto it = labels.find(state);
          it != labels.end() && it->second.cost <= cost)
        return;
      require(labels.size() < 250000, "motor track search exhausted 250,000 "
                                      "states, add intermediate markers");
      labels.insert_or_assign(state, Visit{cost, prior});
      active.emplace(cost, state);
    };
    for (const auto &[lane, hit] : goals.front())
      enqueue({1, lane, true}, hit.score, {});
    Index reached = 1;
    while (!active.empty()) {
      auto [cost, here] = active.top();
      active.pop();
      if (cost != labels.at(here).cost)
        continue;
      reached = std::max(reached, here.next);
      if (here.next == goals.size()) {
        Track result{std::string(name), {}};
        std::optional<Arc> last;
        for (std::optional<State> current = here; current;
             current = labels.at(*current).prior) {
          const auto arc = current->arc;
          if (last != arc) {
            require(result.paths.size() < path_limit,
                    "route exceeds the track path limit");
            result.paths.push_back(
                lane({arc.object, arc.slot, arc.tile, 0}).entry);
            last = arc;
          }
        }
        std::reverse(result.paths.begin(), result.paths.end());
        const auto spans = route(result);
        std::vector<Station> marked;
        for (const auto &[tile, id] : waypoints) {
          const auto prior = marked.empty() ? -1.f : marked.back().distance;
          marked.push_back(locate(spans, tile, id, {}, prior));
        }
        if (calls)
          *calls = std::move(marked);
        return result;
      }
      const auto &id = here.arc;
      const auto &road = lane({id.object, id.slot, id.tile, 0});
      const Span path{&road, id.reverse, 0, road.entry.lane.length};
      const float at =
          here.at_marker ? goals[here.next - 1].at(id).stop.along : 0;
      const auto &goal = goals[here.next];
      if (auto it = goal.find(id); it != goal.end()) {
        const auto &hit = it->second;
        if (hit.stop.along > at + .01f ||
            (!here.at_marker && hit.stop.along >= at))
          enqueue({here.next + 1, id, true},
                  cost + hit.stop.along - at + hit.score, here);
      }
      for (const auto &other : successors(path)) {
        const auto gap = length(other.end(true) - path.end());
        const auto turn =
            std::max(0.f, 1 - dot(path.tangent(), other.tangent(true)));
        enqueue({here.next, key_of(other), false},
                cost + path.length - at + gap + 4 * turn, here);
      }
    }
    throw std::invalid_argument("no continuous motor route to marker " +
                                std::to_string(waypoints[reached].second) +
                                " after " +
                                std::to_string(waypoints[reached - 1].second));
  }
};

TrackNetwork &Project::roads() const {
  if (!network)
    network =
        std::make_shared<TrackNetwork>(content, installed->map_folder, date);
  return *network;
}

const Track *Project::find_track(std::string_view name) const {
  const auto wanted = key(name);
  for (const auto &item : tracks)
    if (key(item.name) == wanted)
      return &item;
  return nullptr;
}

Track &Project::track(std::string_view name) {
  const auto wanted = key(name);
  for (auto &item : tracks)
    if (key(item.name) == wanted)
      return item;
  throw std::invalid_argument("unknown project track " + std::string(name));
}

Track &Project::import_track(std::string_view source, std::string_view name) {
  auto item = Track::read(installed->file(std::string(source) + ".ttr"));
  if (!name.empty())
    item.name = name;
  require(!find_track(item.name), "duplicate track " + item.name);
  return tracks.emplace_back(std::move(item));
}

Track &Project::derive_track(std::string_view linked_trip,
                             std::string_view name) {
  const auto &source = trip(linked_trip);
  require(source.track.empty() && source.stops.size() >= 2,
          "select a linked trip with at least two stations");
  require(!find_track(name), "duplicate track " + std::string(name));
  const auto links = read_links(*installed, source);
  Track result{std::string(name), {}};
  for (Index i = 1; i < source.stops.size(); ++i) {
    const auto &link = links.at({source.stops[i - 1].id, source.stops[i].id});
    require(link.first <= link.last && link.last < link.paths.size(),
            "invalid station path range");
    for (Index j = link.first; j <= link.last; ++j) {
      const auto &lane = link.paths[j];
      if (j == link.first && !result.paths.empty() &&
          same(result.paths.back().lane, lane))
        continue;
      require(result.paths.size() < path_limit, "excessive track entries");
      result.paths.push_back(path(lane.tile, lane.object, lane.slot));
    }
  }
  check_track(result);
  return tracks.emplace_back(std::move(result));
}

Track &Project::route_track(std::string_view name,
                            std::span<const Waypoint> waypoints,
                            std::vector<Station> *calls) {
  require(!find_track(name), "duplicate track " + std::string(name));
  return tracks.emplace_back(roads().trace(name, waypoints, calls));
}

std::vector<Marker> Project::markers(Index tile) const {
  return roads().region(tile).markers;
}

std::vector<TrackPath> Project::paths(Index tile) const {
  std::vector<TrackPath> paths;
  for (const auto &[id, road] : roads().region(tile).lanes)
    paths.push_back(road.entry);
  return paths;
}

std::vector<TrackPath> Project::next_paths(const Track &track) const {
  return roads().following(track);
}

TrackPreview Project::preview(const Track &track) const {
  return roads().preview(track);
}

TrackPath Project::path(Index tile, Id object, int slot) const {
  return roads().lane({object, slot, tile, 0}).entry;
}

std::vector<Station> Project::suggestions(const Track &track) const {
  return roads().candidates(track);
}

Station Project::locate(const Track &track, Index tile, Id marker,
                        std::optional<Index> entry, float after) const {
  const auto spans = roads().route(track);
  return roads().locate(spans, tile, marker, entry, after);
}

void Project::assign_track(Trip &source, const Track &track) const {
  const auto choices = suggestions(track);
  std::vector<Station> result;
  float previous = -1;
  for (const auto &stop : source.stops) {
    auto found =
        std::find_if(choices.begin(), choices.end(), [&](const auto &item) {
          return item.id == stop.id && item.distance > previous;
        });
    require(found != choices.end(),
            "missing forward track marker " + std::to_string(stop.id));
    result.push_back(*found);
    previous = found->distance;
  }
  source.stops = std::move(result);
  source.track = track.name;
}

void Project::check_track(const Track &track) const {
  (void)roads().route(track);
}

void Project::check_stations(const Track &track, const Trip &service) const {
  const auto spans = roads().route(track);
  float previous = -1;
  for (const auto &stop : service.stops) {
    const auto located =
        roads().locate(spans, stop.tile, stop.id, stop.entry, previous);
    require(std::abs(stop.along - located.along) < .25f &&
                std::abs(stop.distance - located.distance) < .25f &&
                std::abs(stop.lateral - located.lateral) < .25f,
            "marker " + std::to_string(stop.id) +
                " has stale offsets, use assign-track again");
    previous = located.distance;
  }
}

} // namespace openbus::timetable
