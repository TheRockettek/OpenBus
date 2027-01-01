#include "coordinates.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>

namespace openbus::editor {
namespace {
Projection required(const Workspace &w) {
  if (auto p = w.projection())
    return *p;
  throw std::runtime_error(
      "set an origin latitude and longitude for this local map first");
}

std::string decimal(double value, int precision = 3) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(precision) << value;
  return out.str();
}

std::optional<std::size_t> index(const TerrainMap &map, TileId id) {
  try {
    const auto i = map.find(id.x, id.z);
    if (map.tiles.at(i).available())
      return i;
  } catch (const std::out_of_range &) {
  }
  return {};
}

void point(const GridPoint &p, const GridPoint &target,
           const Geographic &location, std::ostream &out) {
  out << "tile=" << p.tile_x << ',' << p.tile_z << " x=" << decimal(p.x)
      << " z=" << decimal(p.z) << " y=" << decimal(p.height)
      << " world=" << target.tile_x << ',' << target.tile_z
      << " east=" << decimal(target.x) << " north=" << decimal(target.z)
      << " latitude=" << decimal(location.latitude, 9)
      << " longitude=" << decimal(location.longitude, 9)
      << " elevation=" << decimal(location.elevation);
}
} // namespace

void describe_origin(const Workspace &w, std::ostream &out) {
  if (w.map().world_coordinates) {
    out << "origin=world zoom=16\n";
    return;
  }
  const auto anchor = w.project().origin();
  if (!anchor) {
    out << "origin=unset grid_metres=300\n";
    return;
  }
  const Projection projection(*anchor);
  const auto origin = projection.project({});
  out << "origin=local width=" << decimal(projection.origin_width(), 6) << ' ';
  point({}, origin, *anchor, out);
  out << '\n';
}

void describe_point(const Workspace &w, TileId tile, double x, double z,
                    std::optional<double> y, std::ostream &out) {
  const auto projection = required(w);
  const auto i = w.index(tile);
  const auto width = w.map().tiles.at(i).width;
  if (!(x >= 0 && x <= width && z >= 0 && z <= width))
    throw std::runtime_error("point outside selected tile");
  if (!y)
    y = w.map()
            .sample(i, static_cast<float>(x), static_cast<float>(z))
            .elevation;
  const GridPoint p{tile.x, tile.z, x, z, *y};
  const auto target = projection.project(p);
  point(p, target, projection.location(target), out);
  out << '\n';
}

void locate(Controller &ctl, Geographic location, bool supplied_height,
            std::ostream &out) {
  const auto &w = ctl.workspace;
  const auto projection = required(w);
  const auto target = projection.address(location);
  auto p = projection.unproject(target);
  const TileId tile{p.tile_x, p.tile_z};
  const auto i = index(w.map(), tile);
  if (i) {
    const Centre focus{static_cast<float>(p.x), static_cast<float>(p.z)};
    if (!supplied_height) {
      p.height = w.map().sample(*i, focus.x, focus.z).elevation;
      location.elevation = projection.project(p).height;
    }
    ctl.centre(tile, focus);
  }
  point(p, target, location, out);
  out << " available=" << i.has_value() << '\n';
}

void coverage(Workspace &w, std::optional<TileId> owner, std::ostream &out) {
  const auto projection = required(w);
  const auto &map = w.map();
  const auto start = owner ? w.index(*owner) : 0,
             stop = owner ? start + 1 : map.tiles.size();
  std::set<TileId> targets;
  std::size_t available = 0, unavailable = 0, failed = 0;
  describe_origin(w, out);
  for (auto i = start; i < stop; ++i) {
    const auto &tile = map.tiles.at(i);
    out << "coverage tile=" << tile.x << ',' << tile.z << " index=" << i;
    if (!tile.available()) {
      ++unavailable;
      out << " terrain=unavailable\n";
      continue;
    }
    try {
      const auto lo = projection.project({tile.x, tile.z, 0, 0, 0});
      const auto hi =
          projection.project({tile.x, tile.z, tile.width, tile.width, 0});
      const auto sw = projection.location(lo), ne = projection.location(hi);
      const auto &grid = map.grid(i);
      const auto [bottom, top] =
          std::minmax_element(grid.elevations.begin(), grid.elevations.end());
      const int last_x = hi.tile_x - (hi.x == 0),
                last_z = hi.tile_z - (hi.z == 0);
      if (last_x - lo.tile_x > 16 || last_z - lo.tile_z > 16 ||
          targets.size() > 2'000'000)
        throw std::length_error("world projection exceeds coverage limit");
      for (int x = lo.tile_x; x <= last_x; ++x)
        for (int z = lo.tile_z; z <= last_z; ++z)
          targets.insert({x, z});
      ++available;
      out << " min_world=" << lo.tile_x << ',' << lo.tile_z
          << " max_world=" << last_x << ',' << last_z
          << " south=" << decimal(sw.latitude, 8)
          << " west=" << decimal(sw.longitude, 8)
          << " north=" << decimal(ne.latitude, 8)
          << " east=" << decimal(ne.longitude, 8)
          << " low=" << decimal(*bottom + lo.height)
          << " high=" << decimal(*top + lo.height)
          << " generated=" << tile.generated << '\n';
    } catch (const std::runtime_error &e) {
      ++failed;
      out << " error=" << std::quoted(e.what()) << '\n';
    }
  }
  out << "coverage tiles=" << available << " targets=" << targets.size()
      << " unavailable=" << unavailable << " failed=" << failed << '\n';
}

