#include "pipelines.hpp"

#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
constexpr auto pi = std::numbers::pi_v<float>;
constexpr RasterState translucent{.blend = true, .depth_test = true};

enum SurfaceSlot : unsigned {
  Albedo,
  ShadowMap,
  Night,
  Light,
  Reflection,
  ReflectionMask,
  Alpha,
  Bump,
  Coverage,
  Detail,
  Ground,
  Light1,
  Light2,
  Light3,
  SurfaceSlots
};
using Surface = PacketTechnique<SurfaceParams, SurfaceSlots>;

// The same transform, addressing precedence and alpha convention apply to
// visible surfaces and their cutout silhouettes in the sun depth pass.
template <class Params>
OPENBUS_TRACE_LEAF Sampling addressing(const Packet &packet, Params &params) {
  const auto key = packet.sampler();
  if (key.mode == SamplerKey::Mode::Border) {
    params.use_border = true;
    for (std::size_t i = 0; i < key.rgba.size(); ++i)
      params.border[i] = key.rgba[i] / 255.f;
  }
  return key.mode == SamplerKey::Mode::Repeat ? Sampling::Repeat
                                              : Sampling::Edge;
}

class Renderer final : public Device {
  Context gpu;
  Images images;
  Fonts fonts;
  MirrorTargets mirror_targets;
  MirrorScheduler mirrors;
  Planner planner;
  std::unordered_map<const Mesh *, Geometry> geometry;
  const Mesh *active_mesh{};
  struct TextureLookup {
    const std::filesystem::path *path{};
    ITextureView *view{};
    unsigned mode{};
  };
  // Material paths are stable for the lifetime of the frame. A small
  // direct-mapped cache avoids path hashing and generated-image lookups
  // for repeated materials within one view, without retaining GPU objects.
  std::array<TextureLookup, 4096> texture_lookups{};
  struct MaterialLookup {
    const Material *material{};
    const MaterialBinding *binding{};
    std::uint64_t view{};
    bool lit{};
    SurfaceParams params{};
    Surface::Textures textures{};
  };
  // Shared immutable material arrays are common across repeated buildings,
  // spline segments and vehicles. Resolve their shader state once per view.
  std::array<MaterialLookup, 2048> material_lookups{};
  std::uint64_t material_view_id{};
  std::weak_ptr<const StarCatalog> star_owner;
  BufferHandle star_buffer, particle_buffer;
  std::vector<Sprite> sprites;
  TextureHandle sun_depth;
  Mat4 light_vp;
  Surface surface{gpu,
                  Pass::Surface,
                  {"albedo", "shadowMap", "nightMap", "lightMap", "reflectMap",
                   "reflectMask", "alphaMap", "bumpMap", "coverage",
                   "detailMap", "groundMap", "lightMap1", "lightMap2",
                   "lightMap3"}};
  PacketTechnique<ShadowParams, 3> shadow{
      gpu, Pass::Shadow, {"albedo", "alphaMap", "coverage"}};
  Technique<SkyParams, 5> sky{
      gpu,
      Pass::Sky,
      {"skyBase", "skyOverlay", "sunMap", "moonMap", "cloudMap"}};
  Technique<StarParams> stars{gpu, Pass::Stars};
  Technique<ParticleParams> particles{gpu, Pass::Particle};
  Technique<FlareParams> flares{gpu, Pass::Flare};
  Technique<WeatherParams, 1> weather{gpu, Pass::Weather, {"sprite"}};
  Technique<OverlayParams, 1> overlay{gpu, Pass::Overlay, {"image"}};
  int width{}, height{};
  bool frozen_valid = false, has_background = false;
  Stats frozen_stats;

public:
  Renderer(SDL_Window *window, ImageLoader load, bool vsync)
      : gpu(window, vsync), images(gpu, std::move(load)), fonts(gpu) {}

