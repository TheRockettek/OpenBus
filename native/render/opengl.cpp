#include "backend.hpp"
#include "gl_resources.hpp"
#include "shaders.hpp"
#include "weather.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace openbus::render {
namespace {
using namespace gl;
constexpr auto pi = std::numbers::pi_v<float>;

class ElapsedQuery final : public RenderTimer {
  GLuint id{};
  bool active = false;

public:
  ElapsedQuery() { glGenQueries(1, &id); }
  ~ElapsedQuery() override {
    if (active)
      glEndQuery(GL_TIME_ELAPSED);
    glDeleteQueries(1, &id);
  }
  void begin() override {
    glBeginQuery(GL_TIME_ELAPSED, id);
    active = true;
  }
  void end() override {
    glEndQuery(GL_TIME_ELAPSED);
    active = false;
  }
  bool ready() const override {
    GLint present = 0;
    glGetQueryObjectiv(id, GL_QUERY_RESULT_AVAILABLE, &present);
    return present != 0;
  }
  std::uint64_t elapsed_ns() const override {
    GLuint64 ns = 0;
    glGetQueryObjectui64v(id, GL_QUERY_RESULT, &ns);
    return ns;
  }
};

class OpenGL final : public Device {
  Context context;
  Program sky{shaders::sky_v, shaders::sky_f};
  Program stars{shaders::stars_v, shaders::stars_f};
  GLuint star_vao{}, star_buffer{};
  std::weak_ptr<const StarCatalog> star_owner;
  Program surface{shaders::mesh_v, shaders::mesh_f};
  Program shadow{shaders::depth_v, shaders::depth_f};
  Program flares{shaders::flare_v, shaders::flare_f};
  Program weather{shaders::weather_v, shaders::weather_f};
  Program particles{shaders::particle_v, shaders::particle_f};
  Program overlay{shaders::ui_v, shaders::ui_f};
  GLuint empty_vao{}, particle_vao{}, particle_buffer{}, coverage_sampler{};
  GLuint edge_sampler{}, border_sampler{};
  SamplerKey active_sampler{};
  struct Sprite {
    Color center_radius, color_opacity;
    float angle, aspect;
  };
  std::vector<Sprite> sprites;
  std::unordered_map<const Mesh *, Geometry> geometry;
  Images images;
  GLuint active_vao = 0;
  std::array<GLuint, 14> bound_textures{};
  unsigned active_unit = 14;
  bool cache_bindings = false;
  Fonts fonts;
  DepthBuffer depth;
  ViewBuffer mirror_target;
  MirrorScheduler mirrors;
  Planner planner;
  int width{}, height{};
  Mat4 light_vp;
  GLuint frozen_fbo{}, frozen_color{};
  int frozen_width{}, frozen_height{};
  bool frozen_valid = false;
  Stats frozen_stats;

public:
  OpenGL(SDL_Window *window, ImageLoader load, bool vsync)
      : context(window, vsync), images(std::move(load)) {
    glGenVertexArrays(1, &empty_vao);
    glGenVertexArrays(1, &star_vao);
    glGenBuffers(1, &star_buffer);
    glBindVertexArray(star_vao);
    glBindBuffer(GL_ARRAY_BUFFER, star_buffer);
    const auto star_field = [](GLuint index, int count, std::size_t offset) {
      glEnableVertexAttribArray(index);
      glVertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(Star),
                            reinterpret_cast<const void *>(offset));
    };
    star_field(0, 3, offsetof(Star, direction));
    star_field(1, 3, offsetof(Star, color));
    star_field(2, 1, offsetof(Star, diameter));
    sky.use();
    sky.set("skyBase", 0);
    sky.set("skyOverlay", 1);
    sky.set("sunMap", 2);
    sky.set("moonMap", 3);
    sky.set("cloudMap", 4);
    glGenVertexArrays(1, &particle_vao);
    glGenBuffers(1, &particle_buffer);
    glBindVertexArray(particle_vao);
    glBindBuffer(GL_ARRAY_BUFFER, particle_buffer);
    const auto per_instance = [](GLuint index, int count, std::size_t offset) {
      glEnableVertexAttribArray(index);
      glVertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(Sprite),
                            reinterpret_cast<const void *>(offset));
      glVertexAttribDivisor(index, 1);
    };
    per_instance(0, 4, offsetof(Sprite, center_radius));
    per_instance(1, 4, offsetof(Sprite, color_opacity));
    per_instance(2, 2, offsetof(Sprite, angle));
    glBindVertexArray(0);
    glFrontFace(GL_CW);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                        GL_ONE_MINUS_SRC_ALPHA);
    glDepthFunc(GL_LEQUAL);
    shadow.use();
    shadow.set("albedo", 0);
    shadow.set("alphaMap", 6);
    shadow.set("coverage", 8);
    shadow.set("alphaReference", cutout_reference);
    surface.use();
    surface.set("alphaReference", cutout_reference);
    surface.set("albedo", 0);
    surface.set("shadowMap", 1);
    surface.set("nightMap", 2);
    surface.set("lightMap", 3);
    surface.set("lightMap1", 11);
    surface.set("lightMap2", 12);
    surface.set("lightMap3", 13);
    surface.set("reflectMap", 4);
    surface.set("reflectMask", 5);
    surface.set("alphaMap", 6);
    surface.set("bumpMap", 7);
    surface.set("coverage", 8);
    surface.set("detailMap", 9);
    surface.set("groundMap", 10);
    // Unit 8 represents a single tile's paint coverage. A sampler,
    // separate from the image, clamps *every mip level* even if a
    // different binding also uses the same image in repeat mode.
    glGenSamplers(1, &coverage_sampler);
    glSamplerParameteri(coverage_sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(coverage_sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(coverage_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(coverage_sampler, GL_TEXTURE_MIN_FILTER,
                        GL_LINEAR_MIPMAP_LINEAR);
    glBindSampler(8, coverage_sampler);
    glBindSampler(10, coverage_sampler);
    // The material stages share one address mode per packet. Reuse
    // two sampler objects across every colour and shadow submission.
    const auto init_sampler = [](GLuint &sampler, int wrap) {
      glGenSamplers(1, &sampler);
      glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, wrap);
      glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, wrap);
      glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER,
                          GL_LINEAR_MIPMAP_LINEAR);
      if (epoxy_has_gl_extension("GL_EXT_texture_filter_anisotropic")) {
        float limit = 1;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &limit);
        glSamplerParameterf(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT,
                            std::min(8.f, limit));
      }
    };
    init_sampler(edge_sampler, GL_CLAMP_TO_EDGE);
    init_sampler(border_sampler, GL_CLAMP_TO_BORDER);
  }
  ~OpenGL() override {
    glDeleteSamplers(1, &edge_sampler);
    glDeleteSamplers(1, &border_sampler);
    glDeleteSamplers(1, &coverage_sampler);
    glDeleteBuffers(1, &star_buffer);
    glDeleteVertexArrays(1, &star_vao);
    glDeleteBuffers(1, &particle_buffer);
    glDeleteVertexArrays(1, &particle_vao);
    glDeleteVertexArrays(1, &empty_vao);
    glDeleteFramebuffers(1, &frozen_fbo);
    glDeleteRenderbuffers(1, &frozen_color);
  }
  Stats render(const Frame &f) override;
  Stats render_frozen(const Frame &f, bool reuse) override;
  void present() override {
    if (!SDL_GL_SwapWindow(context.window))
      throw std::runtime_error(SDL_GetError());
  }
  Image capture() const override;
  std::string adapter() const override {
    return std::string(
               reinterpret_cast<const char *>(glGetString(GL_RENDERER))) +
           " | " + reinterpret_cast<const char *>(glGetString(GL_VERSION));
  }
  bool wait_idle() override {
    glFinish();
    return true;
  }
  std::unique_ptr<RenderTimer> timer() override {
    GLint bits = 0;
    glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &bits);
    if (bits < 32)
      return {};
    return std::make_unique<ElapsedQuery>();
  }
  void enable_parallel_image_loading() override {
    images.parallel_loading = true;
  }
  void reset_cache() override {
    frozen_valid = false;
    planner.reset();
    star_owner.reset();
    geometry.clear();
    images.clear();
    mirrors.reset();
    fonts.glyphs.clear();
  }

