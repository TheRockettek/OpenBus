#include "view.hpp"
#include "render/sampling.hpp"
#include "render/theme.hpp"
#include "survey.hpp"
#include "world/origins.hpp"

#include "app/landscape.hpp"
#include "assets/depot_sites.hpp"
#include "assets/standins.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace openbus::editor {
namespace {
constexpr float rad = std::numbers::pi_v<float> / 180;
constexpr auto teal = render::rgb(0x2ff0cd);
struct Hit {
  float distance, u, v;
};

std::optional<Hit> intersect(Point3 eye, Point3 ray, Point3 a, Point3 b,
                             Point3 c) {
  const auto ab = b - a, ac = c - a;
  const auto p = cross(ray, ac);
  const auto d = dot(ab, p);
  if (std::abs(d) < 1e-9f)
    return {};
  const auto offset = eye - a;
  const auto u = dot(offset, p) / d;
  if (u < 0 || u > 1)
    return {};
  const auto q = cross(offset, ab);
  const auto v = dot(ray, q) / d;
  if (v < 0 || u + v > 1)
    return {};
  const auto t = dot(ac, q) / d;
  if (!(t > .05f))
    return {};
  return Hit{t, u, v};
}

float channel(const Image &image, const render::SampleUV &uv) {
  const auto index = [](float x, int extent) {
    return std::min(static_cast<int>(x * static_cast<float>(extent)),
                    extent - 1);
  };
  const auto x = index(uv.u, image.width), y = index(uv.v, image.height);
  return image.rgba.at(4 * (static_cast<std::size_t>(y) *
                                static_cast<std::size_t>(image.width) +
                            static_cast<std::size_t>(x)) +
                       3) /
         255.f;
}

bool visible(assets::Library &assets, const render::Draw &draw,
             std::uint32_t material, const Vertex &a, const Vertex &b,
             const Vertex &c, const Hit &hit) {
  const auto &m = draw.material(material);
  if (!m.alpha_test && !m.blend)
    return m.diffuse[3] > .02f;
  const auto binding = draw.material_bindings().empty()
                           ? nullptr
                           : &draw.material_bindings().at(material);
  const auto &file = binding && !binding->transparency.empty()
                         ? binding->transparency
                         : m.texture;
  auto alpha = m.diffuse[3];
  const auto u = a.u * (1 - hit.u - hit.v) + b.u * hit.u + c.u * hit.v;
  const auto v = a.v * (1 - hit.u - hit.v) + b.v * hit.u + c.v * hit.v;
  const auto uv = render::nearest_uv(binding, u, v);
  if (uv.border_alpha)
    alpha *= *uv.border_alpha;
  else if (!file.empty()) {
    try {
      alpha *= channel(*assets.image(file), uv);
    } catch (const std::exception
                 &) { /* permit picking a missing-image placeholder */
    }
  }
  return alpha > (m.alpha_test ? render::cutout_reference : .04f);
}

void append(render::Frame &f, Mesh &mesh, Point3 origin, bool ground) {
  if (mesh.parts.empty() || mesh.indices.empty())
    return;
  auto &draw = f.draws.emplace_back();
  draw.mesh = std::make_shared<Mesh>(std::move(mesh));
  draw.world = Mat4::translation(origin);
  draw.casts_shadow = false;
  draw.ground = ground;
  draw.stage = ground ? RenderStage::Splines : RenderStage::Water;
}
} // namespace