  Stats render(const Frame &f) override { return render_scene(f, false); }
  Stats render_frozen(const Frame &, bool reuse) override;
  Image capture() const override {
    if (!width || !height)
      throw std::logic_error("render a frame before capturing");
    return gpu.capture();
  }
  void present() override { gpu.present(); }
  std::string adapter() const override { return gpu.adapter(); }
  bool wait_idle() override {
    gpu.commands->WaitForIdle();
    return true;
  }
  std::unique_ptr<RenderTimer> timer() override { return gpu.timer(); }
  void enable_parallel_image_loading() override {
    images.parallel_loading = true;
  }
  void reset_cache() override;

private:
  void shadow_map(const Frame &, const Plan &);
  void background(const Frame &, const Camera &, int w, int h);
  void draw_world(const Frame &, const Camera &, const ViewPlan &);
  OPENBUS_TRACE_BOUNDARY std::size_t submit_world();
  void effects(const Frame &, const Camera &, const ViewPlan &);
  void interface(const Frame &);
  OPENBUS_TRACE_BOUNDARY void render_mirrors(const Frame &, const Plan &);
  OPENBUS_TRACE_BOUNDARY void render_primary(const Frame &, const ViewPlan &);
  Stats render_scene(const Frame &, bool cache);

  OPENBUS_TRACE_LEAF ITextureView *
  material_view(const Frame &f, const std::filesystem::path &path,
                Sampling sampling = Sampling::Repeat, bool linear = false) {
    const unsigned mode =
        static_cast<unsigned>(sampling) * 2 + unsigned(linear);
    const auto key = reinterpret_cast<std::uintptr_t>(&path) >> 3;
    auto &slot =
        texture_lookups[(key * 16777619u ^ mode) % texture_lookups.size()];
    if (slot.path == &path && slot.mode == mode)
      return slot.view;
    auto *view = images.view(f, path, sampling, linear);
    slot = {&path, view, mode};
    return view;
  }

  OPENBUS_TRACE_LEAF void vertices(IBuffer *stream) {
    constexpr Uint64 offset = 0;
    gpu.commands->SetVertexBuffers(0, 1, &stream, &offset, transition,
                                   SET_VERTEX_BUFFERS_FLAG_RESET);
  }
  OPENBUS_TRACE_LEAF void submit(const Packet &packet, Uint32 instances) {
    const auto &mesh = packet.draw->mesh;
    if (mesh.get() != active_mesh) {
      const auto [entry, fresh] = geometry.try_emplace(mesh.get(), gpu, mesh);
      const auto &buffers = entry->second;
      if (fresh)
        gpu.loading_heartbeat();
      vertices(buffers.vertices);
      gpu.commands->SetIndexBuffer(buffers.indices, 0, transition);
      active_mesh = mesh.get();
    }
    gpu.commands->DrawIndexed({packet.part->index_count, VT_UINT32,
                               DRAW_FLAG_VERIFY_ALL, instances,
                               packet.part->first_index});
  }
};

void Renderer::reset_cache() {
  frozen_valid = false;
  planner.reset();
  mirrors.reset();
  active_mesh = nullptr;
  geometry.clear();
  star_owner.reset();
  star_buffer.Release();
  surface.clear();
  shadow.clear();
  sky.clear();
  weather.clear();
  overlay.clear();
  images.clear();
  fonts.glyphs.clear();
  mirror_targets.depths.clear();
}

void Renderer::shadow_map(const Frame &f, const Plan &plan) {
  auto *z = sun_depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
  gpu.commands->SetRenderTargets(0, nullptr, z, transition);
  gpu.commands->ClearDepthStencil(z, CLEAR_DEPTH_FLAG, 1, 0, transition);
  shadow.begin(plan.casters.size());
  active_mesh = nullptr;
  auto *white = images.white.view(images.samplers);
  for (const auto &packet : plan.casters) {
    const auto &m = packet.material();
    ShadowParams params{};
    params.transform = light_vp * packet.draw->world;
    params.cutout = m.alpha_test;
    auto *base = white;
    auto *alpha = white;
    auto *mask = white;
    if (m.alpha_test) {
      const auto &b = packet.layers();
      const auto mode = addressing(packet, params);
      params.slide = {b.u_offset, b.v_offset};
      params.reverse_u = b.reverse_u;
      params.repeat_scale = b.texture_scale;
      params.opacity = m.diffuse[3];
      params.use_alpha_map = !b.transparency.empty();
      params.use_coverage = !b.coverage_mask.empty();
      base = images.view(f, m.texture, mode);
      if (params.use_alpha_map)
        alpha = images.view(f, b.transparency, mode, true);
      if (params.use_coverage)
        mask = images.view(f, b.coverage_mask, Sampling::Mask, true);
    }
    shadow.add(packet, params, {base, alpha, mask},
               {.depth_test = true, .depth_write = true});
  }
  shadow.draw(
      [this](const Packet &packet, Uint32 count) { submit(packet, count); });
}

