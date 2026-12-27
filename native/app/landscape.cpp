#include "landscape.hpp"
#include "editor/project.hpp"

#include "assets/depot_sites.hpp"
#include "assets/ground_light.hpp"
#include "assets/standins.hpp"
#include "data_reader.hpp"
#include "world/origins.hpp"

#include <iostream>
#include <limits>

namespace openbus::app {
namespace {
float distance_xz(Point3 p, Point3 origin, float width) {
  const auto v = p - origin;
  return std::hypot(std::max({-v.x, 0.f, v.x - width}),
                    std::max({-v.z, 0.f, v.z - width}));
}
void static_mesh(Region &region, Mesh &mesh, bool ground) {
  if (mesh.parts.empty() || mesh.indices.empty())
    return;
  auto &draw = region.geometry.emplace_back();
  draw.mesh = std::make_shared<Mesh>(std::move(mesh));
  draw.world = Mat4::translation(region.origin);
  draw.casts_shadow = false;
  draw.ground = ground;
  draw.stage = ground ? RenderStage::Splines : RenderStage::Water;
  draw.source = {ground ? render::Layer::Roads : render::Layer::Water,
                 region.tile.index};
}
} // namespace

render::Draw draw_instance(const Mat4 &pose, assets::Instance part) {
  render::Draw out;
  out.mesh = std::move(part.mesh);
  out.world = pose * part.transform;
  if (part.authored)
    out.model_origin = pose.point({});
  out.overrides = std::move(part.materials);
  out.bindings = std::move(part.bindings);
  return out;
}

render::Draw terrain(const TerrainGrid &grid,
                     const std::vector<world::GroundLayer> &layers,
                     Point3 origin, float width) {
  if (!(width > 0 && std::isfinite(width)))
    throw std::invalid_argument("invalid terrain width");
  constexpr int n = TerrainGrid::cells, stride = TerrainGrid::stride;
  auto mesh = std::make_shared<Mesh>();
  render::Draw result;
  result.mesh = mesh;
  result.world = Mat4::translation(origin);
  result.casts_shadow = false;
  result.ground = true;
  result.stage = RenderStage::Terrain;
  result.source.layer = render::Layer::Terrain;
  mesh->vertices.reserve(stride * stride);
  for (int z = 0; z <= n; ++z)
    for (int x = 0; x <= n; ++x) {
      const auto u = static_cast<float>(x) / n, v = static_cast<float>(z) / n;
      int a = std::max(0, x - 1), b = std::min(n, x + 1),
          c = std::max(0, z - 1), d = std::min(n, z + 1);
      const auto sx = (grid.vertex(b, z) - grid.vertex(a, z)) * n /
                      (width * static_cast<float>(b - a));
      const auto sz = (grid.vertex(x, d) - grid.vertex(x, c)) * n /
                      (width * static_cast<float>(d - c));
      // Keep coplanar road patches visible without changing physics heights.
      mesh->vertices.push_back(
          {{u * width, grid.vertex(x, z) - .023f, v * width},
           normalized({-sx, 1, -sz}),
           u,
           1 - v});
      if (z < n && x < n) {
        auto i = static_cast<std::uint32_t>(z * stride + x);
        mesh->indices.insert(mesh->indices.end(), {i, i + stride + 1, i + 1, i,
                                                   i + stride, i + stride + 1});
      }
    }
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const auto &layer = layers[i];
    if (i > 0 && (layer.mask.empty() || layer.texture.empty()))
      continue;
    auto &m = mesh->materials.emplace_back();
    m.name = "terrain";
    m.texture = layer.texture;
    m.blend = i > 0;
    if (m.texture.empty())
      m.diffuse = {.25f, .38f, .14f, 1};
    auto &b = result.bindings.emplace_back();
    b.texture_scale = layer.scale;
    b.detail_map = layer.detail;
    b.detail_scale = layer.detail_scale;
    b.coverage_mask = layer.mask;
  }
  if (mesh->materials.empty())
    mesh->materials.emplace_back().diffuse = {.22f, .36f, .15f, 1};
  for (std::uint32_t i = 0; i < mesh->materials.size(); ++i)
    mesh->parts.push_back(
        {0, static_cast<std::uint32_t>(mesh->indices.size()), i});
  return result;
}

