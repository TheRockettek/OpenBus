#include "platform/platform.hpp"
#include "survey.hpp"

#include "data_reader.hpp"
#include "service.hpp"
#include "world/origins.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <stdexcept>

namespace openbus::editor {
namespace {
using Lane = LegacyTrack::Path;
using StopPair = std::pair<std::uint32_t, std::uint32_t>;
constexpr std::size_t max_entries = 1'000'000, max_chains = 100'000;

struct Chain {
  std::string name;
  std::vector<Lane> legs;
  bool link{};
};
struct End {
  Point3 point{}, outward{};
};
struct Segment {
  std::array<End, 2> ends;
  std::size_t points{};
  int kind{}, direction{};
  bool spline{};
};
using Key = std::pair<std::uint32_t, int>;
using Region = std::map<Key, Segment>;
using Regions = std::map<std::size_t, Region>;

std::string clean(std::string text) {
  for (char &c : text)
    if (static_cast<unsigned char>(c) < 32 || c == 127)
      c = ' ';
  return text;
}

float horizontal(Point3 a, Point3 b) {
  return std::hypot(a.x - b.x, a.z - b.z);
}

Segment segment(const world::Path &p, Point3 origin) {
  Segment result;
  if (p.points.size() < 2)
    return result;
  for (std::size_t j = 0; j < 2; ++j) {
    const auto &edge = j ? p.points.back() : p.points.front();
    auto &end = result.ends[j];
    end.point = edge + origin;
    for (std::size_t i = 1; i < p.points.size(); ++i) {
      const auto d = edge - p.points[j ? p.points.size() - 1 - i : i];
      if (std::hypot(d.x, d.z) < .0001f)
        continue;
      end.outward = normalized({d.x, 0, d.z});
      break;
    }
    if (dot(end.outward, end.outward) < .5f)
      return {};
  }
  result.points = p.points.size();
  result.kind = p.kind;
  result.direction = p.direction;
  result.spline = p.spline;
  return result;
}

// The old check accepts either previous or next and a lateral move in a
// common path group. The native graph has no stored pointer links. Compare
// endpoints in one metric frame and recognise the same spline lane change
// as Route::bind. Check only physical continuity here.
bool connected(const Lane &a, const Segment &before, const Lane &b,
               const Segment &after, float &gap) {
  if (before.kind == after.kind && a.tile == b.tile && a.object == b.object &&
      a.slot != b.slot && before.spline && after.spline &&
      before.direction == after.direction && before.points == after.points &&
      horizontal(before.ends[0].point, after.ends[0].point) <= 6 &&
      horizontal(before.ends[1].point, after.ends[1].point) <= 6)
    return true;
  gap = std::numeric_limits<float>::max();
  for (const auto &p : before.ends)
    for (const auto &q : after.ends) {
      const auto distance = horizontal(p.point, q.point);
      gap = std::min(gap, distance);
      if (before.kind == after.kind && distance <= 3 &&
          std::abs(p.point.y - q.point.y) <= 1.5f &&
          dot(p.outward, q.outward) < .5f)
        return true;
    }
  return false;
}

void links(const fs::path &path, std::vector<Chain> &result,
           std::size_t &entries, std::set<StopPair> &seen) {
  data::Reader input(path);
  std::string tag;
  Chain *current = nullptr;
  while (input.tag(tag)) {
    if (tag == "[stnlink]") {
      current = nullptr;
      input.number(); // stored length
      const auto from = input.integer(), to = input.integer();
      if (!seen.emplace(from, to).second)
        continue;
      if (result.size() >= max_chains)
        throw std::length_error("too many timetable tracks and links");
      current = &result.emplace_back();
      current->link = true;
      current->name = std::to_string(from) + "-" + std::to_string(to);
    } else if (tag == "[stnlink_entry]" && current) {
      if (entries >= max_entries)
        throw std::length_error("too many timetable entries");
      if (current->legs.size() >= 100000)
        input.fail("excessive station path count");
      current->legs.push_back({input.integer(), input.integer<int>(),
                               input.integer(), input.number()});
      ++entries;
    }
  }
}
} // namespace

TrackReport tracks(Workspace &w, std::optional<TileId> owner,
                   std::ostream &out) {
  TrackReport report;
  const auto &map = w.map();
  const auto selected = owner ? w.index(*owner) : 0;
  const auto include = [&](const Lane &lane) {
    return !owner || lane.tile == selected;
  };
  const auto table = TimetableData::load(w.project().map_folder());
  std::size_t entries = 0;
  std::vector<Chain> chains;
  std::set<StopPair> seen;
  auto failure = [&](const fs::path &file, const std::exception &error) {
    ++report.failed;
    out << "failure file="
        << std::quoted(clean(platform::utf8(file.filename()))) << ' '
        << clean(error.what()) << '\n';
  };
  for (const auto &file : table.definitions(".ttr")) {
    try {
      LegacyTrack track;
      track.read_paths(file);
      if (chains.size() >= max_chains ||
          track.paths.size() > max_entries - entries)
        throw std::length_error("too many timetable tracks or entries");
      entries += track.paths.size();
      chains.push_back({clean(platform::utf8(file.filename())),
                        std::move(track.paths), false});
    } catch (const std::runtime_error &e) {
      failure(file, e);
    }
  }
  for (const auto &file : table.link_lists) {
    const auto start = chains.size();
    try {
      links(file, chains, entries, seen);
    } catch (const std::runtime_error &e) {
      chains.resize(start);
      failure(file, e);
    }
  }

  Regions requested;
  const auto request = [&](const Lane &lane) {
    requested[lane.tile].try_emplace({lane.object, lane.slot});
  };
  for (const auto &chain : chains)
    for (std::size_t i = 0; i < chain.legs.size(); ++i) {
      const auto &a = chain.legs[i];
      if (!include(a))
        continue;
      request(a);
      if (i)
        request(chain.legs[i - 1]);
      if (i + 1 < chain.legs.size())
        request(chain.legs[i + 1]);
    }
  const auto origins = world::tile_origins(
      map, map.spawns.empty() ? 0 : map.spawns.front().tile);
  for (auto &[i, wanted] : requested) {
    if (i >= map.tiles.size() || !map.tiles[i].available()) {
      ++report.unavailable;
      continue;
    }
    try {
      const auto tile = w.load(i);
      ++report.tiles;
      for (const auto &path : tile.paths) {
        if (auto it = wanted.find({path.object_id, path.index});
            it != wanted.end() && !it->second.points)
          it->second = segment(path, origins[i]);
      }
    } catch (const std::runtime_error &e) {
      ++report.failed;
      out << "failure tile=" << map.tiles[i].x << ',' << map.tiles[i].z << ' '
          << clean(e.what()) << '\n';
    }
  }
  const auto lookup = [&](const Lane &ref) -> const Segment & {
    return requested.at(ref.tile).at({ref.object, ref.slot});
  };
  for (const auto &chain : chains) {
    if (owner && std::none_of(chain.legs.begin(), chain.legs.end(), include))
      continue;
    if (chain.link)
      ++report.links;
    else
      ++report.tracks;
    if (chain.legs.empty()) {
      ++report.empty;
      out << "track source=" << std::quoted(chain.name)
          << " issue=no_entries\n";
    }
    for (std::size_t j = 0; j < chain.legs.size(); ++j) {
      const auto &ref = chain.legs[j];
      const bool local = include(ref);
      if (!local && !(j && include(chain.legs[j - 1])))
        continue;
      const auto &current = lookup(ref);
      const bool missing = !current.points;
      if (local)
        ++report.paths;
      float gap = 0;
      if (missing) {
        if (!local)
          continue;
        ++report.invalid;
      } else {
        if (!j)
          continue;
        const auto &previous = chain.legs[j - 1];
        const auto &prior = lookup(previous);
        if (!prior.points || connected(previous, prior, ref, current, gap))
          continue;
        ++report.disconnected;
      }
      out << "track ";
      if (ref.tile < map.tiles.size() && map.tiles[ref.tile].available()) {
        const auto &loc = map.tiles[ref.tile];
        const auto p = missing ? Point3{loc.width * .5f, 0, loc.width * .5f}
                               : current.ends[0].point - origins[ref.tile];
        out << "tile=" << loc.x << ',' << loc.z << " id=" << ref.object
            << " x=" << p.x << " z=" << p.z;
      } else
        out << "id=" << ref.object;
      out << " index=" << ref.tile << " slot=" << ref.slot << " entry=" << j
          << " issue=" << (missing ? "invalid_path" : "disconnected");
      if (!missing)
        out << " previous=" << chain.legs[j - 1].object << " gap=" << gap;
      out << " source=" << std::quoted(chain.name) << '\n';
    }
  }
  out << "survey=tracks tiles=" << report.tiles << " failed=" << report.failed
      << " unavailable=" << report.unavailable << " tracks=" << report.tracks
      << " links=" << report.links << " entries=" << report.paths
      << " invalid=" << report.invalid
      << " disconnected=" << report.disconnected << " empty=" << report.empty
      << '\n';
  return report;
}
} // namespace openbus::editor