void Renderer::background(const Frame &f, const Camera &camera, int w, int h) {
  const auto &e = f.environment;
  if (!e.sky_enabled)
    return;
  const bool visible_stars = e.stars && !e.stars->empty() && e.starlight > 0;
  if (visible_stars) {
    if (star_owner.lock() != e.stars) {
      star_buffer = buffer(gpu, "Star catalogue", BIND_VERTEX_BUFFER,
                           e.stars->size() * sizeof(Star), e.stars->data());
      star_owner = e.stars;
    }
    vertices(star_buffer);
    stars.begin();
    stars.apply({camera.projection(true) * camera.view() * e.equator_to_world,
                 {static_cast<float>(w), static_cast<float>(h)},
                 std::clamp(static_cast<float>(h) / 720.f, 1.f, 4.f)});
    gpu.commands->Draw(
        {4, DRAW_FLAG_VERIFY_ALL, static_cast<Uint32>(e.stars->size())});
  }
  const auto z = normalized(camera.forward, {0, 0, 1});
  const auto x = normalized(cross(camera.up, z), {1, 0, 0});
  const float scale = std::tan(camera.vertical_fov * pi / 360);
  SkyParams params{};
  params.moon_to_world = e.moon_to_world;
  params.forward = z;
  params.right = x * (scale * camera.aspect);
  params.up = cross(z, x) * scale;
  params.zenith = e.zenith;
  params.horizon = e.horizon;
  params.sunlight = e.light;
  params.sun = e.sun;
  params.overcast = e.cloud;
  params.seconds = e.seconds;
  params.blend = e.sky_blend;
  params.exposure = e.sky_exposure;
  params.moon = e.moon;
  params.moonlight = e.moonlight;
  params.starlight = visible_stars ? e.starlight : 0.f;
  params.has_sky = !e.sky_base.empty() && !e.sky_overlay.empty();
  params.has_sun = !e.sun_texture.empty();
  params.has_clouds = !e.cloud_texture.empty();
  params.solid_cloud = e.overcast_texture;
  if (params.has_clouds)
    params.cloud_origin = e.cloud_origin(camera.position);
  sky.begin();
  sky.apply(params,
            {images.view(f, e.sky_base), images.view(f, e.sky_overlay),
             images.view(f, e.sun_texture), images.view(f, e.moon_texture),
             images.view(f, e.cloud_texture)},
            {.blend = visible_stars});
  gpu.commands->Draw({3, DRAW_FLAG_VERIFY_ALL});
}

// Express positions relative to each camera before transforming local mesh
// vertices. World-space addition rounds away sub-millimetre dashboard layers
// at large map coordinates. Lighting and shadow lookup use the same origin.
Lighting lighting(const Frame &f, const Camera &camera, const Mat4 &light_vp) {
  Lighting view{};
  const auto &e = f.environment;
  auto orientation = camera.view();
  orientation.m[12] = orientation.m[13] = orientation.m[14] = 0;
  view.vp = camera.projection(true) * orientation;
  view.light_vp = light_vp * Mat4::translation(camera.position);
  view.sun = e.sun;
  view.sunlight = e.light;
  view.ambient = e.ambient;
  view.overhead = e.overhead;
  view.display_lighting = e.light_curves.has_value();
  view.horizon = e.horizon;
  view.fog = e.fog_density;
  view.lamp_position = e.lamp_position - camera.position;
  view.lamp_direction = e.lamp_direction;
  view.headlights = e.headlights;
  view.lamp_range = e.lamp_range;
  view.lamp_color = e.lamp_color;
  view.lamp_inner = e.lamp_inner;
  view.lamp_outer = e.lamp_outer;
  view.shadows = e.shadows;
  view.wet = std::max(e.rain, e.ground_wetness);
  const auto count = std::min(f.lights.size(), view.light_position.size());
  view.light_count = static_cast<Flag>(count);
  for (std::size_t i = 0; i < count; ++i) {
    const auto &light = f.lights[i];
    const auto [x, y, z] = light.position - camera.position;
    const auto [r, g, b] = light.color;
    view.light_position[i] = {x, y, z, light.radius};
    view.light_color[i] = {r, g, b, light.map_light ? 1.f : 0.f};
  }
  view.contact_count = static_cast<Flag>(f.contacts.size());
  for (std::size_t i = 0; i < f.contacts.size(); ++i) {
    const auto &contact = f.contacts[i];
    const auto [x, y, z] = contact.position - camera.position;
    const auto [a, b, c] = contact.forward;
    view.contact_center[i] = {x, y, z, contact.half_length};
    view.contact_shape[i] = {a, b, c, contact.half_width};
    auto square = [](float v) { return v * v; };
    view.contact_strength[i] = {contact.strength,
                                square(contact.half_width + .66f) +
                                    square(contact.half_length + .66f) + .5f,
                                0, 0};
  }
  return view;
}

