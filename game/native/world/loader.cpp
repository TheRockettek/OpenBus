#include "chrono.hpp"
#include "detail.hpp"
#include "origins.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <unordered_set>

namespace openbus::world {
using namespace detail;
namespace {

void add_stop(Tile &tile, const Instance &object) {
  auto &stop = tile.stops.emplace_back();
  stop.id = object.id;
  stop.position = object.transform.point({});
  const auto fwd = object.transform.vector({0, 0, 1});
  stop.heading = std::atan2(fwd.x, fwd.z) / rad;
  if (stop.heading < 0)
    stop.heading += 360;
  const auto &labels = object.labels;
  if (!labels.empty())
    stop.name = labels.front();
  auto value = [&](std::size_t index, float fallback) {
    if (index >= labels.size() || labels[index].empty())
      return fallback;
    try {
      return numeric(labels[index]);
    } catch (const std::invalid_argument &) {
      tile.warnings.push_back("Stop " + std::to_string(stop.id) +
                              " has an invalid numeric label");
      return fallback;
    }
  };
  stop.boarding_max = value(1, 10);
  stop.boarding_min = value(2, 0);
  stop.alighting =
      std::max(0.0f, value(3, stop.boarding_max / 2 + stop.boarding_min / 2));
  stop.range = value(4, 30);
  const float side = std::round(value(5, 0));
  stop.side = side == 2 ? 2 : side == 1 ? 1 : 0;
  if (labels.size() > 6)
    stop.suffix = labels[6];
}

using Links = std::unordered_map<Id, std::size_t>;

template <class Place>
void repeat(Tile &tile, const Placement &p, const Links &links, Place place) {
  if (p.slot < 0 || static_cast<std::size_t>(p.slot) >= tile.splines.size()) {
    tile.warnings.push_back("Missing spline for attachment " +
                            std::to_string(p.object.id));
    return;
  }
  if (p.spacing < 0 || p.distance < 0)
    throw std::runtime_error("negative repeat distance");
  const float repetitions =
      p.spacing > 0 ? std::floor(p.distance / p.spacing) : 0;
  if (repetitions > 100000)
    throw std::length_error("too many spline repetitions");
  std::size_t index = static_cast<std::size_t>(p.slot);
  std::size_t visited = 0;
  for (int i = p.offset; i <= static_cast<int>(repetitions); ++i) {
    const float z = p.position.z + float(i) * p.spacing;
    for (;;) {
      const auto &s = tile.splines[index];
      float d = z - s.start_z;
      if (d < -0.0005f)
        break;
      if (d <= s.length + 0.0005f) {
        const auto frame = s.frame(p.position.x, p.position.y,
                                   std::clamp(d, 0.0f, s.length), p.tangential);
        place(frame * p.orientation, i);
        break;
      }
      // A different tile carries its own repeater and starting index.
      auto next = links.find(s.next);
      if (!s.next || next == links.end() || ++visited >= tile.splines.size())
        return;
      index = next->second;
    }
  }
}

} // namespace

struct Loader::Data {
  Content content;
  fs::path folder;
  const TerrainMap &map;
  std::vector<GroundLayer> layers;
  Overlays overlays;
  Material asphalt, pavement;
  std::unordered_map<fs::path, fs::path> files;
  std::unordered_map<fs::path, ObjectDefinition> objects;
  std::unordered_map<fs::path, SplineDefinition> splines;
  bool junction_grades;
  std::unordered_map<std::size_t, std::vector<RoadEnd>> ends;

  Data(const Content &source, const fs::path &path, const TerrainMap &terrain,
       std::optional<std::chrono::year_month_day> service_date, bool grades)
      : content(source), folder(content.require(path)), map(terrain),
        junction_grades(grades) {
    if (!fs::is_directory(folder))
      folder = folder.parent_path();
    if (service_date)
      overlays = Overlays(folder, *service_date);
    layers = read_ground(content, content.require(folder, "global.cfg"));
    asphalt.name = "Junction asphalt";
    asphalt.texture = content.find("Texture/str_asphdrk.bmp");
    if (asphalt.texture.empty())
      asphalt.diffuse = {0.33f, 0.33f, 0.32f, 1};
    pavement.name = "Junction pavement";
    pavement.texture = content.find("Texture/str_k_gehweg.bmp");
    if (pavement.texture.empty())
      pavement.diffuse = {0.65f, 0.64f, 0.61f, 1};
  }

