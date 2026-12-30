#include "chrono.hpp"
#include "detail.hpp"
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

// A junction can declare a separate height-deformation model while its
// text paths stay flat. Fit a ramp from the matching road endpoints.
// Read only the path geometry and the spline helpers on this tile.
void fit_approach(Tile &tile, const Instance &object, const Approach &port,
                  std::size_t first_path, std::size_t first_approach) {
  const auto direction = normalized({port.outward.x, 0, port.outward.z});
  const Point3 right{direction.z, 0, -direction.x};
  const auto centre = port.position;
  float rise = 0, slope = 0;
  unsigned count = 0;
  for (std::size_t i = 0; i < first_path; ++i) {
    const auto &lane = tile.paths[i];
    if (!lane.spline || lane.kind != 0 || lane.points.size() < 2)
      continue;
    const auto last = lane.points.size() - 1;
    for (auto k : {std::size_t(0), last}) {
      const auto p = lane.points[k];
      if (std::abs(dot(p - centre, direction)) > .35f)
        continue;
      const auto x = dot(p - centre, right);
      if (x < port.left - .5f || x > port.right + .5f)
        continue;
      const auto delta = lane.points[k ? last - 1 : 1] - p;
      const auto run = dot(delta, direction);
      if (run <= .01f || run < .98f * length(delta))
        continue;
      for (std::size_t j = first_path; j < tile.paths.size(); ++j) {
        const auto &inside = tile.paths[j];
        if (inside.kind != 0 || inside.points.empty())
          continue;
        auto endpoint = [&](Point3 q) {
          return std::hypot(p.x - q.x, p.z - q.z) < .35f;
        };
        Point3 q;
        if (endpoint(inside.points.front()))
          q = inside.points.front();
        else if (endpoint(inside.points.back()))
          q = inside.points.back();
        else
          continue;
        // Reject ambiguous multi-level connections. The same
        // correction must fit every matched lane on this arm.
        if (count && std::abs(p.y - q.y - rise / float(count)) > .15f)
          return;
        rise += p.y - q.y;
        slope += delta.y / run;
        ++count;
        break;
      }
    }
  }
  if (!count)
    return;
  rise /= float(count);
  slope /= float(count);
  if (std::abs(rise) < .06f || std::abs(rise) > 12)
    return;
  const float arm = dot(centre - object.transform.point({}), direction);
  const float available = std::min(120.f, .8f * arm);
  if (available < 10 || std::abs(rise) > .12f * available)
    return;
  // A parabolic transition of length 2h/g has a flat entry and the
  // measured exit grade. Bound that length by the approach arm and
  // use a cubic Hermite segment for the remaining cases.
  const auto depth = std::clamp(
      slope * rise > .001f ? 2 * rise / slope : available, 10.f, available);
  const auto grade = std::clamp(slope * depth / rise, 0.f, 3.f);
  const auto lift = [&](Point3 &p) {
    const float u =
        std::clamp(1 + dot(p - centre, direction) / depth, 0.f, 1.f);
    const auto x = dot(p - centre, right);
    const float v = std::clamp(
        std::max(port.sidewalk_left - x, x - port.sidewalk_right) / 10.f, 0.f,
        1.f);
    p.y += rise * u * u * ((3 - grade) + (grade - 2) * u) *
           (1 - v * v * (3 - 2 * v));
  };
  // A side street can join midway down this same ramp. Its apron must
  // use the same elevation field as the lanes that reach it, even if
  // its helper occurred earlier than the main road in the source.
  for (std::size_t i = first_approach; i < tile.approaches.size(); ++i)
    lift(tile.approaches[i].position);
  for (std::size_t j = first_path; j < tile.paths.size(); ++j) {
    auto &lane = tile.paths[j];
    if (lane.kind != 0 && lane.kind != 1)
      continue;
    for (auto &p : lane.points)
      lift(p);
  }
}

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

  Data(const Content &source, const fs::path &path, const TerrainMap &terrain,
       std::optional<std::chrono::year_month_day> service_date)
      : content(source), folder(content.require(path)), map(terrain) {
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

  std::optional<Tile> load(std::size_t index, bool services_only = false) {
    const auto &location = map.tiles.at(index);
    Tile tile;
    tile.index = index;
    if (location.generated) {
      if (services_only)
        return std::nullopt;
      tile.layers = layers;
      tile.asphalt = asphalt;
      tile.pavement = pavement;
      return tile;
    }
    const auto path = content.require(folder, location.filename);
    auto layout = read_layout(path, tile);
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
        for (auto &tex : definition.textures)
          if (tex.material.texture.empty())
            warn("Missing spline texture " + tex.material.name);
        append_spline(tile, s, definition, layout.spline_rules[i]);
      } catch (const std::runtime_error &e) {
        warn(e.what());
      }
    }

    Links parents;
    std::vector<std::size_t> routing_lanes;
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
        if (definition->deform_approaches)
          for (auto i = first_approach; i < tile.approaches.size(); ++i)
            fit_approach(tile, instance, tile.approaches[i], first_path,
                         first_approach);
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
    // Some maps separate an elevated carriageway's visible strips
    // and all of its traffic paths into different files. Only the
    // absolute-height helper lanes identify these independent decks.
    if (!routing_lanes.empty()) {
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
               std::optional<std::chrono::year_month_day> service_date)
    : data(std::make_unique<Data>(content, map_folder, map, service_date)) {}
Loader::~Loader() = default;
Loader::Loader(Loader &&) noexcept = default;
Loader &Loader::operator=(Loader &&) noexcept = default;
Tile Loader::load(std::size_t tile_index) {
  return data->load(tile_index).value();
}
std::optional<Tile> Loader::service_tile(std::size_t index) {
  return data->load(index, true);
}

} // namespace openbus::world