void Renderer::draw_world(const Frame &f, const Camera &camera,
                          const ViewPlan &view) {
  if (view.passes.empty())
    return;
  texture_lookups.fill({});
  ++material_view_id;
  surface.begin(view.opaque.size() + view.transparent.size());
  surface.set_lighting(lighting(f, camera, light_vp));
  active_mesh = nullptr;
  const auto &e = f.environment;
  Surface::Textures defaults;
  defaults.fill(images.white.view(images.samplers));
  defaults[ShadowMap] = sun_depth->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
  const float glow = std::clamp(.38f - e.sun.y * 5, 0.f, 1.f);
  for (const auto &pass : view.passes) {
    for (const auto &packet : view.packets(pass)) {
      const Material &m = packet.material();
      const auto &b = packet.layers();
      const auto &draw = *packet.draw;
      const bool lit = packet.night_enabled(e);
      const auto key = (reinterpret_cast<std::uintptr_t>(&m) >> 3) * 16777619u ^
                       (reinterpret_cast<std::uintptr_t>(&b) >> 3) ^
                       unsigned(lit);
      auto &cached = material_lookups[key % material_lookups.size()];
      if (cached.view != material_view_id || cached.material != &m ||
          cached.binding != &b || cached.lit != lit) {
        cached.material = &m;
        cached.binding = &b;
        cached.view = material_view_id;
        cached.lit = lit;
        auto &params = cached.params;
        params = {};
        params.diffuse = m.diffuse;
        params.specular = m.specular;
        params.emissive = lit ? m.emissive + b.night_emission : m.emissive;
        params.power = m.power;
        params.two_sided = m.double_sided;
        params.cutout = m.alpha_test;
        params.slide = {b.u_offset, b.v_offset};
        params.repeats = {b.texture_scale, b.detail_scale};
        params.reflection = b.reflection;
        params.bump = b.bump;
        const auto mode = addressing(packet, params);
        auto &textures = cached.textures;
        textures = defaults;
        textures[Albedo] = material_view(f, m.texture, mode);
        auto &layers = params.layers;
        if (!m.texture.empty() && m.texture.native().front() == ':' &&
            m.texture.generic_string().starts_with(":mirror/"))
          layers |= 256;
        if (b.text_index >= 0)
          layers |= 512;
        if (b.reverse_u)
          layers |= 2048;
        if (lit && !b.night_map.empty()) {
          textures[Night] = material_view(f, b.night_map, mode);
          layers |= 1;
        }
        if (!b.light_map.empty() && b.light >= .5f) {
          textures[Light] = material_view(f, b.light_map, mode, true);
          layers |= 2;
        }
        for (unsigned i = 0; i < 3 && i < b.extra_light_maps.size(); ++i) {
          textures[Light1 + i] =
              material_view(f, b.extra_light_maps[i], mode, true);
          layers |= 4096 << i;
        }
        if (!b.environment.empty() && b.reflection > 0) {
          textures[Reflection] = material_view(f, b.environment, mode);
          layers |= 4;
          if (!b.environment_mask.empty()) {
            textures[ReflectionMask] =
                material_view(f, b.environment_mask, mode, true);
            layers |= 8;
          }
        }
        if (!b.transparency.empty()) {
          textures[Alpha] = material_view(f, b.transparency, mode, true);
          layers |= 16;
        }
        if (!b.bump_map.empty() && b.bump != 0) {
          textures[Bump] = material_view(f, b.bump_map, mode, true);
          layers |= 32;
        }
        if (!b.coverage_mask.empty()) {
          textures[Coverage] =
              material_view(f, b.coverage_mask, Sampling::Mask, true);
          layers |= 64;
        }
        if (!b.detail_map.empty()) {
          textures[Detail] = material_view(f, b.detail_map);
          layers |= 128;
        }
      }
      auto params = cached.params;
      auto textures = cached.textures;
      params.world = draw.world;
      params.world.m[12] -= camera.position.x;
      params.world.m[13] -= camera.position.y;
      params.world.m[14] -= camera.position.z;
      params.diffuse[0] *= draw.tint.x;
      params.diffuse[1] *= draw.tint.y;
      params.diffuse[2] *= draw.tint.z;
      params.receive_lamp = draw.receives_headlights;
      params.receive_map = draw.receives_map_light;
      params.ground = draw.ground;
      params.blending = pass.blend;
      if (const auto &map = draw.ground_light;
          map && draw.ground && draw.receives_map_light && glow > 0) {
        textures[Ground] = material_view(f, map->image, Sampling::Mask, true);
        params.ground_region = {map->origin.x - camera.position.x,
                                map->origin.z - camera.position.z,
                                1 / map->width, glow};
        params.layers |= 1024;
      }
      // Authored blend/depth changes do not permit regrouping packets.
      surface.add(packet, params, textures,
                  {pass.blend, b.depth_test, packet.depth_write(pass.blend),
                   !m.double_sided},
                  f.batch_opaque_scenery);
    }
  }
  const auto calls = submit_world();
  static const bool report = SDL_getenv("OPENBUS_VULKAN_STATS") != nullptr;
  if (report)
    std::fprintf(stderr, "Vulkan %s packets=%zu indexed_draws=%zu\n",
                 &camera == &f.camera ? "main" : "mirror",
                 view.opaque.size() + view.transparent.size(), calls);
}

