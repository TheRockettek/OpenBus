#include "plan.hpp"
#include "platform/frame_thread.hpp"
#include "platform/trace_detail.hpp"

#include <atomic>
#include <bit>
#include <limits>
#include <numbers>
#include <numeric>
#include <ranges>
#include <semaphore>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_set>
#include <utility>

namespace openbus::render {
namespace {
constexpr float primary_refine_radius = 20.f;
constexpr float caster_distance = 118.f;
constexpr auto dynamic_materials = std::numeric_limits<std::uint32_t>::max();

// Two close views can only disagree on visibility near a clip plane.
// Use the actual view matrices, including translation, to cover roll and
// nearly vertical views. Other projections retain the full comparison.
bool same_projection(const Camera &a, const Camera &b) {
  return a.shift_x == 0 && a.shift_y == 0 && b.shift_x == 0 && b.shift_y == 0 &&
         a.vertical_fov == b.vertical_fov && a.aspect == b.aspect &&
         a.near_plane == b.near_plane && a.far_plane == b.far_plane &&
         a.vertical_fov <= 150 && a.aspect <= 4;
}
bool small_view_change(const Camera &a, const Camera &b) {
  if (!same_projection(a, b))
    return false;
  const auto x = a.view(), y = b.view();
  for (unsigned i = 0; i < 12; ++i)
    if (std::abs(x.m[i] - y.m[i]) > .00001f)
      return false;
  for (unsigned i = 12; i < 15; ++i)
    if (std::abs(x.m[i]) > 16384 || std::abs(x.m[i] - y.m[i]) > .125f)
      return false;
  return true;
}

bool within_candidate_view(const Camera &a, const Camera &b) {
  if (!same_projection(a, b) || length(a.position - b.position) > 6)
    return false;
  const auto x = a.view(), y = b.view();
  for (unsigned i = 0; i < 3; ++i) {
    const Point3 axis{x.m[i] - y.m[i], x.m[4 + i] - y.m[4 + i],
                      x.m[8 + i] - y.m[8 + i]};
    if (dot(axis, axis) > .04f * .04f)
      return false;
  }
  return true;
}
bool bounded_sphere(Bounds b) {
  return std::abs(b.center.x) <= 16384 && std::abs(b.center.y) <= 16384 &&
         std::abs(b.center.z) <= 16384 && b.radius <= 16384;
}

// For bounded coordinates the change in each camera-space component is
// at most 3 * 16384 * 1e-5 + .125 before rounding. Even a side plane mixes
// at most two such components with unit normal. Allow two metres, including
// float evaluation error. Larger coordinates are always retested.
bool near_boundary(const Frustum &view, Bounds b) {
  if (!bounded_sphere(b))
    return true;
  if (!view.visible(b.center, b.radius + 2))
    return false;
  const float inset =
      b.radius < primary_refine_radius ? b.radius - 2 : -b.radius - 2.05f;
  return !view.visible(b.center, inset);
}

OPENBUS_TRACE_LEAF bool blended(const Material &m) {
  return m.blend || (m.diffuse[3] < .999f && !m.alpha_test);
}

OPENBUS_TRACE_LEAF bool generated(const Material &m) {
  return !m.texture.empty() && m.texture.native().front() == ':';
}

OPENBUS_TRACE_LEAF bool same_material(const Packet &a, const Packet &b) {
  if (a.part->material == b.part->material)
    return true;
  if (a.material() != b.material())
    return false;
  const auto &left = a.layers();
  const auto &right = b.layers();
  return &left == &right || left == right;
}
// Light clip space spans [-1,1] on all axes. Leave a texel of margin
// for projection rounding and the shadow map's depth bias.
OPENBUS_TRACE_LEAF bool shadow_visible(Point3 center, Point3 half,
                                       const Mat4 &light) {
  const auto p = light.point(center);
  constexpr float edge = 1.f + 2.f / shadow_extent;
  const auto extent = [&](std::size_t row) {
    return edge + std::abs(light.m[row] * half.x) +
           std::abs(light.m[4 + row] * half.y) +
           std::abs(light.m[8 + row] * half.z);
  };
  return std::abs(p.x) <= extent(0) && std::abs(p.y) <= extent(1) &&
         std::abs(p.z) <= extent(2);
}
OPENBUS_TRACE_LEAF bool shadow_candidate(Bounds b, float distance,
                                         const Mat4 &light) {
  return distance <= caster_distance + b.radius &&
         shadow_visible(b.center, {b.radius, b.radius, b.radius}, light);
}
OPENBUS_TRACE_LEAF void require(bool holds, const char *what) {
  if (!holds)
    throw std::invalid_argument(what);
}
OPENBUS_TRACE_LEAF bool finite(float x) { return std::isfinite(x); }
OPENBUS_TRACE_LEAF bool finite(Point3 p) {
  return finite(p.x) && finite(p.y) && finite(p.z);
}
template <std::size_t N>
OPENBUS_TRACE_LEAF bool finite(const std::array<float, N> &a) {
  for (float x : a)
    if (!finite(x))
      return false;
  return true;
}
void check_camera(const Camera &c) {
  c.projection();
  require(finite(c.position) && finite(c.forward) && finite(c.up) &&
              length(cross(c.forward, c.up)) > 1.e-6f,
          "invalid camera basis");
}
void check_material(const Material &m) {
  require(finite(m.diffuse) && finite(m.power) && finite(m.specular) &&
              finite(m.emissive),
          "nonfinite material");
}
// Keep validation visible as a single timing boundary. Scalar checks
// deliberately stay in this scope instead of creating a slice per value.
void validate_frame(const Frame &f) {
  require(f.width > 0 && f.height > 0, "invalid viewport");
  check_camera(f.camera);
  require(finite(f.min_object_size) && f.min_object_size >= 0 &&
              finite(f.min_mirror_object_size) &&
              f.min_mirror_object_size >= 0 && finite(f.mirror_min_pixels) &&
              f.mirror_min_pixels >= 0,
          "invalid object culling thresholds");
  const auto &sky = f.environment;
  if (const auto &curves = sky.light_curves)
    require(finite(curves->primary) && finite(curves->secondary) &&
                finite(curves->diffuse) && curves->switch_brightness >= 0 &&
                curves->switch_brightness <= 1,
            "nonfinite light curves");
  require(finite(sky.sun) && finite(sky.moon) && finite(sky.light) &&
              finite(sky.ambient) && finite(sky.overhead) &&
              finite(sky.zenith) && finite(sky.horizon) &&
              finite(sky.equator_to_world.m) && finite(sky.moon_to_world.m) &&
              sky.sky_blend >= 0 && sky.sky_blend <= 1 && sky.starlight >= 0 &&
              sky.starlight <= 1 && sky.moonlight >= 0 && sky.moonlight <= 1 &&
              finite(sky.sky_exposure) && sky.sky_exposure >= 0 &&
              finite(sky.wind) && finite(sky.cloud_period) &&
              sky.cloud_period > 0 && finite(sky.cloud_height) &&
              sky.cloud_height >= 0 && finite(sky.fog_density) &&
              finite(sky.cloud) && finite(sky.seconds) && finite(sky.rain),
          "invalid sky parameters");
  if (sky.stars) {
    require(sky.stars->size() <= 65535, "too many stars");
    for (const auto &star : *sky.stars)
      require(finite(star.direction) && finite(star.color) &&
                  star.diameter >= 0 && finite(star.diameter),
              "invalid catalogue star");
  }
  require(f.contacts.size() <= max_contact_shadows, "too many contact shadows");
  for (const auto &shadow : f.contacts) {
    require(finite(shadow.position) && finite(shadow.forward) &&
                std::abs(length(shadow.forward) - 1) < .001f &&
                std::abs(shadow.forward.y) < .95f &&
                finite(shadow.half_width) && shadow.half_width > 0 &&
                finite(shadow.half_length) && shadow.half_length > 0 &&
                shadow.strength >= 0 && shadow.strength <= 1,
            "invalid contact shadow");
  }
  std::set<std::filesystem::path> names;
  for (const auto &mirror : f.mirrors) {
    check_camera(mirror.camera);
    require(!mirror.texture.empty() && mirror.width > 0 && mirror.height > 0,
            "invalid mirror target");
    require(names.insert(mirror.texture).second, "duplicate mirror target");
  }
  for (const auto &p : f.particles)
    require(finite(p.position) && finite(p.color) && finite(p.radius) &&
                finite(p.opacity) && finite(p.rotation) && finite(p.aspect) &&
                p.aspect > 0 && p.radius >= 0 && p.opacity >= 0 &&
                p.opacity <= 1,
            "invalid particle");
}
} // namespace

const MaterialBinding &Packet::layers() const {
  static const MaterialBinding empty;
  return draw->material_bindings().empty()
             ? empty
             : draw->material_bindings().at(part->material);
}

OPENBUS_TRACE_LEAF bool Packet::night_enabled(const Environment &sky) const {
  const auto &b = layers();
  if (b.night_active)
    return true;
  if (b.night_map.empty() && dot(b.night_emission, b.night_emission) == 0)
    return false;
  return sky.night_factor(b.night_mode, draw->placement) > 0;
}

Stats Plan::stats() const {
  Stats s;
  s.visible = main.visible;
  s.culled = main.culled;
  s.calls = main.opaque.size() + main.transparent.size();
  s.triangles = main.triangles;
  for (const auto &mirror : mirrors) {
    if (mirror.updated)
      ++s.mirrors;
    s.mirror_triangles += mirror.triangles;
  }
  return s;
}

// Start only after publishing immutable draw data. Join every task, including
// the failure path, before its borrowed frame or captured context can expire.
struct Planner::Worker {
  std::binary_semaphore request{0}, complete{0};
  std::function<void()> task;
  std::exception_ptr failure;
  std::jthread thread;