void View::site(world::Tile &tile, const world::Instance &object, Point3 origin,
                bool editable) {
  if (object.editor_only || object.file.empty())
    return;
  auto &w = ctl.workspace;
  auto model = w.assets.model(object.file);
  const auto &info = model->info();
  auto world = Mat4::translation(origin) * object.transform;
  if (!object.surface)
    world =
        world *
        assets::tree_transform(
            info, object.id ^
                      (static_cast<unsigned>(object.repetition) * 0x9e3779b9u) ^
                      1u);
  const auto &environment = frame_.environment;
  const auto glow = environment.night_factor(info.night_mode, object.id);
  Numbers variables{
      {"inuse", environment.in_use(info.night_mode, object.id) ? 1.f : 0.f},
      {"streetlights", environment.night_factor(0, 0)}};
  for (auto name : {"nightlighta", "nightlightb", "nightlightc", "nightlight"})
    variables[name] = glow;
  if (!assets::scenery_time(variables, info, environment.seconds, 6))
    return;
  if (night_ && info.has_lights)
    for (const auto &source : model->lights(variables)) {
      const auto pos = world.point(source.position);
      const auto color = source.color * std::clamp(source.intensity, 0.f, 4.f);
      if (source.intensity < .001f)
        continue;
      if (source.kind == assets::LightKind::Map && source.radius > 0 &&
          lamps_.size() < 65536) {
        lamps_.push_back(
            {pos, color * 2, std::clamp(source.radius * 3, 3.f, 55.f), true});
      } else if (source.kind == assets::LightKind::Flare && source.size > 0 &&
                 frame_.flares.size() < 8192) {
        auto &flare = frame_.flares.emplace_back();
        flare.position = pos;
        flare.direction = normalized(world.vector(source.direction));
        flare.color = color;
        flare.size = source.size;
        flare.star = (source.flags & 1) != 0;
        flare.ignore_fog = (source.flags & 2) != 0;
        flare.omni = source.omni || source.outer_deg == 0;
        flare.depth_offset = source.depth_offset;
        flare.inner_cos = std::cos(source.inner_deg * rad * .5f);
        flare.outer_cos = std::cos(source.outer_deg * rad * .5f);
      }
    }
  auto pieces = model->instances(variables);
  model->apply_scenery_textures(pieces, object.id, 1);
  std::unordered_map<std::string, Text> labels;
  for (std::size_t i = 0;
       i < info.text_textures.size() && i < object.labels.size(); ++i)
    labels[key(info.text_textures[i].variable)] = from_utf8(object.labels[i]);
  const Site key{w.tile_id(tile.index), object.id, object.repetition};
  const auto record = [&](render::Draw draw, bool substitute = false) {
    draw.placement = key.id;
    draw.ground = object.surface;
    draw.stage = info.render_stage;
    draw.receives_map_light = info.receives_map_light;
    if (!labels.empty() || (substitute && !info.text_textures.empty()))
      displays.apply(frame_, draw, info,
                     "editor-" + std::to_string(tile.index) + "-" +
                         std::to_string(key.id) + "-" +
                         std::to_string(key.repetition),
                     labels);
    if (editable && !object.surface) {
      const auto sphere =
          render::transform(render::bounds(*draw.mesh), draw.world);
      targets_.push_back({{key, object.file, object.transform.point({})},
                          frame_.draws.size(),
                          draw.world,
                          sphere});
    }
    frame_.draws.push_back(std::move(draw));
  };
  if (pieces.empty() && object.petrolstation) {
    if (auto canopy = assets::service_canopy(*model)) {
      auto &draw = frame_.draws.emplace_back();
      draw.mesh = std::move(canopy);
      draw.world = world;
      draw.stage = info.render_stage;
      draw.placement = object.id;
      draw.bindings = assets::standin_bindings(*draw.mesh, info.night_mode);
      return;
    }
  }
  if (pieces.empty() && object.surface) {
    tile.add_junction(object);
    return;
  }
  if (pieces.empty() && model->failed_mesh_count()) {
    auto [it, fresh] = substitutes_.try_emplace(object.file);
    if (fresh)
      it->second = assets::standin(info);
    if (it->second) {
      render::Draw draw;
      draw.mesh = it->second;
      draw.world = world;
      draw.bindings = assets::standin_bindings(*draw.mesh, info.night_mode);
      record(std::move(draw), true);
      pieces = assets::standin_attachments(info, environment.seconds);
    }
  }
  for (auto &piece : pieces)
    record(app::draw_instance(world, std::move(piece)));
}

