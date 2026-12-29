#include "landscape.hpp"
#include "editor/project.hpp"

#include "assets/depot_sites.hpp"
#include "assets/ground_light.hpp"
#include "assets/standins.hpp"
#include "data_reader.hpp"
#include "world/origins.hpp"

#include <atomic>
#include <future>
#include <iostream>
#include <limits>
#include <thread>
#include <utility>

namespace openbus::app {
namespace {
float distance_xz(Point3 p, Point3 origin, float width) {
  const auto v = p - origin;
  return std::hypot(std::max({-v.x, 0.f, v.x - width}),
                    std::max({-v.z, 0.f, v.z - width}));
}
bool dynamic_scenery(const assets::Model &model, int signal = -1) {
  const auto &info = model.info();
  return signal >= 0 || !info.text_textures.empty() || info.has_lights ||
         info.scenery_updates;
}

std::vector<assets::Instance> default_sample(const assets::Model &model) {
  // Prime seasonal models in their visible state, including missing meshes
  // that may need a substitute when the month changes.
  static const Numbers summer{{"sommerhalbjahr", 1}};
  return model.info().summer_only ? model.instances(summer) : model.instances();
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

bool Placement::visible(Point3 camera, bool shadows,
                        std::span<const render::Frustum> views,
                        float range) const {
  // Unknown bounds must reach the renderer; nearby offscreen geometry may cast
  // shadows.
  if (!bounds)
    return true;
  const float nearest = length(bounds->center - camera) - bounds->radius;
  return (shadows && nearest <= 118) ||
         (nearest <= range && std::ranges::any_of(views, [&](const auto &view) {
            return view.visible(bounds->center, bounds->radius);
          }));
}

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

// The background reader owns its terrain and loader caches. The live
// simulation never reads or publishes from those caches while they mutate.
struct Landscape::Prefetch {
  TerrainMap map;
  Content content;
  fs::path folder;
  std::optional<std::chrono::year_month_day> date;
  std::optional<world::Loader> loader;
  std::optional<Point3> previous;
  std::size_t index{};
  assets::Library assets;
  std::stop_source stop;
  struct Result {
    world::Tile tile;
    std::map<fs::path, std::shared_ptr<const assets::Model>> models;
    ModelSamples samples;
  };
  // Destroy the future before its reader and map, joining any active task.
  std::future<Result> pending;
  Prefetch(const Content &content, const fs::path &folder,
           const TerrainMap &source,
           std::optional<std::chrono::year_month_day> date,
           assets::Library &library)
      : map(source), content(content), folder(folder), date(date),
        assets(library) {}
  ~Prefetch() { stop.request_stop(); }
  Result read(std::size_t index, std::stop_token requested_stop) {
    if (!loader)
      loader.emplace(content, folder, map, date);
    Result result;
    result.tile = loader->load(index);
    std::set<fs::path> visited;
    for (const auto &obj : result.tile.objects) {
      if (requested_stop.stop_requested())
        break;
      if (obj.carpark_p || obj.editor_only || obj.file.empty() ||
          !visited.insert(obj.file).second)
        continue;
      try {
        auto model = assets.model(obj.file);
        if (dynamic_scenery(*model, obj.signal))
          (void)model->scenery_bounds();
        auto sample = default_sample(*model);
        result.models.emplace(obj.file, std::move(model));
        result.samples.emplace(obj.file,
                               ModelSample{std::move(sample), {}, {}});
      } catch (const std::exception &) {
        // Demand preparation handles missing or unreadable definitions.
      }
    }
    return result;
  }
};

Landscape::~Landscape() = default;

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
  // Editor projects may replace terrain grids or definitions. Their live
  // loader stays authoritative; installed maps can use an independent reader.
  if (options.needs_scene() && !options.project)
    prefetch = std::make_unique<Prefetch>(content, s.map, map,
                                          opt.selection.service_date, assets);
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

void Landscape::place(Region &region, const world::Instance &obj,
                      ModelSamples &samples) {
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
          region.parked_bodies.push_back(
              {obj.id, pose, size, (hi + lo) * .5f, obj.complexity});
      }
      if (options.needs_scene())
        for (auto &part : parts) {
          auto &draw = region.geometry.emplace_back(
              draw_instance(pose, std::move(part)));
          draw.source = {render::Layer::Parked, obj.id};
          draw.complexity = obj.complexity;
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
          options.needs_scene() && dynamic_scenery(*model, obj.signal);
      if (dynamic) {
        std::optional<render::Bounds> bound;
        if (const auto local = model->scenery_bounds()) {
          const auto center = (local->minimum + local->maximum) * .5f;
          const float radius = length(local->maximum - local->minimum) * .5f;
          bound = render::transform({center, radius}, transform);
          // The renderer scales mesh geometry but retains world-space lamp
          // sizes.
          bound->radius = std::max(bound->radius, radius);
        }
        region.animated.push_back({model, transform, obj.id,
                                   obj.variable_parent, obj.signal, obj.labels,
                                   obj.surface, obj.complexity, bound});
      }
      auto sample = samples.find(obj.file);
      if (sample == samples.end())
        sample =
            samples
                .emplace(obj.file, ModelSample{default_sample(*model), {}, {}})
                .first;
      const auto &parts = sample->second.parts;
      // Only authored building categories enter the navigation map.
      const auto &info = model->info();
      const bool building = !obj.surface && !info.tree && !info.editor_only &&
                            !info.helper_arrow &&
                            std::none_of(info.groups.begin(), info.groups.end(),
                                         [](const auto &group) {
                                           return key(group) == "automobile";
                                         }) &&
                            std::any_of(info.groups.begin(), info.groups.end(),
                                        [](const auto &group) {
                                          const auto name = key(group);
                                          return name == "buildings" ||
                                                 name == "dbc buildings" ||
                                                 name.starts_with("gebaeude") ||
                                                 name == "gebäude";
                                        });
      if (building && !parts.empty() && !sample->second.building_bounds) {
        constexpr float high = std::numeric_limits<float>::max();
        Point3 lo{high, high, high}, hi{-high, -high, -high};
        for (const auto &part : parts)
          for (const auto &vertex : part.mesh->vertices) {
            const auto p = part.transform.point(vertex.position);
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y),
                  std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y),
                  std::max(hi.z, p.z)};
          }
        if (hi.x > lo.x && hi.y > lo.y && hi.z > lo.z)
          sample->second.building_bounds = assets::Bounds{lo, hi};
      }
      if (building && sample->second.building_bounds) {
        const auto &bounds = *sample->second.building_bounds;
        region.buildings.push_back({transform, bounds.minimum, bounds.maximum});
      }
      if (obj.surface)
        for (const auto &part : parts)
          region.tile.surfaces.add(*part.mesh, obj.transform * part.transform);
      if (options.needs_scene() && !dynamic) {
        const auto set_placement = [&](render::Draw &draw) {
          draw.placement = obj.id;
          draw.complexity = obj.surface ? 0 : obj.complexity;
          draw.ground = obj.surface;
          draw.stage = model->info().render_stage;
          draw.source = {obj.surface ? render::Layer::Roads
                                     : render::Layer::Scenery,
                         obj.id};
          draw.receives_map_light = model->info().receives_map_light;
        };
        if (model->has_scenery_textures()) {
          // Placement-specific paint must be applied to an independent copy.
          auto painted = parts;
          model->apply_scenery_textures(painted, obj.id, options.seed);
          for (auto &part : painted)
            set_placement(region.geometry.emplace_back(
                draw_instance(transform, std::move(part))));
        } else {
          // Most repeated scenery uses one material state for every
          // placement. Keep one immutable snapshot per sampled model.
          auto &templates = sample->second.static_draws;
          if (templates.empty()) {
            templates.reserve(parts.size());
            for (const auto &part : parts) {
              auto &draw = templates.emplace_back(draw_instance(Mat4{}, part));
              draw.world = part.transform;
              draw.freeze_materials();
            }
          }
          for (const auto &base : templates) {
            auto &draw = region.geometry.emplace_back(base);
            draw.world = transform * base.world;
            if (draw.model_origin)
              draw.model_origin = transform.point({});
            set_placement(draw);
          }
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
            draw.complexity = obj.surface ? 0 : obj.complexity;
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
        region.particle_sources.push_back({model, transform,
                                           (repeated << 32) | obj.id,
                                           obj.surface ? 0 : obj.complexity});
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
  ModelSamples samples;
  if (prefetch && prefetch->pending.valid() && prefetch->index == index) {
    try {
      // If the vehicle reaches the tile early, publish the work completed so
      // far and finish remaining model preparation on the regular workers.
      prefetch->stop.request_stop();
      auto result = prefetch->pending.get();
      region.tile = std::move(result.tile);
      models.merge(result.models);
      samples = std::move(result.samples);
    } catch (const std::exception &) {
      // Preserve the ordinary loader's error path if speculative I/O failed.
      region.tile = loader.load(index);
    }
  } else {
    region.tile = loader.load(index);
  }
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
  // Configuration and visible mesh preparation are independent between
  // distinct models. Publish the results before placing objects in authored
  // order. Collision, traffic and GPU resources remain on the caller thread.
  std::vector<fs::path> pending;
  std::set<fs::path> unique, signal_models;
  for (const auto &obj : region.tile.objects) {
    if (obj.carpark_p || obj.editor_only || obj.file.empty() ||
        (!options.needs_scene() && !obj.surface) || models.contains(obj.file))
      continue;
    if (obj.signal >= 0)
      signal_models.insert(obj.file);
    if (unique.insert(obj.file).second)
      pending.push_back(obj.file);
  }
  if (pending.size() >= 8) {
    struct Prepared {
      std::shared_ptr<const assets::Model> model;
      std::vector<assets::Instance> sample;
    };
    std::vector<Prepared> prepared(pending.size());
    std::atomic_size_t next{0};
    const auto prepare = [&] {
      for (;;) {
        const auto i = next.fetch_add(1, std::memory_order_relaxed);
        if (i >= pending.size())
          return;
        try {
          auto model = assets.model(pending[i]);
          if (options.needs_scene() &&
              (dynamic_scenery(*model) || signal_models.contains(pending[i])))
            (void)model->scenery_bounds();
          auto sample = default_sample(*model);
          prepared[i] = {std::move(model), std::move(sample)};
        } catch (const std::exception &) {
          // The normal placement path supplies the original warning and
          // substitute handling for failures.
        }
      }
    };
    {
      const auto count = std::min<std::size_t>(
          pending.size(),
          std::clamp(std::thread::hardware_concurrency(), 1u, 4u));
      std::vector<std::jthread> workers;
      workers.reserve(count - 1);
      try {
        for (std::size_t i = 1; i < count; ++i)
          workers.emplace_back(prepare);
      } catch (const std::system_error &) {
        // Finish with the workers already created and the calling thread.
      }
      prepare();
    }
    for (std::size_t i = 0; i < pending.size(); ++i)
      if (prepared[i].model) {
        models.emplace(pending[i], std::move(prepared[i].model));
        samples.emplace(pending[i],
                        ModelSample{std::move(prepared[i].sample), {}, {}});
      }
  }
  for (const auto &obj : region.tile.objects)
    place(region, obj, samples);
  for (const auto &w : region.tile.warnings)
    warn(w);
  if (options.needs_scene()) {
    static_mesh(region, region.tile.roads, true);
    static_mesh(region, region.tile.water_mesh, false);
    for (auto &draw : region.geometry)
      draw.freeze_materials();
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
  prefetch_next(focus);
}

void Landscape::prefetch_next(Point3 focus) {
  if (!prefetch)
    return;
  const auto previous = std::exchange(prefetch->previous, focus);
  if (!previous)
    return;
  auto travel = focus - *previous;
  travel.y = 0;
  const auto distance = length(travel);
  if (distance < 1)
    return;
  if (distance > 128.f) {
    // Teleport and save restoration do not predict a driving direction.
    prefetch->stop.request_stop();
    return;
  }
  const auto predicted = focus + travel * (96.f / distance);
  const float boundary = options.range + 40.f;
  const auto upcoming = [&](std::size_t i) {
    const auto &tile = map.tiles[i];
    return tile.available() && !loaded.contains(i) &&
           !unavailable.contains(i) &&
           distance_xz(focus, origins[i], tile.width) > boundary &&
           distance_xz(predicted, origins[i], tile.width) <= boundary;
  };
  if (prefetch->pending.valid()) {
    if (prefetch->pending.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready) {
      if (!upcoming(prefetch->index))
        prefetch->stop.request_stop();
      return;
    }
    if (upcoming(prefetch->index))
      return;
    // A turn or teleport can make the speculative tile unnecessary.
    try {
      prefetch->pending.get();
    } catch (const std::exception &) {
    }
  }
  std::optional<std::pair<float, std::size_t>> nearest;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    if (!upcoming(i))
      continue;
    const auto &tile = map.tiles[i];
    const auto candidate =
        std::pair{distance_xz(focus, origins[i], tile.width), i};
    if (!nearest || candidate < *nearest)
      nearest = candidate;
  }
  if (nearest) {
    prefetch->index = nearest->second;
    // At most one tile is speculative. It is never inserted into traffic,
    // collision or the visible scene until stream() requests it normally.
    try {
      prefetch->stop = std::stop_source{};
      prefetch->pending = std::async(
          std::launch::async, [reader = prefetch.get(), index = prefetch->index,
                               token = prefetch->stop.get_token()] {
            return reader->read(index, token);
          });
    } catch (const std::system_error &) {
      // The synchronous demand path remains available without a worker.
    }
  }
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
void Landscape::render_static(render::Frame &f, StaticDraws *reuse) const {
  std::vector<std::size_t> selected;
  for (auto &[i, region] : loaded) {
    if (distance_xz(f.camera.position, region.origin, region.width) >
        options.range + 160)
      continue;
    f.images.insert(region.painted_masks.begin(), region.painted_masks.end());
    selected.push_back(i);
  }
  if (reuse) {
    if (reuse->revision == revision &&
        reuse->complexity == options.max_complexity &&
        reuse->regions == selected && f.draws.size() >= reuse->count) {
      // Dynamic draws are regenerated each frame. Static draws keep their
      // ownership and original submission order until this selection changes.
      f.draws.resize(reuse->count);
      return;
    }
    f.draws.clear();
  }
  for (auto i : selected) {
    const auto &region = loaded.at(i);
    if (options.max_complexity == 5)
      f.draws.insert(f.draws.end(), region.geometry.begin(),
                     region.geometry.end());
    else
      for (const auto &draw : region.geometry)
        if (draw.complexity <= options.max_complexity)
          f.draws.push_back(draw);
  }
  if (reuse)
    *reuse = {std::move(selected),
              revision,
              f.draws.size(),
              options.max_complexity,
              {}};
}
} // namespace openbus::app
