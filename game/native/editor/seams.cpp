#include "workspace.hpp"

#include <cmath>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace openbus::editor {
namespace {
constexpr int n = TerrainGrid::cells;
constexpr long double threshold = .001L;
struct Source {
  std::size_t index{};
  int x{}, z{};
  bool fallback{};
};

std::optional<std::size_t> adjacent(const TerrainMap &map, const MapTile &tile,
                                    int dx, int dz) {
  const auto x = static_cast<long long>(tile.x) + dx;
  const auto z = static_cast<long long>(tile.z) + dz;
  if (!std::in_range<int>(x) || !std::in_range<int>(z))
    return {};
  try {
    const auto index = map.find(static_cast<int>(x), static_cast<int>(z));
    if (map.tiles.at(index).available())
      return index;
  } catch (const std::out_of_range &) {
  }
  return {};
}

// The original survey copies east and north samples [0,60) then the NE
// corner. At the outer edge a missing NE tile may leave two or three copies
// of a corner inconsistent. Rank its surviving owners SE, NW, SW, in that
// order. Each destination observes the same source regardless of traversal.
std::optional<Source> donor(const TerrainMap &map, const MapTile &tile, int x,
                            int z) {
  const int dx = x == n, dz = z == n;
  if (auto index = adjacent(map, tile, dx, dz))
    return Source{*index, x % n, z % n};
  if (x % n || z % n)
    return {};
  if (auto index = adjacent(map, tile, dx, dz - 1))
    return Source{*index, 0, n, true};
  if (auto index = adjacent(map, tile, dx - 1, dz))
    return Source{*index, n, 0, true};
  return {}; // the only remaining owner would be this tile
}
} // namespace

std::size_t Workspace::stitch(std::optional<TileId> scope, bool apply,
                              std::ostream &out) {
  const auto first = scope ? index(*scope) : 0;
  const auto last = scope ? first + 1 : live_.tiles.size();
  std::size_t tiles = 0, unavailable = 0, duplicates = 0, changed = 0,
              count = 0, fallback = 0;
  long double peak = 0;
  detail::Step step;
  auto store = [&](std::size_t i, int x, int z, float elevation) {
    if (!apply)
      return;
    const auto id = tile_id(i);
    const auto &base =
        live_.tiles[i].generated ? state_->generated.at(id) : base_.grid(i);
    step.terrain.try_emplace({id, x, z},
                             detail::Height{base.vertex(x, z), elevation});
    if (step.size() > detail::max_edits)
      throw std::length_error(
          "too many seam samples for a project, use stitch tile");
  };
  for (auto i = first; i < last; ++i) {
    const auto &loc = live_.tiles.at(i);
    if (!loc.available()) {
      ++unavailable;
      continue;
    }
    if (live_.find(loc.x, loc.z) != i) {
      ++duplicates;
      out << "warning tile=" << loc.x << ',' << loc.z
          << " duplicate coordinate index=" << i << '\n';
      continue;
    }
    ++tiles;
    const auto &grid = live_.grid(i);
    const auto before = count;
    // Emit one selectable row for each affected edge and the NE corner.
    for (int edge = 0; edge < 3; ++edge) {
      int at = 0;
      std::size_t samples = 0, other = 0, exceptions = 0;
      long double worst = 0;
      for (int j = 0; j < (edge == 2 ? 1 : n); ++j) {
        const int x = edge == 1 ? j : n, z = edge == 0 ? j : n;
        const auto source = donor(live_, loc, x, z);
        if (!source || source->index == i)
          continue;
        const auto h = live_.grid(source->index).vertex(source->x, source->z);
        const auto gap =
            std::abs(static_cast<long double>(grid.vertex(x, z)) - h);
        if (gap <= threshold)
          continue;
        ++count;
        ++samples;
        if (source->fallback) {
          ++fallback;
          ++exceptions;
        }
        if (gap > worst) {
          worst = gap;
          at = j;
          other = source->index;
        }
        // Include the authoritative vertex as a replay guard so a
        // changed neighbour cannot silently re-open this seam.
        store(source->index, source->x, source->z, h);
        store(i, x, z, h);
      }
      if (!samples)
        continue;
      peak = std::max(peak, worst);
      const auto donor_id = tile_id(other);
      out << "seam tile=" << loc.x << ',' << loc.z
          << " neighbour=" << donor_id.x << ',' << donor_id.z
          << " vertex=" << (edge == 2 ? n : at) << " metres=" << worst
          << " samples=" << samples << " grid=" << (edge == 1 ? at : n) << ','
          << (edge == 0 ? at : n) << " fallback=" << exceptions << '\n';
    }
    if (count != before)
      ++changed;
  }
  if (apply && count) {
    step.title = "Stitch terrain edges";
    commit(std::move(step));
  }
  out << "survey=" << (apply ? "stitch" : "seams")
      << " scope=" << (scope ? "tile" : "map") << " tiles=" << tiles
      << " unavailable=" << unavailable << " failed=0 duplicates=" << duplicates
      << " changed=" << changed << " samples=" << count
      << " fallback=" << fallback << " maximum=" << peak << '\n';
  return count;
}
} // namespace openbus::editor
