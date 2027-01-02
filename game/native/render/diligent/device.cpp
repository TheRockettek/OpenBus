#include "dlss.hpp"
#include "fsr3.hpp"
#include "indirect.hpp"
#include "log.hpp"
#include "motion.hpp"
#include "platform/frame_thread.hpp"
#include "smaa.hpp"
#include "xess.hpp"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <semaphore>
#include <stdexcept>
#include <thread>
#include <utility>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
constexpr auto pi = std::numbers::pi_v<float>;
constexpr RasterState translucent{.blend = true, .depth_test = true};

using Surface = PacketTechnique<SurfaceParams, SurfaceSlots>;

// The worker sees only the immutable world. The calling thread owns all
// device state and may still append interface images before validation.
struct WorldWorker {
  std::binary_semaphore start{0};
  enum Stage : unsigned {
    Preparing = 0,
    Shadows = 1,
    Mirrors = 2,
    Complete = 4
  };
  std::atomic<unsigned> stage{Complete};
  std::optional<std::span<const Packet>> casters;
  std::span<const ViewPlan> reflections;
  const Frame *frame{};
  std::span<const std::uint8_t> mirrors;
  const Plan *result{};
  std::exception_ptr failure;
  std::jthread thread;

  // The two workers can finish in either order. A failed plan always signals
  // Complete, even if one of the earlier ranges could not be published.
  void publish(Stage range) noexcept {
    stage.fetch_or(range, std::memory_order_release);
    stage.notify_one();
  }
  unsigned wait_for(unsigned ranges) const noexcept {
    unsigned state = stage.load(std::memory_order_acquire);
    while (!(state & (ranges | Complete))) {
      stage.wait(state, std::memory_order_acquire);
      state = stage.load(std::memory_order_acquire);
    }
    return state;
  }

  explicit WorldWorker(Planner &planner)
      : thread([this, &planner] {
          platform::FrameThread placement;
          for (;;) {
            start.acquire();
            if (!frame)
              return;
            try {
              result = &planner.prepare_world(
                  *frame, mirrors,
                  [this](auto packets) {
                    if (frame->environment.shadows) {
                      casters = packets;
                      publish(Shadows);
                    }
                  },
                  [this](auto views) {
                    reflections = views;
                    publish(Mirrors);
                  });
            } catch (...) {
              failure = std::current_exception();
            }
            stage.store(Complete, std::memory_order_release);
            stage.notify_one();
          }
        }) {}
  ~WorldWorker() {
    if (frame)
      wait_for_world();
    start.release();
    thread.join();
  }
  void begin(const Frame &f, std::span<const std::uint8_t> updates) {
    frame = &f;
    mirrors = updates;
    failure = {};
    casters.reset();
    reflections = {};
    stage.store(Preparing, std::memory_order_relaxed);
    start.release();
  }
  OPENBUS_TRACE_BOUNDARY auto wait_for_casters() const noexcept {
    wait_for(Shadows);
    return casters;
  }
  OPENBUS_TRACE_BOUNDARY std::span<const ViewPlan>
  wait_for_mirrors() const noexcept {
    return (wait_for(Mirrors) & Mirrors) ? reflections
                                         : std::span<const ViewPlan>{};
  }
  OPENBUS_TRACE_BOUNDARY void wait_for_world() noexcept {
    wait_for(Complete);
    frame = nullptr;
  }
};

// Retain installed shader inputs by section for the lifetime
// of the immutable prefix. Images invalidates the borrowed sampler views
// before a file can leave the resident cache or change its mip filtering.
struct RetainedSurfaces {
  struct Files {
    std::array<Texture *, SurfaceSlots> data{};
    unsigned count{};
    bool stable{};
  };
  struct Layered {
    SurfaceParams params;
    Surface::Textures textures;
    Files files;
  };
  std::shared_ptr<const Frame::StaticPrefix> prefix;
  std::uint64_t generation{};
  bool ground_maps{}, gpu_bounds{};
  std::vector<SurfaceLookup> lookup;
  std::vector<SurfaceEntry> entries;
  std::vector<Layered> layered;
  std::vector<SurfaceParams> direct;
  Uint32 singles{};

  void begin(const Frame &f, const Images &images,
             Indirect<SurfaceParams> *indirect) {
    const auto &stamp = f.static_prefix;
    if (!stamp || stamp->owner != &f || stamp->data != f.draws.data() ||
        stamp->count > f.draws.size() || !images.stable_files(f) ||
        std::ranges::any_of(f.mirrors, [](const auto &mirror) {
          return mirror.texture.empty() ||
                 mirror.texture.native().front() != ':';
        })) {
      if (prefix && indirect)
        indirect->reset_prefix(0);
      prefix.reset();
      return;
    }
    const bool ground = .38f - f.environment.sun.y * 5 > 0;
    if (prefix == stamp && generation == images.file_generation &&
        ground_maps == ground && gpu_bounds == f.gpu_commands)
      return;
    prefix.reset();
    entries.clear();
    layered.clear();
    singles = 0;
    direct.clear();
    // Bound lookup memory across the complete static scene. The planner
    // numbers sections before visibility tests, ordering and merging.
    constexpr std::size_t limit = 1u << OPENBUS_PACKET_BITS;
    std::size_t count = 0;
    for (std::size_t i = 0; i < stamp->count; ++i) {
      count += std::min(limit - count, f.draws[i].mesh->parts.size());
    }
    lookup.assign(count, {});
    if (indirect)
      indirect->reset_prefix(count);
    generation = images.file_generation;
    ground_maps = ground;
    gpu_bounds = f.gpu_commands;
    prefix = stamp;
  }