std::size_t Renderer::submit_world() {
  return surface.draw(
      [this](const Packet &packet, Uint32 count) { submit(packet, count); });
}

void Renderer::effects(const Frame &f, const Camera &camera,
                       const ViewPlan &view) {
  const auto &e = f.environment;
  if (e.rain <= .001f && f.flares.empty() && view.particles.empty())
    return;
  const auto vp = camera.projection(true) * camera.view();
  const auto z = normalized(camera.forward, {0, 0, 1});
  const auto x = normalized(cross(camera.up, z), {1, 0, 0});
  const auto y = cross(z, x);
  if (!view.particles.empty()) {
    sprites.clear();
    sprites.reserve(view.particles.size());
    for (const auto *p : view.particles)
      sprites.push_back(
          {{p->position.x, p->position.y, p->position.z, p->radius},
           {p->color.x, p->color.y, p->color.z, p->opacity},
           p->rotation,
           p->aspect});
    const auto bytes = sprites.size() * sizeof(Sprite);
    if (!particle_buffer || particle_buffer->GetDesc().Size < bytes)
      particle_buffer =
          buffer(gpu, "Particle instances", BIND_VERTEX_BUFFER, bytes);
    write_buffer(gpu, particle_buffer, sprites.data(), bytes);
    vertices(particle_buffer);
    particles.begin();
    particles.apply({vp, camera.position, e.fog_density, x, y, e.horizon}, {},
                    translucent);
    gpu.commands->Draw(
        {4, DRAW_FLAG_VERIFY_ALL, static_cast<Uint32>(sprites.size())});
  }
  flares.begin();
  for (const auto &lamp : f.flares) {
    const auto v = camera.position - lamp.position;
    const float d = length(v);
    if (d < .02f || !camera.visible(lamp.position, lamp.size))
      continue;
    const auto toward = v / d;
    const float facing = dot(toward, lamp.direction);
    const float visibility =
        lamp.omni
            ? 1.f
            : std::clamp((facing - lamp.outer_cos) /
                             std::max(.01f, lamp.inner_cos - lamp.outer_cos),
                         0.f, 1.f);
    if (visibility <= 0)
      continue;
    const float haze = e.fog_density * d;
    const float attenuation = lamp.ignore_fog ? 1.f : std::exp(-haze * haze);
    const float glare = std::clamp(lamp.size, .02f, 3.5f);
    flares.apply({vp, lamp.position + toward * lamp.depth_offset, x * glare,
                  y * glare, lamp.color * (visibility * attenuation),
                  lamp.star},
                 {}, translucent);
    gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  }
  if (e.rain > .001f) {
    const float amount = std::clamp(e.rain, 0.f, 1.f);
    const float light =
        std::clamp(e.ambient.y * 2.1f + e.headlights * .26f, .15f, 1.f);
    weather.begin();
    weather.apply({vp, camera.position, e.seconds, e.vehicle_center, light,
                   e.vehicle_half_size, camera.aspect, e.vehicle_forward,
                   amount, e.wind, e.snow, !e.precipitation_texture.empty()},
                  {images.view(f, e.precipitation_texture)}, translucent);
    const auto count = static_cast<Uint32>(17000 * amount);
    gpu.commands->Draw(
        {4, DRAW_FLAG_VERIFY_ALL, e.snow ? count : std::min(count, 10000u)});
  }
}

