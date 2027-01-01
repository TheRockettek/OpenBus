#include "terrain.hpp"
#include "data_reader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace openbus {
namespace {
namespace fs = std::filesystem;

// Decode the on-disk little-endian DWORDs without unaligned loads or aliasing.
std::uint32_t word(std::istream &in) {
  std::array<unsigned char, 4> bytes{};
  if (!in.read(reinterpret_cast<char *>(bytes.data()), 4))
    throw std::runtime_error("short terrain read");
  return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
         (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

void read_spawns(data::Reader &reader, std::vector<EntryPoint> &spawns) {
  const auto count = reader.integer();
  if (count > 100000 || !spawns.empty())
    reader.fail("invalid entry point list");
  // TMap global reader at 007872e3, TEntrypoint fields at 007ec56c.
  for (std::uint32_t i = 0; i < count; ++i) {
    EntryPoint entry{};
    entry.object_index = reader.integer<int>();
    entry.object_id = reader.integer();
    entry.instance = reader.integer<int>();
    entry.position = {reader.number(), reader.number(), reader.number()};
    for (float &value : entry.rotation)
      value = reader.number();
    entry.tile = reader.integer();
    entry.name = reader.text();
    spawns.push_back(std::move(entry));
  }
}
} // namespace

TerrainGrid TerrainGrid::load(const fs::path &file) {
  // TFileTerrain.LoadFromFile (007a795c). The first word is the number
  // of cells per axis, followed by 61 * 61 little-endian Single values.
  static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
  std::ifstream input(file, std::ios::binary | std::ios::ate);
  if (!input)
    throw std::runtime_error("cannot open terrain " + file.string());
  if (input.tellg() != 4 + 4 * stride * stride || !input.seekg(0) ||
      word(input) != cells)
    throw std::runtime_error("expected 60 cells and 61 x 61 elevations in " +
                             file.string());
  TerrainGrid grid;
  for (auto &height : grid.elevations) {
    height = std::bit_cast<float>(word(input));
    if (!std::isfinite(height))
      throw std::runtime_error("invalid elevation in " + file.string());
  }
  return grid;
}

float TerrainGrid::vertex(int x, int z) const {
  if (x < 0 || x > cells || z < 0 || z > cells)
    throw std::out_of_range("invalid terrain vertex");
  return elevations[static_cast<std::size_t>(z * stride + x)];
}

Surface TerrainGrid::sample(float x, float z, float width) const {
  if (!(std::isfinite(width) && width > 0 && x >= 0 && z >= 0 && x <= width &&
        z <= width))
    throw std::out_of_range("point outside terrain tile");
  // TFileTerrain.getCoordVertex divides the southern width into 60 steps.
  // RefreshTerrain (007a8170) emits triangles 00-11-10 and 00-01-11.
  const double spacing = double(width) / cells;
  const double u = x / spacing, v = z / spacing;
  const int col = std::min(cells - 1, static_cast<int>(u));
  const int row = std::min(cells - 1, static_cast<int>(v));
  const double dx = u - col, dz = v - row;
  const double a = vertex(col, row), b = vertex(col + 1, row);
  const double c = vertex(col, row + 1), d = vertex(col + 1, row + 1);
  const double sx = dx >= dz ? b - a : d - c;
  const double sz = dx >= dz ? d - b : c - a;
  const double norm = std::hypot(sx, spacing, sz);
  return {static_cast<float>(a + dx * sx + dz * sz),
          {static_cast<float>(-sx / norm), static_cast<float>(spacing / norm),
           static_cast<float>(-sz / norm)},
          SurfaceSource::Terrain};
}

Point3 EntryPoint::transform(Point3 local) const {
  // Rotate the vehicle-local point by the stored XYZW quaternion and
  // translate to tile coordinates. Files round quaternion components.
  const double x = rotation[0], y = rotation[1], z = rotation[2],
               w = rotation[3];
  const double squared = x * x + y * y + z * z + w * w;
  if (!(squared > 0))
    throw std::runtime_error("empty entry point rotation");
  const double k = 2.0 / squared;
  const double a = k * (y * local.z - z * local.y);
  const double b = k * (z * local.x - x * local.z);
  const double c = k * (x * local.y - y * local.x);
  return {
      static_cast<float>(position.x + double(local.x) + w * a + y * c - z * b),
      static_cast<float>(position.y + double(local.y) + w * b + z * a - x * c),
      static_cast<float>(position.z + double(local.z) + w * c + x * b - y * a)};
}

float TerrainMap::world_tile_width(int z) {
  // 0077b809 passes (row, 16) to 007f283c. Its scale is cos(latitude),
  // with latitude = 2 atan(exp(row * 2 pi / 2^16)) - pi/2.
  constexpr double divisions = 65536.0;
  const auto width =
      static_cast<float>((40075016.69 / divisions) /
                         std::cosh((2 * std::numbers::pi / divisions) * z));
  if (!(width > 0))
    throw std::out_of_range("world row outside supported range");
  return width;
}

TerrainMap TerrainMap::load(const fs::path &global, Coordinates policy) {
  const auto path = fs::is_directory(global) ? global / "global.cfg" : global;
  data::Reader reader(path);
  TerrainMap map;
  std::string tag;
  while (reader.tag(tag)) {
    if (tag == "[name]")
      map.name = reader.text();
    else if (tag == "[friendlyname]")
      map.friendly_name = reader.text();
    else if (tag == "[description]") {
      map.description.clear();
      for (auto line = reader.text(); key(line) != "[end]";
           line = reader.text())
        map.description.push_back(std::move(line));
    } else if (tag == "[worldcoordinates]")
      map.world_coordinates = true;
    else if (tag == "[lht]")
      map.left_hand_traffic = true;
    else if (tag == "[entrypoints]")
      read_spawns(reader, map.spawns);
    else if (tag == "[map]") {
      const int x = reader.integer<int>(), z = reader.integer<int>();
      const auto file = reader.text();
      if (!key(file).ends_with(".map"))
        reader.fail("expected a .map tile");
      // GetKachelInfoIndexWithCoord (0077b424) scans from zero and
      // returns immediately on the first X,Y match. Retain all original
      // indices so later [entrypoints] and station links stay valid.
      if (!map.indices.emplace(std::pair{x, z}, map.tiles.size()).second) {
        if (policy == Coordinates::Unique)
          reader.fail("duplicate map tile");
        map.duplicates.push_back(map.tiles.size());
      }
      map.tiles.push_back({x, z, file, {}, 300.0f});
    }
  }
  if (map.tiles.empty())
    reader.fail("no map tiles");
  for (auto &tile : map.tiles) {
    tile.terrain = data::sibling(path, tile.filename + ".terrain", true);
    if (map.world_coordinates)
      tile.width = world_tile_width(tile.z);
  }
  for (const auto &entry : map.spawns)
    if (entry.tile >= map.tiles.size())
      reader.fail("entry point references a missing tile");
  return map;
}

std::size_t TerrainMap::find(int x, int z) const {
  auto it = indices.find({x, z});
  if (it == indices.end())
    throw std::out_of_range("unknown map tile");
  return it->second;
}

std::size_t TerrainMap::append_grid(int x, int z, TerrainGrid value) {
  if (indices.contains({x, z}))
    throw std::runtime_error("map coordinate already occupied");
  const float width = world_coordinates ? world_tile_width(z) : 300.f;
  if (width < 1 || !std::all_of(
                       value.elevations.begin(), value.elevations.end(),
                       [](float h) { return std::isfinite(h); }))
    throw std::runtime_error("invalid project terrain");
  const auto index = tiles.size();
  const auto name =
      "project_tile_" + std::to_string(x) + "_" + std::to_string(z) + ".map";
  // Generated tiles have no backing filename to resolve. Keep every
  // pre-existing index stable for stop, timetable and spawn references.
  tiles.push_back({x, z, name, {}, width, true});
  indices.emplace(std::pair{x, z}, index);
  cache.emplace(index, std::move(value));
  return index;
}

const TerrainGrid &TerrainMap::grid(std::size_t tile) const {
  const auto &path = tiles.at(tile).terrain;
  if (auto it = cache.find(tile); it != cache.end())
    return it->second;
  if (path.empty())
    throw std::runtime_error("missing terrain for " + tiles[tile].filename);
  return cache.emplace(tile, TerrainGrid::load(path)).first->second;
}

Surface TerrainMap::sample(std::size_t tile, float x, float z) const {
  return grid(tile).sample(x, z, tiles.at(tile).width);
}

float TerrainMap::clearance(std::size_t spawn, Point3 local) const {
  const auto &entry = spawns.at(spawn);
  const auto pos = entry.transform(local);
  return pos.y - sample(entry.tile, pos.x, pos.z).elevation;
}

} // namespace openbus
