#include "data.hpp"
#include "platform/platform.hpp"

#include "world/detail.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace openbus::editor::detail {
namespace {
bool bounded(float v, float lo, float hi) { return v >= lo && v <= hi; }

std::vector<int>
mask_dimensions(const std::vector<world::GroundLayer> &layers) {
  std::vector<int> dimensions;
  for (const auto &layer : layers) {
    const int exponent = layer.resolution_log2;
    dimensions.push_back(exponent >= 6 && exponent <= 10 ? 1 << exponent : 512);
  }
  return dimensions;
}
bool repeat(float value) {
  return bounded(value, 0, 255) && std::trunc(value) == value;
}

bool inside(const fs::path &root, const fs::path &target) {
  return platform::within(root, target);
}

void check_target(const Scenery &s, float width) {
  if (!bounded(s.x, 0, width) || !bounded(s.z, 0, width) ||
      !bounded(s.source_x, -10000, 10000) ||
      !bounded(s.source_z, -10000, 10000) || !bounded(s.lift, -1000, 1000) ||
      !bounded(s.yaw, -360, 360))
    throw std::runtime_error("placement outside tile or supported range");
  for (const auto &[slot, text] : s.labels) {
    if (slot < 0 || slot >= 64)
      throw std::runtime_error("label number must be 0 through 63");
    check_text(text, 512);
  }
}
} // namespace

Data::Data(Content source, const fs::path &map_folder)
    : content(std::move(source)), folder(content.require(map_folder)) {
  if (folder.parent_path() != content.require("maps") ||
      !fs::is_directory(folder) ||
      !fs::is_regular_file(content.require(folder, "global.cfg")))
    throw std::runtime_error("project needs an installed map folder");
  check_text(platform::utf8(folder.filename()), 255);
  installed = world::detail::read_ground(content,
                                         content.require(folder, "global.cfg"));
  layers = installed;
  resolution = mask_dimensions(layers);
}

std::size_t Data::index(const TerrainMap &map, TileId id) const {
  const auto i = map.find(id.x, id.z);
  const auto &tile = map.tiles.at(i);
  if (!tile.generated &&
      (tile.terrain.empty() || !inside(folder, content.require(tile.terrain))))
    throw std::runtime_error("unavailable terrain in tile " + tile.filename);
  return i;
}

fs::path Data::asset_path(const fs::path &relative) const {
  const auto name = platform::utf8(relative);
  check_text(name, 1024);
  if (relative.is_absolute() ||
      key(platform::utf8(relative.extension())) != ".sco" ||
      name.find_first_of("\\:") != std::string::npos ||
      std::find(relative.begin(), relative.end(), "..") != relative.end())
    throw std::runtime_error(
        "expected a relative Sceneryobjects path ending in .sco");
  const auto file = content.require(relative);
  if (!inside(content.require("Sceneryobjects"), file) ||
      !fs::is_regular_file(file))
    throw std::runtime_error("asset is outside Sceneryobjects");
  return file;
}

Definition definition(const Content &content, const fs::path &path) {
  const auto d = world::detail::read_object(content, path);
  if ((d.editor_only && !d.tree) || d.help_arrow)
    throw std::runtime_error("Editor helpers are not independent scenery.");
  if (d.stop || d.traffic_light || d.carpark_p || d.depot || d.petrolstation)
    throw std::runtime_error(
        "Stop, signal, parking and service markers are read-only.");
  Definition result;
  result.prototype.file = path;
  if (d.surface || !d.paths.empty() || !d.approaches.empty() ||
      !d.signals.lights.empty()) {
    // A new visual copy owns no lanes, junction surface, signals or collider.
    result.prop = true;
    result.prototype.no_collision = true;
    result.prototype.fixed = true;
    return result;
  }
  result.absolute_height = d.absolute_height;
  const auto text = key(read_text(path));
  result.map_lamp = text.starts_with("[maplight]") ||
                    text.find("\n[maplight]") != std::string::npos;
  auto &obj = result.prototype;
  obj.collision = d.collision;
  obj.tree = d.tree;
  obj.box_size = d.box_size;
  obj.box_centre = d.box_centre;
  obj.fixed = d.fixed;
  obj.no_collision = d.no_collision;
  obj.visual_collision = d.visual_collision;
  obj.breakaway = d.breakaway;
  return result;
}