void Renderer::interface(const Frame &f) {
  gpu.bind_primary(!has_background);
  overlay.begin();
  const Float2 viewport{static_cast<float>(width), static_cast<float>(height)};
  if (has_background) {
    // Rasterize world views with upward row coordinates so thin paint and
    // coplanar edges interpolate as in the reference. Resolve the rows once,
    // before UI, without filtering or a second display-space conversion.
    OverlayParams params{};
    params.u[0] = params.extent[0] = viewport[0];
    params.v[1] = params.extent[1] = viewport[1];
    params.viewport = viewport;
    params.mode = 3;
    overlay.apply(params, {gpu.world_view()});
    gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  }
  using Kind = Overlay::Kind;
  for (const auto &item : f.ui.items) {
    auto *image = images.white.view(images.samplers);
    int mode = 0;
    float x = item.x, y = item.y, ux = item.w, uy = 0, vx = 0, vy = item.h;
    float radius = 0;
    switch (item.kind) {
    case Kind::Box:
      radius =
          std::clamp(item.weight, 0.f, std::max(0.f, std::min(ux, vy) * .5f));
      break;
    case Kind::Line: {
      ux = item.w - x;
      uy = item.h - y;
      float l = std::hypot(ux, uy);
      if (l < .001f)
        continue;
      vx = -uy * item.weight / l;
      vy = ux * item.weight / l;
      x -= vx * .5f;
      y -= vy * .5f;
      break;
    }
    case Kind::Text: {
      if (item.text.empty())
        continue;
      auto &bitmap = fonts.get(item.text, item.h);
      mode = 1;
      image = bitmap.view(images.samplers, Sampling::Edge);
      ux = static_cast<float>(bitmap.image->GetDesc().Width);
      vy = static_cast<float>(bitmap.image->GetDesc().Height);
      if (item.w > 0 && ux > item.w) {
        const auto scale = item.w / ux;
        ux = item.w;
        y += vy * (1 - scale) * .5f;
        vy *= scale;
      }
      if (item.w > 0) {
        if (item.align == Overlay::Align::Center)
          x = std::floor(x + (item.w - ux) * .5f);
        if (item.align == Overlay::Align::Right)
          x += item.w - ux;
      }
      x = std::round(x);
      y = std::round(y);
      if (item.rotation != 0) {
        const float cosine = std::cos(item.rotation),
                    sine = std::sin(item.rotation);
        uy = ux * sine;
        vx = -vy * sine;
        ux *= cosine;
        const float old_height = vy;
        vy *= cosine;
        // Keep the aligned glyph centre fixed while rotating its basis.
        const float old_width = std::hypot(ux, uy);
        x += (old_width - ux - vx) * .5f;
        y += (old_height - uy - vy) * .5f;
      }
      break;
    }
    case Kind::Triangle:
      ux = item.w - x;
      uy = item.h - y;
      vx = item.third.x - x;
      vy = item.third.z - y;
      break;
    case Kind::Picture:
      mode = 2;
      image = images.view(f, item.texture);
      break;
    }
    overlay.apply({{x, y},
                   {ux, uy},
                   {vx, vy},
                   viewport,
                   item.color,
                   {ux, vy},
                   radius,
                   mode},
                  {image}, {.blend = true});
    gpu.commands->Draw(
        {item.kind == Kind::Triangle ? 3u : 4u, DRAW_FLAG_VERIFY_ALL});
  }
}

