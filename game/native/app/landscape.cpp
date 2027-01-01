#include "landscape.hpp"
#include "editor/project.hpp"
#include "log.hpp"
#include "user_files.hpp"
#include <cstring>
#include <fstream>

#include "assets/depot_sites.hpp"
#include "assets/ground_light.hpp"
#include "assets/standins.hpp"
#include "data_reader.hpp"
#include "world/origins.hpp"

#include <atomic>
#include <deque>
#include <future>
#include <iostream>
#include <limits>
#include <mutex>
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

bool map_building(const assets::ModelInfo &info) {
  if (info.tree || info.editor_only || info.helper_arrow)
    return false;
  // London files posts and street furniture under the same parent as
  // houses. Only accept its known building subgroups.
  bool building = false, london = false, district = false;
  for (const auto &group : info.groups) {
    const auto name = key(group);
    if (name == "automobile")
      return false;
    if (name == "london buildings")
      london = true;
    else if (name == "building" || name == "buildings" ||
             name.ends_with(" buildings") || name.starts_with("gebaeude") ||
             name.starts_with("gebäude") || name == "gebÃ¤ude")
      building = true;
    else if (name == "residential" || name.ends_with("garage") ||
             name == "bus garages" || name == "waterloo" ||
             name == "parliament")
      district = true;
  }
  return building || (london && district);
}

// Some city junctions include entire streets of facades in the road model.
// Follow the long edges of vertical walls instead of boxing the junction,
// which would cover the carriageway and every street inside it.
void map_facades(Region &region, const Mat4 &pose,
                 std::span<const assets::Instance> parts) {
  std::map<std::array<float, 4>, std::pair<float, float>> walls;
  for (const auto &part : parts) {
    const auto &mesh = *part.mesh;
    const auto point = [&](std::size_t i) {
      return part.transform.point(mesh.vertices[mesh.indices[i]].position);
    };
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
      auto a = point(i), b = point(i + 1), c = point(i + 2);
      const float lo = std::min({a.y, b.y, c.y});
      const float hi = std::max({a.y, b.y, c.y});
      if (hi - lo < 4.f)
        continue;
      // A rectangular wall splits into two triangles sharing the same
      // horizontal span. Ignore ramps, sloped roofs and narrow poles.
      a.y = b.y = c.y = 0;
      if (length(a - b) < .1f)
        b = c;
      else if (length(a - c) >= .1f && length(b - c) >= .1f)
        continue;
      if (length(a - b) < 2.f)
        continue;
      if (a.x > b.x || (a.x == b.x && a.z > b.z))
        std::swap(a, b);
      const std::array key{a.x, a.z, b.x, b.z};
      auto &span = walls.try_emplace(key, lo, hi).first->second;
      span.first = std::min(span.first, lo);
      span.second = std::max(span.second, hi);
    }
  }
  for (const auto &[edge, height] : walls) {
    const auto [x, z, end_x, end_z] = edge;
    const auto rotation =
        Mat4::rotation({0, 1, 0}, std::atan2(z - end_z, end_x - x));
    const float width = std::hypot(end_x - x, end_z - z);
    region.buildings.push_back({pose * Mat4::translation({x, 0, z}) * rotation,
                                {0, height.first, -1},
                                {width, height.second, 1}});
  }
}

// Some maps place paint as a separate flat scenery mesh. Test the placed
// centre against the completed deck so bridges and tilted roads work too.
bool ground_decal(const render::Draw &draw, const Region &region,
                  const TerrainMap &map) {
  if (draw.source.layer != render::Layer::Scenery || !draw.receives_map_light ||
      !draw.mesh || draw.mesh->vertices.empty() ||
      draw.world.vector({0, 1, 0}).y < .9f)
    return false;
  auto lo = draw.mesh->vertices.front().position;
  auto hi = lo;
  for (const auto &vertex : draw.mesh->vertices) {
    const auto p = vertex.position;
    if (std::abs(p.y - lo.y) > .01f)
      return false;
    lo.x = std::min(lo.x, p.x);
    lo.z = std::min(lo.z, p.z);
    hi.x = std::max(hi.x, p.x);
    hi.z = std::max(hi.z, p.z);
  }
  const auto p = draw.world.point((lo + hi) * .5f) - region.origin;
  // Allow the small offset authors use to avoid depth fighting.
  constexpr float clearance = .15f;
  if (const auto road = region.tile.surfaces.sample(p.x, p.z, p.y))
    return std::abs(p.y - road->elevation) <= clearance;
  return p.x >= 0 && p.z >= 0 && p.x <= region.width && p.z <= region.width &&
         std::abs(p.y - map.sample(region.tile.index, p.x, p.z).elevation) <=
             clearance;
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
  out.lods = std::move(part.lods);
  out.world = pose * part.transform;
  if (part.authored)
    out.model_origin = pose.point({});
  out.overrides = std::move(part.materials);
  out.bindings = std::move(part.bindings);
  return out;
}