private:
  OPENBUS_TRACE_LEAF void address(SamplerKey next) {
    if (next == active_sampler)
      return;
    using Mode = SamplerKey::Mode;
    if (next.mode == Mode::Border) {
      Color rgba{};
      for (std::size_t i = 0; i < rgba.size(); ++i)
        rgba[i] = next.rgba[i] / 255.f;
      glSamplerParameterfv(border_sampler, GL_TEXTURE_BORDER_COLOR,
                           rgba.data());
    }
    if (next.mode != active_sampler.mode) {
      const auto sampler = next.mode == Mode::Repeat ? 0u
                           : next.mode == Mode::Edge ? edge_sampler
                                                     : border_sampler;
      // Keep the shadow comparison (1), coverage mask (8) and
      // independently repeated terrain detail (9) untouched.
      for (unsigned unit : {0u, 2u, 3u, 4u, 5u, 6u, 7u, 11u, 12u, 13u})
        glBindSampler(unit, sampler);
    }
    active_sampler = next;
  }
  OPENBUS_TRACE_LEAF void submit(const Packet &packet) {
    const auto &mesh = packet.draw->mesh;
    const auto [it, inserted] = geometry.try_emplace(mesh.get(), mesh);
    const auto &gpu = it->second;
    if (inserted || active_vao != gpu.vao) {
      glBindVertexArray(gpu.vao);
      active_vao = gpu.vao;
    }
    const auto offset =
        std::uintptr_t(packet.part->first_index) * sizeof(std::uint32_t);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(packet.part->index_count),
                   GL_UNSIGNED_INT, reinterpret_cast<const void *>(offset));
  }
  void background(const Frame &, const Camera &, int w, int h);
  void shadow_map(const Frame &, const Plan &);
  void draw_world(const Frame &, const Camera &, const ViewPlan &);
  void effects(const Frame &, const Camera &, const ViewPlan &);
  void interface(const Frame &);
  void render_mirrors(const Frame &, const Plan &);
  void render_primary(const Frame &, const ViewPlan &);
  Stats render_scene(const Frame &, bool cache);
  void save_background();
  void restore_background();
  OPENBUS_TRACE_LEAF void bind(const Frame &f, unsigned unit,
                               const std::filesystem::path &p,
                               bool linear = false) {
    if (!cache_bindings || active_unit != unit) {
      glActiveTexture(GL_TEXTURE0 + unit);
      active_unit = unit;
    }
    const auto id = images.get(f, p, linear).id;
    if (!cache_bindings || bound_textures[unit] != id) {
      glBindTexture(GL_TEXTURE_2D, id);
      bound_textures[unit] = id;
    }
  }
};