void profile(const Workspace &w, TileId target, std::ostream &out) {
  const auto patch = world_patch(w.map(), required(w), target);
  double low = std::numeric_limits<double>::max(), high = -low, total = 0;
  for (std::size_t i = 0; i < patch.covered.size(); ++i)
    if (patch.covered[i]) {
      const double value = patch.grid.elevations[i];
      low = std::min(low, value);
      high = std::max(high, value);
      total += value;
    }
  const auto samples = patch.covered.count();
  out << "profile world=" << target.x << ',' << target.z
      << " width=" << decimal(patch.width, 6)
      << " sources=" << patch.sources.size() << " samples=" << samples
      << " gaps=" << patch.covered.size() - samples;
  if (samples)
    out << " low=" << decimal(low) << " high=" << decimal(high)
        << " mean=" << decimal(total / double(samples));
  out << '\n';
}

void describe_atlas(Workspace &w, std::optional<TileId> target,
                    std::ostream &out) {
  const auto atlas = w.atlas();
  if (!target) {
    std::size_t objects = 0, splines = 0, paths = 0, stops = 0, spawns = 0;
    for (const auto &[id, t] : atlas->tiles()) {
      out << "target world=" << id.x << ',' << id.z
          << " sources=" << t.sources.size() << " objects=" << t.objects
          << " splines=" << t.splines << " paths=" << t.paths
          << " stops=" << t.stops << " spawns=" << t.spawns << '\n';
      objects += t.objects;
      splines += t.splines;
      paths += t.paths;
      stops += t.stops;
      spawns += t.spawns;
    }
    out << "survey=atlas tiles=" << atlas->tiles().size()
        << " sources=" << atlas->sources()
        << " unavailable=" << atlas->unavailable()
        << " duplicates=" << atlas->duplicates()
        << " warnings=" << atlas->warnings()
        << " failed=0 entries=" << atlas->entries().size()
        << " objects=" << objects << " splines=" << splines
        << " paths=" << paths << " stops=" << stops << " spawns=" << spawns
        << '\n';
    return;
  }
  const auto found = atlas->tiles().find(*target);
  if (found == atlas->tiles().end())
    throw std::runtime_error("world tile outside the projected map");
  const auto &cell = found->second;
  const auto patch = world_patch(w.map(), atlas->projection(), *target);
  const auto surface = patch.surface();
  constexpr std::array types{"object", "spline", "path", "stop", "spawn"};
  for (auto i : cell.entries) {
    const auto &entry = atlas->entries().at(i);
    const auto t = w.tile_id(entry.source.tile);
    out << "mapped tile=" << t.x << ',' << t.z << " id=" << entry.id
        << " x=" << entry.original.x << " z=" << entry.original.z
        << " kind=" << types.at(static_cast<std::size_t>(entry.source.kind))
        << " slot=" << entry.slot << " source=" << entry.source.tile
        << " ordinal=" << entry.source.index
        << " east=" << decimal(entry.address.x)
        << " north=" << decimal(entry.address.z)
        << " elevation=" << decimal(entry.address.height);
    if (entry.previous)
      out << " previous=" << entry.previous;
    if (entry.next)
      out << " next=" << entry.next;
    if (entry.parent)
      out << " parent=" << entry.parent;
    if (entry.variable_parent)
      out << " variable_parent=" << entry.variable_parent;
    out << '\n';
  }
  // Offer terrain navigation even for a world tile without placements.
  for (auto i : cell.sources) {
    const auto &src = w.map().tiles.at(i);
    const auto p = atlas->projection().project({src.x, src.z, 0, 0, 0});
    const auto centre = [&](int world, int base, double offset) {
      const auto begin = (world - base) * patch.width - offset;
      return std::clamp(begin + patch.width * .5, 0., double(src.width));
    };
    out << "mapped tile=" << src.x << ',' << src.z
        << " id=0 x=" << centre(target->x, p.tile_x, p.x)
        << " z=" << centre(target->z, p.tile_z, p.z)
        << " kind=terrain slot=0 source=" << i << '\n';
  }
  out << "survey=target world=" << target->x << ',' << target->z
      << " tiles=" << cell.sources.size() << " entries=" << cell.entries.size()
      << " samples=" << patch.covered.count()
      << " gaps=" << patch.covered.size() - patch.covered.count()
      << " triangles=" << (surface ? surface->indices.size() / 3 : 0)
      << " unavailable=0 failed=0\n";
}
} // namespace openbus::editor
