#include "atlas.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace openbus::editor {
namespace {
constexpr std::size_t n = TerrainGrid::cells, stride = TerrainGrid::stride;
constexpr std::size_t max_items = 2'000'000, max_targets = 200'000;

void validate(const TerrainMap &map, const Projection &p) {
  if (map.world_coordinates != (p.origin_width() == 0))
    throw std::invalid_argument("projection does not match the map's grid");
}
void check(TileId target) {
  if (std::abs(double(target.x)) > 32768 || std::abs(double(target.z)) > 32768)
    throw std::runtime_error("target outside signed world grid");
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
} // namespace

Point3 WorldEntry::offset() const {
  return {static_cast<float>(address.x - original.x),
          static_cast<float>(address.height - original.y),
          static_cast<float>(address.z - original.z)};
}

WorldPatch world_patch(const TerrainMap &map, const Projection &projection,
                       TileId target) {
  validate(map, projection);
  check(target);
  WorldPatch patch;
  patch.target = target;
  patch.width = projection.width(target.z);
  std::set<std::size_t> sources;
  for (std::size_t j = 0; j <= n; ++j)
    for (std::size_t i = 0; i <= n; ++i) {
      const auto p =
          projection.unproject({target.x, target.z, patch.width * double(i) / n,
                                patch.width * double(j) / n, 0});
      const auto k = j * stride + i;
      // The old owner can still supply a closed edge if the ordinary
      // east or north owner is missing. Never fill an interior gap.
      for (int dx = 0; dx <= (p.x == 0) && !patch.covered[k]; ++dx)
        for (int dz = 0; dz <= (p.z == 0) && !patch.covered[k]; ++dz) {
          if ((dx && p.tile_x == std::numeric_limits<int>::min()) ||
              (dz && p.tile_z == std::numeric_limits<int>::min()))
            continue;
          const auto src = index(map, {p.tile_x - dx, p.tile_z - dz});
          if (!src)
            continue;
          sources.insert(*src);
          const auto side = map.tiles[*src].width;
          const auto x =
              dx ? side : std::clamp(static_cast<float>(p.x), 0.f, side);
          const auto z =
              dz ? side : std::clamp(static_cast<float>(p.z), 0.f, side);
          const auto y = map.sample(*src, x, z).elevation - p.height;
          if (!(std::abs(y) <= 1e7))
            throw std::runtime_error("invalid projected elevation");
          patch.grid.elevations[k] = static_cast<float>(y);
          patch.covered[k] = true;
        }
    }
  patch.sources.assign(sources.begin(), sources.end());
  return patch;
}

std::shared_ptr<const Mesh> WorldPatch::surface() const {
  if (!(width > 0 && width < 10000))
    throw std::invalid_argument("invalid projected patch width");
  auto mesh = std::make_shared<Mesh>();
  std::array<std::uint32_t, stride * stride> indices{};
  auto vertex = [&](std::size_t k) {
    auto &i = indices[k];
    if (!i) {
      const auto u = static_cast<float>(k % stride) / n,
                 v = static_cast<float>(k / stride) / n;
      const auto side = static_cast<float>(width);
      mesh->vertices.push_back(
          {{u * side, grid.elevations[k], v * side}, {}, u, 1 - v});
      i = static_cast<std::uint32_t>(mesh->vertices.size());
    }
    return i - 1;
  };
  auto triangle = [&](std::size_t a, std::size_t b, std::size_t c) {
    if (!covered[a] || !covered[b] || !covered[c])
      return;
    const auto i = vertex(a), j = vertex(b), k = vertex(c);
    mesh->indices.insert(mesh->indices.end(), {i, j, k});
    auto &v = mesh->vertices;
    const auto normal =
        cross(v[j].position - v[i].position, v[k].position - v[i].position);
    for (const auto slot : {i, j, k})
      v[slot].normal = v[slot].normal + normal;
  };
  for (std::size_t z = 0; z < n; ++z)
    for (std::size_t x = 0; x < n; ++x) {
      const auto k = z * stride + x;
      triangle(k, k + stride + 1, k + 1);
      triangle(k, k + stride, k + stride + 1);
    }
  if (mesh->indices.empty())
    return {};
  for (auto &v : mesh->vertices)
    v.normal = normalized(v.normal, {0, 1, 0});
  auto &material = mesh->materials.emplace_back();
  material.name = "projected terrain";
  material.diffuse = {.12f, .44f, .37f, 1.f};
  mesh->parts.push_back(
      {0, static_cast<std::uint32_t>(mesh->indices.size()), 0});
  return mesh;
}

WorldAtlas::WorldAtlas(const TerrainMap &map, Projection projection,
                       const Load &load)
    : projection_(projection) {
  validate(map, projection);
  std::multimap<std::size_t, std::size_t> spawns;
  for (std::size_t i = 0; i < map.spawns.size(); ++i)
    spawns.emplace(map.spawns[i].tile, i);
  std::size_t footprints = 0;
  const auto target = [&](TileId id) -> WorldTile & {
    check(id);
    auto &tile = tiles_[id];
    if (tiles_.size() > max_targets)
      throw std::length_error("projected tile count exceeds 200000");
    return tile;
  };
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &src = map.tiles[i];
    if (!src.available()) {
      ++unavailable_;
      continue;
    }
    if (map.find(src.x, src.z) != i) {
      ++duplicates_;
      continue;
    }
    const auto convert = [&](Point3 point) {
      const auto address =
          projection.project({src.x, src.z, point.x, point.z, point.y});
      (void)projection.location(address);
      return address;
    };
    const auto lo = convert({}), hi = convert({src.width, 0, src.width});
    const auto end_x = hi.tile_x - (hi.x == 0), end_z = hi.tile_z - (hi.z == 0);
    for (int x = lo.tile_x; x <= end_x; ++x)
      for (int z = lo.tile_z; z <= end_z; ++z) {
        if (++footprints > max_items)
          throw std::length_error("projected footprint count exceeds 2000000");
        target({x, z}).sources.push_back(i);
      }
    const auto source = load(i);
    if (source.index != i)
      throw std::invalid_argument("unexpected source tile during conversion");
    ++sources_;
    warnings_ += source.warnings.size();
    const auto add = [&](MapRecord kind, std::size_t ordinal, std::uint32_t id,
                         int slot, Point3 p) -> WorldEntry & {
      if (entries_.size() >= max_items)
        throw std::length_error("projected record count exceeds 2000000");
      const auto address = convert(p);
      auto &cell = target({address.tile_x, address.tile_z});
      cell.entries.push_back(entries_.size());
      switch (kind) {
      case MapRecord::Object:
        ++cell.objects;
        break;
      case MapRecord::Spline:
        ++cell.splines;
        break;
      case MapRecord::Path:
        ++cell.paths;
        break;
      case MapRecord::Stop:
        ++cell.stops;
        break;
      case MapRecord::Spawn:
        ++cell.spawns;
        break;
      }
      entries_.push_back({{i, kind, ordinal}, id, slot, p, address});
      return entries_.back();
    };
    // SourceRef order makes lookups deterministic without an extra
    // per-record tree. Keep original ordinal gaps and repeated IDs.
    for (std::size_t j = 0; j < source.objects.size(); ++j) {
      const auto &obj = source.objects[j];
      auto &item = add(MapRecord::Object, j, obj.id, obj.repetition,
                       obj.transform.point({}));
      item.parent = obj.parent_id;
      item.variable_parent = obj.variable_parent;
    }
    for (std::size_t j = 0; j < source.splines.size(); ++j) {
      const auto &s = source.splines[j];
      auto &item = add(MapRecord::Spline, j, s.id, 0, s.start);
      item.previous = s.previous;
      item.next = s.next;
    }
    for (std::size_t j = 0; j < source.paths.size(); ++j) {
      const auto &path = source.paths[j];
      if (path.points.empty()) {
        ++warnings_;
        continue;
      }
      add(MapRecord::Path, j, path.object_id, path.index, path.points.front());
    }
    for (std::size_t j = 0; j < source.stops.size(); ++j) {
      const auto &stop = source.stops[j];
      add(MapRecord::Stop, j, stop.id, 0, stop.position);
    }
    const auto [first, last] = spawns.equal_range(i);
    for (auto it = first; it != last; ++it) {
      const auto &spawn = map.spawns[it->second];
      add(MapRecord::Spawn, it->second, spawn.object_id, spawn.instance,
          spawn.position);
    }
  }
}
const WorldEntry *WorldAtlas::resolve(SourceRef ref) const {
  const auto it = std::lower_bound(
      entries_.begin(), entries_.end(), ref,
      [](const auto &entry, SourceRef key) { return entry.source < key; });
  return it != entries_.end() && it->source == ref ? &*it : nullptr;
}
} // namespace openbus::editor