void OpenGL::shadow_map(const Frame &f, const Plan &plan) {
  glBindFramebuffer(GL_FRAMEBUFFER, depth.fbo);
  glViewport(0, 0, depth.size, depth.size);
  glDepthMask(GL_TRUE);
  glEnable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glDisable(GL_CULL_FACE);
  glClear(GL_DEPTH_BUFFER_BIT);
  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(1.7f, 3);
  shadow.use();
  active_vao = 0;
  for (const auto &s : plan.casters) {
    auto &m = s.material();
    shadow.set("transform", light_vp * s.draw->world);
    shadow.set("cutout", m.alpha_test);
    if (m.alpha_test) {
      const auto &b = s.layers();
      bind(f, 0, m.texture);
      shadow.set("slide", b.u_offset, b.v_offset);
      shadow.set("reverseU", b.reverse_u);
      address(s.sampler());
      shadow.set("repeatScale", b.texture_scale);
      shadow.set("opacity", m.diffuse[3]);
      shadow.set("useAlphaMap", !b.transparency.empty());
      shadow.set("useCoverage", !b.coverage_mask.empty());
      if (!b.transparency.empty())
        bind(f, 6, b.transparency, true);
      if (!b.coverage_mask.empty())
        bind(f, 8, b.coverage_mask, true);
    }
    submit(s);
  }
  address({});
  glDisable(GL_POLYGON_OFFSET_FILL);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void OpenGL::background(const Frame &f, const Camera &camera, int w,
                        int height_px) {
  const auto &e = f.environment;
  glViewport(0, 0, w, height_px);
  glDisable(GL_CULL_FACE);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glDepthMask(GL_TRUE);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  if (!e.sky_enabled)
    return;
  const bool visible_stars = e.stars && !e.stars->empty() && e.starlight > 0;
  if (visible_stars) {
    stars.use();
    glBindVertexArray(star_vao);
    if (star_owner.lock() != e.stars) {
      glBindBuffer(GL_ARRAY_BUFFER, star_buffer);
      glBufferData(GL_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(e.stars->size() * sizeof(Star)),
                   e.stars->data(), GL_STATIC_DRAW);
      star_owner = e.stars;
    }
    stars.set("equatorToClip",
              camera.projection() * camera.view() * e.equator_to_world);
    stars.set("scale",
              std::clamp(static_cast<float>(height_px) / 720.f, 1.f, 4.f));
    glEnable(GL_PROGRAM_POINT_SIZE);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(e.stars->size()));
    glDisable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_BLEND);
    // The sky supplies the star transmission, including cloud cover.
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                        GL_ONE_MINUS_SRC_ALPHA);
  }
  sky.use();
  const auto z = normalized(camera.forward, {0, 0, 1});
  const auto x = normalized(cross(camera.up, z), {1, 0, 0});
  const float h = std::tan(camera.vertical_fov * pi / 360);
  sky.set("rightAxis", x * (h * camera.aspect));
  sky.set("upAxis", cross(z, x) * h);
  sky.set("forward", z);
  sky.set("zenith", e.zenith);
  sky.set("horizon", e.horizon);
  sky.set("sunlight", e.light);
  sky.set("sun", e.sun);
  sky.set("overcast", e.cloud);
  sky.set("seconds", e.seconds);
  sky.set("skyBlend", e.sky_blend);
  sky.set("skyExposure", e.sky_exposure);
  sky.set("moon", e.moon);
  sky.set("moonToWorld", e.moon_to_world);
  sky.set("moonlight", e.moonlight);
  sky.set("starlight", visible_stars ? e.starlight : 0.f);
  sky.set("hasSky", !e.sky_base.empty() && !e.sky_overlay.empty());
  sky.set("hasSun", !e.sun_texture.empty());
  bind(f, 0, e.sky_base);
  bind(f, 1, e.sky_overlay);
  bind(f, 2, e.sun_texture);
  bind(f, 3, e.moon_texture);
  sky.set("hasClouds", !e.cloud_texture.empty());
  sky.set("solidCloud", e.overcast_texture);
  if (!e.cloud_texture.empty()) {
    sky.set("cloudOrigin", e.cloud_origin(camera.position));
    bind(f, 4, e.cloud_texture);
  }
  glBindVertexArray(empty_vao);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  if (visible_stars) {
    glDisable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                        GL_ONE_MINUS_SRC_ALPHA);
  }
}

