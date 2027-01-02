#include "data.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace openbus::editor::detail {

void check_metadata(const Changes &step) {
  if (step.display) {
    check_text(*step.display, 256);
    if (step.display->find_first_not_of(' ') == std::string::npos)
      throw std::runtime_error("map display name cannot be empty");
  }
  if (step.description) {
    if (step.description->size() > 128)
      throw std::runtime_error("at most 128 map description lines");
    std::size_t total = 0;
    for (const auto &line : *step.description) {
      check_text(line, 2048);
      total += line.size();
    }
    if (total > 8192)
      throw std::runtime_error("map description exceeds 8192 bytes");
  }
}

bool texture_type(const fs::path &name) {
  const auto ext = key(platform::utf8(name.extension()));
  return ext == ".bmp" || ext == ".dds" || ext == ".tga" || ext == ".png" ||
         ext == ".jpg" || ext == ".jpeg";
}

fs::path Data::texture_path(const fs::path &relative) const {
  const auto name = platform::utf8(relative);
  check_text(name, 1024);
  if (relative.is_absolute() || !texture_type(relative) ||
      name.find_first_of("\\:") != std::string::npos ||
      std::find(relative.begin(), relative.end(), "..") != relative.end())
    throw std::runtime_error(
        "expected an installation-relative ground texture path");
  const auto file = content.require(relative);
  if (!texture_type(file) || !fs::is_regular_file(file))
    throw std::runtime_error("expected a regular image for the ground texture");
  return file;
}

void Data::apply_layers(world::Tile &tile) const {
  if (active.ground.empty())
    return;
  if (tile.layers.size() != installed.size())
    throw std::runtime_error("unexpected ground layer count");
  auto updated = layers;
  for (std::size_t i = 0; i < installed.size(); ++i) {
    if (tile.layers[i].texture != installed[i].texture)
      throw std::runtime_error(
          "base ground texture changed while opening the project");
    updated[i].mask = tile.layers[i].mask;
  }
  tile.layers = std::move(updated);
}

// A new tile is flat in its interior. Copy shared vertices from neighbours
// as they looked at the moment of insertion, including earlier brush edits.
// Explicit order resolves source files that disagree about a shared corner.
TerrainGrid start_grid(const TerrainMap &map, const Changes &prior,
                       const AddedTile &tile) {
  if (!(tile.height >= -10000 && tile.height <= 10000))
    throw std::runtime_error("invalid initial terrain height");
  TerrainGrid result;
  result.elevations.fill(tile.height);
  constexpr int cells = TerrainGrid::cells;
  std::array<bool, TerrainGrid::stride * TerrainGrid::stride> filled{};
  for (const auto d : std::array<TileId, 8>{{{-1, 0},
                                             {1, 0},
                                             {0, -1},
                                             {0, 1},
                                             {-1, -1},
                                             {-1, 1},
                                             {1, -1},
                                             {1, 1}}}) {
    const auto tx = static_cast<std::int64_t>(tile.id.x) + d.x;
    const auto tz = static_cast<std::int64_t>(tile.id.z) + d.z;
    if (!std::in_range<int>(tx) || !std::in_range<int>(tz))
      continue;
    const TileId id{static_cast<int>(tx), static_cast<int>(tz)};
    std::size_t neighbour{};
    try {
      neighbour = map.find(id.x, id.z);
    } catch (const std::out_of_range &) {
      continue;
    }
    if (!map.tiles.at(neighbour).available())
      continue;
    const auto &adjacent = map.grid(neighbour);
    for (int z = d.z > 0 ? cells : 0; z <= (d.z < 0 ? 0 : cells); ++z)
      for (int x = d.x > 0 ? cells : 0; x <= (d.x < 0 ? 0 : cells); ++x) {
        const auto i = static_cast<std::size_t>(z * TerrainGrid::stride + x);
        if (filled[i])
          continue;
        filled[i] = true;
        const VertexKey neighbour_point{id, x - d.x * cells, z - d.z * cells};
        const auto original = prior.terrain.find(neighbour_point);
        result.elevations[i] =
            original == prior.terrain.end()
                ? adjacent.vertex(neighbour_point.x, neighbour_point.z)
                : original->second.value;
      }
  }
  return result;
}
} // namespace openbus::editor::detail