  Worker()
      : thread([this] {
          platform::FrameThread placement;
          for (;;) {
            request.acquire();
            if (!task)
              return;
            try {
              task();
            } catch (...) {
              failure = std::current_exception();
            }
            complete.release();
          }
        }) {}
  ~Worker() {
    task = {};
    request.release();
    thread.join();
  }
  void begin(std::function<void()> work) {
    task = std::move(work);
    failure = {};
    request.release();
  }
  OPENBUS_TRACE_BOUNDARY std::exception_ptr wait_for_view() {
    complete.acquire();
    task = {};
    return failure;
  }
};

void Planner::WorkList::append(const WorkList &tail) {
  const auto offset = submissions.size();
  submissions.insert(submissions.end(), tail.submissions.begin(),
                     tail.submissions.end());
  for (std::size_t stage = 0; stage < groups.size(); ++stage) {
    auto &out = groups[stage];
    const auto &in = tail.groups[stage];
    if (out.size() + in.size() > out.capacity())
      out.reserve(std::max(out.size() + in.size(), out.capacity() * 2));
    for (auto group : in) {
      group.first += offset;
      out.push_back(group);
    }
  }
}

Planner::Planner() = default;
Planner::~Planner() = default;

OPENBUS_TRACE_LEAF void
Planner::Entry::append_materials(const Draw &draw,
                                 std::vector<MaterialUse> &out) {
  const auto &sections = draw.mesh->parts;
  const auto &shared = draw.shared_materials;
  const bool plain = !shared && draw.overrides.empty() && draw.bindings.empty();
  // A streamed revision changes the ordering of draws, but most meshes and
  // their immutable materials survive. Copy results into plan-owned storage
  // so a second placement can safely select another paint for the same mesh.
  if (!uses.empty() && (plain ? original : shared && frozen.lock() == shared)) {
    out.insert(out.end(), uses.begin(), uses.end());
    return;
  }
  const auto start = out.size();
  for (std::size_t i = 0; i < sections.size(); ++i) {
    const Packet next{&draw, &sections[i], 0};
    const auto &m = next.material();
    auto preceding = Match::Unknown;
    if (i && !blended(m)) {
      const Packet prev{&draw, &sections[i - 1], 0};
      preceding = same_material(prev, next) ? Match::Equal : Match::Different;
    }
    out.push_back({preceding, blended(m), generated(m)});
  }
  if (plain || shared) {
    uses.assign(out.begin() + static_cast<std::ptrdiff_t>(start), out.end());
    original = plain;
    frozen = shared;
  }
}

void Planner::reset() {
  cache.clear();
  sweeps = 0;
  result = {};
  batches.clear();
  world.clear();
  materials.clear();
  prepared_prefix.reset();
  occlusion.reset();
  prefix_mirrors = prefix_shadows = false;
  scratch = {};
  mirror_scratch.clear();
  shadow_range = {};
  shadow_worker.reset();
  for (auto &worker : workers)
    worker.reset();
}

// Resolve geometry and transform its bounds once, then reuse those entries
// for the primary view and every due mirror.
void Planner::prepare_draws(const Frame &f, bool prepare_mirrors) {
  // Validate potentially recycled addresses on every lookup. Reclaim other
  // expired entries periodically, avoiding a scan of all the static meshes.
  if (++sweeps == 32) {
    std::erase_if(cache,
                  [](const auto &item) { return item.second.owner.expired(); });
    sweeps = 0;
  }
  // The presentation-owned prefix keeps both transforms and mesh ownership
  // stable. A new prefix, independent frame or newly needed primitive bounds
  // must go through full validation and preparation again.
  auto prefix = f.static_prefix;
  if (prefix && (prefix->owner != &f || prefix->data != f.draws.data() ||
                 prefix->count > f.draws.size()))
    prefix.reset();
  const auto previous = std::exchange(prepared_prefix, {});
  const bool reuse = prefix && prefix == previous &&
                     (!prepare_mirrors || prefix_mirrors) &&
                     (!f.environment.shadows || prefix_shadows);
  if (reuse)
    world.resize(prefix->count);
  else {
    world.clear();
    materials.clear();
  }
  world.reserve(f.draws.size());
  for (const auto &draw : std::span(f.draws).subspan(world.size())) {
    require(bool(draw.mesh), "missing draw geometry");
    require(!draw.model_origin || finite(*draw.model_origin),
            "nonfinite model origin");
    if (const auto &light = draw.ground_light)
      require(!light->image.empty() && finite(light->origin) &&
                  finite(light->width) && light->width >= 1.f,
              "invalid ground-light region");
    auto it = cache.find(draw.mesh.get());
    if (it != cache.end() && it->second.owner.expired()) {
      cache.erase(it);
      it = cache.end();
    }
    if (it == cache.end()) {
      validate(*draw.mesh);
      for (const auto &material : draw.mesh->materials)
        check_material(material);
      it = cache
               .emplace(draw.mesh.get(),
                        Entry{draw.mesh, bounds(*draw.mesh), {}, {}, {}})
               .first;
    }
    const auto size = draw.mesh->materials.size();
    require(draw.material_overrides().empty() ||
                draw.material_overrides().size() == size,
            "incomplete draw material overrides");
    require(draw.material_bindings().empty() ||
                draw.material_bindings().size() == size,
            "incomplete draw material bindings");
    require(finite(draw.world.m) && finite(draw.tint),
            "invalid draw transform or tint");
    auto b = transform(it->second.local, draw.world);
    if (!finite(b.center) || !finite(b.radius)) {
      const auto &local = it->second.local;
      std::ostringstream diagnostic;
      diagnostic << "invalid transformed bounds for draw " << world.size()
                 << " placement " << draw.placement << " vertices "
                 << draw.mesh->vertices.size() << " center " << local.center.x
                 << ' ' << local.center.y << ' ' << local.center.z << " radius "
                 << local.radius << " material " << draw.material(0).name
                 << " texture " << draw.material(0).texture << " transform";
      for (float x : draw.world.m)
        diagnostic << ' ' << x;
      throw std::invalid_argument(diagnostic.str());
    }
    if ((prepare_mirrors || (f.environment.shadows && draw.casts_shadow) ||
         b.radius >= primary_refine_radius) &&
        it->second.parts.empty()) {
      const auto &mesh = *draw.mesh;
      auto &parts = it->second.parts;
      parts.reserve(mesh.parts.size());
      for (const auto &part : mesh.parts) {
        if (part.index_count == 0) {
          parts.push_back({{}, {}, 0});
          continue;
        }
        Point3 lo = mesh.vertices[mesh.indices[part.first_index]].position;
        Point3 hi = lo;
        const auto end = std::size_t(part.first_index) + part.index_count;
        for (auto i = std::size_t(part.first_index); i < end; ++i) {
          const auto p = mesh.vertices[mesh.indices[i]].position;
          lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
          hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        const auto half = (hi - lo) * .5f;
        parts.push_back({(lo + hi) * .5f, half, length(half)});
      }
    }
    auto offset = dynamic_materials;
    if (prefix && world.size() < prefix->count &&
        draw.mesh->parts.size() <= dynamic_materials - materials.size()) {
      offset = static_cast<std::uint32_t>(materials.size());
      it->second.append_materials(draw, materials);
    }
    const bool size_culling = !draw.ground && draw.stage != RenderStage::Cab &&
                              draw.stage > RenderStage::Surface;
    world.push_back({b, &it->second, offset, size_culling, draw.casts_shadow});
  }
  if (!prefix || !(f.spatial_culling || f.mirror_hierarchy) || !reuse) {
    leaves.clear();
    branches.clear();
  }
  if (prefix && (f.spatial_culling || f.mirror_hierarchy) && leaves.empty()) {
    // A loose parent sphere is sufficient. Non-local coordinates force
    // descent so that rounding cannot reject a borderline object.
    const auto build = [](auto &nodes, std::size_t count, auto child) {
      for (std::size_t i = 0; i < count; i += leaf_size) {
        const auto end = std::min(count, i + leaf_size);
        Point3 center{};
        for (auto j = i; j < end; ++j)
          center = center + child(j).center;
        center = center * (1.f / static_cast<float>(end - i));
        float radius = 0;
        for (auto j = i; j < end; ++j) {
          const auto b = child(j);
          if (!bounded_sphere(b)) {
            radius = std::numeric_limits<float>::infinity();
            break;
          }
          radius = std::max(radius, length(b.center - center) + b.radius);
        }
        nodes.push_back({center, radius + .25f});
      }
    };
    build(leaves, prefix->count, [&](auto i) { return world[i].sphere; });
    build(branches, leaves.size(), [&](auto i) { return leaves[i]; });
  }
  prepared_prefix = std::move(prefix);
  if (!prepared_prefix || !f.static_occlusion)
    occlusion.reset();
  else if (!occlusion || occlusion->prefix != prepared_prefix) {
    auto geometry = std::make_unique<Occlusion>();
    geometry->prefix = prepared_prefix;
    for (std::size_t i = 0; i < prepared_prefix->count; ++i) {
      auto &mesh = *world[i].mesh;
      geometry->add(f.draws[i], world[i].sphere, mesh.local.radius, mesh.walls);
    }
    occlusion = std::move(geometry);
  }
  prefix_mirrors = prepare_mirrors || (reuse && prefix_mirrors);
  prefix_shadows = f.environment.shadows || (reuse && prefix_shadows);
}

void Planner::validate_images(const Frame &f) {
  for (const auto &mirror : f.mirrors)
    require(!f.images.contains(mirror.texture),
            "duplicate mirror or image target");
  for (const auto &[path, ptr] : f.images) {
    require(ptr && !path.empty(), "invalid generated image");
    validate(*ptr);
  }
}

const Plan &Planner::prepare(const Frame &f,
                             std::span<const std::uint8_t> mirror_updates) {
  validate_images(f);
  return prepare_world(f, mirror_updates);
}

const Plan &Planner::prepare_world(const Frame &f,
                                   std::span<const std::uint8_t> mirror_updates,
                                   const ShadowReady &shadow_ready,
                                   const MirrorsReady &mirrors_ready) {
  require(mirror_updates.empty() || mirror_updates.size() == f.mirrors.size(),
          "invalid mirror update mask");
  const bool prepare_mirrors =
      !f.mirrors.empty() &&
      (mirror_updates.empty() ||
       std::any_of(mirror_updates.begin(), mirror_updates.end(),
                   [](auto update) { return update != 0; }));
  validate_frame(f);
  prepare_draws(f, prepare_mirrors);
  result.mirrors.resize(f.mirrors.size());
  mirror_scratch.resize(f.mirrors.size());
  batches.resize(f.mirrors.size() + 1);
  const bool parallel =
      f.draws.size() >= 1500 && std::thread::hardware_concurrency() >= 3;
  std::size_t running = 0;
  // The depth pass can be consumed immediately on the device thread.
  // For larger worlds, overlap the light frustum with both colour views.
  // A moving sun must not invalidate a stationary colour view when a
  // planner-only consumer does not request early publication.
  const bool early =
      (shadow_ready || (prepared_prefix && prepared_prefix->count >= 1500)) &&
      f.environment.shadows && f.draws.size() >= 2000 &&
      std::thread::hardware_concurrency() >= 6;
  if (early && !shadow_worker) {
    try {
      shadow_worker = std::make_unique<Worker>();
    } catch (const std::system_error &) {
      // The primary view also supports collecting the same packets inline.
    }
  }
  const bool split = early && shadow_worker;
  if (split)
    shadow_worker->begin([&] { shadow_view(f, shadow_ready); });
  // Start up to two due mirror plans, then prepare the main view on the
  // calling thread. Small frames keep the cheaper serial path.
  // The last completed view acquires all earlier writes, including cleared
  // entries for skipped views. Failure leaves the range unpublished.
  std::atomic<std::size_t> pending{f.mirrors.size()};
  const auto finish_mirror = [&] {
    if (mirrors_ready && pending.fetch_sub(1, std::memory_order_acq_rel) == 1)
      mirrors_ready(result.mirrors);
  };
  std::exception_ptr failure;
  try {
    for (std::size_t i = 0; i < f.mirrors.size(); ++i) {
      auto &mirror = result.mirrors[i];
      if (mirror_updates.empty() || mirror_updates[i]) {
        if (parallel && running < workers.size()) {
          auto &worker = workers[running];
          if (!worker)
            try {
              worker = std::make_unique<Worker>();
            } catch (const std::system_error &) {
              // Limited hosts can still prepare the same view locally.
            }
          if (worker) {
            worker->begin([&, i] {
              mirror_view(f, i, result.mirrors[i], mirror_scratch[i]);
              finish_mirror();
            });
            ++running;
            continue;
          }
        }
        mirror_view(f, i, mirror, mirror_scratch[i]);
      } else {
        mirror.opaque.clear();
        mirror.transparent.clear();
        mirror.passes.clear();
        mirror.particles.clear();
        mirror.visible = mirror.culled = mirror.triangles = mirror.occluded = 0;
        mirror.updated = false;
        mirror.planning = {};
      }
      finish_mirror();
    }
    primary_view(f, split ? nullptr : &shadow_ready);
  } catch (...) {
    failure = std::current_exception();
  }
  if (split) {
    const auto error = shadow_worker->wait_for_view();
    if (!failure)
      failure = error;
  }
  for (std::size_t i = 0; i < running; ++i) {
    const auto error = workers[i]->wait_for_view();
    if (!failure)
      failure = error;
  }
  if (failure)
    std::rethrow_exception(failure);
  return result;
}

void Planner::append_caster(const Packet &packet, const PartBounds &box,
                            const Mat4 &local_light) {
  if (shadow_visible(box.center, box.half, local_light))
    result.casters.push_back(packet);
}

void Planner::shadow_view(const Frame &f, const ShadowReady &ready) {
  const auto light = sun_matrix(f);
  result.casters.clear();
  const auto collect = [&](std::size_t i) {
    const auto &prepared = world[i];
    if (!prepared.casts_shadow)
      return;
    const auto b = prepared.sphere;
    const float distance = length(b.center - f.camera.position);
    if (!shadow_candidate(b, distance, light))
      return;
    const auto &draw = f.draws[i];
    const auto local_light = light * draw.world;
    const auto *uses = prepared.materials == dynamic_materials
                           ? nullptr
                           : materials.data() + prepared.materials;
    for (std::size_t j = 0; j < draw.mesh->parts.size(); ++j) {
      const auto &part = draw.mesh->parts[j];
      const Packet sub{&draw, &part, distance};
      if (!part.index_count || (uses ? uses[j].blend : blended(sub.material())))
        continue;
      append_caster(sub, prepared.mesh->parts[j], local_light);
    }
  };
  // Only immutable draws can enter this index. Keep 32 m of travel in
  // reserve and rebuild after 24 m. The exact current distance, light
  // projection and per-part tests still run for every possible caster.
  const auto fixed = prepared_prefix ? prepared_prefix->count : 0;
  if (fixed) {
    auto &range = shadow_range;
    if (range.prefix != prepared_prefix ||
        length(f.camera.position - range.anchor) > 24) {
      range.prefix.reset();
      range.anchor = f.camera.position;
      range.candidates.clear();
      for (std::size_t i = 0; i < fixed; ++i) {
        const auto &draw = world[i];
        const auto &b = draw.sphere;
        if (draw.casts_shadow &&
            length(b.center - range.anchor) <=
                caster_distance + 32.f + b.radius * 1.00001f)
          range.candidates.push_back(i);
      }
      range.prefix = prepared_prefix;
    }
    for (const auto i : range.candidates)
      collect(i);
  }
  for (std::size_t i = fixed; i < world.size(); ++i)
    collect(i);
  if (ready)
    ready(result.casters);
}

void Planner::primary_view(const Frame &f, const ShadowReady *shadow_ready) {
  view(f, f.camera, result.main, false, f.height, scratch, batches[0],
       shadow_ready);
}

void Planner::mirror_view(const Frame &f, std::size_t i, ViewPlan &plan,
                          Scratch &work) {
  const auto &mirror = f.mirrors[i];
  view(f, mirror.camera, plan, true, mirror.height, work, batches[i + 1]);
}

// Cull whole draws first, then refine secondary views by primitive bounds.
// Primary-view shadow casters may lie outside the visible frustum.
OPENBUS_TRACE_LEAF void Planner::view(const Frame &f, const Camera &camera,
                                      ViewPlan &plan, bool secondary,
                                      int view_height, Scratch &work,
                                      std::vector<Primitive> &ranges,
                                      const ShadowReady *shadow_ready) {
  auto &submissions = work.submissions;
  const Frustum frustum(camera);
  // A non-null pointer gives this view exclusive ownership of the caster
  // list, including clearing it when shadows are disabled. The callback
  // itself is optional for synchronous consumers.
  const bool shadows = shadow_ready && f.environment.shadows;
  const auto light = shadows ? sun_matrix(f) : Mat4{};
  const float pixel_ratio =
      2 * std::tan(camera.vertical_fov * std::numbers::pi_v<float> / 360.f) /
      static_cast<float>(view_height);
  const float minimum = secondary ? std::max(f.min_mirror_object_size,
                                             f.mirror_min_pixels * pixel_ratio)
                                  : f.min_object_size;
  constexpr float fade_end = 1.5f;
  // Preserve the original cutoff. Smoothly reach full coverage at 150%
  // of the minimum projected diameter, independently for each view.
  const auto coverage = [&](float radius, float depth) {
    const float cutoff = minimum * std::max(0.f, depth - radius);
    if (cutoff <= 0 || 2 * radius >= fade_end * cutoff)
      return 1.f;
    const float t =
        std::clamp((2 * radius - cutoff) / ((fade_end - 1) * cutoff), 0.f, 1.f);
    // The coverage shader has 64 ordered samples. Cache the actual coverage
    // step so motion within an indistinguishable step can retain the plan.
    const auto step =
        static_cast<unsigned>(t * t * (3.f - 2.f * t) * 64.f + .5f);
    return static_cast<float>(step) / 64.f;
  };
  const auto forward = normalized(camera.forward);
  plan.updated = true;
  plan.planning = {};
  plan.opaque.clear();
  plan.transparent.clear();
  plan.passes.clear();
  plan.visible = plan.culled = plan.triangles = plan.occluded = 0;
  plan.particles.clear();
  for (const auto &p : f.particles) {
    if (p.opacity <= 0 || p.radius <= 0)
      continue;
    if (frustum.visible(p.position, p.radius * std::max(1.f, p.aspect)))
      plan.particles.push_back(&p);
  }
  std::stable_sort(plan.particles.begin(), plan.particles.end(),
                   [&](const auto *a, const auto *b) {
                     return dot(a->position, camera.forward) >
                            dot(b->position, camera.forward);
                   });
  // Rotation preserves distances and ordering. Tiny translations can retain
  // visibility too, but must refresh distances and the affected sort keys.
  const auto on_screen = [&](const Frustum &view, Point3 axis, Bounds b,
                             bool size_culling) {
    const bool small =
        size_culling &&
        2 * b.radius <
            minimum *
                std::max(0.f, dot(b.center - camera.position, axis) - b.radius);
    return !small && view.visible(b.center, b.radius);
  };
  const auto included = [&](const Frustum &view, const PartBounds &box,
                            const Mat4 &local, bool contained,
                            bool size_culling, float scale) {
    if (!contained && !view.visible_box(box.center, box.half, local))
      return false;
    if (!size_culling)
      return true;
    const float radius = box.radius * scale;
    const float depth = local.point(box.center).z;
    return !(2 * radius < minimum * std::max(0.f, depth - radius));
  };
  auto &saved = work.saved;
  const auto prefix_count = prepared_prefix ? prepared_prefix->count : 0;
  const auto same_visibility = [&] {
    if (occlusion || saved.submissions < 512)
      return false;
    const bool moved = camera.position != saved.camera.position;
    const bool nearby =
        !secondary && minimum == 0 && small_view_change(saved.camera, camera);
    if (moved && (!nearby || shadows))
      return false;
    const Frustum prior(saved.camera);
    const auto prior_forward = normalized(saved.camera.forward);
    const auto unchanged = [&](std::size_t i) {
      const auto &prepared = world[i];
      const auto b = prepared.sphere;
      const bool cull = minimum > 0 && prepared.size_culling;
      const bool visible = on_screen(frustum, forward, b, cull);
      if (visible != on_screen(prior, prior_forward, b, cull))
        return false;
      if (visible && cull &&
          coverage(b.radius, dot(b.center - camera.position, forward)) !=
              coverage(b.radius,
                       dot(b.center - saved.camera.position, prior_forward)))
        return false;
      if (!visible || (!secondary && b.radius < primary_refine_radius))
        return true;
      const bool contained = frustum.visible(b.center, -b.radius - .05f);
      const bool was_contained = prior.visible(b.center, -b.radius - .05f);
      if (contained && was_contained && !cull)
        return true;
      const auto &transform = f.draws[i].world;
      const auto local = frustum.local_view(transform);
      const auto before = prior.local_view(transform);
      const float scale = cull && prepared.mesh->local.radius > 0
                              ? b.radius / prepared.mesh->local.radius
                              : 1.f;
      for (const auto &box : prepared.mesh->parts) {
        const bool now = included(frustum, box, local, contained, cull, scale);
        if (now != included(prior, box, before, was_contained, cull, scale) ||
            (now && cull &&
             coverage(box.radius * scale, local.point(box.center).z) !=
                 coverage(box.radius * scale, before.point(box.center).z)))
          return false;
      }
      return true;
    };
    // Tiny rotations from cab suspension are frequent even with the parking
    // brake on. Build a short exact-test list only after such a reuse.
    if (nearby) {
      auto &edge = work.boundary;
      if (edge.prefix != prepared_prefix ||
          !small_view_change(edge.camera, saved.camera) ||
          !small_view_change(edge.camera, camera)) {
        edge.prefix.reset();
        edge.camera = saved.camera;
        edge.draws.clear();
        for (std::size_t i = 0; i < prefix_count; ++i)
          if (near_boundary(prior, world[i].sphere))
            edge.draws.push_back(i);
        edge.prefix = prepared_prefix;
      }
      return std::ranges::all_of(edge.draws, unchanged);
    }
    for (std::size_t i = 0; i < prefix_count; ++i)
      if (!unchanged(i))
        return false;
    return true;
  };
  const bool same_prefix = prepared_prefix && saved.prefix == prepared_prefix;
  const bool reuse =
      same_prefix && saved.minimum == minimum &&
      saved.occlusion == f.static_occlusion && saved.shadows == shadows &&
      (!shadows || saved.light.m == light.m) &&
      (!secondary || std::ranges::equal(saved.targets, f.mirrors, {}, {},
                                        &Mirror::texture)) &&
      (saved.camera == camera || same_visibility());
  for (auto &groups : work.groups)
    groups.clear();
  if (reuse) {
    submissions.resize(saved.submissions);
    plan.visible = saved.visible;
    plan.culled = saved.culled;
    plan.triangles = saved.triangles;
    plan.occluded = saved.occluded;
    if (shadow_ready)
      result.casters.resize(saved.casters);
  } else {
    saved.prefix.reset();
    work.ordered.valid = false;
    submissions.clear();
    if (shadow_ready)
      result.casters.clear();
  }
  const bool reserved_targets =
      secondary && std::ranges::all_of(f.mirrors, [](const Mirror &m) {
        return !m.texture.empty() && m.texture.native().front() == ':';
      });
  const auto hidden =
      occlusion && !reuse && (!secondary || reserved_targets)
          ? occlusion->test(camera, minimum * fade_end, work.mask)
          : std::span<const std::uint8_t>{};
  const auto order_key = [](const Draw &draw, bool blend, float distance,
                            float model_distance) {
    // Authored models can deliberately alternate glass, an opaque
    // [matl_noZwrite] panel and a registration label. Preserve that
    // sequence even when the animated parts have different bounds.
    if (draw.model_origin)
      return model_distance;
    if (!blend)
      return std::numeric_limits<float>::infinity();
    return draw.stage == RenderStage::Terrain ? 0.f : distance;
  };
  const auto group = [&](WorkList &out, std::size_t index, const Draw &draw,
                         bool blend, float distance, float model_distance) {
    const auto order = order_key(draw, blend, distance, model_distance);
    auto &groups = out.groups.at(static_cast<std::size_t>(draw.stage));
    if (groups.empty() || groups.back().order != order ||
        groups.back().count == std::numeric_limits<std::uint32_t>::max() ||
        groups.back().first + groups.back().count != index)
      groups.push_back({order, 0, index});
    ++groups.back().count;
  };
  const auto collect = [&](std::size_t first_draw, std::size_t end,
                           WorkList &out, ViewPlan &totals,
                           std::span<const std::size_t> selected = {}) {
    for (std::size_t j = first_draw; j < end; ++j) {
      const auto i = selected.empty() ? j : selected[j];
      const auto &prepared = world[i];
      const auto b = prepared.sphere;
      // Use a conservative near edge of the bound; preserve ground and cab
      // geometry.
      const bool size_culling = minimum > 0 && prepared.size_culling;
      bool visible = on_screen(frustum, forward, b, size_culling);
      if (visible && i < hidden.size() && hidden[i]) {
        visible = false;
        ++totals.occluded;
      }
      const bool may_cast = shadows && prepared.casts_shadow;
      if (visible)
        ++totals.visible;
      else
        ++totals.culled;
      if (!visible && !may_cast)
        continue;
      // Distance affects shadow range and packet order, so rejected mirror
      // draws need no square root or mesh-cache lookup.
      const float distance = length(b.center - camera.position);
      const bool cast = may_cast && shadow_candidate(b, distance, light);
      if (!visible && !cast)
        continue;
      const auto &draw = f.draws[i];
      const float object_fade =
          size_culling && visible
              ? coverage(b.radius, dot(b.center - camera.position, forward))
              : 1.f;
      const float model_distance =
          visible && draw.model_origin
              ? length(*draw.model_origin - camera.position)
              : 0;
      // Even a single long road segment can have a sphere spanning an entire
      // street. Test the tighter box independently of shadow visibility.
      const bool refine_primary =
          !secondary && visible && b.radius >= primary_refine_radius;
      const auto *part_bounds =
          secondary || refine_primary ? &prepared.mesh->parts : nullptr;
      // Test the centre against the frustum inset by the enclosing radius.
      // Parts entirely inside still need the per-part size and glass tests.
      const bool contained =
          part_bounds && frustum.visible(b.center, -b.radius - .05f);
      const auto local_view = part_bounds && (!contained || size_culling)
                                  ? frustum.local_view(draw.world)
                                  : Mat4{};
      const auto local_light = cast ? light * draw.world : Mat4{};
      // Reuse the conservative transform scale already computed for the draw.
      // Tiny submeshes on a large object can disappear in a low-resolution
      // mirror.
      const float scale =
          size_culling && part_bounds && prepared.mesh->local.radius > 0
              ? b.radius / prepared.mesh->local.radius
              : 1.f;
      const auto *uses = prepared.materials == dynamic_materials
                             ? nullptr
                             : materials.data() + prepared.materials;
      std::size_t adjacent = draw.mesh->parts.size();
      for (std::size_t part_index = 0; part_index < draw.mesh->parts.size();
           ++part_index) {
        const auto &part = draw.mesh->parts[part_index];
        if (secondary) {
          if (!part.index_count)
            continue;
          const auto &box = (*part_bounds)[part_index];
          if (!included(frustum, box, local_view, contained, size_culling,
                        scale))
            continue;
        }
        const Packet sub{&draw, &part, distance,
                         uses ? prepared.materials +
                                    static_cast<std::uint32_t>(part_index)
                              : dynamic_materials};
        const auto *use = uses ? uses + part_index : nullptr;
        if (secondary &&
            (!reserved_targets ||
             (use ? use->generated : generated(sub.material()))) &&
            std::ranges::any_of(f.mirrors, [&](const auto &mirror) {
              return mirror.texture == sub.material().texture;
            }))
          continue;
        const bool blend = use ? use->blend : blended(sub.material());
        if (cast && !blend && part.index_count)
          append_caster(sub, prepared.mesh->parts[part_index], local_light);
        if (!visible)
          continue;
        if (refine_primary) {
          if (!part.index_count)
            continue;
          const auto &box = (*part_bounds)[part_index];
          if (!included(frustum, box, local_view, contained, size_culling,
                        scale))
            continue;
        }
        auto color = sub;
        color.size_fade = object_fade;
        if (size_culling && part_bounds) {
          const auto &box = (*part_bounds)[part_index];
          color.size_fade =
              std::min(object_fade, coverage(box.radius * scale,
                                             local_view.point(box.center).z));
        }
        // Retain the original section identity for its immutable material.
        // The provider selects fresh coverage constants for faded packets.
        // Adjacent identical opaque parts of this draw have one order key.
        // Fold after visibility and caster decisions, before storing them.
        totals.triangles += part.index_count / 3;
        if (use && use->preceding == Match::Equal && adjacent == part_index &&
            (draw.source.layer == Layer::Roads ||
             draw.source.layer == Layer::Scenery)) {
          auto &previous = out.submissions.back();
          const auto first = previous.packet.part->first_index;
          if (previous.packet.size_fade == color.size_fade &&
              part.first_index >= first &&
              part.first_index - first == previous.indices &&
              part.index_count <= 0x7fffffffu - previous.indices) {
            previous.indices += part.index_count;
            previous.combined = true;
            ++adjacent;
            continue;
          }
        }
        adjacent = part_index + 1;
        group(out, out.submissions.size(), draw, blend, distance,
              model_distance);
        out.submissions.push_back({color, blend,
                                   use ? use->preceding : Match::Unknown, false,
                                   part.index_count});
      }
    }
  };
  const auto update_order = [&] {
    if (!saved.sorted || !work.ordered.valid)
      return false;
    const auto distance = [&](const Draw &draw) {
      const auto i = static_cast<std::size_t>(&draw - f.draws.data());
      return length(world[i].sphere.center - camera.position);
    };
    const auto key = [&](const Submission &sub) {
      const auto &draw = *sub.packet.draw;
      return order_key(
          draw, sub.blend, distance(draw),
          draw.model_origin ? length(*draw.model_origin - camera.position) : 0);
    };
    // Small changes of eye height often keep the exact sorted permutation.
    // Check every old tie as well as the order between consecutive groups.
    // A failure replaces the partial keys with a fresh grouping below.
    for (auto &stage : saved.groups) {
      const Group *prior = nullptr;
      for (auto &g : stage) {
        g.order = key(submissions[g.first]);
        if (prior && (g.order > prior->order ||
                      (g.order == prior->order && g.first < prior->first)))
          return false;
        for (std::size_t i = g.first + 1; i < g.first + g.count; ++i)
          if (g.order != key(submissions[i]))
            return false;
        prior = &g;
      }
    }
    // The materialized arrays own the static packets used until the next
    // regroup. Always update geometric distance, even for authored ties.
    auto &view = work.ordered.view;
    for (auto *list : {&view.opaque, &view.transparent})
      for (auto &packet : *list)
        packet.distance = distance(*packet.draw);
    saved.camera = camera;
    return true;
  };
  const bool relocate =
      reuse && camera.position != saved.camera.position && !update_order();
  plan.planning.reused_visibility = reuse;
  plan.planning.reused_order = reuse && !relocate && saved.sorted;
  if (relocate) {
    // The same primitives survived culling. A change of origin still
    // requires exact distances and fresh order keys, even at a near tie.
    saved.prefix.reset();
    work.ordered.valid = false;
    for (std::size_t i = 0; i < submissions.size();) {
      const auto *draw = submissions[i].packet.draw;
      const auto index = static_cast<std::size_t>(draw - f.draws.data());
      const auto distance =
          length(world[index].sphere.center - camera.position);
      const auto model_distance =
          draw->model_origin ? length(*draw->model_origin - camera.position)
                             : 0;
      do {
        auto &sub = submissions[i];
        sub.packet.distance = distance;
        group(work, i, *draw, sub.blend, distance, model_distance);
        ++i;
      } while (i < submissions.size() && submissions[i].packet.draw == draw);
    }
  } else if (!reuse && prefix_count) {
    // A moving mirror often sees only a small fraction of the map. For
    // each axis, translation and rotation move a centre by at most
    // 6 + .04 * distance. Double that for side planes and add two metres
    // for rounding. Survivors still receive all current visibility tests.
    std::span<const std::size_t> selected;
    auto draw_count = prefix_count;
    if (!shadows && (secondary ? f.mirror_hierarchy : f.spatial_culling) &&
        bounded_sphere({camera.position, 0}) && !branches.empty()) {
      auto &indices = work.survivors;
      indices.clear();
      const auto outside = [&](Bounds b) {
        return bounded_sphere(b) && !frustum.visible(b.center, b.radius);
      };
      for (std::size_t i = 0; i < branches.size(); ++i) {
        if (outside(branches[i]))
          continue;
        const auto end = std::min(leaves.size(), (i + 1) * leaf_size);
        for (auto j = i * leaf_size; j < end; ++j) {
          if (outside(leaves[j]))
            continue;
          const auto last = std::min(prefix_count, (j + 1) * leaf_size);
          for (auto k = j * leaf_size; k < last; ++k)
            indices.push_back(k);
        }
      }
      selected = indices;
      draw_count = selected.size();
      plan.culled += prefix_count - draw_count;
    } else if (!shadows && same_prefix && prefix_count >= 1200 &&
               camera.shift_x == 0 && camera.shift_y == 0 &&
               saved.visible < prefix_count / 6 && camera.vertical_fov <= 150 &&
               camera.aspect <= 4 && bounded_sphere({camera.position, 0})) {
      auto &set = work.candidates;
      if (set.prefix != prepared_prefix ||
          !within_candidate_view(set.camera, camera)) {
        set.prefix.reset();
        set.draws.clear();
        set.camera = camera;
        for (std::size_t i = 0; i < prefix_count; ++i) {
          const auto b = world[i].sphere;
          if (!bounded_sphere(b) ||
              frustum.visible(b.center,
                              b.radius + 14 +
                                  .08f * length(b.center - camera.position)))
            set.draws.push_back(i);
        }
        set.prefix = prepared_prefix;
      }
      selected = set.draws;
      draw_count = selected.size();
      plan.culled += prefix_count - draw_count;
    }
    plan.planning.candidates = draw_count;
    plan.planning.partitions = 1;
    // On a busy moving view, test disjoint draw intervals in parallel.
    // Split only between draws, then restore submission order before sort.
    const bool busy =
        !shadows && draw_count >= 1500 && saved.submissions >= 3000 &&
        std::thread::hardware_concurrency() >= 8 && f.mirrors.size() <= 3;
    if (busy) {
      const std::size_t maximum =
          std::thread::hardware_concurrency() >= 12 ? 3 : 1;
      const auto count = std::min(maximum, saved.submissions / 2600);
      auto &parts = work.partitions;
      std::size_t available = 0;
      for (; available < count; ++available) {
        if (parts[available])
          continue;
        try {
          auto part = std::make_unique<Partition>();
          part->worker = std::make_unique<Worker>();
          parts[available] = std::move(part);
        } catch (const std::system_error &) {
          break;
        }
      }
      // Nearby tiles can fill a whole interval with visible models while
      // other intervals only reject spheres. Balance contiguous chunks by
      // the last view's visibility and section counts, keeping source order.
      constexpr std::size_t chunk = 128;
      const auto chunks = (draw_count + chunk - 1) / chunk;
      auto &costs = work.costs;
      if (!same_prefix || costs.size() != chunks)
        costs.assign(chunks, chunk);
      std::array<std::size_t, std::tuple_size_v<decltype(work.partitions)> + 2>
          cuts{};
      cuts[available + 1] = chunks;
      const auto total =
          std::accumulate(costs.begin(), costs.end(), std::size_t{});
      std::size_t at = 0, done = 0;
      for (std::size_t i = 1; i <= available; ++i) {
        const auto target = total * i / (available + 1);
        do {
          done += costs[at++];
        } while (at < chunks - (available + 1 - i) &&
                 done + costs[at] / 2 < target);
        cuts[i] = at;
      }
      const auto interval = [&](std::size_t n, WorkList &out,
                                ViewPlan &counts) {
        for (auto block = cuts[n]; block < cuts[n + 1]; ++block) {
          const auto first = block * chunk;
          const auto end = std::min(draw_count, first + chunk);
          const auto before = out.submissions.size();
          const auto seen = counts.visible;
          collect(first, end, out, counts, selected);
          costs[block] = end - first + 5 * (counts.visible - seen) +
                         2 * (out.submissions.size() - before);
        }
      };
      std::size_t active = 0;
      std::exception_ptr failure;
      try {
        for (; active < available; ++active)
          parts[active]->worker->begin([&, n = active] {
            auto &part = *parts[n];
            part.counts.visible = part.counts.culled = part.counts.triangles =
                0;
            part.counts.occluded = 0;
            part.tail.submissions.clear();
            for (auto &g : part.tail.groups)
              g.clear();
            interval(n + 1, part.tail, part.counts);
          });
        interval(0, work, plan);
      } catch (...) {
        failure = std::current_exception();
      }
      for (std::size_t j = 0; j < active; ++j) {
        const auto error = parts[j]->worker->wait_for_view();
        if (!failure)
          failure = error;
      }
      if (failure)
        std::rethrow_exception(failure);
      plan.planning.partitions += active;
      for (std::size_t j = 0; j < active; ++j) {
        auto &part = *parts[j];
        work.append(part.tail);
        plan.visible += part.counts.visible;
        plan.culled += part.counts.culled;
        plan.triangles += part.counts.triangles;
        plan.occluded += part.counts.occluded;
      }
    } else
      collect(0, draw_count, work, plan, selected);
  }
  if ((!reuse || relocate) && prefix_count) {
    saved.camera = camera;
    saved.minimum = minimum;
    saved.shadows = shadows;
    saved.occlusion = f.static_occlusion;
    saved.light = light;
    saved.visible = plan.visible;
    saved.culled = plan.culled;
    saved.triangles = plan.triangles;
    saved.occluded = plan.occluded;
    saved.submissions = submissions.size();
    saved.groups = work.groups;
    saved.sorted = false;
    if (!secondary)
      saved.casters = shadow_ready ? result.casters.size() : 0;
    else {
      saved.targets.resize(f.mirrors.size());
      for (std::size_t j = 0; j < f.mirrors.size(); ++j)
        saved.targets[j] = f.mirrors[j].texture;
    }
    saved.prefix = prepared_prefix;
  }
  collect(prefix_count, f.draws.size(), work, plan);
  if (shadow_ready && *shadow_ready)
    (*shadow_ready)(result.casters);
  order_packets(plan, work, ranges, reuse && !relocate);
  if (f.effects.scenery_lod || work.lod_quality)
    select_lods(f, camera, plan, secondary, view_height, work);
  if (f.batch_opaque_scenery)
    batch_scenery(plan, work);
}

// Copy an interval of already resolved geometry. A live group can interrupt
// an opaque or blended pass at either end, so rebuild the pass boundaries.
void Planner::OrderedPrefix::append(ViewPlan &out, Cursor &begin,
                                    Cursor end) const {
  // Copy each packet array once even for a street with many alternating
  // glass and opaque materials. A cut can land inside either end pass.
  const auto copy = [](auto &dst, const auto &src, auto first, auto last) {
    const auto base = dst.size();
    if (first != last) {
      const auto slice = std::span(src).subspan(first, last - first);
      dst.insert(dst.end(), slice.begin(), slice.end());
    }
    return base;
  };
  const auto opaque = copy(out.opaque, view.opaque, begin.opaque, end.opaque);
  const auto transparent = copy(out.transparent, view.transparent,
                                begin.transparent, end.transparent);
  for (auto i = begin.passes ? begin.passes - 1 : 0; i < end.passes; ++i) {
    const auto &pass = view.passes[i];
    const auto start = pass.blend ? begin.transparent : begin.opaque;
    const auto limit = pass.blend ? end.transparent : end.opaque;
    const auto first = std::max(start, pass.first);
    const auto last = std::min(limit, pass.first + pass.count);
    if (last <= first)
      continue;
    if (out.passes.empty() || out.passes.back().stage != pass.stage ||
        out.passes.back().blend != pass.blend) {
      const auto offset = (pass.blend ? transparent : opaque) + (first - start);
      out.passes.push_back({pass.stage, pass.blend, offset, last - first});
    } else {
      out.passes.back().count += last - first;
    }
  }
  begin = end;
}

void Planner::order_packets(ViewPlan &plan, Scratch &work,
                            std::vector<Primitive> &ranges, bool reuse) {
  const auto &submissions = work.submissions;
  // Complete each map priority before beginning the next, including its
  // blended materials. A late coverage mask can overwrite a nearer opaque
  // [matl_noZwrite] panel even with a perfectly functioning depth test.
  // Sort runs with equal keys instead of copying every material packet
  // through a stable sort. Original sequence is the tie-breaker, including
  // alternating opaque and blended primitives within an authored model.
  const auto precedes = [](const auto &a, const auto &b) {
    if (a.order != b.order)
      return a.order > b.order;
    return a.first < b.first;
  };
  // Each submission can carry one combined range. Reserve before
  // publishing pointers so growth cannot invalidate earlier packets.
  ranges.clear();
  ranges.reserve(submissions.size());
  const Primitive *previous_end = nullptr;
  // Stages have a fixed small domain. Sort only within each stage, and
  // skip sorting when the authored sequence is already in order.
  const auto sort = [&](std::vector<Group> &groups) {
    if (!std::is_sorted(groups.begin(), groups.end(), precedes)) {
      if (groups.size() < 192 || groups.size() > UINT32_MAX)
        std::sort(groups.begin(), groups.end(), precedes);
      else {
        // Distances are nonnegative IEEE floats (including +infinity for
        // opaque generated geometry). Their inverted bits sort back to
        // front. Stable byte passes preserve the original sequence at ties.
        static_assert(sizeof(float) == sizeof(std::uint32_t) &&
                      std::numeric_limits<float>::is_iec559);
        const auto key = [](const Group &group) {
          // Ignore the sign of zero, the only possible signed distance.
          return ~std::bit_cast<std::uint32_t>(group.order) & 0x7fffffffu;
        };
        const auto first = key(groups.front());
        std::uint32_t changes = 0;
        std::array<std::array<std::uint32_t, 256>, 4> histogram{};
        for (const auto &group : groups) {
          const auto bits = key(group);
          changes |= bits ^ first;
          for (unsigned i = 0; i < 4; ++i)
            ++histogram[i][(bits >> (i * 8)) & 255u];
        }
        for (unsigned shift = 0; shift < 32; shift += 8) {
          auto &positions = histogram[shift / 8];
          if (!((changes >> shift) & 255u))
            continue;
          std::uint32_t offset = 0;
          for (auto &position : positions) {
            const auto count = position;
            position = offset;
            offset += count;
          }
          auto &sorted = work.sorted_groups;
          sorted.resize(groups.size());
          for (const auto &group : groups)
            sorted[positions[(key(group) >> shift) & 255u]++] = group;
          groups.swap(sorted);
        }
      }
    }
  };
  const auto emit = [&](ViewPlan &output, std::vector<Primitive> &merged_parts,
                        RenderStage stage, const Group &group) {
    for (const auto &sub :
         std::span(submissions).subspan(group.first, group.count)) {
      auto &list = sub.blend ? output.transparent : output.opaque;
      if (output.passes.empty() || output.passes.back().stage != stage ||
          output.passes.back().blend != sub.blend)
        output.passes.push_back({stage, sub.blend, list.size(), 0});
      // A dynamic draw or a gap in section identities can still have
      // contiguous indices. Resolve these matches in final pass order.
      const auto &next = sub.packet;
      // Test against the original section even when the previous packet
      // now points into merged storage. Culling can skip sections.
      const auto match =
          previous_end == next.part ? sub.preceding : Match::Unknown;
      // Sorted submissions often reference widely separated models. Use
      // their compact metadata before touching a draw or mesh again.
      previous_end = sub.combined ? nullptr : next.part + 1;
      if (!sub.blend && match != Match::Different &&
          output.passes.back().count && list.back().draw == next.draw &&
          (next.draw->source.layer == Layer::Roads ||
           next.draw->source.layer == Layer::Scenery)) {
        auto &prev = list.back();
        const auto &a = *prev.part;
        const auto &b = *next.part;
        if (prev.size_fade == next.size_fade &&
            a.first_index <= b.first_index &&
            b.first_index - a.first_index == a.index_count &&
            sub.indices <= 0x7fffffffu - a.index_count &&
            (match == Match::Equal ||
             (match == Match::Unknown && same_material(prev, next)))) {
          if (merged_parts.empty() || prev.part != &merged_parts.back()) {
            merged_parts.push_back(a);
            prev.part = &merged_parts.back();
          }
          merged_parts.back().index_count += sub.indices;
          continue;
        }
      }
      list.push_back(next);
      if (sub.combined) {
        merged_parts.push_back(*next.part);
        merged_parts.back().index_count = sub.indices;
        list.back().part = &merged_parts.back();
      }
      ++output.passes.back().count;
    }
  };
  // Sort cached groups lazily, only when visibility and distances recur.
  // At equal distance, the original submission index breaks the tie.
  auto &saved = work.saved;
  const bool materialize = reuse && saved.sorted && saved.submissions >= 512;
  plan.planning.copied_packets = materialize;
  if (reuse && !saved.sorted) {
    for (auto &groups : saved.groups)
      sort(groups);
    saved.sorted = true;
  }
  // Only materialize a dense view once it has reused the sorted prefix.
  // Moving cameras retain the single collect-and-sort path. A moving group
  // at equal distance follows every corresponding static group by source.
  auto &fixed = work.ordered;
  if (materialize && !fixed.valid) {
    fixed.ranges.clear();
    fixed.ranges.reserve(saved.submissions);
    fixed.view.passes.clear();
    fixed.view.opaque.clear();
    fixed.view.transparent.clear();
    for (std::size_t i = 0; i < saved.groups.size(); ++i) {
      auto &ends = fixed.ends[i];
      ends.clear();
      ends.reserve(saved.groups[i].size());
      for (const auto &group : saved.groups[i]) {
        emit(fixed.view, fixed.ranges, static_cast<RenderStage>(i), group);
        ends.push_back({fixed.view.opaque.size(), fixed.view.transparent.size(),
                        fixed.view.passes.size()});
      }
    }
    previous_end = nullptr;
    fixed.valid = true;
  }
  OrderedPrefix::Cursor cursor;
  for (std::size_t i = 0; i < work.groups.size(); ++i) {
    auto &groups = work.groups[i];
    const auto stage = static_cast<RenderStage>(i);
    plan.planning.groups +=
        groups.size() + (reuse ? saved.groups[i].size() : 0);
    sort(groups);
    if (materialize && !saved.groups[i].empty()) {
      const auto &prefix = saved.groups[i];
      auto at = prefix.begin();
      const auto copy_to = [&](auto end) {
        if (at != end) {
          const auto last = static_cast<std::size_t>(end - prefix.begin() - 1);
          fixed.append(plan, cursor, fixed.ends[i][last]);
          previous_end = nullptr;
          at = end;
        }
      };
      for (const auto &group : groups) {
        if (at != prefix.end() && precedes(*at, group))
          copy_to(std::lower_bound(at, prefix.end(), group, precedes));
        emit(plan, ranges, stage, group);
      }
      copy_to(prefix.end());
      continue;
    }
    std::span<const Group> ordered = groups;
    if (reuse && !saved.groups[i].empty()) {
      const auto &prefix = saved.groups[i];
      if (groups.empty())
        ordered = prefix;
      else {
        auto &merged = work.sorted_groups;
        merged.resize(prefix.size() + groups.size());
        std::merge(prefix.begin(), prefix.end(), groups.begin(), groups.end(),
                   merged.begin(), precedes);
        ordered = merged;
      }
    }
    for (const auto &group : ordered)
      emit(plan, ranges, stage, group);
  }
}

// Select colour variants after the immutable visibility and ordering caches
// have published original ranges. Camera movement can therefore reuse them.
void Planner::select_lods(const Frame &f, const Camera &camera, ViewPlan &plan,
                          bool secondary, int view_height, Scratch &work) {
  const int quality = std::clamp(f.effects.scenery_lod, 0, 3);
  if (work.lod_prefix != prepared_prefix || work.lod_quality != quality) {
    work.lod_prefix = quality ? prepared_prefix : nullptr;
    work.lod_history.assign(
        quality && prepared_prefix ? prepared_prefix->count : 0, 0);
    work.lod_quality = quality;
  }
  work.lod_ranges.clear();
  if (!quality)
    return;
  work.lod_ranges.reserve(plan.opaque.size());
  const int lod_height =
      secondary ? view_height
                : std::max(view_height,
                           view_height *
                               std::min(200, f.render_scale *
                                                 (f.supersampling ? 2 : 1)) /
                               100);
  const float focal_pixels =
      static_cast<float>(lod_height) /
      (2 * std::tan(camera.vertical_fov * std::numbers::pi_v<float> / 360.f));
  const auto forward = normalized(camera.forward);
  const float strength = static_cast<float>(quality);
  const Draw *last_draw = nullptr;
  const std::shared_ptr<const Mesh> *selected_mesh = nullptr;
  for (auto &packet : plan.opaque) {
    const auto &draw = *packet.draw;
    if (!draw.lods || draw.source.layer != Layer::Scenery ||
        !draw.material_overrides().empty() || !draw.material_bindings().empty())
      continue;
    if (last_draw != &draw) {
      last_draw = &draw;
      selected_mesh = nullptr;
      const auto i = static_cast<std::size_t>(&draw - f.draws.data());
      const auto &prepared = world[i];
      const auto &b = prepared.sphere;
      const auto relative = b.center - camera.position;
      const float near = std::max(0.f, length(relative) - b.radius);
      const float depth = dot(relative, forward) - b.radius;
      // Original near bounds and projected error limit guard against early
      // simplification at the edge of a wide-angle camera.
      const float pixels_per_metre = focal_pixels / std::max(.01f, depth);
      const float extent = 2 * b.radius * pixels_per_metre;
      const float world_scale = prepared.mesh->local.radius > 0
                                    ? b.radius / prepared.mesh->local.radius
                                    : 1.f;
      const std::size_t prior =
          i < work.lod_history.size() ? work.lod_history[i] : 0;
      std::uint8_t selected = 0;
      if (near >= 30.f) {
        const auto &levels = draw.lods->levels();
        constexpr float max_extent[]{150.f, 70.f, 28.f};
        constexpr float min_distance[]{45.f, 100.f, 200.f};
        for (std::size_t level = 0; level < levels.size(); ++level) {
          const auto &variant = levels[level];
          const float hysteresis = prior >= level + 1 ? 1.15f : .85f;
          if (variant.mesh &&
              near * hysteresis >= min_distance[level] / strength &&
              extent <= max_extent[level] * strength * hysteresis &&
              variant.error * world_scale * pixels_per_metre <=
                  .6f * strength * hysteresis) {
            selected = static_cast<std::uint8_t>(level + 1);
            selected_mesh = &variant.mesh;
          }
        }
      }
      if (i < work.lod_history.size())
        work.lod_history[i] = selected;
    }
    if (!selected_mesh || !packet.part->index_count)
      continue;
    // The ordered cache owns original sections, including merged ranges.
    // Translate the original contiguous section interval into the variant's
    // matching interval in this view only. Cached packets stay untouched.
    const auto &sections = draw.mesh->parts;
    const auto &variant = (*selected_mesh)->parts;
    if (sections.size() == 1) {
      plan.triangles -= packet.part->index_count / 3;
      packet.part = &variant.front();
      plan.triangles += packet.part->index_count / 3;
      packet.lod_mesh = selected_mesh;
      packet.static_part = dynamic_materials;
      continue;
    }
    auto first = std::ranges::lower_bound(sections, packet.part->first_index,
                                          {}, &Primitive::first_index);
    while (first != sections.end() && !first->index_count)
      ++first;
    if (first == sections.end() ||
        first->first_index != packet.part->first_index ||
        first->material != packet.part->material)
      continue;
    const auto end_index =
        std::size_t(packet.part->first_index) + packet.part->index_count;
    auto last = first;
    while (last != sections.end() &&
           std::size_t(last->first_index) + last->index_count < end_index)
      ++last;
    if (last == sections.end() ||
        std::size_t(last->first_index) + last->index_count != end_index)
      continue;
    const auto &a = variant[static_cast<std::size_t>(first - sections.begin())];
    const auto &b = variant[static_cast<std::size_t>(last - sections.begin())];
    plan.triangles -= packet.part->index_count / 3;
    if (first == last) {
      packet.part = &a;
    } else {
      work.lod_ranges.push_back({a.first_index,
                                 b.first_index + b.index_count - a.first_index,
                                 a.material});
      packet.part = &work.lod_ranges.back();
    }
    plan.triangles += packet.part->index_count / 3;
    packet.lod_mesh = selected_mesh;
    // Original retained arguments contain offsets into the full mesh.
    packet.static_part = dynamic_materials;
  }
}

// Optional grouping changes only opaque, depth-writing world runs within
// their existing stage and pass. First occurrence sets the geometry order;
// each instance retains its original order within its geometry batch.
void Planner::batch_scenery(ViewPlan &plan, Scratch &work) {
  const auto eligible = [](const Packet &p) {
    const auto layer = p.draw->source.layer;
    return (layer == Layer::Scenery || layer == Layer::Roads) &&
           p.layers().depth_test && p.depth_write(false);
  };
  for (const auto &pass : plan.passes) {
    if (pass.blend)
      continue;
    auto packets = std::span(plan.opaque).subspan(pass.first, pass.count);
    std::size_t first = 0;
    while (first < packets.size()) {
      if (!eligible(packets[first])) {
        ++first;
        continue;
      }
      auto last = first + 1;
      while (last < packets.size() && eligible(packets[last]))
        ++last;
      auto run = packets.subspan(first, last - first);
      first = last;
      if (run.size() < 2)
        continue;
      work.batches.clear();
      work.batch_heads.clear();
      work.batch_next.assign(run.size(), run.size());
      for (std::size_t i = 0; i < run.size(); ++i) {
        auto [entry, fresh] =
            work.batches.try_emplace(run[i].part, work.batch_heads.size());
        if (fresh)
          work.batch_heads.emplace_back(i, i);
        else {
          auto &tail = work.batch_heads[entry->second].second;
          work.batch_next[tail] = i;
          tail = i;
        }
      }
      if (work.batch_heads.size() == run.size())
        continue;
      work.grouped.clear();
      work.grouped.reserve(run.size());
      for (const auto &batch : work.batch_heads)
        for (auto i = batch.first; i < run.size(); i = work.batch_next[i])
          work.grouped.push_back(run[i]);
      std::ranges::copy(work.grouped, run.begin());
    }
  }
}

void MirrorScheduler::reset() {
  last.clear();
  updates.clear();
  frame = previous = 0;
  frame_ns = 0;
  lod_quality = 0;
}

std::span<const std::uint8_t> MirrorScheduler::select(const Frame &f,
                                                      std::uint64_t now) {
  if (f.mirrors.empty()) {
    reset();
    return updates;
  }
  // A change can occur while the world is frozen. Refresh each reflection
  // once so a skipped mirror cannot retain the previous detail indefinitely.
  if (lod_quality != f.effects.scenery_lod) {
    lod_quality = f.effects.scenery_lod;
    last.clear();
  }
  if (previous && now > previous) {
    const auto dt = static_cast<double>(now - previous);
    frame_ns = frame_ns > 0 ? frame_ns * .9 + dt * .1 : dt;
  }
  previous = now;
  ++frame;
  const auto interval =
      static_cast<std::uint64_t>(std::clamp(f.mirror_settings.interval, 1, 4));
  const auto cap = std::clamp(f.mirror_settings.max_fps, 0, 500);
  // Round the period up so even a boundary update respects the absolute cap.
  const auto period =
      cap ? (std::uint64_t{1000000000} + static_cast<unsigned>(cap) - 1) /
                static_cast<unsigned>(cap)
          : 0;
  const double fps = frame_ns > 0 ? 1e9 / frame_ns : 0;
  // With a multi-frame interval staggering distributes the same updates
  // across frames regardless of the current rendering speed.
  const bool stagger_frames = f.mirror_settings.stagger && interval > 1;
  const bool stagger_cap =
      f.mirror_settings.stagger && interval == 1 && cap > 0 &&
      fps >= std::max(60., static_cast<double>(cap) *
                               static_cast<double>(f.mirrors.size()));
  std::erase_if(last, [&](const auto &entry) {
    return std::none_of(f.mirrors.begin(), f.mirrors.end(), [&](const auto &m) {
      return m.texture == entry.first;
    });
  });
  updates.assign(f.mirrors.size(), 0);
  bool scheduled = false;
  for (std::size_t i = 0; i < f.mirrors.size(); ++i) {
    auto [it, fresh] = last.try_emplace(f.mirrors[i].texture);
    const auto &entry = it->second;
    if (!fresh && (frame - entry.frame < interval ||
                   (period && now - entry.ns < period) ||
                   (stagger_frames && frame % interval != i % interval) ||
                   (stagger_cap && scheduled)))
      continue;
    updates[i] = 1;
    it->second = {frame, now};
    scheduled = true;
  }
  return updates;
}

Mat4 sun_matrix(const Frame &f, bool zero_to_one, int resolution) {
  require(resolution > 0, "invalid shadow map extent");
  const auto direction = normalized(f.environment.sun, {0, 1, 0});
  Camera cam;
  cam.forward = -direction;
  cam.up = std::abs(direction.y) > .98f ? Point3{0, 0, 1} : Point3{0, 1, 0};
  const auto focus = f.camera.position + normalized(f.camera.forward) * 18;
  constexpr float extent = 66;
  auto light = Mat4::scale({1 / extent, 1 / extent, 1.0f / 160}) * cam.view();
  auto offset = -light.point(focus);
  const float half = static_cast<float>(resolution) * .5f;
  offset.x = std::round(offset.x * half) / half;
  offset.y = std::round(offset.y * half) / half;
  auto result = Mat4::translation(offset) * light;
  if (zero_to_one)
    result = Mat4::translation({0, 0, .5f}) * Mat4::scale({1, 1, .5f}) * result;
  return result;
}

void OverlayMesh::validate(int width, int height) const {
  require(vertices.size() <= std::numeric_limits<std::uint32_t>::max() &&
              indices.size() <= std::numeric_limits<std::uint32_t>::max(),
          "UI geometry exceeds 32-bit address range");
  for (const auto &v : vertices)
    require(finite(v.x) && finite(v.y) && finite(v.u) && finite(v.v),
            "nonfinite UI vertex");
  for (auto index : indices)
    require(index < vertices.size(), "invalid UI vertex index");
  for (const auto &batch : batches) {
    require(!batch.atlas || batch.image.empty(), "ambiguous UI texture");
    require(batch.first <= indices.size() && batch.count > 0 &&
                batch.count % 3 == 0 &&
                batch.count <= indices.size() - batch.first,
            "invalid UI triangle range");
    require(batch.left >= 0 && batch.top >= 0 && batch.right <= width &&
                batch.bottom <= height && batch.right > batch.left &&
                batch.bottom > batch.top,
            "invalid UI scissor");
  }
}

Report inspect(const Frame &f, const Plan &plan) {
  const auto &e = f.environment;
  require(finite(e.sun) && finite(e.light) && finite(e.ambient) &&
              finite(e.zenith) && finite(e.horizon) && finite(e.fog_density) &&
              finite(e.cloud) && finite(e.rain) && finite(e.seconds) &&
              finite(e.wind) && finite(e.ground_wetness) &&
              finite(e.vehicle_center) && finite(e.vehicle_forward) &&
              finite(e.vehicle_half_size),
          "nonfinite environment");
  require(finite(e.lamp_position) && finite(e.lamp_direction) &&
              finite(e.lamp_range) && finite(e.lamp_color) &&
              finite(e.lamp_inner) && finite(e.lamp_outer) &&
              finite(e.headlights),
          "nonfinite headlamp");
  for (const auto &l : f.lights)
    require(finite(l.position) && finite(l.color) && finite(l.radius) &&
                l.radius > 0,
            "invalid local light");
  for (const auto &l : f.flares)
    require(finite(l.position) && finite(l.color) && finite(l.direction) &&
                finite(l.size) && finite(l.inner_cos) && finite(l.outer_cos) &&
                finite(l.depth_offset),
            "nonfinite flare");
  Report out;
  std::unordered_set<const Mesh *> meshes;
  std::unordered_set<const Image *> images;
  std::set<std::filesystem::path> paths;
  auto path = [&](const auto &name) {
    if (!name.empty() && !f.images.contains(name))
      paths.insert(name);
  };
  path(e.sky_base);
  path(e.sky_overlay);
  path(e.moon_texture);
  path(e.sun_texture);
  path(e.cloud_texture);
  if (e.rain > .001f)
    path(e.precipitation_texture);
  if (f.ui.mesh) {
    f.ui.mesh->validate(f.width, f.height);
    for (const auto &batch : f.ui.mesh->batches) {
      if (batch.atlas && images.insert(batch.atlas.get()).second)
        validate(*batch.atlas);
      path(batch.image);
    }
  }
  for (const auto &item : f.ui.items) {
    require(finite(item.color) && finite(item.x) && finite(item.y) &&
                finite(item.w) && finite(item.h) && finite(item.weight) &&
                finite(item.rotation) && finite(item.third) &&
                finite(item.tile_uv),
            "nonfinite overlay");
    if (item.kind == Overlay::Kind::Picture)
      path(item.texture);
  }
  for (const auto &d : f.draws) {
    if (meshes.insert(d.mesh.get()).second) {
      out.vertices += d.mesh->vertices.size();
      out.indices += d.mesh->indices.size();
    }
    out.primitives += d.mesh->parts.size();
    if (d.ground_light)
      path(d.ground_light->image);
    for (std::size_t i = 0; i < d.mesh->materials.size(); ++i) {
      const auto &m = d.material(i);
      check_material(m);
      path(m.texture);
    }
    for (const auto &b : d.material_bindings()) {
      require(finite(b.light) && finite(b.reflection) && finite(b.bump) &&
                  finite(b.u_offset) && finite(b.v_offset) &&
                  finite(b.texture_scale) && finite(b.detail_scale) &&
                  finite(b.night_emission),
              "nonfinite material binding");
      path(b.light_map);
      path(b.night_map);
      path(b.environment);
      path(b.environment_mask);
      require(b.extra_light_maps.size() <= 3, "too many material light maps");
      for (const auto &map : b.extra_light_maps)
        path(map);
      path(b.bump_map);
      path(b.transparency);
      path(b.detail_map);
      path(b.coverage_mask);
    }
  }
  for (const auto &[name, image] : f.images)
    if (images.insert(image.get()).second)
      out.image_bytes += image->rgba.size();
  for (const auto &mirror : f.mirrors)
    paths.erase(mirror.texture);
  out.meshes = meshes.size();
  out.images = images.size();
  out.external_textures = paths.size();
  out.mesh_bytes =
      out.vertices * sizeof(Vertex) + out.indices * sizeof(std::uint32_t);
  for (const auto &c : plan.casters)
    out.shadow_triangles += c.part->index_count / 3;
  for (const auto &v : plan.mirrors)
    out.mirror_calls += v.opaque.size() + v.transparent.size();
  for (const auto *list : {&plan.main.opaque, &plan.main.transparent})
    for (const auto &item : *list)
      if (item.night_enabled(f.environment))
        ++out.night_surfaces;
  return out;
}
} // namespace openbus::render