// Submit the planner's ordered passes with the camera's lighting and material
// state. Authored depth/blend ordering is preserved across every view.
void OpenGL::draw_world(const Frame &f, const Camera &camera,
                        const ViewPlan &view) {
  const auto &e = f.environment;
  surface.use();
  // Subtract the camera origin before transforming mesh vertices. Adding a
  // large tile coordinate to each vertex and subtracting it in the view
  // matrix rounds away sub-millimetre dashboard and display separation.
  // Keep world axes for lighting, but express all positions in this view's
  // local coordinate system, including secondary camera passes.
  auto orientation = camera.view();
  orientation.m[12] = orientation.m[13] = orientation.m[14] = 0;
  surface.set("vp", camera.projection() * orientation);
  surface.set("lightVP", light_vp * Mat4::translation(camera.position));
  surface.set("eye", Point3{});
  surface.set("sun", e.sun);
  surface.set("sunlight", e.light);
  surface.set("ambient", e.ambient);
  surface.set("overhead", e.overhead);
  surface.set("displayLighting", e.light_curves.has_value());
  surface.set("horizon", e.horizon);
  surface.set("fog", e.fog_density);
  surface.set("lampPosition", e.lamp_position - camera.position);
  surface.set("lampDirection", e.lamp_direction);
  surface.set("headlights", e.headlights);
  surface.set("lampRange", e.lamp_range);
  surface.set("lampColor", e.lamp_color);
  surface.set("lampInner", e.lamp_inner);
  surface.set("lampOuter", e.lamp_outer);
  std::array<Color, 20> points{}, intensities{};
  const auto count = std::min(f.lights.size(), points.size());
  for (std::size_t i = 0; i < count; ++i) {
    const auto &light = f.lights[i];
    auto [x, y, z] = light.position - camera.position;
    auto [r, g, b] = light.color;
    points[i] = {x, y, z, light.radius};
    intensities[i] = {r, g, b, light.map_light ? 1.f : 0.f};
  }
  surface.set("lightCount", static_cast<int>(count));
  if (count) {
    surface.colors("lightPosition[0]", std::span(points).first(count));
    surface.colors("lightColor[0]", std::span(intensities).first(count));
  }
  static_assert(max_contact_shadows == 32);
  std::array<Color, max_contact_shadows> centers{}, shapes{}, strengths{};
  for (std::size_t i = 0; i < f.contacts.size(); ++i) {
    const auto &c = f.contacts[i];
    const auto [x, y, z] = c.position - camera.position;
    const auto [a, b, d] = c.forward;
    centers[i] = {x, y, z, c.half_length};
    shapes[i] = {a, b, d, c.half_width};
    auto square = [](float v) { return v * v; };
    strengths[i] = {
        c.strength,
        square(c.half_width + .66f) + square(c.half_length + .66f) + .5f, 0, 0};
  }
  surface.set("contactCount", static_cast<int>(f.contacts.size()));
  if (!f.contacts.empty()) {
    surface.colors("contactCenter[0]",
                   std::span(centers).first(f.contacts.size()));
    surface.colors("contactShape[0]",
                   std::span(shapes).first(f.contacts.size()));
    surface.colors("contactStrength[0]",
                   std::span(strengths).first(f.contacts.size()));
  }
  surface.set("shadows", e.shadows);
  surface.set("wet", std::max(e.rain, e.ground_wetness));
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, depth.depth);

  // The background, mirror attachment and overlay also bind resources.
  // Track bindings only inside the world pass where all changes are known.
  active_vao = 0;
  active_unit = 14;
  bound_textures.fill(0);
  cache_bindings = true;

  // background() and shadow_map() also touch these states. Start unknown
  // for each view, then avoid reissuing identical per-packet state.
  std::optional<bool> double_sided, depth_test, depth_write;
  for (const auto &pass : view.passes) {
    const bool blend = pass.blend;
    if (blend)
      glEnable(GL_BLEND);
    else
      glDisable(GL_BLEND);
    surface.set("blending", blend);
    for (const auto &s : view.packets(pass)) {
      const Material &m = s.material();
      const MaterialBinding &b = s.layers();
      if (double_sided != m.double_sided) {
        double_sided = m.double_sided;
        if (m.double_sided)
          glDisable(GL_CULL_FACE);
        else
          glEnable(GL_CULL_FACE);
      }
      if (depth_test != b.depth_test) {
        depth_test = b.depth_test;
        if (b.depth_test)
          glEnable(GL_DEPTH_TEST);
        else
          glDisable(GL_DEPTH_TEST);
      }
      if (depth_write != s.depth_write(blend)) {
        depth_write = s.depth_write(blend);
        glDepthMask(s.depth_write(blend));
      }
      auto diffuse = m.diffuse;
      const auto &tint = s.draw->tint;
      diffuse[0] *= tint.x;
      diffuse[1] *= tint.y;
      diffuse[2] *= tint.z;
      auto world = s.draw->world;
      world.m[12] -= camera.position.x;
      world.m[13] -= camera.position.y;
      world.m[14] -= camera.position.z;
      surface.set("world", world);
      surface.set("receiveLamp", s.draw->receives_headlights);
      surface.set("receiveMap", s.draw->receives_map_light);
      surface.set("ground", s.draw->ground);
      surface.set("diffuse", diffuse);
      surface.set("specular", m.specular);
      const bool lit = s.night_enabled(e);
      surface.set("emissive", lit ? m.emissive + b.night_emission : m.emissive);
      surface.set("power", m.power);
      surface.set("twoSided", m.double_sided);
      surface.set("cutout", m.alpha_test);
      surface.set("slide", b.u_offset, b.v_offset);
      address(s.sampler());
      surface.set("reflection", b.reflection);
      surface.set("bump", b.bump);
      bind(f, 0, m.texture);
      int layers = !m.texture.empty() && m.texture.native().front() == ':' &&
                           m.texture.generic_string().starts_with(":mirror/")
                       ? 256
                       : 0;
      if (b.text_index >= 0)
        layers |= 512;
      if (b.reverse_u)
        layers |= 2048;
      if (lit && !b.night_map.empty()) {
        bind(f, 2, b.night_map);
        layers |= 1;
      }
      if (!b.light_map.empty() && b.light >= .5f) {
        bind(f, 3, b.light_map, true);
        layers |= 2;
      }
      for (unsigned n = 0; n < 3 && n < b.extra_light_maps.size(); ++n) {
        bind(f, 11 + n, b.extra_light_maps[n], true);
        layers |= 4096 << n;
      }
      if (!b.environment.empty() && b.reflection > 0) {
        bind(f, 4, b.environment);
        layers |= 4;
        if (!b.environment_mask.empty()) {
          bind(f, 5, b.environment_mask, true);
          layers |= 8;
        }
      }
      if (!b.transparency.empty()) {
        bind(f, 6, b.transparency, true);
        layers |= 16;
      }
      if (!b.bump_map.empty() && b.bump != 0) {
        bind(f, 7, b.bump_map, true);
        layers |= 32;
      }
      if (!b.coverage_mask.empty()) {
        bind(f, 8, b.coverage_mask, true);
        layers |= 64;
      }
      if (!b.detail_map.empty()) {
        bind(f, 9, b.detail_map);
        layers |= 128;
      }
      if (const auto &map = s.draw->ground_light;
          map && s.draw->ground && s.draw->receives_map_light) {
        const auto glow = std::clamp(.38f - e.sun.y * 5, 0.f, 1.f);
        if (glow > 0) {
          bind(f, 10, map->image, true);
          surface.set("groundRegion", Color{map->origin.x - camera.position.x,
                                            map->origin.z - camera.position.z,
                                            1 / map->width, glow});
          layers |= 1024;
        }
      }
      surface.set("repeats", b.texture_scale, b.detail_scale);
      surface.set("layers", layers);
      submit(s);
    }
  }
  cache_bindings = false;
  address({});
  glDepthMask(GL_TRUE);
}