void View::rebuild() {
  auto &w = ctl.workspace;
  const auto index = w.index(ctl.tile);
  const auto &map = w.map();
  const auto width = map.tiles[index].width;
  auto tile = w.load(index);
  segments_ = tile.splines;
  lanes_.clear();
  for (const auto &p : tile.paths)
    if (p.kind == 0 && p.points.size() >= 2)
      lanes_.push_back(p);
  patch_.reset();
  warnings_ = tile.warnings;
  displays.next_frame();
  frame_ = {};
  lamps_.clear();
  night_ = ctl.night;
  frame_.environment =
      render::Environment::outdoor(night_ ? 82800.f : 43200.f, .18f, 0);
  frame_.environment.haze(1600, 1);
  frame_.environment.shadows = true;
  targets_.clear();
  frame_.images = w.project().paint(tile, map);
  auto surface = app::terrain(map.grid(index), tile.layers, {}, width);
  ground_ = surface.mesh;
  frame_.draws.emplace_back(std::move(surface));
  // Keep junction construction in tile-local space. Translate meshes and
  // placements once, and only register pick targets on the editable tile.
  const auto geometry = [&](world::Tile &region, Point3 origin) {
    for (const auto &obj : region.objects) {
      try {
        site(region, obj, origin, region.index == index);
      } catch (const std::exception &e) {
        warnings_.push_back(e.what());
        if (obj.surface)
          region.add_junction(obj);
      }
    }
    append(frame_, region.roads, origin, true);
    append(frame_, region.water_mesh, origin, false);
  };
  geometry(tile, {});
  const auto origins = app::tile_origins(map, index);
  const auto &active = map.tiles[index];
  neighbours_.clear();
  const auto meridian = world::tile_meridian(map, active);
  for (int dz = -1; dz <= 1; ++dz)
    for (int dx = -1; dx <= 1; ++dx) {
      const auto x = std::int64_t(active.x) + dx,
                 z = std::int64_t(active.z) + dz;
      if ((!dx && !dz) || !std::in_range<int>(x) || !std::in_range<int>(z))
        continue;
      const TileId id{static_cast<int>(x), static_cast<int>(z)};
      try {
        (void)map.find(id.x, id.z);
      } catch (const std::out_of_range &) {
        const float side = map.world_coordinates
                               ? TerrainMap::world_tile_width(id.z)
                               : active.width;
        const MapTile cell{id.x, id.z, {}, {}, side};
        neighbours_.push_back({id,
                               world::tile_origin(map, active, cell, meridian),
                               side,
                               {},
                               {}});
      }
    }
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &t = map.tiles[i];
    if (i == index || !t.available() || std::abs(double(t.x) - active.x) > 1 ||
        std::abs(double(t.z) - active.z) > 1 || map.find(t.x, t.z) != i)
      continue;
    try {
      world::Tile neighbour;
      bool selectable = true;
      try {
        neighbour = w.load(i);
      } catch (const std::exception &e) {
        // Show fallback terrain, but opening it as an editable layout would
        // fail.
        selectable = false;
        warnings_.push_back(e.what());
        neighbour.index = i;
        neighbour.layers = w.history().layers;
        for (std::size_t j = 1;
             !t.generated && j < w.history().installed.size(); ++j)
          neighbour.layers[j].mask =
              w.content().find(w.history().folder / "texture/map",
                               t.filename + "." + std::to_string(j) + ".dds");
      }
      auto extra = w.project().paint(neighbour, map);
      frame_.images.merge(extra);
      frame_.draws.emplace_back(
          app::terrain(map.grid(i), neighbour.layers, origins[i], t.width));
      if (selectable)
        neighbours_.push_back(
            {{t.x, t.z}, origins[i], t.width, i, frame_.draws.back().mesh});
      geometry(neighbour, origins[i]);
    } catch (const std::exception &e) {
      warnings_.push_back(e.what());
    }
  }
  if (night_) {
    try {
      if (auto lamp_map = preview_lightmap(w, index)) {
        const fs::path key = ":editor/ground-light/" + std::to_string(index);
        frame_.images.emplace(key, std::move(lamp_map));
        auto lighting =
            std::make_shared<render::GroundLight>(key, Point3{}, width);
        for (auto &draw : frame_.draws)
          if (draw.ground && draw.receives_map_light)
            draw.ground_light = lighting;
      }
    } catch (const std::exception &e) {
      warnings_.push_back(e.what());
    }
  }
  scene_draws_ = frame_.draws.size();
  tile_ = ctl.tile;
  revision_ = w.geometry_revision();
}