  OPENBUS_TRACE_LEAF SurfaceLookup *slot(const Packet &packet) {
    return prefix && packet.static_part < lookup.size()
               ? &lookup[packet.static_part]
               : nullptr;
  }
};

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
  std::unique_ptr<WorldWorker> worker;
  RetainedSurfaces retained;
  std::unordered_map<const Mesh *, Geometry> geometry;
  MeshArena arena{gpu};
  std::unique_ptr<Indirect<SurfaceParams>> indirect;
  std::unique_ptr<Indirect<ShadowParams>> indirect_shadow;
  const Mesh *active_mesh{};
  struct TextureLookup {
    const std::filesystem::path *path{};
    ITextureView *view{};
    unsigned mode{};
    std::uint32_t pass{};
    Texture *texture{};
  };
  // Material paths are stable for the lifetime of the frame. A small
  // direct-mapped cache avoids path hashing and generated-image lookups
  // for repeated materials within one view, without retaining GPU objects.
  std::array<TextureLookup, 4096> texture_lookups{};
  std::uint32_t texture_pass{};
  void begin_textures() {
    if (!++texture_pass) {
      texture_lookups.fill({});
      ++texture_pass;
    }
  }
  struct MaterialLookup {
    const Material *material{};
    const MaterialBinding *binding{};
    std::uint64_t view{};
    bool lit{};
    SurfaceParams params{};
    Surface::Textures textures{};
    RetainedSurfaces::Files files;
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
  float cascade_scale = 0;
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
  std::unique_ptr<Technique<OverlayParams, 2>> enhanced_overlay;
  struct OverlayRun {
    ITextureView *image;
    Uint32 vertices, first, count;
    bool blend;
  };
  std::vector<OverlayRun> overlay_runs;
  std::vector<OverlayParams> overlay_instances;
  BufferHandle overlay_buffer;
  std::unique_ptr<Technique<std::array<int, 4>, 1>> fsr;
  TextureHandle fsr_intermediate, panini_fsr_output;
  MotionHistory motion_history;
  std::unique_ptr<PacketTechnique<MotionParams, 3>> motion;
  TextureHandle motion_field, motion_depth;
  bool frozen_motion = false;
  int frozen_generation{}, selected_generation{}, frozen_temporal{},
      selected_temporal{};
  std::unique_ptr<Dlss> dlss;
  std::unique_ptr<Fsr3> fsr3, frame_generator;
  TextureHandle generation_hudless, generation_output, generation_composite,
      real_composite;
  bool generation_active{}, generation_pending{}, generation_warning{};
  std::unique_ptr<Xess> xess;
  std::unique_ptr<Technique<std::array<int, 4>, 3>> temporal_inputs;
  std::array<TextureHandle, 5> temporal_textures;
  TextureHandle temporal_output, pre_effects_color;
  Float2 jitter{}, jitter_ndc{};
  std::uint32_t jitter_index{};
  bool temporal_active{}, temporal_ready{}, temporal_reset{};
  bool temporal_warning{};
  // Debug windows are optional. Defer their shader modules and streams
  // until the first frame with indexed UI geometry.
  struct UiResources {
    Technique<std::array<float, 4>, 1> technique;
    BufferHandle vertices, indices;
    std::map<const Image *, Texture> atlases;
    explicit UiResources(const Context &context)
        : technique(context, Pass::UiMesh, {"image"}) {}
  };
  std::unique_ptr<UiResources> ui_mesh;
  int width{}, height{};
  int frozen_scale = 100, frozen_anisotropy = 8;
  bool frozen_supersampling = false, frozen_mipmaps = true;
  bool frozen_valid = false, has_background = false;
  bool enhancement_warning = false;
  bool hdr_world = false, native_post = false, native_taa = false,
       smaa_active = false, depth_only = false;
  std::unique_ptr<Smaa> smaa;
  std::unique_ptr<Technique<std::array<Color, 15>, 4>> post;
  std::unique_ptr<Technique<Color, 2>> meter;
  std::array<TextureHandle, 2> post_images, meter_images;
  unsigned post_index = 0, meter_index = 0;
  bool post_valid = false, meter_valid = false;
  GraphicsEffects previous_effects;
  Float2 previous_jitter{};
  std::chrono::steady_clock::time_point meter_time{};
  GraphicsEffects frozen_effects;
  Stats frozen_stats;

public:
  Renderer(SDL_Window *window, ImageLoader load, bool vsync)
      : gpu(window, vsync), images(gpu, std::move(load)), fonts(gpu) {
    const auto *mode = SDL_getenv("OPENBUS_VULKAN_INDIRECT");
    if ((!mode || std::string_view(mode) != "0") && gpu.supports_indirect()) {
      indirect = std::make_unique<Indirect<SurfaceParams>>(gpu, arena);
      indirect_shadow = std::make_unique<Indirect<ShadowParams>>(gpu, arena);
    }
    if (SDL_getenv("OPENBUS_VULKAN_STATS"))
      std::fprintf(stderr, "Vulkan submission=%s\n",
                   indirect ? "indirect" : "direct");
  }

  Stats render(const Frame &f) override { return render_scene(f, false); }
  std::size_t geometry_storage_bytes() const override {
    auto bytes = arena.storage_bytes();
    for (const auto &[mesh, buffers] : geometry) {
      (void)mesh;
      bytes += static_cast<std::size_t>(buffers.vertices->GetDesc().Size) +
               static_cast<std::size_t>(buffers.indices->GetDesc().Size);
    }
    return bytes;
  }
  Stats render_frozen(const Frame &, bool reuse) override;
  Image capture_offscreen(const Frame &f) override {
    render_scene(f, false, true);
    auto image = gpu.capture();
    gpu.commands->FinishFrame();
    return image;
  }
  Image capture() const override {
    if (!width || !height)
      throw std::logic_error("render a frame before capturing");
    return gpu.capture();
  }
  void set_vsync(bool enabled) override { gpu.set_vsync(enabled); }
  void present() override {
    if (generation_pending)
      gpu.present_pair(generation_composite, real_composite);
    else
      gpu.present();
    generation_pending = false;
  }
  std::string adapter() const override { return gpu.adapter(); }
  bool wait_idle() override {
    gpu.commands->WaitForIdle();
    return true;
  }
  std::unique_ptr<RenderTimer> timer() override { return gpu.timer(); }
  void enable_parallel_image_loading() override {
    images.parallel_loading = true;
  }
  void set_image_read_ahead(ImageLoader loader) override {
    images.set_read_ahead(std::move(loader));
  }
  void set_image_residency(ImageResidency notify) override {
    images.residency = std::move(notify);
  }
  void reset_cache() override;

private:
  bool start_preparation(const Frame &f) override {
    if (worker && worker->frame)
      throw std::logic_error("World preparation already in progress");
    if (f.draws.size() < 1200 || std::thread::hardware_concurrency() < 4 ||
        f.width < 1 || f.height < 1)
      return false;
    if (!worker)
      try {
        worker = std::make_unique<WorldWorker>(planner);
      } catch (const std::system_error &) {
        return false;
      }
    worker->begin(f, mirrors.select(f));
    return true;
  }
  void cancel_preparation() noexcept override {
    if (worker && worker->frame) {
      worker->wait_for_world();
      // A cancelled view has no new color target to reuse.
      mirrors.reset();
    }
  }
  OPENBUS_TRACE_BOUNDARY void shadow_map(const Frame &,
                                         std::span<const Packet>);
  void shadow_casters(const Frame &, std::span<const Packet>, const Mat4 &);
  void background(const Frame &, const Camera &, int w, int h);
  void draw_world(const Frame &, const Camera &, const ViewPlan &);
  OPENBUS_TRACE_BOUNDARY std::size_t submit_world();
  void effects(const Frame &, const Camera &, const ViewPlan &);
  OPENBUS_TRACE_BOUNDARY void
  interface(const Frame &, ITextureView *target = nullptr,
            ITextureView *background_override = nullptr,
            bool include_ui = true);
  void generate_frame(const Frame &);
  void upscale_world(ITextureView *target = nullptr);
  void render_motion(const Frame &, const ViewPlan &, int w, int h);
  void resolve_temporal(int w, int h, const Camera &camera);
  void resolve_post(const Frame &, int w, int h);
  void meter_exposure(const Frame &);
  void indexed_ui(const Frame &);
  OPENBUS_TRACE_BOUNDARY void render_mirrors(const Frame &,
                                             std::span<const ViewPlan>);
  OPENBUS_TRACE_BOUNDARY void render_primary(const Frame &, const ViewPlan &);
  Stats render_scene(const Frame &, bool cache, bool offscreen = false);

  OPENBUS_TRACE_LEAF ITextureView *
  material_view(const Frame &f, const std::filesystem::path &path,
                Sampling sampling = Sampling::Repeat, bool linear = false,
                Texture **color = nullptr) {
    const unsigned mode =
        static_cast<unsigned>(sampling) * 2 + unsigned(linear);
    const auto key = reinterpret_cast<std::uintptr_t>(&path) >> 3;
    auto &slot =
        texture_lookups[(key * 16777619u ^ mode) % texture_lookups.size()];
    if (slot.pass != texture_pass || slot.path != &path || slot.mode != mode) {
      auto &texture = images.get(f, path, linear);
      slot = {&path, texture.view(images.samplers, sampling), mode,
              texture_pass, &texture};
    }
    if (color)
      *color = slot.texture;
    return slot.view;
  }

  OPENBUS_TRACE_LEAF void vertices(IBuffer *stream) {
    constexpr Uint64 offset = 0;
    gpu.commands->SetVertexBuffers(0, 1, &stream, &offset, transition,
                                   SET_VERTEX_BUFFERS_FLAG_RESET);
  }
  OPENBUS_TRACE_LEAF void submit(const Packet &packet, Uint32 instances) {
    const auto &mesh = packet.geometry();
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
  cancel_preparation();
  frozen_valid = false;
  planner.reset();
  retained = {};
  mirrors.reset();
  active_mesh = nullptr;
  geometry.clear();
  arena.clear();
  if (indirect) {
    indirect->clear();
    indirect_shadow->clear();
  }
  star_owner.reset();
  star_buffer.Release();
  surface.clear();
  shadow.clear();
  sky.clear();
  weather.clear();
  overlay.clear();
  enhanced_overlay.reset();
  fsr.reset();
  fsr_intermediate.Release();
  panini_fsr_output.Release();
  motion_history.reset();
  post.reset();
  meter.reset();
  smaa.reset();
  post_images = {};
  meter_images = {};
  post_valid = meter_valid = false;
  dlss.reset();
  fsr3.reset();
  xess.reset();
  frame_generator.reset();
  generation_hudless.Release();
  generation_output.Release();
  generation_composite.Release();
  real_composite.Release();
  generation_active = generation_pending = generation_warning = false;
  selected_generation = 0;
  selected_temporal = 0;
  temporal_warning = false;
  temporal_inputs.reset();
  temporal_textures = {};
  temporal_output.Release();
  pre_effects_color.Release();
  temporal_active = temporal_ready = false;
  jitter_index = 0;
  motion.reset();
  motion_field.Release();
  motion_depth.Release();
  ui_mesh.reset();
  images.clear();
  fonts.glyphs.clear();
  mirror_targets.depths.clear();
}

void Renderer::shadow_map(const Frame &f, std::span<const Packet> casters) {
  auto *z = sun_depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
  gpu.commands->SetRenderTargets(0, nullptr, z, transition);
  gpu.commands->ClearDepthStencil(z, CLEAR_DEPTH_FLAG, 1, 0, transition);
  if (cascade_scale > 0) {
    Viewport tile{0.f, 0.f, static_cast<float>(shadow_extent),
                  static_cast<float>(shadow_extent)};
    gpu.commands->SetViewports(1, &tile, 2 * shadow_extent, shadow_extent);
    shadow_casters(f, casters, light_vp);
    tile.TopLeftX = shadow_extent;
    gpu.commands->SetViewports(1, &tile, 2 * shadow_extent, shadow_extent);
    shadow_casters(f, casters,
                   Mat4::scale({cascade_scale, cascade_scale, 1}) * light_vp);
  } else
    shadow_casters(f, casters, light_vp);
}

void Renderer::shadow_casters(const Frame &f, std::span<const Packet> casters,
                              const Mat4 &projection) {
  begin_textures();
  active_mesh = nullptr;
  auto *white = images.white.view(images.samplers);
  if (indirect_shadow)
    indirect_shadow->begin(casters.size(), white);
  else
    shadow.begin(casters.size());
  for (const auto &packet : casters) {
    const auto &m = packet.material();
    if (indirect_shadow && !m.alpha_test) {
      indirect_shadow->add_solid_caster(packet, projection);
      continue;
    }
    ShadowParams params{};
    params.transform = projection * packet.draw->world;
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
      base = material_view(f, m.texture, mode);
      if (params.use_alpha_map)
        alpha = material_view(f, b.transparency, mode, true);
      if (params.use_coverage)
        mask = material_view(f, b.coverage_mask, Sampling::Mask, true);
    }
    constexpr RasterState raster{.depth_test = true, .depth_write = true};
    if (indirect_shadow)
      indirect_shadow->add(packet, params, {base, alpha, mask}, raster);
    else
      shadow.add(packet, params, {base, alpha, mask}, raster);
  }
  if (indirect_shadow)
    indirect_shadow->draw();
  else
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
  params.forward =
      z - params.right * camera.shift_x - params.up * camera.shift_y;
  params.cloud_opacity = e.cloud_opacity;
  params.cloud_scale = e.cloud_scale;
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
  params.scattering = f.effects.scattering;
  if (params.has_clouds)
    params.cloud_origin = e.cloud_origin(camera.position);
  sky.enhancement(f.effects.scattering > 0);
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
  view.camera_origin = camera.position;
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
  view.enhancement = {f.effects.wetness, f.effects.scattering,
                      f.effects.height_fog,
                      std::max(1.f, f.effects.fog_height)};
  view.fog_ground =
      e.vehicle_center.y - e.vehicle_half_size.y - camera.position.y;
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
  begin_textures();
  const bool instance = f.batch_opaque_scenery || f.ordered_instances;
  ++material_view_id;
  const auto count = view.opaque.size() + view.transparent.size();
  auto lights = lighting(f, camera, light_vp);
  lights.cascade_scale = cascade_scale;
  if (&camera == &f.camera && (temporal_active || native_taa))
    lights.vp =
        Mat4::translation({jitter_ndc[0], jitter_ndc[1], 0}) * lights.vp;
  active_mesh = nullptr;
  const auto &e = f.environment;
  Surface::Textures defaults;
  defaults.fill(images.white.view(images.samplers));
  defaults[ShadowMap] = sun_depth->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
  const bool enhanced = cascade_scale > 0 || f.effects.wetness > 0 ||
                        f.effects.scattering > 0 || f.effects.height_fog > 0;
  if (indirect) {
    indirect->compute = f.gpu_commands;
    indirect->persistent = f.persistent_commands;
    indirect->primary = &camera == &f.camera;
    indirect->enhancement(enhanced);
    indirect->begin(count, defaults[Albedo], defaults[ShadowMap], &lights);
  } else {
    surface.enhancement(enhanced);
    surface.begin(count);
    surface.set_lighting(lights);
  }
  const float glow = std::clamp(.38f - e.sun.y * 5, 0.f, 1.f);
  std::size_t reused = 0;
  auto single = defaults;
  for (const auto &pass : view.passes) {
    const auto packets = view.packets(pass);
    for (std::size_t i = 0; i < packets.size(); ++i) {
      const auto &packet = packets[i];
      auto *slot = retained.slot(packet);
      const bool fading = packet.size_fade < 1.f;
      const bool dynamic_coverage = indirect && fading;
      const auto id =
          slot ? slot->select(slot->variable && packet.night_enabled(e),
                              dynamic_coverage)
               : 0;
      if (id) {
        const auto &entry = retained.entries[id - 1];
        if (!entry.texture) {
          const auto &layers = retained.layered[entry.record];
          for (unsigned i = 0; i < layers.files.count; ++i)
            layers.files.data[i]->last = images.frame;
          if (fading) {
            auto params = layers.params;
            params.size_fade = packet.size_fade;
            indirect->add(packet, params, layers.textures, entry.raster,
                          instance);
          } else {
            indirect->add(packet, layers.params, layers.textures, entry.raster,
                          instance);
          }
        } else if (indirect) {
          if (packets.size() - i >= indirect->min_block) {
            if (const auto n = indirect->add_block(
                    packets.subspan(i), entry, retained.lookup,
                    retained.entries, instance, images.frame, e)) {
              i += n - 1;
              reused += n;
              continue;
            }
          }
          entry.texture->last = images.frame;
          indirect->add_retained(packet, entry.record, entry.albedo,
                                 entry.raster, instance, entry.geometry);
        } else {
          entry.texture->last = images.frame;
          single[Albedo] = entry.albedo;
          auto params = retained.direct[entry.record];
          params.size_fade = packet.size_fade;
          params.world.m[12] -= camera.position.x;
          params.world.m[13] -= camera.position.y;
          params.world.m[14] -= camera.position.z;
          surface.add(packet, params, single, entry.raster, instance);
        }
        ++reused;
        continue;
      }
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
        auto &files = cached.files;
        files.count = 0;
        files.stable = true;
        const auto bind = [&](unsigned index, const auto &path,
                              Sampling sampling, bool linear = false) {
          Texture *texture;
          textures[index] = material_view(f, path, sampling, linear, &texture);
          files.data[files.count++] = texture;
          if (!path.empty() && (path.native().front() == ':' || !texture->file))
            files.stable = false;
        };
        bind(Albedo, m.texture, mode);
        auto &layers = params.layers;
        if (!m.texture.empty() && m.texture.native().front() == ':' &&
            m.texture.generic_string().starts_with(":mirror/"))
          layers |= 256;
        if (b.text_index >= 0)
          layers |= 512;
        if (b.reverse_u)
          layers |= 2048;
        if (lit && !b.night_map.empty()) {
          bind(Night, b.night_map, mode);
          layers |= 1;
        }
        if (!b.light_map.empty() && b.light >= .5f) {
          bind(Light, b.light_map, mode, true);
          layers |= 2;
        }
        for (unsigned i = 0; i < 3 && i < b.extra_light_maps.size(); ++i) {
          bind(Light1 + i, b.extra_light_maps[i], mode, true);
          layers |= 4096 << i;
        }
        if (!b.environment.empty() && b.reflection > 0) {
          bind(Reflection, b.environment, mode);
          layers |= 4;
          if (!b.environment_mask.empty()) {
            bind(ReflectionMask, b.environment_mask, mode, true);
            layers |= 8;
          }
        }
        if (!b.transparency.empty()) {
          bind(Alpha, b.transparency, mode, true);
          layers |= 16;
        }
        if (!b.bump_map.empty() && b.bump != 0) {
          bind(Bump, b.bump_map, mode, true);
          layers |= 32;
        }
        if (!b.coverage_mask.empty()) {
          bind(Coverage, b.coverage_mask, Sampling::Mask, true);
          layers |= 64;
        }
        if (!b.detail_map.empty()) {
          bind(Detail, b.detail_map, Sampling::Repeat);
          layers |= 128;
        }
      }
      auto params = cached.params;
      auto textures = cached.textures;
      params.size_fade = packet.size_fade;
      params.world = draw.world;
      params.diffuse[0] *= draw.tint.x;
      params.diffuse[1] *= draw.tint.y;
      params.diffuse[2] *= draw.tint.z;
      params.receive_lamp = draw.receives_headlights;
      params.receive_map = draw.receives_map_light;
      params.ground = draw.ground;
      // The road vehicle environment texture should contribute a subtle gloss.
      // Keep the authored reflection equation for scenery and other surfaces.
      if ((params.layers & 4) && (draw.source.layer == Layer::Cars ||
                                  draw.source.layer == Layer::Parked ||
                                  draw.source.layer == Layer::Services ||
                                  draw.source.layer == Layer::Player))
        params.layers |= 32768;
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
      const RasterState raster{pass.blend, b.depth_test,
                               packet.depth_write(pass.blend), !m.double_sided};
      if (slot && cached.files.stable && !(params.layers & 1024)) {
        slot->variable =
            !b.night_active && (!b.night_map.empty() ||
                                dot(b.night_emission, b.night_emission) != 0);
        if (!dynamic_coverage && (params.layers & ~2048) == 0 &&
            (!indirect || indirect->retain(params, packet))) {
          const auto record = retained.singles++;
          retained.entries.push_back(
              {cached.files.data[0], textures[Albedo], raster, record});
          slot->select(lit, dynamic_coverage) =
              static_cast<Uint32>(retained.entries.size());
          if (indirect) {
            auto &range = retained.entries.back().geometry;
            range = arena.resolve(packet.geometry());
            indirect->add_retained(packet, record, textures[Albedo], raster,
                                   instance, range);
            continue;
          }
          retained.direct.push_back(params);
        } else if (indirect) {
          // A table can change the indices of secondary maps every view.
          // Reuse resolved files and parameters, then encode current slots.
          const auto index = static_cast<Uint32>(retained.layered.size());
          retained.layered.push_back({params, textures, cached.files});
          retained.entries.push_back({nullptr, nullptr, raster, index});
          // A fade record keeps the resolved files but supplies current
          // coverage at every submission, independently of the full record.
          slot->select(lit, dynamic_coverage) =
              static_cast<Uint32>(retained.entries.size());
        }
      }
      if (indirect)
        indirect->add(packet, params, textures, raster, instance);
      else {
        params.world.m[12] -= camera.position.x;
        params.world.m[13] -= camera.position.y;
        params.world.m[14] -= camera.position.z;
        surface.add(packet, params, textures, raster, instance);
      }
    }
  }
  const auto calls = submit_world();
  static const bool report = SDL_getenv("OPENBUS_VULKAN_STATS") != nullptr;
  if (report) {
    // Keep diagnostic walks outside the ordinary packet submission loop.
    std::size_t fixed = 0, animated = 0, depth = 0, cull = 0, blend = 0;
    std::size_t initial = 0, ranges = 0, long_run = 0, run = 0, n = 0,
                stable = 0;
    std::size_t limited = 0;
    std::optional<RasterState> prior;
    for (const auto &pass : view.passes) {
      for (const auto &packet : view.packets(pass)) {
        const auto &draw = *packet.draw;
        auto *slot = retained.slot(packet);
        const auto id =
            slot ? slot->select(slot->variable && packet.night_enabled(e),
                                indirect && packet.size_fade < 1.f)
                 : 0;
        if (id && retained.entries[id - 1].texture) {
          if (!run)
            ++ranges;
          ++run;
          ++stable;
          long_run = std::max(long_run, run);
          if (initial == n)
            ++initial;
        } else
          run = 0;
        ++n;
        if (retained.prefix &&
            &draw - f.draws.data() <
                static_cast<std::ptrdiff_t>(retained.prefix->count)) {
          ++fixed;
          limited += !slot;
        } else if (draw.source.layer == Layer::Roads ||
                   draw.source.layer == Layer::Scenery)
          ++animated;
        const RasterState next{pass.blend, packet.layers().depth_test,
                               packet.depth_write(pass.blend),
                               !packet.material().double_sided};
        if (prior) {
          depth += prior->depth_write != next.depth_write ||
                   prior->depth_test != next.depth_test;
          cull += prior->cull != next.cull;
          blend += prior->blend != next.blend;
        }
        prior = next;
      }
    }
    std::fprintf(stderr,
                 "Vulkan %s packets=%zu indexed_draws=%zu submissions=%zu "
                 "retained=%zu table_hits=%zu"
                 " fixed=%zu animated=%zu depth_changes=%zu cull_changes=%zu "
                 "blend_changes=%zu"
                 " singles=%zu first=%zu runs=%zu longest=%zu"
                 " limited=%zu occluded=%zu repeated=%zu gpu_draws=%zu "
                 "resident_draws=%zu"
                 " candidates=%zu groups=%zu partitions=%zu"
                 " visibility_reused=%d order_reused=%d packets_copied=%d\n",
                 &camera == &f.camera ? "main" : "mirror", count, calls,
                 indirect ? indirect->submissions() : calls, reused,
                 indirect ? indirect->table_hits() : 0, fixed, animated, depth,
                 cull, blend, stable, initial, ranges, long_run, limited,
                 view.occluded, indirect ? indirect->repeated() : 0,
                 indirect ? indirect->expanded_draws : 0,
                 indirect ? indirect->resident_draws : 0,
                 view.planning.candidates, view.planning.groups,
                 view.planning.partitions, view.planning.reused_visibility,
                 view.planning.reused_order, view.planning.copied_packets);
  }
}