void OpenGL::effects(const Frame &f, const Camera &camera,
                     const ViewPlan &view) {
  const auto &e = f.environment;
  if (e.rain <= .001f && f.flares.empty() && view.particles.empty())
    return;
  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  glDisable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  glBindVertexArray(empty_vao);
  const auto vp = camera.projection() * camera.view();
  const auto z = normalized(camera.forward, {0, 0, 1});
  const auto x = normalized(cross(camera.up, z), {1, 0, 0});
  const auto y = cross(z, x);
  if (!view.particles.empty()) {
    sprites.clear();
    sprites.reserve(view.particles.size());
    for (auto *p : view.particles)
      sprites.push_back(
          {{p->position.x, p->position.y, p->position.z, p->radius},
           {p->color.x, p->color.y, p->color.z, p->opacity},
           p->rotation,
           p->aspect});
    glBindVertexArray(particle_vao);
    glBindBuffer(GL_ARRAY_BUFFER, particle_buffer);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(sprites.size() * sizeof(Sprite)),
                 sprites.data(), GL_STREAM_DRAW);
    particles.use();
    particles.set("vp", vp);
    particles.set("eye", camera.position);
    particles.set("rightAxis", x);
    particles.set("upAxis", y);
    particles.set("horizon", e.horizon);
    particles.set("fog", e.fog_density);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4,
                          static_cast<GLsizei>(sprites.size()));
    glBindVertexArray(empty_vao);
  }
  if (!f.flares.empty()) {
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    flares.use();
    flares.set("vp", vp);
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
      flares.set("center", lamp.position + toward * lamp.depth_offset);
      flares.set("rightAxis", x * glare);
      flares.set("upAxis", y * glare);
      flares.set("light", lamp.color * (visibility * attenuation));
      flares.set("star", lamp.star);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                        GL_ONE_MINUS_SRC_ALPHA);
  }
  if (e.rain > .001f) {
    weather.use();
    weather.set("vp", vp);
    weather.set("eye", camera.position);
    weather.set("aspect", camera.aspect);
    weather.set("amount", std::clamp(e.rain, 0.f, 1.f));
    weather.set("hasSprite", !e.precipitation_texture.empty());
    weather.set("sprite", 0);
    if (!e.precipitation_texture.empty())
      bind(f, 0, e.precipitation_texture);
    weather.set("vehicleCenter", e.vehicle_center);
    weather.set("vehicleSize", e.vehicle_half_size);
    weather.set("vehicleForward", e.vehicle_forward);
    weather.set("snow", e.snow);
    weather.set("wind", e.wind);
    weather.set("seconds", e.seconds);
    weather.set("light", std::clamp(e.ambient.y * 2.1f + e.headlights * .26f,
                                    .15f, 1.f));
    const auto count =
        static_cast<GLsizei>(17000 * std::clamp(e.rain, 0.f, 1.f));
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4,
                          e.snow ? count : std::min(count, 10000));
  }
  glDepthMask(GL_TRUE);
}
void OpenGL::interface(const Frame &f) {
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  glBindVertexArray(empty_vao);
  glActiveTexture(GL_TEXTURE0);
  overlay.use();
  overlay.set("viewport", static_cast<float>(width),
              static_cast<float>(height));
  using Kind = Overlay::Kind;
  for (auto &item : f.ui.items) {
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
      glBindTexture(GL_TEXTURE_2D, bitmap.id);
      ux = static_cast<float>(bitmap.width);
      vy = static_cast<float>(bitmap.height);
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
      bind(f, 0, item.texture);
      break;
    }
    overlay.set("tint", item.color);
    overlay.set("origin", x, y);
    overlay.set("u", ux, uy);
    overlay.set("v", vx, vy);
    overlay.set("extent", ux, vy);
    overlay.set("radius", radius);
    overlay.set("mode", mode);
    if (item.kind == Kind::Triangle)
      glDrawArrays(GL_TRIANGLES, 0, 3);
    else
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }
}