void View::pan(float right, float forward) {
  const float a = heading * rad;
  const auto width =
      ctl.workspace.map().tiles[ctl.workspace.index(ctl.tile)].width;
  ctl.focus.x = std::clamp(
      ctl.focus.x + right * std::cos(a) + forward * std::sin(a), 0.f, width);
  ctl.focus.z = std::clamp(
      ctl.focus.z - right * std::sin(a) + forward * std::cos(a), 0.f, width);
}
void View::neighbour(int x, int z) {
  const auto &w = ctl.workspace;
  const auto old = w.index(ctl.tile);
  const auto tx = static_cast<std::int64_t>(ctl.tile.x) + x,
             tz = static_cast<std::int64_t>(ctl.tile.z) + z;
  if (!std::in_range<int>(tx) || !std::in_range<int>(tz))
    throw std::runtime_error("outside map");
  TileId next{static_cast<int>(tx), static_cast<int>(tz)};
  const auto current = w.index(next);
  const auto width = w.map().tiles[current].width;
  const auto origin = app::tile_origins(w.map(), old)[current];
  ctl.centre(next, {std::clamp(ctl.focus.x - origin.x, 0.f, width),
                    std::clamp(ctl.focus.z - origin.z, 0.f, width)});
}

Point3 View::ray(Pixel pixel) const {
  return frame_.camera.ray(2 * pixel.x / static_cast<float>(frame_.width) - 1,
                           1 - 2 * pixel.y / static_cast<float>(frame_.height));
}
std::optional<Pixel> View::project(Point3 point) const {
  const auto &c = frame_.camera;
  const auto p = c.view().point(point);
  if (p.z <= c.near_plane || p.z >= c.far_plane)
    return {};
  const auto scale = static_cast<float>(frame_.height) * .5f /
                     (std::tan(c.vertical_fov * rad * .5f) * p.z);
  return Pixel{.5f * static_cast<float>(frame_.width) + scale * p.x,
               .5f * static_cast<float>(frame_.height) - scale * p.y};
}

static float surface_distance(Point3 eye, Point3 direction, const Mesh &mesh,
                              const TerrainGrid &grid, float best) {
  for (std::size_t j = 0; j + 2 < mesh.indices.size(); j += 3) {
    const auto vertex = [&](std::size_t k) {
      const auto i = mesh.indices[j + k];
      // Terrain draw positions have a small road depth bias. Sample and
      // edit the physical grid, which shares their X and Z coordinates.
      auto pos = mesh.vertices[i].position;
      pos.y = grid.elevations[i];
      return pos;
    };
    const auto h = intersect(eye, direction, vertex(0), vertex(1), vertex(2));
    if (h && h->distance < best)
      best = h->distance;
  }
  return best;
}

std::optional<Point3> View::terrain(Pixel p) const {
  if (!ground_ || tile_ != ctl.tile ||
      revision_ != ctl.workspace.geometry_revision())
    return {};
  const auto eye = frame_.camera.position, direction = ray(p);
  const auto index = ctl.workspace.index(*tile_);
  const auto &map = ctl.workspace.map();
  const float best = surface_distance(eye, direction, *ground_, map.grid(index),
                                      frame_.camera.far_plane);
  if (best >= frame_.camera.far_plane)
    return {};
  auto hit = eye + direction * best;
  const auto width = map.tiles.at(index).width;
  hit.x = std::clamp(hit.x, 0.f, width);
  hit.z = std::clamp(hit.z, 0.f, width);
  return hit;
}