std::vector<Point3> tile_origins(const TerrainMap &map, std::size_t reference) {
  return world::tile_origins(map, reference);
}

Landscape::Landscape(const Content &content, const Selection &s,
                     const Options &opt, assets::Library &lib)
    : options(opt), assets(lib), parking(lib, s.map, opt.standins),
      map(TerrainMap::load(s.map)),
      loader(content, s.map, map, opt.selection.service_date),
      traffic(opt.seed) {
  if (options.project)
    options.project->apply(map, s.map);
  try {
    data::Reader reader(content.require(s.map, "global.cfg"));
    std::string tag;
    while (reader.tag(tag)) {
      if (tag == "[description]") {
        while (key(reader.text()) != "[end]") {
        }
      } else if (tag == "[repair_time_min]") {
        const auto minutes = reader.number();
        if (!(minutes >= 0 && minutes < 100000))
          reader.fail("invalid repair time");
        repair_time_min = minutes;
      }
    }
  } catch (const std::exception &e) {
    warn(e.what());
  }
  for (auto index : map.duplicates) {
    const auto &tile = map.tiles[index];
    const auto first = map.find(tile.x, tile.z);
    unavailable.insert(index);
    warn("Tile " + std::to_string(index) + " repeats coordinates of " +
         std::to_string(first) + ". Streaming the first declaration, " +
         map.tiles[first].filename);
  }
  start = options.spawn.value_or(0);
  if (options.pose) {
    const auto &pose = *options.pose;
    const auto tile = map.find(pose.tile_x, pose.tile_z);
    if (!options.spawn)
      start = map.spawns.size();
    map.spawns.push_back(
        {-1, 0, 0, pose.position, pose.rotation,
         static_cast<std::uint32_t>(tile),
         options.workshop ? "Service site " + std::to_string(*options.workshop)
         : options.specified.contains("--place") ? "Selected map position"
                                                 : "Saved vehicle position"});
  }
  if (map.spawns.empty())
    throw std::runtime_error("map contains no entry points");
  if (start >= map.spawns.size())
    throw std::runtime_error("spawn out of range, use --list");
  origins = tile_origins(map, map.spawns[start].tile);
  traffic.set_time(options.time);
}

Spawn Landscape::spawn(std::size_t index) const {
  const auto &entry = map.spawns.at(index);
  auto v = entry.transform({0, 0, 1}) - entry.position;
  return {origins[entry.tile] + entry.position, std::atan2(v.x, v.z)};
}

void Landscape::warn(const std::string &text) {
  if (warnings.insert(text).second && options.verbose)
    std::cerr << "Map: " << text << '\n';
}

std::vector<DepotSite> Landscape::service_sites(std::size_t index) {
  if (auto it = loaded.find(index); it != loaded.end())
    return it->second.depots;
  const auto origin = origins.at(index);
  if (unavailable.contains(index) || !map.tiles[index].available())
    return {};
  auto tile = loader.service_tile(index);
  if (!tile)
    return {};
  if (options.project)
    options.project->apply(*tile, map);
  return sites(*tile, origin);
}

std::vector<DepotSite> Landscape::sites(const world::Tile &tile,
                                        Point3 origin) {
  std::vector<DepotSite> result;
  for (const auto &obj : tile.objects) {
    if (!(obj.depot || obj.petrolstation) || obj.file.empty())
      continue;
    auto [it, fresh] = models.try_emplace(obj.file);
    if (fresh) {
      try {
        it->second = assets.model(obj.file);
      } catch (const std::exception &error) {
        warn(error.what());
      }
    }
    const auto bounds = assets::service_box(
        obj.box_size, obj.box_centre, it->second.get(), assets, obj.collision);
    result.push_back({obj.id, obj.file,
                      Mat4::translation(origin) * obj.transform, bounds.size,
                      bounds.centre, obj.petrolstation, obj.depot,
                      bounds.approximate});
  }
  return result;
}