std::size_t Renderer::submit_world() {
  if (indirect)
    return indirect->draw();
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
    weather.enhancement(e.snow && f.effects.snow > 0);
    weather.begin();
    weather.apply({vp, camera.position, e.seconds, e.vehicle_center, light,
                   e.vehicle_half_size, camera.aspect, e.vehicle_forward,
                   amount, e.wind, e.snow, !e.precipitation_texture.empty(),
                   f.effects.snow, f.effects.snow_size},
                  {images.view(f, e.precipitation_texture)}, translucent);
    const auto count = static_cast<Uint32>(17000 * amount);
    gpu.commands->Draw(
        {4, DRAW_FLAG_VERIFY_ALL, e.snow ? count : std::min(count, 10000u)});
  }
}

void Renderer::indexed_ui(const Frame &f) {
  const auto &mesh = *f.ui.mesh;
  mesh.validate(f.width, f.height);
  if (mesh.batches.empty())
    return;
  if (!ui_mesh)
    ui_mesh = std::make_unique<UiResources>(gpu);
  auto &ui = *ui_mesh;
  ui.technique.sweep();
  std::erase_if(ui.atlases,
                [](const auto &pair) { return pair.second.owner.expired(); });
  const auto upload = [&](BufferHandle &stream, BIND_FLAGS usage,
                          const auto &items) {
    const auto bytes = items.size() * sizeof(items[0]);
    if (!stream || stream->GetDesc().Size < bytes)
      stream = buffer(gpu, "Indexed UI stream", usage, std::bit_ceil(bytes));
    write_buffer(gpu, stream, items.data(), bytes);
  };
  upload(ui.vertices, BIND_VERTEX_BUFFER, mesh.vertices);
  upload(ui.indices, BIND_INDEX_BUFFER, mesh.indices);
  vertices(ui.vertices);
  gpu.commands->SetIndexBuffer(ui.indices, 0, transition);
  for (const auto &batch : mesh.batches) {
    ITextureView *texture;
    if (batch.atlas) {
      auto &atlas = ui.atlases[batch.atlas.get()];
      if (atlas.owner.lock() != batch.atlas) {
        atlas.upload(gpu, *batch.atlas, true, false);
        atlas.owner = batch.atlas;
      }
      texture = atlas.view(images.samplers, Sampling::Edge);
    } else {
      texture = images.view(f, batch.image, Sampling::Edge);
    }
    const Rect clip{batch.left, batch.top, batch.right, batch.bottom};
    gpu.commands->SetScissorRects(1, &clip, static_cast<Uint32>(width),
                                  static_cast<Uint32>(height));
    ui.technique.apply({2.f / static_cast<float>(width),
                        -2.f / static_cast<float>(height),
                        batch.atlas ? 0.f : 1.f, 0.f},
                       {texture}, {.blend = true});
    gpu.commands->DrawIndexed(
        {batch.count, VT_UINT32, DRAW_FLAG_VERIFY_ALL, 1, batch.first});
  }
}

