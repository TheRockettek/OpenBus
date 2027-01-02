#include "survey.hpp"
#include "platform/platform.hpp"

#include "assets/ground_light.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace openbus::editor {
namespace {

std::string name(const Workspace &w, const fs::path &path) {
  if (!path.is_absolute())
    return platform::utf8(path);
  const auto rel = path.lexically_relative(w.content().root());
  if (rel.empty() || *rel.begin() == "..")
    return platform::utf8(path.filename());
  return platform::utf8(rel);
}

std::string line(std::string text) {
  for (char &c : text)
    if (static_cast<unsigned char>(c) < 32 || c == 127)
      c = ' ';
  if (text.size() > 2048) {
    std::size_t end = 2048;
    while (end && (static_cast<unsigned char>(text[end]) & 192) == 128)
      --end;
    text.resize(end);
    text += "...";
  }
  return text;
}

std::string address(TileId tile) {
  return std::to_string(tile.x) + "," + std::to_string(tile.z);
}

std::optional<std::size_t> neighbour(const TerrainMap &map, const MapTile &tile,
                                     int dx, int dz) {
  const auto x = static_cast<long long>(tile.x) + dx;
  const auto z = static_cast<long long>(tile.z) + dz;
  if (!std::in_range<int>(x) || !std::in_range<int>(z))
    return {};
  try {
    return map.find(static_cast<int>(x), static_cast<int>(z));
  } catch (const std::out_of_range &) {
    return {};
  }
}

class Lamps {
  Workspace &w;
  assets::Library models;
  std::map<std::size_t, std::vector<assets::GroundLamp>> cached;
  std::size_t total{};

public:
  explicit Lamps(Workspace &source) : w(source), models(w.content()) {}
  const std::vector<assets::GroundLamp> &
  load(std::size_t i, const world::Tile *resident = nullptr) {
    if (const auto it = cached.find(i); it != cached.end())
      return it->second;
    std::optional<world::Tile> tile;
    if (!resident)
      resident = &tile.emplace(w.load(i));
    std::vector<assets::GroundLamp> lamps;
    for (const auto &obj : resident->objects) {
      if (obj.editor_only)
        continue;
      try {
        assets::append_ground_lamps(lamps, *models.model(obj.file),
                                    obj.transform);
      } catch (const std::runtime_error &) {
        continue;
      }
      if (lamps.size() > 65536 || total + lamps.size() > 1'000'000)
        throw std::runtime_error("map light budget exceeded");
    }
    total += lamps.size();
    return cached.emplace(i, std::move(lamps)).first->second;
  }
  std::shared_ptr<const Image> bake(std::size_t i) {
    const auto &map = w.map();
    const auto &centre = map.tiles.at(i);
    std::vector<assets::GroundLamp> lamps;
    std::set<std::size_t> neighbourhood{i};
    for (int x = -1; x <= 1; ++x)
      for (int z = -1; z <= 1; ++z) {
        if (!x && !z)
          continue;
        const auto entry = neighbour(map, centre, x, z);
        if (entry && map.tiles.at(*entry).available())
          neighbourhood.insert(*entry);
      }
    for (const auto j : neighbourhood) {
      const auto &other = map.tiles[j];
      const auto &nearby = load(j);
      if (lamps.size() + nearby.size() > 65536)
        throw std::runtime_error("tile light budget exceeded");
      const Point3 shift{static_cast<float>(other.x - centre.x) * centre.width,
                         0,
                         static_cast<float>(other.z - centre.z) * centre.width};
      for (auto lamp : nearby) {
        lamp.position += shift;
        lamps.push_back(lamp);
      }
    }
    return assets::bake_ground_light(lamps, {}, centre.width);
  }
  void inspect(const world::Tile &tile, Report &report, std::ostream &out) {
    const auto n = load(tile.index, &tile).size();
    const auto baked = bake(tile.index);
    report.lamps += n;
    if (baked)
      ++report.baked;
    const auto source =
        tile.lightmap.empty() ? nullptr : models.image(tile.lightmap);
    constexpr auto dim = assets::ground_light_size;
    const auto id = address(w.tile_id(tile.index));
    out << "lightmap tile=" << id << " lamps=" << n << " lit=" << bool(baked);
    if (!source || source->width != dim || source->height != dim) {
      out << " source=" << (source ? "different-size" : "absent") << '\n';
      return;
    }
    ++report.compared;
    // Only the central third belongs to this tile. The side bands
    // intentionally include contributions from adjoining tiles.
    std::uint64_t changed = 0, delta = 0;
    for (int y = (dim + 2) / 3; y < (2 * dim + 2) / 3; ++y)
      for (int x = (dim + 2) / 3; x < (2 * dim + 2) / 3; ++x)
        for (int c = 0; c < 3; ++c) {
          const auto offset = static_cast<std::size_t>(4 * (x + dim * y) + c);
          const int a = source->rgba.at(offset),
                    b = baked ? baked->rgba.at(offset) : 0;
          if (a || b)
            ++report.active;
          if (a == b)
            ++report.exact;
          else
            ++changed;
          ++report.components;
          delta += static_cast<unsigned>(std::abs(a - b));
        }
    report.difference += delta;
    out << " changed=" << changed << " difference=" << delta << '\n';
  }
};

using State = assets::Dependency::State;

class Inventory {
  Workspace &w;
  std::map<std::tuple<std::string, std::string, State>, std::size_t> files;
  std::map<fs::path, std::size_t> models;
  void add(const std::string &type, const fs::path &path, std::size_t count = 1,
           State status = State::Available) {
    if (path.empty())
      return;
    if (files.size() >= 500'000)
      throw std::length_error("map inventory exceeds 500000 resources");
    files[{type, name(w, path), status}] += count;
  }

public:
  explicit Inventory(Workspace &source) : w(source) {
    add("global", w.history().folder / "global.cfg");
  }
  void tile(const world::Tile &tile) {
    const auto &info = w.map().tiles[tile.index];
    if (!info.generated) {
      add("layout", w.content().find(w.history().folder, info.filename));
      add("terrain", info.terrain);
    }
    add("lightmap", tile.lightmap);
    add("water", tile.water);
    for (const auto &layer : tile.layers) {
      add("ground", layer.texture);
      add("detail", layer.detail);
      add("mask", layer.mask);
    }
    for (const auto &item : tile.objects) {
      add("scenery", item.file);
      add("collision", item.collision);
      if (!item.editor_only)
        ++models[item.file];
    }
    for (const auto &spline : tile.splines)
      if (spline.length > 0)
        add("spline", spline.file);
    for (const auto &mat : tile.roads.materials)
      add("road", mat.texture);
    for (const auto &mat : tile.water_mesh.materials)
      add("water-texture", mat.texture);
  }
  void finish(std::string_view filter, Report &report, std::ostream &out) {
    // Release mesh data between models. A survey must not turn the
    // interactive preview cache into a resident copy of the whole map.
    for (const auto &[file, count] : models) {
      assets::Library inspector(w.content());
      try {
        for (const auto &d : inspector.model(file)->dependencies())
          add(d.kind == assets::Dependency::Kind::Mesh ? "mesh" : "texture",
              d.path, count, d.state);
      } catch (const std::runtime_error &e) {
        ++report.warnings;
        out << "warning file=" << std::quoted(line(name(w, file))) << ' '
            << line(e.what()) << '\n';
      }
    }
    report.resources = files.size();
    for (const auto &[entry, count] : files) {
      const auto &[kind, path, state] = entry;
      if (state == State::Missing)
        ++report.missing;
      if (state == State::Unreadable)
        ++report.unreadable;
      if (!filter.empty() && key(path).find(filter) == std::string::npos)
        continue;
      ++report.matches;
      out << "kind=" << kind << " references=" << count << " state="
          << (state == State::Missing      ? "missing"
              : state == State::Unreadable ? "unreadable"
                                           : "available")
          << " file=" << std::quoted(line(path)) << '\n';
    }
  }
};

struct Query {
  std::string text;
  std::optional<std::uint32_t> id;
  explicit Query(std::string_view value) : text(key(value)) {
    if (text.empty())
      throw std::runtime_error("enter a path, label or #id");
    if (text[0] == '#') {
      std::uint32_t number{};
      const char *end = text.data() + text.size();
      const auto parsed = std::from_chars(text.data() + 1, end, number);
      if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("invalid #id");
      id = number;
    }
  }
  bool matches(std::string_view value) const {
    return key(value).find(text) != std::string::npos;
  }
  void scan(const Workspace &w, const world::Tile &tile, Report &report,
            std::ostream &out) const {
    const auto address_ = address(w.tile_id(tile.index));
    for (const auto &obj : tile.objects) {
      const auto path = name(w, obj.file);
      bool hit = id ? *id == obj.id : matches(path);
      std::string label;
      if (!id)
        for (const auto &value : obj.labels)
          if (matches(value)) {
            hit = true;
            label = value;
            break;
          }
      if (!hit)
        continue;
      ++report.matches;
      const auto p = obj.transform.point({});
      out << "object tile=" << address_ << " id=" << obj.id
          << " repetition=" << obj.repetition << " x=" << p.x << " z=" << p.z
          << " y=" << p.y << " file=" << std::quoted(line(path));
      if (!label.empty())
        out << " label=" << std::quoted(line(label));
      if (obj.editor_only)
        out << " helper=1";
      out << '\n';
    }
    for (const auto &s : tile.splines) {
      const auto path = name(w, s.file);
      if (id ? *id != s.id : !matches(path))
        continue;
      ++report.matches;
      out << "spline tile=" << address_ << " id=" << s.id << " x=" << s.start.x
          << " z=" << s.start.z << " y=" << s.start.y
          << " file=" << std::quoted(line(path)) << '\n';
    }
  }
};

class Validation {
  Workspace &w;
  Report &report;
  std::ostream &out;
  bool all;
  std::unordered_map<std::uint32_t, std::size_t> owners;
  struct Link {
    std::size_t tile;
    std::uint32_t child, parent;
  };
  std::vector<Link> parents;
  void record(std::size_t index, std::uint32_t id) {
    if (id == 0)
      return;
    if (owners.size() >= 4'000'000)
      throw std::length_error("map exceeds 4000000 ID entries");
    const auto [it, unique] = owners.emplace(id, index);
    if (unique)
      return;
    ++report.duplicates;
    out << "duplicate id=" << id << " tile=" << address(w.tile_id(index))
        << " first=" << address(w.tile_id(it->second)) << '\n';
  }
  void edges(std::size_t index) {
    const auto &map = w.map();
    const auto &a = map.grid(index);
    for (const auto &[dx, dz] : {std::pair{1, 0}, {0, 1}, {-1, 0}, {0, -1}}) {
      if (all && (dx < 0 || dz < 0))
        continue;
      const auto other = neighbour(map, map.tiles[index], dx, dz);
      if (!other || !map.tiles.at(*other).available())
        continue;
      const auto &b = map.grid(*other);
      constexpr int n = TerrainGrid::cells;
      float worst = 0;
      int at = 0;
      for (int i = 0; i <= n; ++i) {
        const float ah =
            a.vertex(dx ? (dx > 0 ? n : 0) : i, dz ? (dz > 0 ? n : 0) : i);
        const float bh =
            b.vertex(dx ? (dx > 0 ? 0 : n) : i, dz ? (dz > 0 ? 0 : n) : i);
        if (std::abs(ah - bh) > worst) {
          worst = std::abs(ah - bh);
          at = i;
        }
      }
      if (worst <= .02f)
        continue;
      ++report.seams;
      out << "seam tile=" << address(w.tile_id(index))
          << " neighbour=" << address(w.tile_id(*other)) << " vertex=" << at
          << " metres=" << worst << '\n';
    }
  }

public:
  Validation(Workspace &source, Report &result, std::ostream &stream,
             bool whole)
      : w(source), report(result), out(stream), all(whole) {}
  void scan(const world::Tile &tile) {
    const auto index = tile.index;
    const auto pos = w.tile_id(index);
    if (w.map().find(pos.x, pos.z) != index) {
      ++report.warnings;
      out << "warning tile=" << address(pos)
          << " duplicate coordinate index=" << index << '\n';
    }
    edges(index);
    for (const auto &s : tile.splines)
      record(index, s.id);
    for (const auto &obj : tile.objects) {
      if (obj.repetition != 0)
        continue;
      record(index, obj.id);
      for (auto parent : {obj.parent_id, obj.variable_parent})
        if (parent && parent != obj.id)
          parents.push_back({index, obj.id, parent});
    }
  }
  void finish() {
    for (const auto &link : parents) {
      if (owners.contains(link.parent))
        continue;
      ++report.dangling;
      out << "unresolved tile=" << address(w.tile_id(link.tile))
          << " id=" << link.child << " parent=" << link.parent << '\n';
    }
  }
};

} // namespace

std::size_t Workspace::links(std::optional<TileId> owner, bool apply,
                             std::ostream &out) {
  if (owner)
    (void)index(*owner);
  // A tile-only report still checks IDs over the entire installed map.
  const detail::SplineAudit audit(content_, state_->folder, base_);
  for (const auto &[link, expected] : state_->active.detach) {
    const auto it = audit.missing.find(link);
    if (it == audit.missing.end() || it->second.expected != expected)
      throw std::runtime_error("spline links changed since the project opened");
  }
  detail::Step step;
  for (const auto &[link, missing] : audit.missing) {
    if ((owner && link.tile != *owner) || state_->active.detach.contains(link))
      continue;
    out << "link tile=" << address(link.tile) << " id=" << link.id
        << " x=" << missing.start.x << " z=" << missing.start.z
        << " field=" << (link.previous ? "previous" : "next")
        << " target=" << missing.expected << '\n';
    step.detach.emplace(link, missing.expected);
  }
  const auto count = step.size();
  if (apply && count) {
    step.title = "Clear dangling spline links";
    commit(std::move(step));
  }
  out << "survey=" << (apply ? "trim-links" : "links")
      << " scope=" << (owner ? "tile" : "map") << " tiles=" << audit.tiles
      << " unavailable=" << audit.unavailable
      << " failed=0 splines=" << audit.splines
      << " duplicates=" << audit.duplicates
      << " protected=" << audit.protected_links << " invalid=" << count << '\n';
  return count;
}

Report survey(Workspace &w, std::optional<TileId> owner, Survey mode,
              std::string_view filter, std::ostream &out) {
  Report report;
  const auto first = owner ? w.index(*owner) : 0;
  const auto last = owner ? first + 1 : w.map().tiles.size();
  std::optional<Query> query;
  if (mode == Survey::Find)
    query.emplace(filter);
  Inventory inventory(w);
  Validation validation(w, report, out, !owner);
  Lamps lamps(w);
  for (auto i = first; i < last; ++i) {
    try {
      if (!w.map().tiles[i].available()) {
        ++report.unavailable;
        out << "unavailable tile=" << address(w.tile_id(i))
            << " terrain absent\n";
        continue;
      }
      const auto tile = w.load(i);
      ++report.tiles;
      report.objects += tile.objects.size();
      report.splines += tile.splines.size();
      for (const auto &text : tile.warnings) {
        ++report.warnings;
        out << "warning tile=" << address(w.tile_id(i)) << ' ' << line(text)
            << '\n';
      }
      if (query)
        query->scan(w, tile, report, out);
      else if (mode == Survey::Dependencies)
        inventory.tile(tile);
      else if (mode == Survey::Lightmaps)
        lamps.inspect(tile, report, out);
      else
        validation.scan(tile);
    } catch (const std::runtime_error &e) {
      ++report.failed;
      out << "failure tile=" << address(w.tile_id(i)) << ' ' << line(e.what())
          << '\n';
    }
  }
  if (mode == Survey::Validate)
    validation.finish();
  if (mode == Survey::Dependencies)
    inventory.finish(key(filter), report, out);
  out << "survey="
      << (query                       ? "find"
          : mode == Survey::Validate  ? "validate"
          : mode == Survey::Lightmaps ? "lightmaps"
                                      : "dependencies")
      << " tiles=" << report.tiles << " failed=" << report.failed
      << " unavailable=" << report.unavailable << " objects=" << report.objects
      << " splines=" << report.splines << " warnings=" << report.warnings;
  if (mode == Survey::Validate)
    out << " duplicates=" << report.duplicates
        << " dangling=" << report.dangling << " seams=" << report.seams;
  if (mode == Survey::Dependencies)
    out << " resources=" << report.resources << " missing=" << report.missing
        << " unreadable=" << report.unreadable;
  if (mode == Survey::Dependencies || query)
    out << " matches=" << report.matches;
  if (mode == Survey::Lightmaps) {
    const auto mean =
        report.active ? double(report.difference) / double(report.active) : 0.;
    out << " lamps=" << report.lamps << " lit=" << report.baked
        << " compared=" << report.compared
        << " components=" << report.components << " active=" << report.active
        << " exact=" << report.exact << " mean_active_error=" << mean;
  }
  out << '\n';
  return report;
}

std::shared_ptr<const Image> preview_lightmap(Workspace &w, std::size_t index) {
  return Lamps(w).bake(index);
}

} // namespace openbus::editor