void Landscape::place(Region &region, const world::Instance &obj) {
  if (obj.carpark_p && (options.needs_scene() || options.collisions)) {
    try {
      const auto marker = obj.labels.empty()
                              ? std::string_view{}
                              : std::string_view{obj.labels.front()};
      auto parts = parking.instances(obj.id, obj.repetition, options.seed,
                                     marker, options.parking);
      const auto pose = Mat4::translation(region.origin) * obj.transform;
      if (!parts.empty())
        ++region.parked;
      if ((options.collisions || (options.needs_scene() && options.shadows)) &&
          !parts.empty()) {
        constexpr auto high = std::numeric_limits<float>::max();
        Point3 lo{high, high, high}, hi{-high, -high, -high};
        for (const auto &part : parts)
          for (const auto &vertex : part.mesh->vertices) {
            const auto p = part.transform.point(vertex.position);
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y),
                  std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y),
                  std::max(hi.z, p.z)};
          }
        const auto size = hi - lo;
        if (size.x > .1f && size.y > .1f && size.z > .1f)
          region.parked_bodies.push_back({obj.id, pose, size, (hi + lo) * .5f});
      }
      if (options.needs_scene())
        for (auto &part : parts) {
          auto &draw = region.geometry.emplace_back(
              draw_instance(pose, std::move(part)));
          draw.source = {render::Layer::Parked, obj.id};
        }
    } catch (const std::exception &ex) {
      warn(std::string("Parking: ") + ex.what());
    }
    return;
  }
  if (obj.editor_only || obj.file.empty() ||
      (!options.needs_scene() && !obj.surface))
    return;
  auto transform = Mat4::translation(region.origin) * obj.transform;
  bool found = false;
  try {
    auto [it, inserted] = models.try_emplace(obj.file);
    if (inserted)
      it->second = assets.model(obj.file);
    const auto &model = it->second;
    if (model) {
      if (!obj.surface)
        transform =
            transform *
            assets::tree_transform(
                model->info(),
                obj.id ^ (static_cast<unsigned>(obj.repetition) * 0x9e3779b9u) ^
                    options.seed);
      const bool dynamic =
          options.needs_scene() &&
          (obj.signal >= 0 || !model->info().text_textures.empty() ||
           model->info().has_lights || model->info().scenery_updates);
      if (dynamic) {
        region.animated.push_back({model, transform, obj.id,
                                   obj.variable_parent, obj.signal, obj.labels,
                                   obj.surface});
      }
      // Prime a seasonal model in its visible state so an unavailable
      // mesh can still receive a substitute if the month changes.
      static const Numbers summer{{"sommerhalbjahr", 1}};
      auto parts = model->info().summer_only ? model->instances(summer)
                                             : model->instances();
      if (options.needs_scene() && !dynamic)
        model->apply_scenery_textures(parts, obj.id, options.seed);
      for (auto &part : parts) {
        if (obj.surface)
          region.tile.surfaces.add(*part.mesh, obj.transform * part.transform);
        if (options.needs_scene() && !dynamic) {
          auto &draw = region.geometry.emplace_back(
              draw_instance(transform, std::move(part)));
          draw.placement = obj.id;
          draw.ground = obj.surface;
          draw.stage = model->info().render_stage;
          draw.source = {obj.surface ? render::Layer::Roads
                                     : render::Layer::Scenery,
                         obj.id};
          draw.receives_map_light = model->info().receives_map_light;
        }
      }
      found = !parts.empty();
      if (!found && !obj.surface && model->failed_mesh_count() == 0)
        return;
      const auto &emitters = model->info().emitters;
      bool plume =
          options.needs_scene() &&
          std::any_of(emitters.begin(), emitters.end(), [](const auto &e) {
            return e.supported() && e.frequency.mean.constant > 0;
          });
      if (!found && options.standins &&
          (!obj.surface || (obj.petrolstation && options.needs_scene()))) {
        auto [pos, fresh] = substitutes.try_emplace(obj.file);
        if (fresh) {
          if (obj.petrolstation)
            pos->second = assets::service_canopy(*model);
          if (!pos->second && !obj.surface)
            pos->second = assets::standin(model->info());
        }
        if (pos->second) {
          if (plume)
            plume =
                assets::standin_supports_emitters(*pos->second, model->info());
          if (!dynamic) {
            auto &draw = region.geometry.emplace_back();
            draw.mesh = pos->second;
            draw.stage = model->info().render_stage;
            draw.source = {obj.surface ? render::Layer::Roads
                                       : render::Layer::Scenery,
                           obj.id};
            draw.placement = obj.id;
            draw.bindings =
                assets::standin_bindings(*draw.mesh, model->info().night_mode);
            draw.world = transform;
          }
          ++region.substitutes;
          found = true;
        }
      }
      // A static chimney has an active plume but keeps the building
      // itself in the immutable tile geometry.
      if (found && plume) {
        const auto repeated =
            static_cast<std::uint64_t>(std::max(0, obj.repetition));
        region.particle_sources.push_back(
            {model, transform, (repeated << 32) | obj.id});
      }
    }
  } catch (const std::exception &ex) {
    warn(obj.file.filename().string() + ": " + ex.what());
  }
  if (!found && obj.surface) {
    const auto old = region.tile.surfaces.size();
    region.tile.add_junction(obj);
    if (region.tile.surfaces.size() > old) {
      ++region.junctions;
      return;
    }
  }
  if (!found)
    ++region.unresolved;
}