void Renderer::upscale_world(ITextureView *target) {
  if (!fsr)
    fsr = std::make_unique<Technique<std::array<int, 4>, 1>>(
        gpu, Pass::Fsr, std::array<const char *, 1>{"image"});
  if (!fsr_intermediate ||
      fsr_intermediate->GetDesc().Width != static_cast<Uint32>(width) ||
      fsr_intermediate->GetDesc().Height != static_cast<Uint32>(height)) {
    fsr_intermediate =
        gpu.attachment("FSR 1 EASU", width, height, gpu.color_format,
                       BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
    fsr_intermediate->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        ->SetSampler(images.samplers.get(Sampling::Edge, false));
  }
  fsr->sweep();
  gpu.bind_output_image(
      fsr_intermediate->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET));
  fsr->apply({width, height, 0, 0}, {gpu.world_view()});
  gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  if (target)
    gpu.bind_output_image(target);
  else
    gpu.bind_primary(false);
  fsr->begin();
  fsr->apply({width, height, 1, 0},
             {fsr_intermediate->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)});
  gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
}

void Renderer::interface(const Frame &f, ITextureView *target,
                         ITextureView *background_override, bool include_ui) {
  const PaniniProjection panini(
      f.camera, include_ui && !f.motion_vectors ? f.effects.panini : 0.f,
      f.effects.panini_squeeze);
  bool spatial_upscale = false;
  if (has_background && f.fsr1 && !hdr_world && !native_post && !smaa_active &&
      f.effects.bloom <= 0 && !f.motion_vectors && !temporal_ready &&
      !background_override) {
    const auto &world = gpu.world_view()->GetTexture()->GetDesc();
    spatial_upscale = world.Width < static_cast<Uint32>(width) &&
                      world.Height < static_cast<Uint32>(height);
  }
  if (spatial_upscale && panini.distance > 0) {
    // FSR's sharpened native image is rectilinear and top-left. Warp it only
    // after the scaler, leaving both the native UI and SDK motion untouched.
    if (!panini_fsr_output ||
        panini_fsr_output->GetDesc().Width != static_cast<Uint32>(width) ||
        panini_fsr_output->GetDesc().Height != static_cast<Uint32>(height)) {
      panini_fsr_output =
          gpu.attachment("Panini FSR output", width, height, gpu.color_format,
                         BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
      panini_fsr_output->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
          ->SetSampler(images.samplers.get(Sampling::Edge, false));
    }
    upscale_world(
        panini_fsr_output->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET));
    background_override =
        panini_fsr_output->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
  } else {
    panini_fsr_output.Release();
    if (spatial_upscale)
      upscale_world(target);
    else {
      fsr.reset();
      fsr_intermediate.Release();
    }
  }
  if (!spatial_upscale || background_override) {
    if (target)
      gpu.bind_output_image(target);
    else
      gpu.bind_primary(!has_background);
  }
  const bool use_enhanced_overlay =
      has_background && !f.motion_vectors &&
      (hdr_world || f.effects.bloom > 0 || (native_post && post_valid) ||
       smaa_active);
  if (use_enhanced_overlay) {
    if (!enhanced_overlay)
      enhanced_overlay = std::make_unique<Technique<OverlayParams, 2>>(
          gpu, Pass::EnhancedOverlay,
          std::array<const char *, 2>{"image", "exposureImage"});
    enhanced_overlay->sweep();
  } else {
    enhanced_overlay.reset();
    overlay.begin();
  }
  overlay_runs.clear();
  overlay_instances.clear();
  if (f.ui.items.size() >= std::numeric_limits<Uint32>::max())
    throw std::length_error("Overlay exceeds instance range");
  overlay_instances.reserve(f.ui.items.size() + 1);
  // Only consecutive primitives with the same image and topology may share
  // a draw. Paint order matters for translucent roads, labels and panels.
  const auto append = [&](const OverlayParams &params, ITextureView *image,
                          Uint32 count, bool blend) OPENBUS_TRACE_LEAF {
    if (overlay_runs.empty() || overlay_runs.back().image != image ||
        overlay_runs.back().vertices != count ||
        overlay_runs.back().blend != blend)
      overlay_runs.push_back({image, count,
                              static_cast<Uint32>(overlay_instances.size()), 0,
                              blend});
    ++overlay_runs.back().count;
    overlay_instances.push_back(params);
  };
  const Float2 viewport{static_cast<float>(width), static_cast<float>(height)};
  if (has_background && (!spatial_upscale || background_override)) {
    // Rasterize world views with upward row coordinates so thin paint and
    // coplanar edges interpolate as in the reference. Resolve the rows once,
    // before UI, without filtering or a second display-space conversion.
    OverlayParams params{};
    params.u[0] = params.extent[0] = viewport[0];
    params.v[1] = params.extent[1] = viewport[1];
    params.viewport = viewport;
    const auto &world = gpu.world_view()->GetTexture()->GetDesc();
    const bool native = world.Width == static_cast<Uint32>(width) &&
                        world.Height == static_cast<Uint32>(height);
    params.panini = {panini.distance, panini.horizontal,
                     std::lerp(1.f, panini.fit, f.effects.photo.crop),
                     panini.squeeze};
    params.mode = f.edge_aa ? 6 : native ? 3 : 5;
    if (params.mode == 3 && panini.distance > 0)
      params.mode = 5;
    if (background_override) {
      params.mode = 8;
      append(params, background_override, 4, false);
    } else if (f.motion_vectors && motion_field) {
      params.mode = 7;
      append(params, motion_field->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
             4, false);
    } else if (temporal_ready && f.temporal_upscaler) {
      params.mode = 8;
      append(params,
             temporal_output->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE), 4,
             false);
    } else {
      auto *source = gpu.world_view();
      if (native_post && post_valid)
        source = post_images[post_index]->GetDefaultView(
            TEXTURE_VIEW_SHADER_RESOURCE);
      if (smaa_active && smaa)
        source = smaa->view();
      if (hdr_world || f.effects.bloom > 0 || (native_post && post_valid) ||
          smaa_active) {
        params.mode = native_post && post_valid ? 10 : 9;
        const float flags = (f.effects.hdr && hdr_world ? 1.f : 0.f) +
                            (meter_valid ? 2.f : 0.f);
        params.tint = {f.effects.bloom, f.effects.bloom_threshold,
                       f.effects.bloom_radius, flags};
        params.radius =
            f.effects.hdr && hdr_world ? std::exp2(f.effects.exposure) : 1.f;
      }
      append(params, source, 4, false);
    }
  }
  using Kind = Overlay::Kind;
  auto *white = images.white.view(images.samplers);
  if (include_ui)
    for (const auto &item : f.ui.items) {
      auto *image = white;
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
        mode = item.tile_uv[2] != 0 || item.tile_uv[3] != 0 ? 4 : 2;
        // The map is painted in display-space UI colors, like the unbaked
        // roads.
        image = mode == 4 ? images.view(f, item.texture, Sampling::Edge, true)
                          : images.view(f, item.texture);
        break;
      }
      // An untinted tile uses the four tint channels for its UV transform.
      append({{x, y},
              {ux, uy},
              {vx, vy},
              viewport,
              mode == 4 ? item.tile_uv : item.color,
              {ux, vy},
              radius,
              mode},
             image, item.kind == Kind::Triangle ? 3u : 4u, true);
    }
  if (!overlay_instances.empty()) {
    const auto bytes = overlay_instances.size() * sizeof(OverlayParams);
    if (!overlay_buffer || overlay_buffer->GetDesc().Size < bytes)
      overlay_buffer = buffer(gpu, "Overlay instances", BIND_VERTEX_BUFFER,
                              std::bit_ceil(bytes));
    write_buffer(gpu, overlay_buffer, overlay_instances.data(), bytes);
    vertices(overlay_buffer);
    auto *exposure_view = meter_valid
                              ? meter_images[meter_index]->GetDefaultView(
                                    TEXTURE_VIEW_SHADER_RESOURCE)
                              : white;
    for (const auto &run : overlay_runs) {
      if (use_enhanced_overlay)
        enhanced_overlay->select_overlay({run.image, exposure_view}, run.blend);
      else
        overlay.select_overlay({run.image}, run.blend);
      gpu.commands->Draw(
          {run.vertices, DRAW_FLAG_VERIFY_ALL, run.count, 0, run.first});
    }
  }
  if (include_ui && f.ui.mesh)
    indexed_ui(f);
}