std::optional<TilePick> View::tile_at(Pixel p) const {
  if (!ground_ || tile_ != ctl.tile ||
      revision_ != ctl.workspace.geometry_revision())
    return {};
  const auto &map = ctl.workspace.map();
  const auto index = ctl.workspace.index(ctl.tile);
  const auto eye = frame_.camera.position, dir = ray(p);
  const float limit = frame_.camera.far_plane;
  float best = surface_distance(eye, dir, *ground_, map.grid(index), limit);
  std::optional<TilePick> result;
  // Prefer the closest physical terrain, including slopes across a seam.
  for (const auto &cell : neighbours_) {
    if (!cell.index)
      continue;
    const auto local = eye - cell.origin;
    // While Ctrl is held, skip meshes outside the remaining ray segment.
    const auto end = local + dir * best;
    if (std::max(local.x, end.x) < 0 || std::min(local.x, end.x) > cell.width ||
        std::max(local.z, end.z) < 0 || std::min(local.z, end.z) > cell.width)
      continue;
    const float t =
        surface_distance(local, dir, *cell.mesh, map.grid(*cell.index), best);
    if (t >= best)
      continue;
    best = t;
    const auto point = local + dir * t;
    result = TilePick{cell.id,
                      {std::clamp(point.x, 0.f, cell.width),
                       std::clamp(point.z, 0.f, cell.width)},
                      point.y,
                      false};
  }
  if (best < limit || dir.y >= 0)
    return result;
  // Empty space has no mesh. Use the same initial height as New tile.
  const auto height = map.sample(index, ctl.focus.x, ctl.focus.z).elevation;
  const float t = (height - eye.y) / dir.y;
  if (!(t > 0 && t < limit))
    return {};
  const auto point = eye + dir * t;
  for (const auto &cell : neighbours_) {
    const auto local = point - cell.origin;
    if (!cell.index && local.x >= 0 && local.x < cell.width && local.z >= 0 &&
        local.z < cell.width)
      return TilePick{cell.id, {local.x, local.z}, height, true};
  }
  return {};
}

std::optional<Pick> View::pick(Pixel pixel) {
  const auto eye = frame_.camera.position, direction = ray(pixel);
  const auto occlusion = terrain(pixel);
  float best =
      occlusion ? length(*occlusion - eye) + .08f : frame_.camera.far_plane;
  std::optional<Pick> result;
  for (const auto &target : targets_) {
    const auto centre = target.sphere.center - eye;
    const auto t = std::clamp(dot(direction, centre), 0.f, best);
    if (length(centre - direction * t) > target.sphere.radius)
      continue;
    const auto &draw = frame_.draws[target.draw];
    const auto &mesh = *draw.mesh;
    for (const auto &part : mesh.parts) {
      const auto end =
          static_cast<std::size_t>(part.first_index) + part.index_count;
      for (std::size_t j = part.first_index; j + 2 < end; j += 3) {
        const auto &a = mesh.vertices[mesh.indices[j]];
        const auto &b = mesh.vertices[mesh.indices[j + 1]];
        const auto &c = mesh.vertices[mesh.indices[j + 2]];
        const auto h =
            intersect(eye, direction, target.transform.point(a.position),
                      target.transform.point(b.position),
                      target.transform.point(c.position));
        if (h && h->distance < best &&
            visible(ctl.workspace.assets, draw, part.material, a, b, c, *h)) {
          best = h->distance;
          result = target.pick;
        }
      }
    }
  }
  return result;
}