void Renderer::render_mirrors(const Frame &f, const Plan &plan) {
  for (std::size_t i = 0; i < f.mirrors.size(); ++i) {
    const auto &mirror = f.mirrors[i];
    if (!plan.mirrors[i].updated) {
      images.cache.at(mirror.texture).last = images.frame;
      continue;
    }
    // Rotate both axes to preserve winding. With upward rows the panel
    // already reads the reflected view in its authored orientation.
    Camera camera = mirror.camera;
    camera.up = -camera.up;
    mirror_targets.attach(images, mirror);
    background(f, camera, mirror.width, mirror.height);
    draw_world(f, camera, plan.mirrors[i]);
    effects(f, camera, plan.mirrors[i]);
  }
}

void Renderer::render_primary(const Frame &f, const ViewPlan &view) {
  gpu.bind_world(images.samplers.get(Sampling::Edge, false));
  background(f, f.camera, width, height);
  draw_world(f, f.camera, view);
  effects(f, f.camera, view);
}

Stats Renderer::render_scene(const Frame &f, bool cache) {
  frozen_valid = false;
  const auto &plan = planner.prepare(f, mirrors.select(f));
  gpu.begin(f.width, f.height);
  width = f.width;
  height = f.height;
  surface.sweep();
  shadow.sweep();
  sky.sweep();
  weather.sweep();
  overlay.sweep();
  std::erase_if(geometry,
                [](const auto &item) { return item.second.owner.expired(); });
  images.set_mipmaps(f.mipmaps);
  images.sweep();
  fonts.sweep();
  images.prefetch(f, plan);
  Stats stats = plan.stats();
  const bool overlay_only =
      !f.environment.sky_enabled && !f.environment.shadows &&
      f.environment.rain <= .001f && f.draws.empty() && f.mirrors.empty() &&
      f.flares.empty() && f.particles.empty();
  has_background = !overlay_only;
  if (has_background) {
    if (!sun_depth) {
      sun_depth = gpu.attachment("Sun depth", shadow_extent, shadow_extent,
                                 gpu.depth_format,
                                 BIND_SHADER_RESOURCE | BIND_DEPTH_STENCIL);
      sun_depth->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
          ->SetSampler(images.samplers.comparison);
    }
    light_vp = sun_matrix(f, true);
    if (f.environment.shadows)
      shadow_map(f, plan);
    if (!f.mirrors.empty())
      render_mirrors(f, plan);
    render_primary(f, plan.main);
  }
  interface(f);
  frozen_valid = cache;
  stats.resident_meshes = geometry.size();
  stats.textures = images.size();
  stats.missing_textures = images.errors;
  return stats;
}

Stats Renderer::render_frozen(const Frame &f, bool reuse) {
  if (!reuse || !frozen_valid || width != f.width || height != f.height) {
    frozen_stats = render_scene(f, true);
  } else {
    fonts.sweep();
    overlay.sweep();
    interface(f);
  }
  return frozen_stats;
}
} // namespace
} // namespace openbus::render::diligent

namespace openbus::render {
Backend desktop_backend() {
  const std::string_view driver = SDL_GetCurrentVideoDriver();
  const auto flags =
      driver == "offscreen" || driver == "dummy" ? 0 : SDL_WINDOW_VULKAN;
  return {"Diligent", flags,
          [](SDL_Window *window, ImageLoader loader,
             bool vsync) -> std::unique_ptr<Device> {
            return std::make_unique<diligent::Renderer>(
                window, std::move(loader), vsync);
          }};
}
} // namespace openbus::render