bool independent(const world::Tile &tile, const world::Instance &obj) {
  if (obj.surface || obj.editor_only || obj.signal_head || obj.signal >= 0 ||
      obj.help_arrow || obj.carpark_p || obj.depot || obj.petrolstation ||
      obj.parent_id || obj.variable_parent || !obj.id)
    return false;
  for (const auto &other : tile.objects)
    if (other.parent_id == obj.id || other.variable_parent == obj.id)
      return false;
  for (const auto &path : tile.paths)
    if (path.object_id == obj.id)
      return false;
  for (const auto &stop : tile.stops)
    if (stop.id == obj.id)
      return false;
  for (const auto &signal : tile.signals)
    if (signal.object_id == obj.id)
      return false;
  return true;
}

void Data::compile(const TerrainMap &source) {
  if (steps.size() > max_steps || cursor > steps.size())
    throw std::runtime_error("invalid project history cursor or length");
  active = {};
  generated.clear();
  layers = installed;
  resolution = mask_dimensions(layers);
  auto timeline = layers;
  auto current = resolution, maximum = resolution;
  Changes prior;
  std::optional<TerrainMap> staged;
  if (std::any_of(steps.begin(), steps.end(),
                  [](const auto &s) { return !s.tiles.empty(); }))
    staged = source;
  const auto &base = staged ? *staged : source;
  std::size_t created = 0;
  std::size_t edits = 0;
  std::map<TileId, std::size_t> tiles;
  auto tile = [&](TileId id) {
    const auto [it, fresh] = tiles.try_emplace(id);
    if (fresh) {
      if (tiles.size() > 512)
        throw std::runtime_error("project tile limit exceeded");
      it->second = index(base, id);
    }
    return it->second;
  };
  std::map<Site, const Scenery *> targets;
  std::set<LinkKey> checked;
  std::map<std::uint32_t, Site> additions;
  std::set<fs::path> referenced;
  for (std::size_t n = 0; n < steps.size(); ++n) {
    const auto &step = steps[n];
    check_text(step.title, 128);
    edits += step.size();
    if (!step.size() || edits > max_edits)
      throw std::runtime_error("empty or excessive project edit");
    check_metadata(step);
    for (const auto &[lane, policy] : step.lanes) {
      const auto validate = [&](world::LaneId k) {
        if (k.tile >= base.tiles.size() || !base.tiles[k.tile].available() ||
            !k.object || k.path < 0 || k.path >= 100000)
          throw std::runtime_error("invalid lane reference");
      };
      validate(lane);
      if (policy.speed < 0 || policy.speed > 200 || policy.priority < -1 ||
          policy.priority > 255 || policy.exits.size() > 128)
        throw std::runtime_error("invalid lane settings");
      std::set<world::LaneId> unique;
      for (auto target : policy.exits) {
        validate(target);
        if (target == lane || !unique.insert(target).second)
          throw std::runtime_error("invalid lane exit");
      }
      if (n < cursor) {
        if (policy == world::LaneSettings{})
          active.lanes.erase(lane);
        else
          active.lanes[lane] = policy;
      }
    }
    for (const auto &road : step.roads) {
      (void)tile(road.tile);
      if (n < cursor)
        active.roads.push_back(road);
    }
    if (step.origin || step.clear_origin) {
      if (step.origin && step.clear_origin)
        throw std::runtime_error("duplicate map origin");
      if (base.world_coordinates)
        throw std::runtime_error(
            "world maps already have a fixed coordinate grid");
      if (step.origin)
        (void)Projection(*step.origin);
      if (n < cursor)
        active.origin = step.origin;
    }
    if (n < cursor) {
      if (step.display)
        active.display = step.display;
      if (step.description)
        active.description = step.description;
    }
    for (const auto &t : step.tiles) {
      if (++created > 128)
        throw std::runtime_error("at most 128 new terrain tiles");
      const auto grid = start_grid(base, prior, t);
      staged->append_grid(t.id.x, t.id.z, grid);
      if (n < cursor) {
        active.tiles.push_back(t);
        generated.emplace(t.id, grid);
      }
    }
    // Validate paint at the point in history where it was authored.
    // Later replacements deliberately keep the slot and its old mask.
    for (const auto &change : step.ground) {
      const auto i = change.index;
      const auto &v = change.value;
      if (!repeat(v.scale) || !repeat(v.detail_scale) || v.resolution < 64 ||
          v.resolution > 1024 || (v.resolution & (v.resolution - 1)) != 0)
        throw std::runtime_error(
            "expected repeats 0..255 and 64..1024 power-of-two mask");
      if (change.added) {
        if (i != timeline.size() || i >= 256)
          throw std::runtime_error("invalid new layer index or limit");
        timeline.emplace_back();
        current.push_back(0);
        maximum.push_back(0);
      } else if (i >= timeline.size() || timeline[i].texture.lexically_relative(
                                             content.root()) != change.previous)
        throw std::runtime_error("ground layer changed or unavailable");
      timeline[i] = {texture_path(v.texture),
                     v.detail.empty() ? fs::path{} : texture_path(v.detail),
                     {},
                     v.scale,
                     v.detail_scale,
                     std::countr_zero(static_cast<unsigned>(v.resolution))};
      current[i] = v.resolution;
      maximum[i] = std::max(maximum[i], v.resolution);
      if (n < cursor) {
        layers = timeline;
        resolution = current;
        active.ground.push_back(change);
      }
    }
    for (const auto &s : step.paint) {
      tile(s.tile);
      if (s.layer >= 0) {
        const auto i = static_cast<std::size_t>(s.layer);
        if (i >= timeline.size() || timeline[i].texture.empty() ||
            !fs::is_regular_file(timeline[i].texture) ||
            timeline[i].texture.lexically_relative(content.root()) != s.texture)
          throw std::runtime_error(
              "terrain texture is missing or its layer has changed");
      } else if (!s.texture.empty())
        throw std::runtime_error("unexpected eraser texture");
    }
    for (const auto &[loc, value] : step.terrain) {
      const auto i = tile(loc.tile);
      if (!bounded(value.value, -10000, 10000) ||
          base.grid(i).vertex(loc.x, loc.z) != value.source)
        throw std::runtime_error(
            "invalid elevation or changed terrain source at " +
            base.tiles[i].filename);
      if (staged)
        prior.terrain[loc] = value;
      if (n < cursor)
        active.terrain[loc] = value;
    }
    for (const auto &[link, target] : step.detach) {
      tile(link.tile);
      if (!spline_audit)
        spline_audit = std::make_shared<SplineAudit>(content, folder, source);
      const auto it = spline_audit->missing.find(link);
      if (it == spline_audit->missing.end() || it->second.expected != target ||
          !checked.insert(link).second)
        throw std::runtime_error("invalid detach or changed spline link " +
                                 std::to_string(link.id));
      if (n < cursor)
        active.detach.emplace(link, target);
    }
    for (const auto &[site, value] : step.scenery) {
      const auto &location = base.tiles.at(tile(site.tile));
      check_target(value, location.width);
      if (!site.id || site.repetition < 0 || site.repetition >= 200000)
        throw std::runtime_error("invalid object id or repetition");
      if (value.added) {
        if (site.id < first_added || site.repetition || value.source_x != 0 ||
            value.source_z != 0)
          throw std::runtime_error("invalid added object key");
        if (!additions.emplace(site.id, site).second &&
            additions.at(site.id) != site)
          throw std::runtime_error("duplicate added object id");
      }
      const auto &expected = *targets.emplace(site, &value).first->second;
      if (expected.file != value.file || expected.added != value.added ||
          expected.source_x != value.source_x ||
          expected.source_z != value.source_z)
        throw std::runtime_error(
            "inconsistent scenery target in project history");
      if (targets.size() > 20000 || (referenced.size() >= max_definitions &&
                                     !referenced.contains(value.file)))
        throw std::runtime_error("project scenery limit exceeded");
      referenced.insert(value.file);
      if (!definitions.contains(value.file))
        definitions.emplace(value.file,
                            definition(content, asset_path(value.file)));
      if (definitions.at(value.file).prop != value.prop ||
          (value.prop && !value.added))
        throw std::runtime_error(
            "road models require a new visual prop placement");
      if (n < cursor)
        active.scenery[site] = value;
    }
  }
  compile_roads(base);
  compile_paint(base, maximum);
  std::erase_if(definitions, [&](const auto &item) {
    return !referenced.contains(item.first);
  });
}
} // namespace openbus::editor::detail