void View::ghost(const fs::path &relative, Point3 position, float yaw) {
  auto &w = ctl.workspace;
  const auto model = w.assets.model(relative);
  const auto &info = model->info();
  const auto transform =
      Mat4::translation(position) * Mat4::rotation({0, 1, 0}, yaw * rad);
  auto pieces = model->instances({{"sommerhalbjahr", 1}});
  if (pieces.empty()) {
    auto [it, fresh] = substitutes_.try_emplace(info.source);
    if (fresh)
      it->second = assets::standin(info);
    if (it->second)
      pieces.emplace_back().mesh = it->second;
  }
  for (auto &piece : pieces) {
    auto draw = app::draw_instance(transform, std::move(piece));
    draw.casts_shadow = false;
    draw.tint = {.42f, 1.65f, 1.45f};
    frame_.draws.emplace_back(std::move(draw));
  }
}
void View::line(Point3 a, Point3 b, render::Color color, float width) {
  const auto u = project(a), v = project(b);
  if (u && v)
    frame_.ui.line(u->x, u->y, v->x, v->y, color, width);
}
void View::lane_overlay() {
  for (const auto &lane : lanes_) {
    const auto color = render::rgb(lane.spline ? 0x40eacb : 0xffc554);
    const auto &points = lane.points;
    for (std::size_t i = 1; i < points.size(); ++i)
      line(points[i - 1], points[i], color, 2);
    for (bool front : {true, false}) {
      const auto end = front ? points.front() : points.back();
      const auto p = project(end);
      if (!p)
        continue;
      frame_.ui.box(p->x - 3, p->y - 3, 6, 6, color);
      if (lane.direction == (front ? 0 : 1))
        continue;
      const auto q = project(front ? points[1] : points[points.size() - 2]);
      if (!q)
        continue;
      const float len = std::hypot(q->x - p->x, q->y - p->y);
      if (len < 1)
        continue;
      const float dx = (q->x - p->x) / len, dy = (q->y - p->y) / len;
      for (float side : {-5.f, 5.f})
        frame_.ui.line(p->x + 4 * dx, p->y + 4 * dy, p->x + 13 * dx + side * dy,
                       p->y + 13 * dy - side * dx, color, 2);
    }
  }
}
void View::circle(Centre point, float radius, render::Color color) {
  const auto &w = ctl.workspace;
  const auto i = w.index(ctl.tile);
  const auto width = w.map().tiles.at(i).width;
  std::optional<Point3> prev;
  for (int n = 0; n <= 72; ++n) {
    const float a = rad * static_cast<float>(n * 5);
    const float x = point.x + radius * std::sin(a),
                z = point.z + radius * std::cos(a);
    if (x < 0 || x > width || z < 0 || z > width) {
      prev.reset();
      continue;
    }
    const Point3 p{x, w.map().sample(i, x, z).elevation + .07f, z};
    if (prev)
      line(*prev, p, color, 2);
    prev = p;
  }
}

void View::projected_grid(const Projection &projection) {
  const auto point =
      projection.project({ctl.tile.x, ctl.tile.z, ctl.focus.x, ctl.focus.z, 0});
  (void)projection.location(point);
  const TileId target{point.tile_x, point.tile_z};
  if (!patch_ || patch_->target != target)
    patch_ = world_patch(ctl.workspace.map(), projection, target);
  const auto &patch = *patch_;
  const Point3 origin{ctl.focus.x - static_cast<float>(point.x),
                      .08f - static_cast<float>(point.height),
                      ctl.focus.z - static_cast<float>(point.z)};
  constexpr int n = TerrainGrid::cells;
  const auto step = static_cast<float>(patch.width) / n;
  constexpr auto gold = render::rgb(0xffd062);
  for (int k = 0; k < 2; ++k)
    for (int lane = 0; lane <= n; ++lane) {
      std::optional<Point3> previous;
      const bool edge = lane == 0 || lane == n;
      const auto color =
          edge ? gold : render::rgb(0xffd062, lane % 5 ? .33f : .73f);
      for (int j = 0; j <= n; ++j) {
        const int x = k ? lane : j, z = k ? j : lane;
        if (!patch.covered[static_cast<std::size_t>(x +
                                                    z * TerrainGrid::stride)]) {
          previous.reset();
          continue;
        }
        const auto p = origin + Point3{step * static_cast<float>(x),
                                       patch.grid.vertex(x, z),
                                       step * static_cast<float>(z)};
        if (previous && frame_.camera.visible(p, step * 1.5f))
          line(*previous, p, color, edge ? 2.4f : lane % 5 ? 1.f : 1.6f);
        previous = p;
      }
    }
  if (frame_.width < 580)
    return;
  const float span = std::min(375.f, static_cast<float>(frame_.width) - 430);
  auto text =
      "World  " + std::to_string(target.x) + ", " + std::to_string(target.z);
  if (span >= 321)
    text += "    Â·    " + std::to_string(patch.covered.count()) + " / " +
            std::to_string(patch.covered.size()) + " samples";
  frame_.ui.box(260, 69, span, 31, theme::hud);
  frame_.ui.text(271, 76, 14, text, gold, span - 21);
}