// Store only deterministic vertex data. Rebuild topology and all layer
// bindings from live definitions, including seasonal and editor changes.
std::uint64_t terrain_hash(std::string_view bytes) {
  std::uint64_t value = 14695981039346656037ull;
  for (char byte : bytes)
    value = (value ^ static_cast<unsigned char>(byte)) * 1099511628211ull;
  return value;
}

struct TerrainCache {
  fs::path file;
  std::string key;

  bool read(const fs::path &folder, const TerrainGrid &grid, float width,
            std::vector<Vertex> &vertices) {
    if (folder.empty())
      return false;
    static_assert(sizeof(Vertex) == 8 * sizeof(float));
    key.assign(reinterpret_cast<const char *>(&width), sizeof(width));
    key.append(reinterpret_cast<const char *>(grid.elevations.data()),
               grid.elevations.size() * sizeof(float));
    file = folder / (std::to_string(terrain_hash(key)) + ".bin");
    std::ifstream input(file, std::ios::binary);
    if (!input)
      return false;
    const auto size = grid.elevations.size() * sizeof(Vertex);
    std::string bytes(key.size() + size, '\0');
    std::uint64_t checksum{};
    if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) ||
        !input.read(reinterpret_cast<char *>(&checksum), sizeof(checksum)) ||
        !bytes.starts_with(key) || terrain_hash(bytes) != checksum)
      return false;
    vertices.resize(grid.elevations.size());
    std::memcpy(vertices.data(), bytes.data() + key.size(), size);
    return true;
  }

  void store(const std::vector<Vertex> &vertices) {
    if (file.empty())
      return;
    key.append(reinterpret_cast<const char *>(vertices.data()),
               vertices.size() * sizeof(Vertex));
    const auto checksum = terrain_hash(key);
    key.append(reinterpret_cast<const char *>(&checksum), sizeof(checksum));
    try {
      fs::create_directories(file.parent_path());
      platform::write_atomic(file, key, true, [] {});
    } catch (const std::exception &) {
      // Read-only profiles and concurrent writers can use the live mesh.
    }
  }
};