namespace openbus::editor {
Project Project::load(const Content &content, const fs::path &file) {
  return Project(detail::parse(content, detail::read_project(content, file)));
}
const fs::path &Project::map_folder() const { return data->folder; }
std::optional<Geographic> Project::origin() const {
  return data->active.origin;
}
std::string Project::serialize() const { return detail::serialize(*data); }

bool Project::changes_ground_lights(int tile_x, int tile_z) const {
  const TileId id{tile_x, tile_z};
  const auto &edits = data->active.scenery;
  for (auto it = edits.lower_bound({id, 0, 0});
       it != edits.end() && it->first.tile == id; ++it) {
    const auto &obj = it->second;
    if (data->definitions.at(obj.file).map_lamp &&
        (obj.added || obj.hidden || obj.x != obj.source_x ||
         obj.z != obj.source_z || obj.lift != 0 || obj.yaw != 0))
      return true;
  }
  return false;
}

void Project::apply(TerrainMap &original,
                    const fs::path &selected_folder) const {
  if (data->content.require(selected_folder) != data->folder)
    throw std::runtime_error("map does not match the selected edit project");
  std::optional<TerrainMap> expanded;
  if (!data->active.tiles.empty()) {
    expanded = original;
    for (const auto &t : data->active.tiles)
      expanded->append_grid(t.id.x, t.id.z, data->generated.at(t.id));
  }
  auto &map = expanded ? *expanded : original;
  // Validate all preconditions first. Shared edges in neighbouring grids are
  // separate samples in the source and are explicitly represented in a step.
  std::map<std::size_t, TerrainGrid> staged;
  TileId previous{};
  std::size_t index = 0;
  for (const auto &[loc, value] : data->active.terrain) {
    if (staged.empty() || loc.tile != previous) {
      previous = loc.tile;
      index = data->index(map, loc.tile);
      staged.emplace(index, map.grid(index));
    }
    auto &grid = staged.at(index);
    if (grid.vertex(loc.x, loc.z) != value.source)
      throw std::runtime_error(
          "base terrain changed while opening the project");
    grid.elevations[static_cast<std::size_t>(loc.z * TerrainGrid::stride +
                                             loc.x)] = value.value;
  }
  for (auto &[i, grid] : staged)
    map.set_grid(i, std::move(grid));
  for (const auto &[id, source] : data->layouts)
    map.layouts[map.find(id.x, id.z)] = source;
  if (data->active.display)
    map.friendly_name = *data->active.display;
  if (data->active.description)
    map.description = *data->active.description;
  if (expanded)
    original = std::move(*expanded);
}

void Project::apply(world::Tile &tile, const TerrainMap &map) const {
  const auto &entry = map.tiles.at(tile.index);
  data->apply_layers(tile);
  const TileId id{entry.x, entry.z};
  if (map.find(id.x, id.z) != tile.index)
    return; // second declaration of a duplicate tile
  const auto &rules = data->active.lanes;
  for (auto it = rules.lower_bound({tile.index});
       it != rules.end() && it->first.tile == tile.index; ++it) {
    const auto &k = it->first;
    const auto matches =
        std::count_if(tile.paths.begin(), tile.paths.end(), [&](const auto &p) {
          return p.kind == 0 && p.object_id == k.object && p.index == k.path &&
                 (p.direction == 2 || p.direction == int(k.reverse));
        });
    if (matches == 1)
      tile.lane_settings.insert(*it);
    else
      tile.warnings.push_back("Project skipped missing or ambiguous lane on " +
                              std::to_string(k.object));
  }
  const auto &detached = data->active.detach;
  if (!detached.empty())
    for (auto &spline : tile.splines)
      for (bool previous : {true, false}) {
        if (const auto it = detached.find({id, spline.id, previous});
            it != detached.end()) {
          auto &field = previous ? spline.previous : spline.next;
          if (field == it->second)
            field = 0;
          else if (field)
            tile.warnings.push_back("Project skipped changed link on spline " +
                                    std::to_string(spline.id));
        }
      }
  const auto &edits = data->active.scenery;
  auto start = edits.lower_bound({id, 0, 0});
  if (start == edits.end() || start->first.tile != id)
    return;
  std::map<Site, std::size_t> originals;
  std::set<std::uint32_t> taken;
  constexpr auto ambiguous = std::numeric_limits<std::size_t>::max();
  for (const auto &s : tile.splines)
    taken.insert(s.id);
  for (std::size_t i = 0; i < tile.objects.size(); ++i) {
    const auto &obj = tile.objects[i];
    const Site key{id, obj.id, obj.repetition};
    if (!originals.emplace(key, i).second)
      originals.at(key) = ambiguous;
    taken.insert(obj.id);
  }
  const auto ground = [&](float x, float z) {
    return map
        .sample(tile.index, std::clamp(x, 0.f, entry.width),
                std::clamp(z, 0.f, entry.width))
        .elevation;
  };
  std::vector<bool> removed(tile.objects.size());
  for (auto it = start; it != edits.end() && it->first.tile == id; ++it) {
    const auto &[site, edit] = *it;
    const auto &def = data->definitions.at(edit.file);
    auto warn = [&] {
      tile.warnings.push_back(
          "Project skipped missing, changed or linked scenery " +
          std::to_string(site.id) + " in " + entry.filename);
    };
    world::Instance *target = nullptr;
    Mat4 rotation;
    float y = ground(edit.x, edit.z);
    if (edit.added) {
      if (edit.hidden)
        continue;
      if (taken.contains(site.id) || tile.objects.size() >= 200000) {
        warn();
        continue;
      }
      target = &tile.objects.emplace_back(def.prototype);
      target->id = site.id;
    } else {
      auto original = originals.find(site);
      if (original == originals.end() || original->second == ambiguous) {
        warn();
        continue;
      }
      auto &current = tile.objects[original->second];
      const auto p = current.transform.point({});
      if (current.file != def.prototype.file ||
          std::abs(p.x - edit.source_x) > .002f ||
          std::abs(p.z - edit.source_z) > .002f ||
          !detail::independent(tile, current)) {
        warn();
        continue;
      }
      if (edit.hidden) {
        removed[original->second] = true;
        continue;
      }
      target = &current;
      rotation = Mat4::translation(-p) * current.transform;
      y = def.absolute_height ? p.y : p.y + (y - ground(p.x, p.z));
    }
    const float angle = edit.yaw * (std::numbers::pi_v<float> / 180);
    target->transform = Mat4::translation({edit.x, y + edit.lift, edit.z}) *
                        Mat4::rotation({0, 1, 0}, angle) * rotation;
    for (const auto &[slot, text] : edit.labels) {
      const auto i = static_cast<std::size_t>(slot);
      if (i >= target->labels.size())
        target->labels.resize(i + 1);
      target->labels[i] = text;
    }
  }
  std::size_t next = 0;
  for (std::size_t i = 0; i < tile.objects.size(); ++i) {
    if (i < removed.size() && removed[i])
      continue;
    if (next != i)
      tile.objects[next] = std::move(tile.objects[i]);
    ++next;
  }
  tile.objects.resize(next);
}
} // namespace openbus::editor