render::Frame &View::frame(int width, int height, bool helpers) {
  if (!tile_ || *tile_ != ctl.tile ||
      revision_ != ctl.workspace.geometry_revision() || night_ != ctl.night)
    rebuild();
  if (width <= 0 || height <= 0)
    throw std::runtime_error("invalid drawable size");
  auto &f = frame_;
  f.draws.resize(scene_draws_);
  f.width = width;
  f.height = height;
  f.ui.items.clear();
  const auto &map = ctl.workspace.map();
  const auto index = ctl.workspace.index(ctl.tile);
  const float y = map.sample(index, ctl.focus.x, ctl.focus.z).elevation;
  const float p = pitch * rad, a = heading * rad;
  auto &cam = f.camera;
  cam.aspect = static_cast<float>(width) / static_cast<float>(height);
  cam.vertical_fov = 48;
  cam.forward = {std::cos(p) * std::sin(a), -std::sin(p),
                 std::cos(p) * std::cos(a)};
  cam.position =
      Point3{ctl.focus.x, y + .7f, ctl.focus.z} - cam.forward * distance;
  cam.far_plane = 800;
  if (!lamps_.empty()) {
    f.lights.resize(std::min<std::size_t>(20, lamps_.size()));
    std::partial_sort_copy(lamps_.begin(), lamps_.end(), f.lights.begin(),
                           f.lights.end(), [&](const auto &a, const auto &b) {
                             return length(a.position - cam.position) <
                                    length(b.position - cam.position);
                           });
  }
  if (helpers) {
    const auto &ground = *ground_;
    const auto vertex = [&](int x, int z) {
      return ground.vertices
          .at(static_cast<std::size_t>(z * TerrainGrid::stride + x))
          .position;
    };
    // Keep the editable boundary visible against the neighbouring scenery.
    for (int i = 0; i <= 60; i += grid ? 1 : 60)
      for (int j = 0; j < 60; ++j) {
        const auto c = i == 0 || i == 60
                           ? (grid ? teal : render::rgb(0x2ff0cd, .55f))
                           : render::rgb(0xffffff, i % 5 ? .13f : .33f);
        const auto thickness = grid && (i == 0 || i == 60) ? 2.f : 1.f;
        for (int k = 0; k < 2; ++k) {
          const auto b = k ? vertex(j, i) : vertex(i, j);
          if (!cam.visible(b, 9))
            continue;
          line(b, k ? vertex(j + 1, i) : vertex(i, j + 1), c, thickness);
        }
      }
  }
  if (helpers && ctl.projected) {
    if (const auto p = ctl.workspace.projection()) {
      try {
        projected_grid(*p);
      } catch (const std::runtime_error &e) {
        f.ui.text(260, 76, 14, e.what(), theme::warning,
                  std::max(120.f, float(width) - 430));
      }
    }
  }
  std::optional<Point3> selected;
  for (auto &target : targets_) {
    auto &draw = f.draws[target.draw];
    draw.world = target.transform;
    draw.tint = {1, 1, 1};
    if (!ctl.selected || *ctl.selected != target.pick.site)
      continue;
    const auto shift = preview_offset.value_or(Point3{});
    draw.world = Mat4::translation(shift) * target.transform;
    if (!helpers)
      continue;
    draw.tint = {.72f, 1.28f, 1.18f};
    selected = target.pick.position + shift;
  }
  if (selected) {
    circle({selected->x, selected->z}, 1.1f, teal);
    line(*selected, *selected + Point3{0, 3, 0}, teal, 2);
    line(*selected, *selected + Point3{2, 0, 0}, render::rgb(0xff8068), 2);
    line(*selected, *selected + Point3{0, 0, 2}, render::rgb(0x7cafff), 2);
  }
  return f;
}
} // namespace openbus::editor
