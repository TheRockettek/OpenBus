#include "data.hpp"
#include "platform/platform.hpp"
#include "world/chrono.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace openbus::editor::detail {
namespace {
using Id = std::uint32_t;
constexpr std::size_t limit = 1'000'000;
struct Record {
  TileId tile;
  Id id, previous, next;
  Point3 start;
};

// Protect the union of additions from every date. A link absent in the base
// map can be valid in a Chrono layer. Never treat a deletion as permission
// to clear one of the base map's links.
std::unordered_set<Id> calendar_splines(const Content &content,
                                        const fs::path &folder,
                                        Id *maximum = nullptr) {
  std::unordered_set<Id> result;
  const auto chrono = content.find(folder, "Chrono");
  if (chrono.empty())
    return result;
  if (chrono.parent_path() != folder || !fs::is_directory(chrono))
    throw std::runtime_error("invalid Chrono directory");
  std::size_t files = 0;
  for (const auto &layer : fs::directory_iterator(chrono)) {
    if (layer.is_symlink() || !layer.is_directory())
      continue;
    for (const auto &f : fs::directory_iterator(layer)) {
      if (f.is_symlink() || !f.is_regular_file() ||
          key(platform::utf8(f.path().extension())) != ".map")
        continue;
      if (++files > 100000)
        throw std::length_error("too many Chrono layouts in spline audit");
      world::Tile tile;
      world::detail::Layout layout;
      world::detail::Changes changes;
      world::detail::append_layout(f.path(), tile, layout, &changes);
      if (maximum)
        for (const auto &p : layout.placements)
          *maximum = std::max(*maximum, p.object.id);
      for (const auto &s : tile.splines) {
        if (maximum)
          *maximum = std::max(*maximum, s.id);
        result.insert(s.id);
        if (result.size() > limit)
          throw std::length_error("too many Chrono spline IDs");
      }
    }
  }
  return result;
}
} // namespace

std::uint32_t next_road_id(const Content &content, const fs::path &folder,
                           const TerrainMap &map) {
  Id highest = 0;
  calendar_splines(content, folder, &highest);
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &t = map.tiles[i];
    auto path = t.generated ? folder / platform::path(t.filename)
                            : content.find(folder, platform::path(t.filename));
    if (!map.layout(i) && (t.generated || path.empty()))
      continue;
    world::Tile tile;
    auto layout = world::detail::read_layout(path, tile, map.layout(i));
    for (const auto &s : tile.splines)
      highest = std::max({highest, s.id, s.previous, s.next});
    for (const auto &p : layout.placements)
      highest = std::max(highest, p.object.id);
  }
  std::istringstream in(read_text(folder / "global.cfg"));
  std::string line;
  while (std::getline(in, line))
    if (key(line).starts_with("[nextidcode]") && std::getline(in, line))
      highest = std::max(highest, static_cast<Id>(std::stoul(line)));
  if (highest >= first_added - 1)
    throw std::runtime_error("map road ID range exhausted");
  return highest + 1;
}

SplineAudit::SplineAudit(const Content &content, const fs::path &folder,
                         const TerrainMap &map) {
  std::unordered_map<Id, int> ids;
  const auto chrono = calendar_splines(content, folder);
  std::vector<Record> records;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &entry = map.tiles[i];
    if (entry.generated)
      continue;
    const auto path = content.find(folder, entry.filename);
    if (path.empty() && !entry.available()) {
      ++unavailable;
      continue;
    }
    if (!fs::is_regular_file(path) ||
        key(platform::utf8(path.extension())) != ".map" ||
        !platform::within(folder, path))
      throw std::runtime_error("unavailable layout for spline audit " +
                               entry.filename);
    world::Tile tile;
    (void)world::detail::read_layout(path, tile);
    ++tiles;
    if (tile.splines.size() > limit - splines)
      throw std::length_error("too many splines in the map");
    splines += tile.splines.size();
    const bool selected = map.find(entry.x, entry.z) == i && entry.available();
    for (const auto &s : tile.splines) {
      if (!s.id)
        continue;
      if (++ids[s.id] > 1)
        ++duplicates;
      if (selected && (s.previous || s.next))
        records.push_back(
            {{entry.x, entry.z}, s.id, s.previous, s.next, s.start});
    }
  }
  for (const auto &s : records)
    for (bool previous : {true, false}) {
      const auto target = previous ? s.previous : s.next;
      if (!target || ids.contains(target))
        continue;
      if (chrono.contains(target) || chrono.contains(s.id) ||
          ids.at(s.id) != 1) {
        ++protected_links;
        continue;
      }
      if (missing.size() >= max_edits)
        throw std::length_error("too many invalid spline references");
      missing.emplace(LinkKey{s.tile, s.id, previous},
                      Missing{target, s.start});
    }
}
} // namespace openbus::editor::detail