Region Landscape::load(std::size_t index) {
  Region region;
  region.origin = origins.at(index);
  region.width = map.tiles.at(index).width;
  region.tile = loader.load(index);
  if (options.project)
    options.project->apply(region.tile, map);
  region.depots = sites(region.tile, region.origin);
  if (options.needs_scene()) {
    if (options.project)
      region.painted_masks = options.project->paint(region.tile, map);
    region.geometry.push_back(terrain(map.grid(index), region.tile.layers,
                                      region.origin, region.width));
    region.geometry.back().source.id = index;
  }
  for (const auto &obj : region.tile.objects)
    place(region, obj);
  for (const auto &w : region.tile.warnings)
    warn(w);
  if (options.needs_scene()) {
    static_mesh(region, region.tile.roads, true);
    static_mesh(region, region.tile.water_mesh, false);
  } else {
    region.tile.roads = {};
    region.tile.water_mesh = {};
  }
  return region;
}

void Landscape::stream(Point3 focus, const Progress &progress) {
  observer = focus;
  std::vector<std::pair<float, std::size_t>> todo;
  bool changed = false;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &t = map.tiles[i];
    const float distance = distance_xz(focus, origins[i], t.width);
    if (distance > options.range + 150 && loaded.contains(i)) {
      traffic.remove(i);
      if (options.collisions)
        collision.remove(i);
      loaded.erase(i);
      changed = true;
    } else if (distance <= options.range + 40 && !loaded.contains(i) &&
               !unavailable.contains(i)) {
      if (!t.available())
        unavailable.insert(i);
      else
        todo.emplace_back(distance, i);
    }
  }
  std::sort(todo.begin(), todo.end());
  std::size_t done = 0;
  for (auto [distance, i] : todo) {
    const auto &tile = map.tiles.at(i);
    if (progress)
      progress(tile.filename,
               static_cast<float>(done) / static_cast<float>(todo.size()));
    ++done;
    try {
      auto &region = loaded.emplace(i, load(i)).first->second;
      if (options.collisions) {
        collision.add(region.tile, region.origin, [this](const fs::path &file) {
          return assets.mesh(file);
        });
        for (const auto &b : region.parked_bodies)
          collision.add_box(i, b.id, b.world, b.size, b.centre,
                            world::ContactKind::parked);
      }
      traffic.add(region.tile, region.origin);
      changed = true;
    } catch (const std::exception &ex) {
      if (options.collisions)
        collision.remove(i);
      loaded.erase(i);
      if (distance == 0)
        throw;
      warn(tile.filename + ": " + ex.what());
      unavailable.insert(i);
    }
  }
  if (changed) {
    ++revision;
    if (options.needs_scene())
      refresh_ground_lights();
    traffic.connect();
  }
  if (progress)
    progress("Preparing vehicle", 1);
}