render::Draw terrain(const TerrainGrid &grid,
                     const std::vector<world::GroundLayer> &layers,
                     Point3 origin, float width, const fs::path &folder) {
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
  TerrainCache cache;
  const bool hit = cache.read(folder, grid, width, mesh->vertices);
  mesh->indices.reserve(n * n * 6);
  for (int z = 0; z < n; ++z)
    for (int x = 0; x < n; ++x) {
      auto i = static_cast<std::uint32_t>(z * stride + x);
      mesh->indices.insert(mesh->indices.end(), {i, i + stride + 1, i + 1, i,
                                                 i + stride, i + stride + 1});
    }
  if (!hit) {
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
      }
    cache.store(mesh->vertices);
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

std::vector<MapPatch> map_patches(const world::Tile &tile,
                                  const TerrainMap &map, Point3 origin) {
  std::vector<MapPatch> patches;
  if (tile.water_mesh.vertices.empty() &&
      std::ranges::none_of(tile.objects, &world::Instance::tree))
    return patches;
  const float width = map.tiles.at(tile.index).width;
  // A lone roadside tree is weak evidence of a park. Require clusters in
  // two dimensions and merge adjacent cells into strips for the overlay.
  constexpr int cells = 30;
  const float step = width / cells;
  const auto cell = [](int x, int z) { return std::size_t(z * cells + x); };
  std::array<int, cells * cells> trees{};
  for (const auto &object : tile.objects) {
    if (!object.tree || object.editor_only)
      continue;
    const auto p = object.transform.point({});
    if (p.x >= 0 && p.z >= 0 && p.x < width && p.z < width)
      ++trees[cell(std::min(cells - 1, int(p.x / step)),
                   std::min(cells - 1, int(p.z / step)))];
  }
  const auto &vertices = tile.water_mesh.vertices;
  const int side = int(std::sqrt(vertices.size()));
  const auto &grid = map.grid(tile.index);
  std::array<float, cells> levels{};
  const auto classify = [&](int x, int z) {
    auto &height = levels[std::size_t(x)];
    height = grid.vertex(2 * x + 1, 2 * z + 1);
    if (side > 1) {
      // Water is an entire height sheet, often buried under dry terrain.
      const float u = (float(x) + .5f) * float(side - 1) / cells;
      const float v = (float(z) + .5f) * float(side - 1) / cells;
      const int i = int(u), j = int(v);
      const float dx = u - float(i), dz = v - float(j);
      const auto level = [&](int col, int row) {
        return vertices[std::size_t(row * side + col)].position.y;
      };
      // Use the same diagonal as the two water triangles in each grid cell.
      const float water =
          level(i, j) * (1 - std::max(dx, dz)) +
          level(i + 1, j + 1) * std::min(dx, dz) +
          (dx > dz ? level(i + 1, j) * (dx - dz) : level(i, j + 1) * (dz - dx));
      if (water > height) {
        height = water;
        return 2;
      }
    }
    int count = 0;
    bool across = false, along = false;
    for (int j = std::max(0, z - 1); j <= std::min(cells - 1, z + 1); ++j)
      for (int i = std::max(0, x - 1); i <= std::min(cells - 1, x + 1); ++i) {
        const auto n = trees[cell(i, j)];
        if (!n)
          continue;
        count += n;
        across |= i != x;
        along |= j != z;
      }
    return trees[cell(x, z)] && count >= 5 && across && along ? 1 : 0;
  };
  for (int z = 0; z < cells; ++z) {
    int begin = 0, previous = 0;
    for (int x = 0; x <= cells; ++x) {
      const int type = x < cells ? classify(x, z) : 0;
      if (type == previous)
        continue;
      if (previous) {
        const float y = levels[std::size_t((begin + x - 1) / 2)];
        patches.push_back(
            {origin + Point3{float(begin) * step, y, float(z) * step},
             origin + Point3{float(x) * step, y, float(z + 1) * step},
             previous == 2});
      }
      begin = x;
      previous = type;
    }
  }
  return patches;
}

// The reader and the demand loader place objects using the same immutable
// inputs. Only the session publishes a completed region to traffic and physics.
struct Landscape::Assembly {
  struct Settings {
    bool scene, collisions, shadows, standins, auto_lights, junction_grades;
    unsigned seed;
    float parking;

    fs::path folder;
    Settings(const Options &o, const fs::path &cache)
        : scene(o.needs_scene()), collisions(o.needs_collision_index()),
          shadows(o.shadows), standins(o.standins), auto_lights(o.auto_lights),
          junction_grades(o.junction_grades), seed(o.seed), parking(o.parking),
          folder(o.terrain_cache ? cache : fs::path{}) {}
    bool operator==(const Settings &) const = default;
  };
  Settings options;
  assets::Library &assets;
  const assets::ParkingLot &parking;
  decltype(Landscape::models) &models;
  decltype(Landscape::substitutes) &substitutes;
  std::function<void(const std::string &)> warn;

  void place(Region &, const world::Instance &, ModelSamples &);
  void build(Region &region, ModelSamples &samples, const TerrainMap &map) {
    if (options.scene) {
      const auto index = region.tile.index;
      region.geometry.reserve(region.tile.objects.size() + 3);
      auto &ground = region.geometry.emplace_back(
          terrain(map.grid(index), region.tile.layers, region.origin,
                  region.width, options.folder));
      ground.source.id = index;
      region.patches = map_patches(region.tile, map, region.origin);
    }
    for (const auto &obj : region.tile.objects)
      place(region, obj, samples);
    if (options.scene) {
      static_mesh(region, region.tile.roads, true);
      static_mesh(region, region.tile.water_mesh, false);
      for (auto &draw : region.geometry) {
        if (ground_decal(draw, region, map)) {
          draw.ground = true;
          draw.casts_shadow = false;
        }
        draw.freeze_materials();
      }
      // Animated placements are absent from the static mesh scan. Keep
      // distinct files from the default sample without predicting a phase.
      std::set<const assets::Model *> visited;
      std::set<fs::path> files;
      const auto remember = [&](const fs::path &path, bool linear) {
        if (!path.empty() && path.native().front() != ':' &&
            files.insert(path).second)
          region.animated_images.emplace_back(path, linear);
      };
      for (const auto &placement : region.animated) {
        if (!visited.insert(placement.model.get()).second)
          continue;
        const auto it = samples.find(placement.model->info().source);
        if (it == samples.end())
          continue;
        for (const auto &part : it->second.parts)
          for (const auto &section : part.mesh->parts) {
            remember(part.material(section.material).texture, false);
            if (!part.bindings.empty()) {
              const auto &binding = part.bindings.at(section.material);
              remember(binding.light_map, true);
              remember(binding.night_map, false);
            }
          }
      }
    } else {
      region.tile.roads = {};
      region.tile.water_mesh = {};
    }
  }
};

// The background reader owns its terrain and loader caches. The live
// simulation never reads or publishes from those caches while they mutate.
struct Landscape::Prefetch {
  // A lossy hint avoids preparing files that the GPU still holds. Hash
  // collisions only affect speculative work. Demand uses exact file paths.
  struct Demand {
    std::array<std::atomic<std::size_t>, 8192> recent{};
    static std::size_t key(const fs::path &path, assets::Season season) {
      return fs::hash_value(path) ^
             (static_cast<std::size_t>(season) * 16777619u);
    }
    void note(const fs::path &path, assets::Season season, bool resident) {
      auto id = key(path, season);
      auto &slot = recent[id % recent.size()];
      if (resident)
        slot.store(id, std::memory_order_relaxed);
      else
        slot.compare_exchange_strong(id, 0, std::memory_order_relaxed);
    }
    bool seen(const fs::path &path, assets::Season season) const {
      const auto id = key(path, season);
      return recent[id % recent.size()].load(std::memory_order_relaxed) == id;
    }
  };
  std::shared_ptr<Demand> demand;
  TerrainMap map;
  Content content;
  fs::path folder;
  std::optional<std::chrono::year_month_day> date;
  std::optional<world::Loader> loader;
  std::size_t index{};
  assets::Library assets;
  std::stop_source stop;
  using Pixels = std::map<fs::path, std::shared_ptr<const Image>>;
  Pixels published;
  std::future<void> retiring;
  assets::Season published_season{};
  assets::Season season_in_flight{};
  std::mutex upcoming_mutex;
  std::deque<render::Frame::UpcomingImage> upcoming;
  struct Result {
    Region region;
    decltype(Landscape::models) models;
    decltype(Landscape::substitutes) substitutes;
    std::vector<std::string> warnings;
    std::optional<Assembly::Settings> completed;
    ModelSamples samples;
    Pixels pixels;
    std::size_t bytes{};
    bool finished{};
    assets::Season season{};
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
  void retire() {
    // A tile can leave tens of MiB of decoded pixels after publication.
    // Detach the references before the next tick, letting a worker release
    // the allocations without borrowing any mutable landscape state.
    if (published.size() >= 8 &&
        (!retiring.valid() || retiring.wait_for(std::chrono::seconds(0)) ==
                                  std::future_status::ready)) {
      try {
        retiring =
            std::async(std::launch::async,
                       [pixels = std::exchange(published, {})]() mutable {
                         pixels.clear();
                       });
      } catch (const std::system_error &) {
        // The temporary owner releases the references on this thread.
      }
    }
    published.clear();
  }
  Result read(std::size_t index, std::stop_token requested_stop,
              assets::Season season, bool textures,
              const assets::ParkingLot &parking, Assembly::Settings options,
              Point3 origin) {
    if (!loader)
      loader.emplace(content, folder, map, date, options.junction_grades);
    Result result;
    auto &region = result.region;
    region.origin = origin;
    region.width = map.tiles.at(index).width;
    region.tile = loader->load(index);
    result.season = season;
    std::set<fs::path> visited;
    for (const auto &obj : region.tile.objects) {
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
    if (requested_stop.stop_requested())
      return result;
    Assembly assembly{
        options,
        assets,
        parking,
        result.models,
        result.substitutes,
        [&](const auto &text) { result.warnings.push_back(text); }};
    assembly.build(region, result.samples, map);
    result.completed = options;
    result.samples.clear();

    // Retain a bounded set of CPU pixels until the streaming boundary.
    // Use the actual parked liveries and placement-specific material overrides.
    if (textures) {
      constexpr std::size_t budget = 96u << 20;
      std::size_t remaining = budget;
      std::set<fs::path> files;
      const auto warm = [&](const fs::path &path, bool linear = false) {
        if (path.empty() || path.native().front() == ':' ||
            !files.insert(path).second || demand->seen(path, season))
          return;
        try {
          auto pixels = assets.image(path, season);
          if (pixels && pixels->rgba.size() <= remaining) {
            remaining -= pixels->rgba.size();
            result.bytes += pixels->rgba.size();
            result.pixels.emplace(path, pixels);
            std::lock_guard lock(upcoming_mutex);
            upcoming.push_back({path, std::move(pixels), linear});
          }
        } catch (const std::exception &) {
          // Report missing or damaged images only if actually requested.
        }
      };
      for (const auto &layer : region.tile.layers) {
        if (requested_stop.stop_requested())
          return result;
        warm(layer.mask, true);
      }
      for (const auto layer : {render::Layer::Parked, render::Layer::Roads,
                               render::Layer::Scenery}) {
        for (const auto &draw : region.geometry) {
          if (requested_stop.stop_requested() || !remaining)
            return result;
          if (layer == render::Layer::Parked &&
              remaining <= budget - (24u << 20))
            break;
          if (draw.source.layer == layer)
            for (const auto &section : draw.mesh->parts) {
              if (requested_stop.stop_requested() || !remaining)
                return result;
              warm(draw.material(section.material).texture);
            }
        }
      }
      for (const auto &[path, linear] : region.animated_images) {
        if (requested_stop.stop_requested() || !remaining)
          return result;
        warm(path, linear);
      }
    }
    result.finished = true;
    return result;
  }
};

Landscape::~Landscape() = default;

Landscape::Landscape(const Content &content, const Selection &s,
                     const Options &opt, assets::Library &lib)
    : options(opt), assets(lib), parking(lib, s.map, opt.standins),
      map(TerrainMap::load(s.map)),
      loader(content, s.map, map, opt.selection.service_date,
             opt.junction_grades),
      traffic(opt.seed) {
  if (options.project)
    options.project->apply(map, s.map);
  // Read only the authored rules, including junction road paths, without
  // loading distant geometry. Frequencies keep a few metric side roads from
  // outweighing the prevailing imperial limits on maps such as London.
  for (const auto &tile : map.tiles) {
    if (!tile.available() || tile.generated)
      continue;
    try {
      const auto file = content.find(s.map, platform::path(tile.filename));
      if (file.empty())
        continue;
      data::Reader reader(file);
      std::string tag;
      while (reader.tag(tag)) {
        if (tag != "[rule]")
          continue;
        reader.integer<int>();
        if (key(reader.text()) != "speedlimit")
          continue;
        const auto value = reader.number();
        if (value >= 8 && value <= 130)
          ++authored_speed_limits[static_cast<int>(std::lround(value))];
      }
    } catch (const std::exception &) {
      // An unreadable distant tile does not prevent the journey starting.
    }
  }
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
  if (options.needs_scene() && !options.project) {
    try {
      terrain_folder = user_folder(content, false, false) / "terrain-v1";
    } catch (const std::exception &) {
      terrain_folder.clear();
    }
    auto demand = std::make_shared<Prefetch::Demand>();
    for (auto &reader : readers) {
      reader = std::make_unique<Prefetch>(content, s.map, map,
                                          opt.selection.service_date, assets);
      reader->demand = demand;
    }
  }
}

Spawn Landscape::spawn(std::size_t index) const {
  const auto &entry = map.spawns.at(index);
  auto v = entry.transform({0, 0, 1}) - entry.position;
  return {origins[entry.tile] + entry.position, std::atan2(v.x, v.z)};
}

void Landscape::warn(const std::string &text) {
  if (warnings.insert(text).second)
    log::write(log::Level::Warn, "map", text);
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

void Landscape::Assembly::place(Region &region, const world::Instance &obj,
                                ModelSamples &samples) {
  if (obj.help_arrow) {
    if (options.scene && !obj.file.empty()) {
      try {
        auto [it, inserted] = models.try_emplace(obj.file);
        if (inserted)
          it->second = assets.model(obj.file);
        if (it->second)
          region.route_markers.push_back(
              {it->second,
               Mat4::translation(region.origin) * obj.transform,
               obj.id,
               obj.variable_parent,
               obj.signal,
               obj.labels,
               false,
               obj.complexity,
               {}});
      } catch (const std::exception &ex) {
        warn(ex.what());
      }
    }
    return;
  }
  if (obj.carpark_p &&
      (options.scene || options.collisions || options.auto_lights)) {
    try {
      const auto marker = obj.labels.empty()
                              ? std::string_view{}
                              : std::string_view{obj.labels.front()};
      auto parts = parking.instances(obj.id, obj.repetition, options.seed,
                                     marker, options.parking);
      const auto pose = Mat4::translation(region.origin) * obj.transform;
      if (!parts.empty())
        ++region.parked;
      if ((options.collisions || options.auto_lights ||
           (options.scene && options.shadows)) &&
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
      if (options.scene)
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
  if (obj.editor_only || obj.file.empty() || (!options.scene && !obj.surface))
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
      const bool dynamic = options.scene && dynamic_scenery(*model, obj.signal);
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
      // Keep the shared model untouched. Wheel contact and the renderer use
      // the very same fitted triangles, including in a prefetched region.
      std::vector<assets::Instance> fitted;
      if (obj.grade_index && !dynamic_scenery(*model, obj.signal)) {
        world::SurfaceIndex original;
        for (const auto &part : sample->second.parts)
          original.add(*part.mesh, obj.transform * part.transform);
        auto grade = region.tile.grades.at(obj.grade_index - 1);
        if (grade.check_deck(original)) {
          fitted = sample->second.parts;
          for (auto &part : fitted) {
            auto mesh = std::make_shared<Mesh>(*part.mesh);
            grade.apply(*mesh, obj.transform * part.transform);
            part.mesh = std::move(mesh);
            part.lods.reset();
          }
        }
      }
      const auto &parts = fitted.empty() ? sample->second.parts : fitted;
      const auto &info = model->info();
      if (options.scene && obj.surface &&
          std::ranges::any_of(info.groups, [](const auto &group) {
            return key(group) == "london crossings";
          }))
        map_facades(region, transform, parts);
      const bool building = !obj.surface && map_building(info);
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
      if (options.scene && !dynamic) {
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
        if (!fitted.empty() || model->has_scenery_textures()) {
          // Placement-specific paint must be applied to an independent copy.
          auto painted = fitted.empty() ? parts : std::move(fitted);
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
      found = !sample->second.parts.empty();
      if (!found && !obj.surface && model->failed_mesh_count() == 0)
        return;
      const auto &emitters = model->info().emitters;
      bool plume =
          options.scene &&
          std::any_of(emitters.begin(), emitters.end(), [](const auto &e) {
            return e.supported() && e.frequency.mean.constant > 0;
          });
      if (!found && options.standins &&
          (!obj.surface || (obj.petrolstation && options.scene))) {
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
  const auto prepared = std::ranges::find_if(readers, [&](const auto &reader) {
    return reader && reader->pending.valid() && reader->index == index &&
           !reader->stop.stop_requested();
  });
  if (prepared != readers.end()) {
    auto &prefetch = *prepared;
    try {
      // If the vehicle reaches the tile early, publish the work completed so
      // far and finish remaining model preparation on the regular workers.
      prefetch->stop.request_stop();
      auto result = prefetch->pending.get();
      if (options.verbose)
        std::clog << "Stream tile=" << index
                  << " models=" << result.models.size()
                  << " decoded=" << result.pixels.size()
                  << " bytes=" << result.bytes
                  << " queued=" << prefetch->upcoming.size()
                  << " finished=" << result.finished << '\n';
      prefetch->upcoming.clear();
      prefetch->published = std::move(result.pixels);
      prefetch->published_season = result.season;
      if (result.completed == Assembly::Settings(options, terrain_folder) &&
          std::ranges::none_of(result.substitutes, [&](const auto &entry) {
            return substitutes.contains(entry.first);
          })) {
        models.merge(result.models);
        substitutes.merge(result.substitutes);
        for (const auto &text : result.warnings)
          warn(text);
        auto &ready = result.region;
        ready.depots = sites(ready.tile, ready.origin);
        for (const auto &w : ready.tile.warnings)
          warn(w);
        return std::move(ready);
      }
      if (result.completed) {
        // Live settings or an earlier substitute choice changed while loading.
        region.tile = loader.load(index);
      } else {
        region.tile = std::move(result.region.tile);
        models.merge(result.models);
        samples = std::move(result.samples);
      }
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
  if (options.needs_scene() && options.project)
    region.painted_masks = options.project->paint(region.tile, map);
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
  Assembly assembly{Assembly::Settings(options, terrain_folder),
                    assets,
                    parking,
                    models,
                    substitutes,
                    [this](const auto &text) { warn(text); }};
  assembly.build(region, samples, map);
  for (const auto &w : region.tile.warnings)
    warn(w);
  return region;
}

std::shared_ptr<const Image> Landscape::image(const fs::path &path,
                                              assets::Season season) const {
  for (const auto &reader : readers)
    if (reader && reader->published_season == season) {
      const auto &files = reader->published;
      if (const auto it = files.find(path); it != files.end())
        return it->second;
    }
  return assets.image(path, season);
}

render::ImageResidency Landscape::image_residency(assets::Season season) const {
  if (!readers.front())
    return {};
  return [demand = readers.front()->demand, season](const fs::path &file,
                                                    bool resident) {
    demand->note(file, season, resident);
  };
}

void Landscape::upcoming_images(render::Frame &frame, assets::Season season) {
  // The simulation only polls the two readers. Turning, a slow decoder or
  // a change of season must never hold up a display frame.
  for (auto &reader : readers) {
    if (!reader || !reader->pending.valid() || reader->stop.stop_requested() ||
        reader->season_in_flight != season)
      continue;
    std::unique_lock lock(reader->upcoming_mutex, std::try_to_lock);
    if (!lock || reader->upcoming.empty())
      continue;
    auto &next = reader->upcoming.front();
    frame.upcoming.push_back(std::move(next));
    reader->upcoming.pop_front();
  }
  // Visit one installed path at a time. An index can wrap safely if the
  // active regions change between frames.
  auto cursor = next_animated_image;
  for (const auto &[index, region] : loaded) {
    if (cursor < region.animated_images.size()) {
      const auto &[file, linear] = region.animated_images[cursor];
      frame.upcoming.push_back({file, {}, linear});
      ++next_animated_image;
      return;
    }
    cursor -= region.animated_images.size();
  }
  next_animated_image = 0;
}

void Landscape::stream(Point3 focus, const Progress &progress,
                       assets::Season season) {
  observer = focus;
  for (auto &reader : readers)
    if (reader)
      reader->retire();
  std::vector<std::pair<float, std::size_t>> todo;
  std::vector<std::size_t> touched;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &t = map.tiles[i];
    const float distance = distance_xz(focus, origins[i], t.width);
    if (distance > options.range + 150 && loaded.contains(i)) {
      traffic.remove(i);
      if (options.needs_collision_index())
        collision.remove(i);
      loaded.erase(i);
      touched.push_back(i);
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
      progress("Loading tile " + std::to_string(done + 1) + " of " +
                   std::to_string(todo.size()) + " - " + tile.filename,
               static_cast<float>(done) / static_cast<float>(todo.size()));
    ++done;
    try {
      auto &region = loaded.emplace(i, load(i)).first->second;
      if (options.needs_collision_index()) {
        collision.add(region.tile, region.origin, [this](const fs::path &file) {
          return assets.mesh(file);
        });
        for (const auto &b : region.parked_bodies)
          collision.add_box(i, b.id, b.world, b.size, b.centre,
                            world::ContactKind::parked);
      }
      traffic.add(region.tile, region.origin);
      touched.push_back(i);
    } catch (const std::exception &ex) {
      if (options.needs_collision_index())
        collision.remove(i);
      loaded.erase(i);
      if (distance == 0)
        throw;
      warn(tile.filename + ": " + ex.what());
      unavailable.insert(i);
    }
  }
  if (progress)
    progress("Connecting map tiles", 1);
  if (!touched.empty()) {
    ++revision;
    if (options.needs_scene())
      refresh_ground_lights(touched);
    traffic.connect();
  }
  prefetch_next(focus, season);
}

bool Landscape::imperial_speed_limits() const {
  std::size_t imperial = 0, metric = 0;
  for (const auto &[limit, count] : authored_speed_limits) {
    if (limit % 5 == 0)
      metric += count;
    else if (std::abs(static_cast<float>(limit) -
                      std::round(static_cast<float>(limit) / 8.04672f) *
                          8.04672f) <= .6f)
      imperial += count;
  }
  return imperial > 0 && imperial >= metric;
}

void Landscape::anticipate(Point3 focus, assets::Season season) {
  if (!readers.front() || !previous_focus)
    return;
  const auto travel = focus - *previous_focus;
  if (travel.x * travel.x + travel.z * travel.z >= 8 * 8)
    prefetch_next(focus, season);
}

void Landscape::prefetch_next(Point3 focus, assets::Season season) {
  if (!readers.front())
    return;
  const auto previous = std::exchange(previous_focus, focus);
  if (!previous)
    return;
  auto travel = focus - *previous;
  travel.y = 0;
  const auto distance = length(travel);
  if (distance < 1)
    return;
  if (distance > 128.f) {
    // Teleports and save restoration do not predict a driving direction.
    for (auto &reader : readers)
      reader->stop.request_stop();
    return;
  }
  const float horizon = options.tile_lookahead ? 192.f : 96.f;
  const auto predicted = focus + travel * (horizon / distance);
  const float boundary = options.range + 40.f;
  std::vector<std::pair<float, std::size_t>> candidates;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &tile = map.tiles[i];
    if (!tile.available() || loaded.contains(i) || unavailable.contains(i))
      continue;
    const float gap = distance_xz(focus, origins[i], tile.width) - boundary;
    // Between stream calls a tile can already be inside the demand radius.
    // Keep preparing it until the normal publication tick consumes it.
    if (gap <= horizon && (gap <= 33.f || distance_xz(predicted, origins[i],
                                                      tile.width) <= boundary))
      candidates.emplace_back(gap, i);
  }
  // A turn can bring two adjacent tiles into view on the same tick. Keep
  // the nearest pair and allow a retiring reader to finish without waiting.
  std::ranges::sort(candidates);
  if (candidates.size() > readers.size())
    candidates.resize(readers.size());
  for (auto &reader : readers) {
    if (!reader->pending.valid())
      continue;
    const auto found = std::ranges::find(
        candidates, reader->index, &std::pair<float, std::size_t>::second);
    if (found != candidates.end() && !reader->stop.stop_requested()) {
      candidates.erase(found);
      continue;
    }
    reader->stop.request_stop();
    if (reader->pending.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready) {
      try {
        reader->pending.get();
      } catch (const std::exception &) {
      }
    }
  }
  for (auto &reader : readers) {
    if (candidates.empty())
      break;
    if (reader->pending.valid())
      continue;
    reader->index = candidates.front().second;
    if (options.verbose)
      std::clog << "Preparing tile=" << reader->index
                << " gap_m=" << candidates.front().first << '\n';
    candidates.erase(candidates.begin());
    try {
      reader->stop = std::stop_source{};
      reader->season_in_flight = season;
      reader->upcoming.clear();
      reader->pending =
          std::async(std::launch::async,
                     [owner = reader.get(), index = reader->index,
                      token = reader->stop.get_token(), season,
                      textures = !options.headless, cars = parking,
                      settings = Assembly::Settings(options, terrain_folder),
                      origin = origins[reader->index]] {
                       return owner->read(index, token, season, textures, cars,
                                          settings, origin);
                     });
    } catch (const std::system_error &) {
      // Demand loading is always available without a worker.
    }
  }
}

// A tile's original lamp raster already covers its eight neighbours. Keep
// those samples unless the source layout changed. New or edited light fields
// come from the streamed placements and are never written to the installation.
void Landscape::refresh_ground_lights(std::span<const std::size_t> touched) {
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
    // A lamp raster depends only on the owning tile and its eight
    // neighbours. Include departures as well as arrivals in the dirty set.
    if (options.tile_lookahead && !options.project &&
        std::ranges::none_of(touched,
                             [&](auto index) { return nearby(i, index); }))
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
      // Discard actors and the cab. Only the caller can validate the
      // placement, model inputs and order of the previous animated range.
      if (reuse->animated_count > f.draws.size() - reuse->count)
        reuse->animated_count = 0;
      f.draws.resize(reuse->count + reuse->animated_count);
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