void Renderer::render_mirrors(const Frame &f, std::span<const ViewPlan> views) {
  for (std::size_t i = 0; i < f.mirrors.size(); ++i) {
    const auto &mirror = f.mirrors[i];
    if (!views[i].updated) {
      images.cache.at(mirror.texture).last = images.frame;
      continue;
    }
    // Rotate both axes to preserve winding. With upward rows the panel
    // already reads the reflected view in its authored orientation.
    Camera camera = mirror.camera;
    camera.up = -camera.up;
    mirror_targets.attach(images, mirror);
    background(f, camera, mirror.width, mirror.height);
    draw_world(f, camera, views[i]);
    effects(f, camera, views[i]);
  }
}

void Renderer::render_motion(const Frame &f, const ViewPlan &view, int w,
                             int h) {
  // A wet reflection needs depth and ground eligibility only. Avoid creating
  // or matching previous actor poses for the non-temporal screen-space pass.
  const bool track_history =
      !native_post || native_taa || f.effects.photo.motion > 0;
  if (track_history)
    motion_history.begin(f, w, h);
  else
    motion_history.reset();
  temporal_reset = !track_history || !motion_history.has_history();
  if (!motion)
    motion = std::make_unique<PacketTechnique<MotionParams, 3>>(
        gpu, Pass::Motion,
        std::array<const char *, 3>{"albedo", "alphaMap", "coverage"});
  if (!motion_field ||
      motion_field->GetDesc().Width != static_cast<Uint32>(w) ||
      motion_field->GetDesc().Height != static_cast<Uint32>(h)) {
    motion_field =
        gpu.attachment("Motion and depth", w, h, TEX_FORMAT_RGBA32_FLOAT,
                       BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
    motion_field->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        ->SetSampler(images.samplers.get(Sampling::Edge, false));
    motion_depth = gpu.attachment("Motion depth test", w, h, gpu.depth_format,
                                  BIND_DEPTH_STENCIL);
  }
  auto *target = motion_field->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
  auto *depth = motion_depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
  gpu.commands->SetRenderTargets(1, &target, depth, transition);
  constexpr float clear[] = {0, 0, 1, 0};
  gpu.commands->ClearRenderTarget(target, clear, transition);
  gpu.commands->ClearDepthStencil(depth, CLEAR_DEPTH_FLAG, 1, 0, transition);
  motion->sweep();
  motion->begin(view.opaque.size() + view.transparent.size());
  active_mesh = nullptr;
  const auto current_vp = lighting(f, f.camera, light_vp).vp;
  const auto &prior = track_history ? motion_history.camera() : f.camera;
  const auto previous_vp = lighting(f, prior, light_vp).vp;
  auto relative = [](Mat4 m, const Camera &camera) {
    m.m[12] -= camera.position.x;
    m.m[13] -= camera.position.y;
    m.m[14] -= camera.position.z;
    return m;
  };
  auto *white = images.white.view(images.samplers);
  begin_textures();
  std::unordered_map<const Draw *, std::optional<MotionHistory::Entry>> samples;
  for (const auto &pass : view.passes)
    for (const auto &packet : view.packets(pass)) {
      const auto &draw = *packet.draw;
      const auto &m = packet.material();
      const auto &b = packet.layers();
      const bool transparent =
          pass.blend || !b.depth_test || !packet.depth_write(pass.blend);
      // For wet reflections the opaque depth behind cab glass remains the
      // visible receiver. Temporal consumers still mark blended pixels invalid.
      if (!track_history && transparent)
        continue;
      MotionParams p{};
      p.current_vp = current_vp;
      p.previous_vp = previous_vp;
      p.current_world = relative(draw.world, f.camera);
      p.previous_world = p.current_world;
      if (track_history) {
        const auto [sample, fresh] = samples.try_emplace(&draw);
        if (fresh)
          sample->second = motion_history.pose(draw);
        const auto &pose = sample->second;
        p.previous_world = relative(pose ? pose->world : draw.world, prior);
        p.valid = pose.has_value() && !(f.effects.scenery_lod && draw.lods) &&
                  !m.texture.generic_string().starts_with(":mirror/");
      }
      p.extent = {static_cast<float>(w), static_cast<float>(h)};
      p.jitter = temporal_active || native_taa ? jitter_ndc : Float2{};
      p.transparent = transparent;
      p.blended = pass.blend;
      if (native_post && !p.transparent)
        p.surface_flags = 1 | (draw.ground ? 2 : 0);
      p.cutout = m.alpha_test;
      p.reverse_u = b.reverse_u;
      p.slide = {b.u_offset, b.v_offset};
      p.repeat_scale = b.texture_scale;
      p.opacity = m.diffuse[3];
      p.size_fade = packet.size_fade;
      auto *base = white, *alpha = white, *mask = white;
      if (p.cutout || pass.blend) {
        const auto mode = addressing(packet, p);
        base = material_view(f, m.texture, mode);
        p.use_alpha_map = !b.transparency.empty();
        p.use_coverage = !b.coverage_mask.empty();
        if (p.use_alpha_map)
          alpha = material_view(f, b.transparency, mode, true);
        if (p.use_coverage)
          mask = material_view(f, b.coverage_mask, Sampling::Mask, true);
      }
      motion->add(packet, p, {base, alpha, mask},
                  {false, b.depth_test, packet.depth_write(pass.blend),
                   !m.double_sided});
    }
  const Mesh *active_previous = nullptr;
  motion->draw([&](const Packet &packet, Uint32 count) {
    const auto &mesh = packet.geometry();
    const auto *pose = track_history ? &samples.at(packet.draw) : nullptr;
    const auto &previous =
        pose && *pose && !(f.effects.scenery_lod && packet.draw->lods)
            ? (*pose)->mesh
            : mesh;
    if (mesh.get() != active_mesh || previous.get() != active_previous) {
      const auto [current_entry, current_fresh] =
          geometry.try_emplace(mesh.get(), gpu, mesh);
      // Save handles before inserting another entry, which may rehash.
      auto current_vertices = current_entry->second.vertices;
      auto current_indices = current_entry->second.indices;
      auto previous_vertices = current_vertices;
      if (previous.get() != mesh.get()) {
        const auto [previous_entry, previous_fresh] =
            geometry.try_emplace(previous.get(), gpu, previous);
        previous_vertices = previous_entry->second.vertices;
        if (previous_fresh)
          gpu.loading_heartbeat();
      }
      if (current_fresh)
        gpu.loading_heartbeat();
      IBuffer *streams[] = {current_vertices, previous_vertices};
      constexpr Uint64 offsets[] = {0, 0};
      gpu.commands->SetVertexBuffers(0, 2, streams, offsets, transition,
                                     SET_VERTEX_BUFFERS_FLAG_RESET);
      gpu.commands->SetIndexBuffer(current_indices, 0, transition);
      active_mesh = mesh.get();
      active_previous = previous.get();
    }
    gpu.commands->DrawIndexed({packet.part->index_count, VT_UINT32,
                               DRAW_FLAG_VERIFY_ALL, count,
                               packet.part->first_index});
  });
  active_mesh = nullptr;
  if (track_history)
    motion_history.commit(f.camera, w, h);
}

void Renderer::resolve_temporal(int w, int h, const Camera &camera) {
  if (!temporal_inputs)
    temporal_inputs = std::make_unique<Technique<std::array<int, 4>, 3>>(
        gpu, Pass::TemporalInputs,
        std::array<const char *, 3>{"worldImage", "motionImage",
                                    "beforeEffects"});
  if (!temporal_textures[0] ||
      temporal_textures[0]->GetDesc().Width != static_cast<Uint32>(w) ||
      temporal_textures[0]->GetDesc().Height != static_cast<Uint32>(h)) {
    constexpr std::array formats{TEX_FORMAT_RGBA16_FLOAT, TEX_FORMAT_RG16_FLOAT,
                                 TEX_FORMAT_R32_FLOAT, TEX_FORMAT_R8_UNORM,
                                 TEX_FORMAT_RG16_FLOAT};
    constexpr std::array names{"Temporal colour", "Temporal velocity",
                               "Temporal depth", "Temporal bias",
                               "DLSS generation velocity"};
    for (std::size_t i = 0; i < formats.size(); ++i)
      temporal_textures[i] =
          gpu.attachment(names[i], w, h, formats[i],
                         BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
  }
  std::array<ITextureView *, 5> targets{};
  for (std::size_t i = 0; i < targets.size(); ++i)
    targets[i] =
        temporal_textures[i]->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
  gpu.commands->SetRenderTargets(static_cast<Uint32>(targets.size()),
                                 targets.data(), nullptr, transition);
  temporal_inputs->sweep();
  temporal_inputs->apply(
      {w, h, 0, 0},
      {gpu.world_view(),
       motion_field->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
       pre_effects_color->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)});
  gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  if (!temporal_active)
    return;
  if (!temporal_output ||
      temporal_output->GetDesc().Width != static_cast<Uint32>(width) ||
      temporal_output->GetDesc().Height != static_cast<Uint32>(height)) {
    temporal_output = gpu.attachment(
        "Temporal output", width, height, TEX_FORMAT_RGBA16_FLOAT,
        BIND_UNORDERED_ACCESS | BIND_SHADER_RESOURCE);
    temporal_output->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        ->SetSampler(images.samplers.get(Sampling::Edge, false));
  }
  if (selected_temporal == 1)
    temporal_ready =
        dlss->evaluate(temporal_textures[0], temporal_textures[1],
                       temporal_textures[2], temporal_textures[3],
                       temporal_output, jitter[0], jitter[1], temporal_reset);
  else if (selected_temporal == 2)
    temporal_ready = fsr3->evaluate(temporal_textures[0], temporal_textures[1],
                                    temporal_textures[2], temporal_textures[3],
                                    temporal_output, jitter[0], jitter[1],
                                    temporal_reset, camera);
  else if (selected_temporal == 3)
    temporal_ready =
        xess->evaluate(temporal_textures[0], temporal_textures[1],
                       temporal_textures[2], temporal_textures[3],
                       temporal_output, jitter[0], jitter[1], temporal_reset);
}

void Renderer::resolve_post(const Frame &f, int w, int h) {
  if (!post)
    post = std::make_unique<Technique<std::array<Color, 15>, 4>>(
        gpu, Pass::Post,
        std::array<const char *, 4>{"worldImage", "motionImage",
                                    "beforeEffects", "previousImage"});
  if (!post_images[0] ||
      post_images[0]->GetDesc().Width != static_cast<Uint32>(w) ||
      post_images[0]->GetDesc().Height != static_cast<Uint32>(h)) {
    post_valid = false;
    for (auto &image : post_images) {
      image = gpu.attachment("Screen effects history", w, h,
                             TEX_FORMAT_RGBA16_FLOAT,
                             BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
      image->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
          ->SetSampler(images.samplers.get(Sampling::Edge, false));
    }
  }
  auto *white = images.white.view(images.samplers);
  auto *prior = post_valid ? post_images[post_index]->GetDefaultView(
                                 TEXTURE_VIEW_SHADER_RESOURCE)
                           : white;
  post_index ^= 1;
  auto *target =
      post_images[post_index]->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
  gpu.commands->SetRenderTargets(1, &target, nullptr, transition);
  const auto &camera = f.camera;
  const float tangent =
      std::tan(camera.vertical_fov * std::numbers::pi_v<float> / 360);
  const auto view = camera.view();
  const auto &e = f.effects;
  const auto &p = e.photo;
  post->sweep();
  post->apply(
      {Color{tangent * camera.aspect, tangent, camera.near_plane,
             camera.far_plane},
       Color{view.m[4], view.m[5], view.m[6],
             std::clamp(
                 std::max(f.environment.rain, f.environment.ground_wetness),
                 0.f, 1.f)},
       Color{e.taa, e.ao, e.screen_wetness, e.gi},
       Color{e.ao_radius, e.reflection_range, e.gi_radius,
             depth_only                      ? -1.f
             : post_valid && !temporal_reset ? 1.f
                                             : 0.f},
       Color{previous_jitter[0] - jitter[0], previous_jitter[1] - jitter[1],
             jitter[0], jitter[1]},
       Color{p.enabled ? p.gain : -1.f, p.contrast, p.saturation, p.brightness},
       Color{p.warmth, p.tint, p.shadows, p.highlights},
       Color{p.focus, p.distance, p.coc * static_cast<float>(h), p.blades},
       Color{p.near_start, p.near_end, p.far_start, p.far_end},
       Color{p.near_blur, p.far_blur, p.roundness, p.clipping},
       Color{p.motion, p.minimum, p.maximum, p.tolerance},
       Color{p.vignette, p.smoothness, p.shape, p.anamorphism},
       Color{p.red, p.green, p.blue, p.grain},
       Color{p.center_x, p.center_y, p.response, p.grain_type},
       Color{camera.shift_x, camera.shift_y, 0, 0}},
      {gpu.world_view(),
       depth_only ? gpu.world_depth_view()
                  : motion_field->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
       pre_effects_color
           ? pre_effects_color->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
           : white,
       prior});
  gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  post_valid = true;
  previous_jitter = jitter;
}

void Renderer::meter_exposure(const Frame &f) {
  if (!meter)
    meter = std::make_unique<Technique<Color, 2>>(
        gpu, Pass::Meter,
        std::array<const char *, 2>{"worldImage", "previousMeter"});
  if (!meter_images[0]) {
    meter_valid = false;
    for (auto &image : meter_images) {
      image = gpu.attachment("Exposure history", 1, 1, TEX_FORMAT_RGBA16_FLOAT,
                             BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
      image->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
          ->SetSampler(images.samplers.get(Sampling::Edge, false));
    }
  }
  auto *prior = meter_valid ? meter_images[meter_index]->GetDefaultView(
                                  TEXTURE_VIEW_SHADER_RESOURCE)
                            : images.white.view(images.samplers);
  meter_index ^= 1;
  auto *target =
      meter_images[meter_index]->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
  gpu.commands->SetRenderTargets(1, &target, nullptr, transition);
  const auto now = std::chrono::steady_clock::now();
  const float dt = std::clamp(
      std::chrono::duration<float>(now - meter_time).count(), 0.f, .25f);
  meter_time = now;
  meter->sweep();
  meter->apply({f.effects.auto_exposure,
                1 - std::exp(-dt * f.effects.exposure_speed),
                meter_valid ? 1.f : 0.f, 0.f},
               {gpu.world_view(), prior});
  gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  meter_valid = true;
}

void Renderer::render_primary(const Frame &f, const ViewPlan &view) {
  const int limit = static_cast<int>(
      gpu.device->GetAdapterInfo().Texture.MaxTexture2DDimension);
  const int scale = std::clamp(f.render_scale, 50, 200);
  const int samples = f.supersampling ? std::min(200, scale * 2) : scale;
  const int spatial_w = std::clamp(width * samples / 100, 1, limit);
  const int spatial_h = std::clamp(height * samples / 100, 1, limit);
  int w = spatial_w, h = spatial_h;
  const bool was_active = temporal_active;
  temporal_active = temporal_ready = false;
  jitter = {};
  jitter_ndc = {};
  if (previous_effects != f.effects) {
    previous_effects = f.effects;
    post_valid = meter_valid = false;
    motion_history.reset();
    jitter_index = 0;
  }
  const bool enhanced_resolve = f.effects.screen_space() || f.effects.smaa ||
                                f.effects.hdr || f.effects.bloom > 0 ||
                                f.effects.auto_exposure > 0;
  const auto hdr_flags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
  const bool float_target =
      enhanced_resolve &&
      (gpu.device->GetTextureFormatInfoExt(TEX_FORMAT_RGBA16_FLOAT).BindFlags &
       hdr_flags) == hdr_flags;
  if (enhanced_resolve && !float_target && !enhancement_warning) {
    log::write(log::Level::Warn, "graphics effects",
               "Floating-point world attachments unavailable");
    enhancement_warning = true;
  } else if (!enhanced_resolve)
    enhancement_warning = false;
  const bool wet_screen =
      f.effects.screen_wetness > 0 &&
      std::max(f.environment.rain, f.environment.ground_wetness) > 0;
  native_post = (f.effects.taa > 0 || f.effects.ao > 0 || f.effects.gi > 0 ||
                 wet_screen || f.effects.photo.enabled) &&
                float_target && !f.motion_vectors;
  native_taa = native_post && f.effects.taa > 0;
  depth_only =
      native_post && !native_taa && !wet_screen && f.effects.photo.motion == 0;
  smaa_active = f.effects.smaa && float_target && !f.motion_vectors;
  hdr_world =
      (f.effects.hdr || f.effects.bloom > 0 || f.effects.auto_exposure > 0) &&
      !f.motion_vectors && float_target;
  const int requested =
      f.motion_vectors || hdr_world || native_post || smaa_active
          ? 0
          : f.temporal_upscaler;
  if (requested != selected_temporal) {
    if (requested != 1 && selected_generation != 2)
      dlss.reset();
    fsr3.reset();
    xess.reset();
    temporal_inputs.reset();
    temporal_textures = {};
    temporal_output.Release();
    motion_history.reset();
    jitter_index = 0;
    temporal_warning = false;
    selected_temporal = requested;
  }
  if (selected_temporal == 1) {
    if (!dlss)
      dlss = std::make_unique<Dlss>(gpu);
    temporal_active = dlss->size(width, height, scale, w, h);
  } else if (selected_temporal == 2) {
    if (!fsr3)
      fsr3 = std::make_unique<Fsr3>(gpu);
    temporal_active = fsr3->size(width, height, scale, w, h);
  } else if (selected_temporal == 3) {
    if (!xess)
      xess = std::make_unique<Xess>(gpu);
    temporal_active = xess->size(width, height, scale, w, h);
  }
  if (!temporal_active) {
    w = spatial_w;
    h = spatial_h;
  }
  if (selected_temporal && !temporal_active && !temporal_warning) {
    log::write(log::Level::Warn, "temporal upscaler",
               "Unavailable; using selected spatial resolve");
    temporal_warning = true;
  }
  if (temporal_active != was_active) {
    motion_history.reset();
    jitter_index = 0;
  }
  if (temporal_active || native_taa) {
    const auto halton = [](unsigned index, unsigned base) {
      float value = 0, factor = 1;
      for (; index; index /= base) {
        factor /= static_cast<float>(base);
        value += factor * static_cast<float>(index % base);
      }
      return value;
    };
    const auto index = ++jitter_index;
    jitter = {halton(index % 32 + 1, 2) - .5f, halton(index % 32 + 1, 3) - .5f};
    jitter_ndc = {2 * jitter[0] / static_cast<float>(w),
                  -2 * jitter[1] / static_cast<float>(h)};
  }
  generation_active = false;
  generation_pending = false;
  const int requested_generation =
      f.motion_vectors || hdr_world || native_post || smaa_active
          ? 0
          : f.frame_generation;
  if (requested_generation != selected_generation) {
    frame_generator.reset();
    if (dlss)
      dlss->reset_generation();
    generation_hudless.Release();
    generation_output.Release();
    generation_composite.Release();
    real_composite.Release();
    generation_warning = false;
    motion_history.reset();
    selected_generation = requested_generation;
  }
  if (selected_generation == 1) {
    if (!frame_generator)
      frame_generator = std::make_unique<Fsr3>(gpu);
    generation_active = gpu.color_format == TEX_FORMAT_RGBA8_UNORM &&
                        frame_generator->generation_size(width, height, w, h);
  } else if (selected_generation == 2) {
    if (!dlss)
      dlss = std::make_unique<Dlss>(gpu);
    generation_active = gpu.color_format == TEX_FORMAT_RGBA8_UNORM &&
                        dlss->generation_size(width, height, w, h);
  } else if (selected_temporal != 1)
    dlss.reset();
  if (selected_generation && !generation_active && !generation_warning) {
    log::write(log::Level::Warn, "frame generation",
               selected_generation == 1
                   ? "AMD FSR 3 unavailable"
                   : "NVIDIA DLSS frame generation unavailable on this device");
    generation_warning = true;
  }
  gpu.bind_world(images.samplers.get(Sampling::Edge, false), w, h, true,
                 hdr_world, depth_only);
  background(f, f.camera, w, h);
  draw_world(f, f.camera, view);
  if (temporal_active || generation_active || native_taa) {
    const auto format = gpu.world_view()->GetTexture()->GetDesc().Format;
    if (!pre_effects_color || pre_effects_color->GetDesc().Format != format ||
        pre_effects_color->GetDesc().Width != static_cast<Uint32>(w) ||
        pre_effects_color->GetDesc().Height != static_cast<Uint32>(h)) {
      pre_effects_color = gpu.attachment("World before effects", w, h, format,
                                         BIND_SHADER_RESOURCE);
      pre_effects_color->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
          ->SetSampler(images.samplers.get(Sampling::Edge, false));
    }
    gpu.commands->SetRenderTargets(0, nullptr, nullptr,
                                   RESOURCE_STATE_TRANSITION_MODE_NONE);
    gpu.copy(gpu.world_view()->GetTexture(), pre_effects_color);
    gpu.bind_world(images.samplers.get(Sampling::Edge, false), w, h, false,
                   hdr_world);
  } else
    pre_effects_color.Release();
  effects(f, f.camera, view);
  if (f.motion_vectors || temporal_active || generation_active ||
      (native_post && !depth_only))
    render_motion(f, view, w, h);
  else if (motion) {
    motion_history.reset();
    motion.reset();
    motion_field.Release();
    motion_depth.Release();
  }
  if (temporal_active || generation_active)
    resolve_temporal(w, h, f.camera);
  else {
    temporal_inputs.reset();
    temporal_textures = {};
    temporal_output.Release();
  }
  if (native_post)
    resolve_post(f, w, h);
  else if (post) {
    post.reset();
    post_images = {};
    post_valid = false;
  }
  if (smaa_active) {
    auto *sampler = images.samplers.get(Sampling::Edge, false);
    if (!smaa)
      smaa = std::make_unique<Smaa>(gpu, sampler);
    auto *source = native_post && post_valid
                       ? post_images[post_index]->GetDefaultView(
                             TEXTURE_VIEW_SHADER_RESOURCE)
                       : gpu.world_view();
    smaa->apply(source, f.effects, sampler);
  } else
    smaa.reset();
  if (hdr_world && f.effects.auto_exposure > 0)
    meter_exposure(f);
  else if (meter) {
    meter.reset();
    meter_images = {};
    meter_valid = false;
  }
}

void Renderer::generate_frame(const Frame &f) {
  if (!generation_active)
    return;
  if (!generation_hudless ||
      generation_hudless->GetDesc().Width != static_cast<Uint32>(width) ||
      generation_hudless->GetDesc().Height != static_cast<Uint32>(height)) {
    generation_hudless = gpu.attachment(
        "Frame generation HUDless", width, height, TEX_FORMAT_RGBA8_UNORM,
        BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
    generation_output =
        gpu.attachment("Generated world", width, height, TEX_FORMAT_RGBA8_UNORM,
                       BIND_UNORDERED_ACCESS | BIND_SHADER_RESOURCE);
    generation_composite =
        gpu.attachment("Generated frame with UI", width, height,
                       gpu.color_format, BIND_RENDER_TARGET);
    real_composite = gpu.attachment("Real frame with UI", width, height,
                                    gpu.color_format, BIND_RENDER_TARGET);
    generation_output->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        ->SetSampler(images.samplers.get(Sampling::Edge, false));
  }
  interface(f, generation_hudless->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET),
            nullptr, false);
  if (selected_generation == 1)
    generation_pending = frame_generator->generate(
        generation_hudless, temporal_textures[1], temporal_textures[2],
        generation_output, jitter[0], jitter[1], temporal_reset, f.camera);
  else if (selected_generation == 2)
    generation_pending =
        dlss->generate(generation_hudless, temporal_textures[4],
                       temporal_textures[2], generation_output, jitter_ndc[0],
                       jitter_ndc[1], temporal_reset, f.camera);
  if (generation_pending)
    interface(f,
              generation_composite->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET),
              generation_output->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
}

Stats Renderer::render_scene(const Frame &f, bool cache, bool offscreen) {
  frozen_valid = false;
  generation_pending = false;
  const Plan *ready = nullptr;
  if (worker && worker->frame) {
    if (worker->frame != &f)
      throw std::logic_error(
          "Rendering a different frame during world preparation");
    Planner::validate_images(f);
  } else
    ready = &planner.prepare(f, mirrors.select(f));
  gpu.begin(f.width, f.height, offscreen);
  width = f.width;
  height = f.height;
  surface.sweep();
  shadow.sweep();
  sky.sweep();
  weather.sweep();
  overlay.sweep();
  if (indirect) {
    indirect->sweep();
    indirect_shadow->sweep();
    if (arena.sweep()) {
      retained.prefix.reset();
      indirect->reset_prefix(0);
    }
  } else
    std::erase_if(geometry,
                  [](const auto &item) { return item.second.owner.expired(); });
  images.set_mipmaps(f.mipmaps);
  images.set_anisotropy(f.anisotropy);
  images.sweep(&f);
  images.stage_upcoming(f);
  retained.begin(f, images, indirect.get());
  fonts.sweep();
  const bool overlay_only =
      !f.environment.sky_enabled && !f.environment.shadows &&
      f.environment.rain <= .001f && f.draws.empty() && f.mirrors.empty() &&
      f.flares.empty() && f.particles.empty();
  has_background = !overlay_only;
  if (overlay_only) {
    post_valid = meter_valid = false;
    temporal_ready = false;
    motion_history.reset();
    frame_generator.reset();
    if (dlss)
      dlss->reset_generation();
    generation_active = false;
  }
  if (has_background) {
    cascade_scale =
        f.effects.cascades &&
                gpu.device->GetAdapterInfo().Texture.MaxTexture2DDimension >=
                    2 * shadow_extent
            ? 66.f / std::clamp(f.effects.cascade_extent, 8.f, 48.f)
            : 0.f;
    const int shadow_width =
        cascade_scale > 0 ? 2 * shadow_extent : shadow_extent;
    if (!sun_depth ||
        sun_depth->GetDesc().Width != static_cast<Uint32>(shadow_width)) {
      sun_depth = gpu.attachment("Sun depth", shadow_width, shadow_extent,
                                 gpu.depth_format,
                                 BIND_SHADER_RESOURCE | BIND_DEPTH_STENCIL);
      sun_depth->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
          ->SetSampler(images.samplers.comparison);
    }
    light_vp = sun_matrix(f, true);
  }
  // On a warm frame the caster list is usable while the planner finishes
  // colour packet ordering. Cold frames still collect the complete texture
  // batch first, including textures visible only in mirrors.
  bool early_shadow = false, early_mirrors = false;
  if (!ready && f.environment.shadows && images.skip_prefetch(f)) {
    if (const auto casters = worker->wait_for_casters()) {
      shadow_map(f, *casters);
      early_shadow = true;
      // Bounds and the current frame are immutable after publication.
      // Keep read-ahead and all mirror draws on the device thread, in the
      // same order as a complete plan, while the primary view finishes.
      images.read_ahead(f, planner);
      if (!f.mirrors.empty()) {
        const auto views = worker->wait_for_mirrors();
        if (!views.empty()) {
          render_mirrors(f, views);
          early_mirrors = true;
        }
      }
    }
  }
  if (!ready) {
    worker->wait_for_world();
    if (worker->failure) {
      mirrors.reset();
      std::rethrow_exception(worker->failure);
    }
    ready = worker->result;
  }
  const auto &plan = *ready;
  if (!early_shadow) {
    images.prefetch(f, plan);
    images.read_ahead(f, planner);
  }
  Stats stats = plan.stats();
  if (has_background) {
    if (f.environment.shadows && !early_shadow)
      shadow_map(f, plan.casters);
    if (!early_mirrors && !f.mirrors.empty())
      render_mirrors(f, plan.mirrors);
    render_primary(f, plan.main);
  }
  images.finish_world();
  if (!cache && !offscreen)
    generate_frame(f);
  else {
    frame_generator.reset();
    if (dlss)
      dlss->reset_generation();
    generation_active = false;
  }
  interface(f);
  frozen_valid = cache;
  frozen_effects = f.effects;
  frozen_scale = f.render_scale;
  frozen_anisotropy = f.anisotropy;
  frozen_supersampling = f.supersampling;
  frozen_mipmaps = f.mipmaps;
  frozen_motion = f.motion_vectors;
  frozen_generation = f.frame_generation;
  frozen_temporal = f.temporal_upscaler;
  stats.resident_meshes = indirect ? arena.size() : geometry.size();
  stats.textures = images.size();
  stats.missing_textures = images.errors;
  return stats;
}

Stats Renderer::render_frozen(const Frame &f, bool reuse) {
  if (!reuse || !frozen_valid || width != f.width || height != f.height ||
      frozen_effects != f.effects || frozen_scale != f.render_scale ||
      frozen_anisotropy != f.anisotropy ||
      frozen_supersampling != f.supersampling || frozen_mipmaps != f.mipmaps ||
      frozen_motion != f.motion_vectors ||
      frozen_generation != f.frame_generation ||
      frozen_temporal != f.temporal_upscaler) {
    frozen_stats = render_scene(f, true);
  } else {
    fonts.sweep();
    overlay.sweep();
    generation_pending = false;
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