void OpenGL::render_mirrors(const Frame &f, const Plan &plan) {
  for (std::size_t i = 0; i < f.mirrors.size(); ++i) {
    const auto &mirror = f.mirrors[i];
    if (!plan.mirrors[i].updated) {
      // Keep cached targets resident even when their update interval is long.
      images.cache.at(mirror.texture).last = images.frame;
      continue;
    }
    // Flip both axes. This combines horizontal reflection with GL's
    // bottom-left framebuffer to top-left texture conversion.
    Camera c = mirror.camera;
    c.up = -c.up;
    mirror_target.attach(images, mirror);
    background(f, c, mirror.width, mirror.height);
    draw_world(f, c, plan.mirrors[i]);
    effects(f, c, plan.mirrors[i]);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
void OpenGL::render_primary(const Frame &f, const ViewPlan &view) {
  background(f, f.camera, width, height);
  draw_world(f, f.camera, view);
  effects(f, f.camera, view);
}

void OpenGL::save_background() {
  if (!frozen_fbo) {
    glGenFramebuffers(1, &frozen_fbo);
    glGenRenderbuffers(1, &frozen_color);
  }
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, frozen_fbo);
  if (width != frozen_width || height != frozen_height) {
    glBindRenderbuffer(GL_RENDERBUFFER, frozen_color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, frozen_color);
    frozen_width = width;
    frozen_height = height;
  }
  if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    throw std::runtime_error("frozen background buffer unavailable");
  glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
                    GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  frozen_valid = true;
}

void OpenGL::restore_background() {
  glBindFramebuffer(GL_READ_FRAMEBUFFER, frozen_fbo);
  glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
                    GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glViewport(0, 0, width, height);
}

Stats OpenGL::render(const Frame &f) { return render_scene(f, false); }

Stats OpenGL::render_frozen(const Frame &f, bool reuse) {
  if (!reuse || !frozen_valid || frozen_width != f.width ||
      frozen_height != f.height) {
    frozen_stats = render_scene(f, true);
    return frozen_stats;
  }
  restore_background();
  fonts.sweep();
  interface(f);
  if (const auto error = glGetError(); error != GL_NO_ERROR)
    throw std::runtime_error("OpenGL error " + std::to_string(error));
  return frozen_stats;
}

Stats OpenGL::render_scene(const Frame &f, bool cache) {
  frozen_valid = false;
  width = f.width;
  height = f.height;
  if (images.mipmaps != f.mipmaps) {
    images.set_mipmaps(f.mipmaps);
    const auto filter = f.mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
    for (auto sampler : {coverage_sampler, edge_sampler, border_sampler})
      glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, filter);
    if (epoxy_has_gl_extension("GL_EXT_texture_filter_anisotropic")) {
      float limit = 1;
      glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &limit);
      for (auto sampler : {edge_sampler, border_sampler})
        glSamplerParameterf(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT,
                            f.mipmaps ? std::min(8.f, limit) : 1.f);
    }
  }
  std::erase_if(geometry,
                [](const auto &item) { return item.second.owner.expired(); });
  images.sweep();
  fonts.sweep();
  const auto &plan = planner.prepare(f, mirrors.select(f));
  images.prefetch(f, plan);
  Stats stats = plan.stats();
  const bool overlay_only =
      !f.environment.sky_enabled && !f.environment.shadows &&
      f.environment.rain <= .001f && f.draws.empty() && f.mirrors.empty() &&
      f.flares.empty() && f.particles.empty();
  if (overlay_only) {
    background(f, f.camera, width, height);
  } else {
    light_vp = sun_matrix(f);
    if (f.environment.shadows)
      shadow_map(f, plan);
    if (!f.mirrors.empty())
      render_mirrors(f, plan);
    render_primary(f, plan.main);
  }
  if (cache)
    save_background();
  interface(f);
  stats.resident_meshes = geometry.size();
  stats.textures = images.size();
  stats.missing_textures = images.errors;
  if (const auto error = glGetError(); error != GL_NO_ERROR)
    throw std::runtime_error("OpenGL error " + std::to_string(error));
  return stats;
}

Image OpenGL::capture() const {
  if (width <= 0 || height <= 0)
    throw std::logic_error("render a frame before capturing");
  const auto row = std::size_t(width) * 4;
  Image image{width, height, {}};
  image.rgba.resize(row * std::size_t(height));
  glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE,
               image.rgba.data());
  if (glGetError() != GL_NO_ERROR)
    throw std::runtime_error("OpenGL readback failed");
  for (int y = 0; y < height / 2; ++y) {
    auto *a = image.rgba.data() + std::size_t(y) * row;
    auto *b = image.rgba.data() + std::size_t(height - 1 - y) * row;
    std::swap_ranges(a, a + row, b);
  }
  return image;
}
} // namespace
std::unique_ptr<Device> opengl(SDL_Window *window, ImageLoader loader,
                               bool vsync) {
  return std::make_unique<OpenGL>(window, std::move(loader), vsync);
}
Backend desktop_backend() {
  setup_gl();
  return {"OpenGL", SDL_WINDOW_OPENGL, &opengl};
}
} // namespace openbus::render