  fs::path resolve(const fs::path &path) {
    if (auto i = files.find(path); i != files.end())
      return i->second;
    return files.emplace(path, content.find(path)).first->second;
  }
  const SplineDefinition &spline(const fs::path &path) {
    if (auto it = splines.find(path); it != splines.end())
      return it->second;
    return splines.emplace(path, read_spline(content, path)).first->second;
  }
  const ObjectDefinition &object(const fs::path &path) {
    if (auto it = objects.find(path); it != objects.end())
      return it->second;
    return objects.emplace(path, read_object(content, path)).first->second;
  }

  // Do not wait for adjacent terrain to stream in. Match the same dated
  // spline endpoints in the demand reader and each independent worker.
  const std::vector<RoadEnd> &road_ends(std::size_t index, const Tile &owner) {
    if (auto found = ends.find(index); found != ends.end())
      return found->second;
    std::vector<RoadEnd> roads;
    if (index == owner.index) {
      for (const auto &s : owner.splines)
        if (auto def = splines.find(s.file); def != splines.end())
          collect_road_ends(roads, s, def->second);
    } else {
      Tile adjacent;
      adjacent.index = index;
      const auto &entry = map.tiles[index];
      const auto file = entry.generated
                            ? folder / entry.filename
                            : content.require(folder, entry.filename);
      auto layout = read_layout(file, adjacent, map.layout(index));
      if (!entry.generated)
        overlays.apply(file, adjacent, layout);
      for (auto &s : adjacent.splines) {
        if (s.length <= 0)
          continue;
        try {
          auto path = resolve(s.file);
          if (path.empty())
            continue;
          const auto &def = spline(path);
          s.half_cant_width = def.half_cant_width;
          collect_road_ends(roads, s, def);
        } catch (const std::runtime_error &) {
          // The owning tile reports its own missing or malformed splines.
        }
      }
    }
    return ends.emplace(index, std::move(roads)).first->second;
  }

  std::vector<GradeRegion> grade_regions(const Tile &tile) {
    const auto &base = map.tiles[tile.index];
    const auto origins = tile_origins(map, tile.index);
    std::vector<GradeRegion> regions;
    for (std::size_t i = 0; i < map.tiles.size(); ++i) {
      const auto &other = map.tiles[i];
      if (!other.available() || (other.generated && !map.layout(i)) ||
          std::abs(double(other.x) - base.x) > 1 ||
          std::abs(double(other.z) - base.z) > 1)
        continue;
      try {
        regions.push_back({origins[i], road_ends(i, tile)});
      } catch (const std::runtime_error &) {
        // A neighbour that cannot be read must not prevent this tile loading.
      }
    }
    return regions;
  }

  bool has_site(const Layout &layout) {
    for (const auto &p : layout.placements) {
      const auto file = resolve(p.object.file);
      if (file.empty())
        continue;
      try {
        const auto &def = object(file);
        if (def.depot || def.petrolstation)
          return true;
      } catch (const std::runtime_error &) {
        // An unreadable SCO is skipped just as in a normal load.
      }
    }
    return false;
  }