// A tile's original lamp raster already covers its eight neighbours. Keep
// those samples unless the source layout changed. New or edited light fields
// come from the streamed placements and are never written to the installation.
void Landscape::refresh_ground_lights() {
  std::set<std::size_t> changed;
  for (const auto &[i, r] : loaded) {
    const auto &t = map.tiles[i];
    if (!r.tile.chrono_files.empty() ||
        (options.project && options.project->changes_ground_lights(t.x, t.z)))
      changed.insert(i);
  }
  const auto nearby = [&](std::size_t a, std::size_t b) {
    const auto &p = map.tiles[a];
    const auto &q = map.tiles[b];
    return std::abs(double(p.x) - q.x) <= 1 && std::abs(double(p.z) - q.z) <= 1;
  };
  std::map<std::size_t, std::vector<assets::GroundLamp>> cached;
  for (auto &[i, r] : loaded) {
    if (r.geometry.empty())
      continue;
    const auto &source = r.tile.lightmap;
    const auto dynamic =
        source.empty() ||
        std::any_of(changed.begin(), changed.end(),
                    [&](std::size_t index) { return nearby(i, index); });
    if (!dynamic && r.ground_light() && r.ground_light()->image == source)
      continue;
    const auto path = fs::path(":ground-light/" + std::to_string(i));
    r.painted_masks.erase(path);
    std::shared_ptr<const render::GroundLight> lighting;
    if (!dynamic) {
      try {
        const auto image = assets.image(source);
        if (image->width == image->height && image->width > 0)
          lighting =
              std::make_shared<render::GroundLight>(source, r.origin, r.width);
      } catch (const std::exception &e) {
        warn(e.what());
      }
    }
    if (!lighting) {
      std::vector<assets::GroundLamp> lamps;
      for (const auto &[j, adjacent] : loaded) {
        if (!nearby(i, j))
          continue;
        auto [it, fresh] = cached.try_emplace(j);
        if (fresh)
          for (const auto &item : adjacent.animated)
            assets::append_ground_lamps(it->second, *item.model,
                                        item.transform);
        lamps.insert(lamps.end(), it->second.begin(), it->second.end());
      }
      if (auto image = assets::bake_ground_light(lamps, r.origin, r.width)) {
        r.painted_masks.emplace(path, std::move(image));
        lighting =
            std::make_shared<render::GroundLight>(path, r.origin, r.width);
      }
    }
    for (auto &draw : r.geometry)
      if (draw.ground && draw.receives_map_light)
        draw.ground_light = lighting;
  }
}

std::optional<std::size_t> Landscape::tile_at(Point3 point) const {
  for (const auto &[i, region] : loaded)
    if (distance_xz(point, region.origin, region.width) == 0)
      return i;
  return {};
}
bool Landscape::on_depot(const Mat4 &body, Point3 size, Point3 centre) const {
  const auto tile = tile_at(body.point({}));
  if (!tile)
    return false;
  for (const auto &site : loaded.at(*tile).depots)
    if (assets::boxes_overlap(body, size, centre, site.world, site.size,
                              site.centre))
      return true;
  return false;
}

std::optional<Surface> Landscape::sample(float x, float z) const {
  std::optional<Surface> ground, road;
  const float near = observer.y + .1f;
  for (const auto &[i, r] : loaded) {
    const auto dx = x - r.origin.x, dz = z - r.origin.z;
    if (!ground && dx >= 0 && dz >= 0 && dx <= r.width && dz <= r.width)
      ground = map.sample(i, dx, dz);
    // Road geometry often crosses into the next tile.
    if (auto s = r.tile.surfaces.sample(dx, dz, near)) {
      if (!road ||
          std::abs(s->elevation - near) < std::abs(road->elevation - near))
        road = s;
    }
  }
  if (road &&
      (!ground || std::abs(road->elevation - near) < 1.75f ||
       std::abs(road->elevation - near) < std::abs(ground->elevation - near)))
    return road;
  return ground;
}
void Landscape::render_static(render::Frame &f) const {
  for (auto &[i, region] : loaded) {
    if (distance_xz(f.camera.position, region.origin, region.width) >
        options.range + 160)
      continue;
    f.images.insert(region.painted_masks.begin(), region.painted_masks.end());
    f.draws.insert(f.draws.end(), region.geometry.begin(),
                   region.geometry.end());
  }
}
} // namespace openbus::app