  enum class Purpose { scene, services, vectors };
  std::optional<Tile> load(std::size_t index,
                           Purpose purpose = Purpose::scene) {
    const bool services_only = purpose == Purpose::services;
    const auto &location = map.tiles.at(index);
    Tile tile;
    tile.index = index;
    if (location.generated && !map.layout(index)) {
      if (services_only)
        return std::nullopt;
      tile.layers = layers;
      tile.asphalt = asphalt;
      tile.pavement = pavement;
      return tile;
    }
    const auto path = location.generated
                          ? folder / location.filename
                          : content.require(folder, location.filename);
    auto layout = read_layout(path, tile, map.layout(index));
    if (!location.generated)
      overlays.apply(path, tile, layout);
    // Use the exact same attachment transforms, road data and project
    // guards on marked tiles. The majority contain no service markers.
    if (services_only && !has_site(layout))
      return std::nullopt;
    tile.asphalt = asphalt;
    tile.pavement = pavement;
    tile.lightmap = content.find(folder, location.filename + ".LM.bmp");
    tile.layers = layers;
    for (std::size_t i = 1; i < tile.layers.size(); ++i) {
      const auto name = location.filename + "." + std::to_string(i) + ".dds";
      tile.layers[i].mask = content.find(folder / "texture/map", name);
    }
    if (layout.water) {
      tile.water = content.find(folder, location.filename + ".water");
      if (tile.water.empty())
        tile.warnings.push_back("Missing water grid for " + location.filename);
      else
        tile.water_mesh = make_water(tile.water, location.width);
    }

    std::unordered_set<std::string> reported;
    auto warn = [&](const std::string &message) {
      if (reported.insert(message).second)
        tile.warnings.push_back(message);
    };
    Links links;
    for (std::size_t i = 0; i < tile.splines.size(); ++i) {
      auto &s = tile.splines[i];
      links.emplace(s.id, i);
      // Preserve zero-length placeholders and their indices. Some
      // edited maps keep them between neighbouring live segments.
      if (s.length < 0) {
        warn("Negative spline length for " + std::to_string(s.id) + " in " +
             location.filename + ", preserved as an empty segment");
        s.length = 0;
      }
      if (s.length == 0)
        continue;
      const auto reference = s.file;
      s.file = resolve(reference);
      if (s.file.empty()) {
        warn("Missing spline " + platform::utf8(reference));
        continue;
      }
      try {
        const auto &definition = spline(s.file);
        s.half_cant_width = definition.half_cant_width;
        s.editor_only = definition.editor_only;
        if (purpose == Purpose::vectors && definition.paths.empty())
          continue;
        for (auto &tex : definition.textures)
          if (tex.material.texture.empty())
            warn("Missing spline texture " + tex.material.name);
        append_spline(tile, s, definition, layout.spline_rules[i]);
      } catch (const std::runtime_error &e) {
        warn(e.what());
      }
    }

    Links parents;
    std::vector<JunctionSite> marked, fixed;
    std::vector<std::size_t> routing_lanes;
    std::unordered_set<Id> attachment_parents;
    if (purpose == Purpose::vectors)
      for (const auto &p : layout.placements)
        if (p.type == Placement::Type::child)
          attachment_parents.insert(p.object.parent_id);
    for (auto &p : layout.placements) {
      auto &obj = p.object;
      auto resolved = resolve(obj.file);
      if (resolved.empty()) {
        warn("Missing scenery object " + platform::utf8(obj.file));
        continue;
      }
      obj.file = std::move(resolved);
      const ObjectDefinition *definition = nullptr;
      try {
        definition = &object(obj.file);
      } catch (const std::runtime_error &e) {
        warn(e.what());
        continue;
      }
      // Excessive decorative repeats must not discard a tile's roads. Keep
      // parents even when only their children contribute paths or stops.
      if (purpose == Purpose::vectors && p.type == Placement::Type::spline &&
          definition->paths.empty() && definition->approaches.empty() &&
          !definition->stop && !attachment_parents.contains(obj.id))
        continue;
      if (!definition->waiting_warning.empty())
        warn(definition->waiting_warning);
      obj.surface = definition->surface;
      obj.tree = definition->tree;
      obj.help_arrow = definition->help_arrow;
      obj.carpark_p = definition->carpark_p;
      obj.depot = definition->depot;
      obj.petrolstation = definition->petrolstation;
      obj.sound = definition->sound;
      obj.editor_only =
          (definition->editor_only || obj.help_arrow) && !obj.tree;
      obj.collision = definition->collision;
      obj.box_size = definition->box_size;
      obj.box_centre = definition->box_centre;
      obj.fixed = definition->fixed;
      obj.no_collision = definition->no_collision;
      obj.visual_collision = definition->visual_collision;
      obj.breakaway = definition->breakaway;
      obj.signal_head = definition->traffic_light;
      if (definition->traffic_light && !obj.labels.empty()) {
        const auto &value = obj.labels.front();
        int signal = -1;
        auto [end, ec] =
            std::from_chars(value.data(), value.data() + value.size(), signal);
        if (ec == std::errc{} && end == value.data() + value.size() &&
            signal >= 0)
          obj.signal = signal;
      }

      auto place = [&](const Mat4 &transform, int repetition = 0) {
        if (tile.objects.size() >= 200000)
          throw std::length_error("too many instances in one tile");
        parents.emplace(obj.id, tile.objects.size());
        auto &instance = tile.objects.emplace_back(obj);
        instance.transform = transform;
        instance.repetition = repetition;
        if (definition->stop)
          add_stop(tile, instance);
        if (!definition->waiting.empty()) {
          auto &area = tile.waiting_areas.emplace_back();
          area.id = obj.id;
          area.anchor = transform.point({});
          area.places.reserve(definition->waiting.size());
          for (const auto &seat : definition->waiting) {
            const auto facing = transform.vector(
                {std::sin(seat.heading), 0, std::cos(seat.heading)});
            area.places.push_back({transform.point(seat.position),
                                   std::atan2(facing.x, facing.z),
                                   seat.height});
          }
        }
        const auto first_path = tile.paths.size();
        append_paths(tile, instance, *definition, p.rules);
        if (definition->editor_only && definition->absolute_height)
          for (auto i = first_path; i < tile.paths.size(); ++i)
            if (tile.paths[i].kind == 0)
              routing_lanes.push_back(i);
        const auto first_approach = tile.approaches.size();
        for (const auto &helper : definition->approaches) {
          try {
            append_approach(tile, instance, helper, spline(helper.file));
          } catch (const std::runtime_error &e) {
            warn(e.what());
          }
        }
        const JunctionSite site{tile.objects.size() - 1, first_path,
                                tile.paths.size() - first_path, first_approach,
                                tile.approaches.size() - first_approach};
        if (junction_grades && obj.surface &&
            p.type == Placement::Type::fixed) {
          if (definition->deform_approaches)
            marked.push_back(site);
          else if (site.port_count && site.path_count)
            fixed.push_back(site);
        } else if (definition->deform_approaches)
          fit_junction(tile, site);
      };

      if (p.type == Placement::Type::fixed) {
        auto pos = p.position;
        // Stored coordinates on world-grid edges occasionally exceed
        // the nominal width by centimetres. Keep XZ and sample the edge.
        if (!definition->absolute_height)
          pos.y += map.sample(index, std::clamp(pos.x, 0.0f, location.width),
                              std::clamp(pos.z, 0.0f, location.width))
                       .elevation;
        place(Mat4::translation(pos) * p.orientation);
      } else if (p.type == Placement::Type::spline) {
        repeat(tile, p, links, place);
      } else {
        auto it = parents.find(obj.parent_id);
        if (it == parents.end()) {
          warn("Missing parent for object " + std::to_string(obj.id));
          continue;
        }
        const auto &parent = tile.objects[it->second];
        const auto &anchors = object(parent.file).attachments;
        Mat4 anchor;
        if (p.slot >= 0 && static_cast<std::size_t>(p.slot) < anchors.size())
          anchor = anchors[static_cast<std::size_t>(p.slot)];
        else
          warn("Missing attachment point for object " + std::to_string(obj.id));
        place(parent.transform * anchor * p.orientation);
      }
    }
    // A marked crossroads can abut a fixed one placed later in the file.
    if (!marked.empty())
      fit_junctions(tile, marked, fixed, grade_regions(tile));
    // Some maps separate an elevated carriageway's visible strips
    // and all of its traffic paths into different files. Only the
    // absolute-height helper lanes identify these independent decks.
    if (purpose != Purpose::vectors && !routing_lanes.empty()) {
      std::vector<const Path *> lanes;
      for (const auto i : routing_lanes)
        lanes.push_back(&tile.paths[i]);
      for (const auto &s : tile.splines) {
        if (s.length <= 0 || s.editor_only)
          continue;
        auto it = splines.find(s.file);
        if (it != splines.end() && it->second.paths.empty())
          supplement_decks(tile, s, it->second, lanes);
      }
    }
    return tile;
  }
};

Loader::Loader(const Content &content, const fs::path &map_folder,
               const TerrainMap &map,
               std::optional<std::chrono::year_month_day> service_date,
               bool junction_grades)
    : data(std::make_unique<Data>(content, map_folder, map, service_date,
                                  junction_grades)) {}
Loader::~Loader() = default;
Loader::Loader(Loader &&) noexcept = default;
Loader &Loader::operator=(Loader &&) noexcept = default;
Tile Loader::load(std::size_t tile_index) {
  return data->load(tile_index).value();
}
std::optional<Tile> Loader::service_tile(std::size_t index) {
  return data->load(index, Data::Purpose::services);
}
Tile Loader::vector_tile(std::size_t index) {
  return data->load(index, Data::Purpose::vectors).value();
}

} // namespace openbus::world
