#include "plan.hpp"
#include "platform/trace_detail.hpp"

#include <bit>
#include <limits>
#include <numbers>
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
// Light clip space spans [-1,1] on all axes. Leave a texel of margin
// for projection rounding and the shadow map's depth bias.
OPENBUS_TRACE_LEAF bool shadow_visible(Point3 center, Point3 half,
                                       const Mat4 &light) {
  const auto p = light.point(center);
  const auto x = light.vector({half.x, 0, 0});
  const auto y = light.vector({0, half.y, 0});
  const auto z = light.vector({0, 0, half.z});
  constexpr float edge = 1.f + 2.f / shadow_extent;
  return std::abs(p.x) <=
             edge + std::abs(x.x) + std::abs(y.x) + std::abs(z.x) &&
         std::abs(p.y) <=
             edge + std::abs(x.y) + std::abs(y.y) + std::abs(z.y) &&
         std::abs(p.z) <= edge + std::abs(x.z) + std::abs(y.z) + std::abs(z.z);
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
    require(names.insert(mirror.texture).second &&
                !f.images.contains(mirror.texture),
            "duplicate mirror or image target");
  }
  for (const auto &[path, ptr] : f.images) {
    require(ptr && !path.empty(), "invalid generated image");
    validate(*ptr);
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

// Each worker owns its sorting storage. The caller publishes immutable
// frame and bound data before starting any view, then joins all work before
// returning the borrowed plan. Only the primary view writes shadow casters.
struct Planner::Worker {
  Planner &owner;
  Scratch scratch;
  std::binary_semaphore request{0}, complete{0};
  const Frame *frame{};
  ViewPlan *plan{};
  std::size_t index{};
  bool stopping = false;
  std::exception_ptr failure;
  std::jthread thread;

  explicit Worker(Planner &planner)
      : owner(planner), thread([this] {
          for (;;) {
            request.acquire();
            if (stopping)
              return;
            try {
              owner.mirror_view(*frame, index, *plan, scratch);
            } catch (...) {
              failure = std::current_exception();
            }
            complete.release();
          }
        }) {}
  ~Worker() {
    stopping = true;
    request.release();
    thread.join();
  }
  void begin(const Frame &f, std::size_t i, ViewPlan &target) {
    frame = &f;
    index = i;
    plan = &target;
    failure = {};
    request.release();
  }
  OPENBUS_TRACE_BOUNDARY std::exception_ptr wait_for_view() {
    complete.acquire();
    return failure;
  }
};

Planner::Planner() = default;
Planner::~Planner() = default;

void Planner::reset() {
  cache.clear();
  result = {};
  batches.clear();
  world.clear();
  prepared_prefix.reset();
  prefix_mirrors = prefix_shadows = false;
  scratch = {};
  for (auto &worker : workers)
    worker.reset();
}

// Resolve geometry and transform its bounds once, then reuse those entries
// for the primary view and every due mirror.
void Planner::prepare_draws(const Frame &f, bool prepare_mirrors) {
  // Pointer reuse is legal between frames. Discard expired owners before
  // using raw pointers as lookup keys.
  std::erase_if(cache,
                [](const auto &item) { return item.second.owner.expired(); });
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
  else
    world.clear();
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
    if (it == cache.end()) {
      validate(*draw.mesh);
      for (const auto &material : draw.mesh->materials)
        check_material(material);
      it = cache
               .emplace(draw.mesh.get(),
                        Entry{draw.mesh, bounds(*draw.mesh), {}})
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
    world.push_back({b, &it->second});
  }
  prepared_prefix = std::move(prefix);
  prefix_mirrors = prepare_mirrors || (reuse && prefix_mirrors);
  prefix_shadows = f.environment.shadows || (reuse && prefix_shadows);
}

const Plan &Planner::prepare(const Frame &f,
                             std::span<const std::uint8_t> mirror_updates) {
  require(mirror_updates.empty() || mirror_updates.size() == f.mirrors.size(),
          "invalid mirror update mask");
  const bool prepare_mirrors =
      !f.mirrors.empty() &&
      (mirror_updates.empty() ||
       std::any_of(mirror_updates.begin(), mirror_updates.end(),
                   [](auto update) { return update != 0; }));
  validate_frame(f);
  prepare_draws(f, prepare_mirrors);
  result.casters.clear();
  result.mirrors.resize(f.mirrors.size());
  batches.resize(f.mirrors.size() + 1);
  const bool parallel =
      f.draws.size() >= 1500 && std::thread::hardware_concurrency() >= 3;
  std::size_t running = 0;
  // Start up to two due mirror plans, then prepare the main view on the
  // calling thread. Small frames keep the cheaper serial path.
  std::exception_ptr failure;
  try {
    for (std::size_t i = 0; i < f.mirrors.size(); ++i) {
      auto &mirror = result.mirrors[i];
      if (mirror_updates.empty() || mirror_updates[i]) {
        if (parallel && running < workers.size()) {
          auto &worker = workers[running];
          if (!worker)
            try {
              worker = std::make_unique<Worker>(*this);
            } catch (const std::system_error &) {
              // Limited hosts can still prepare the same view locally.
            }
          if (worker) {
            worker->begin(f, i, mirror);
            ++running;
            continue;
          }
        }
        mirror_view(f, i, mirror, scratch);
      } else {
        mirror.opaque.clear();
        mirror.transparent.clear();
        mirror.passes.clear();
        mirror.particles.clear();
        mirror.visible = mirror.culled = mirror.triangles = 0;
        mirror.updated = false;
      }
    }
    primary_view(f);
  } catch (...) {
    failure = std::current_exception();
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

void Planner::primary_view(const Frame &f) {
  view(f, f.camera, result.main, false, f.height, scratch, batches[0]);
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
                                      std::vector<Primitive> &ranges) {
  auto &submissions = work.submissions;
  for (auto &groups : work.groups)
    groups.clear();
  const Frustum frustum(camera);
  const auto light =
      !secondary && f.environment.shadows ? sun_matrix(f) : Mat4{};
  const float pixel_ratio =
      2 * std::tan(camera.vertical_fov * std::numbers::pi_v<float> / 360.f) /
      static_cast<float>(view_height);
  const float minimum = secondary ? std::max(f.min_mirror_object_size,
                                             f.mirror_min_pixels * pixel_ratio)
                                  : f.min_object_size;
  const auto forward = normalized(camera.forward);
  plan.updated = true;
  plan.opaque.clear();
  plan.transparent.clear();
  plan.passes.clear();
  submissions.clear();
  plan.visible = plan.culled = plan.triangles = 0;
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
  for (std::size_t i = 0; i < f.draws.size(); ++i) {
    const auto &draw = f.draws[i];
    const auto &prepared = world[i];
    const auto b = prepared.sphere;
    // Use a conservative near edge of the bound; preserve ground and cab
    // geometry.
    const bool size_culling = minimum > 0 && !draw.ground &&
                              draw.stage != RenderStage::Cab &&
                              draw.stage > RenderStage::Surface;
    const bool small =
        size_culling &&
        2 * b.radius <
            minimum * std::max(0.f, dot(b.center - camera.position, forward) -
                                        b.radius);
    const bool visible = !small && frustum.visible(b.center, b.radius);
    const bool may_cast =
        !secondary && f.environment.shadows && draw.casts_shadow;
    if (visible)
      ++plan.visible;
    else
      ++plan.culled;
    if (!visible && !may_cast)
      continue;
    // Distance affects shadow range and packet order, so rejected mirror
    // draws need no square root or mesh-cache lookup.
    const float distance = length(b.center - camera.position);
    const bool cast =
        may_cast && distance <= 118 + b.radius &&
        shadow_visible(b.center, {b.radius, b.radius, b.radius}, light);
    if (!visible && !cast)
      continue;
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
    const auto local_view =
        part_bounds ? frustum.local_view(draw.world) : Mat4{};
    const auto local_light = cast ? light * draw.world : Mat4{};
    // Reuse the conservative transform scale already computed for the draw.
    // Tiny submeshes on a large object can disappear in a low-resolution
    // mirror.
    const float scale =
        size_culling && part_bounds && prepared.mesh->local.radius > 0
            ? b.radius / prepared.mesh->local.radius
            : 1.f;
    const auto small_part = [&](const PartBounds &box) {
      if (!size_culling)
        return false;
      const float radius = box.radius * scale;
      const float depth = local_view.point(box.center).z;
      return 2 * radius < minimum * std::max(0.f, depth - radius);
    };
    for (std::size_t part_index = 0; part_index < draw.mesh->parts.size();
         ++part_index) {
      const auto &part = draw.mesh->parts[part_index];
      if (secondary) {
        if (!part.index_count)
          continue;
        const auto &box = (*part_bounds)[part_index];
        if (!frustum.visible_box(box.center, box.half, local_view) ||
            small_part(box))
          continue;
      }
      const Packet sub{&draw, &part, distance};
      const auto &m = sub.material();
      if (secondary && std::any_of(f.mirrors.begin(), f.mirrors.end(),
                                   [&](const auto &mirror) {
                                     return mirror.texture == m.texture;
                                   }))
        continue;
      const bool blend = m.blend || (m.diffuse[3] < .999f && !m.alpha_test);
      if (cast && !blend && part.index_count) {
        const auto &box = prepared.mesh->parts[part_index];
        if (shadow_visible(box.center, box.half, local_light))
          result.casters.push_back(sub);
      }
      if (!visible)
        continue;
      if (refine_primary) {
        if (!part.index_count)
          continue;
        const auto &box = (*part_bounds)[part_index];
        if (!frustum.visible_box(box.center, box.half, local_view) ||
            small_part(box))
          continue;
      }
      // Authored models can deliberately alternate glass, an opaque
      // [matl_noZwrite] panel and a registration label. Preserve that
      // sequence even when the animated parts have different bounds.
      const float order = draw.model_origin ? model_distance
                          : !blend ? std::numeric_limits<float>::infinity()
                          : draw.stage == RenderStage::Terrain ? 0
                                                               : distance;
      auto &groups = work.groups.at(static_cast<std::size_t>(draw.stage));
      if (groups.empty() || groups.back().order != order ||
          groups.back().first + groups.back().count != submissions.size())
        groups.push_back({draw.stage, order, submissions.size(), 0});
      ++groups.back().count;
      submissions.push_back({sub, blend});
      plan.triangles += part.index_count / 3;
    }
  }
  order_packets(plan, work, ranges);
  if (f.batch_opaque_scenery)
    batch_scenery(plan, work);
}

void Planner::order_packets(ViewPlan &plan, Scratch &work,
                            std::vector<Primitive> &ranges) {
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
  // Each new range consumes at least two submissions. Reserve before
  // publishing pointers so growth cannot invalidate earlier packets.
  ranges.clear();
  ranges.reserve(submissions.size() / 2);
  // Stages have a fixed small domain. Sort only within each stage, and
  // skip sorting when the authored sequence is already in order.
  for (auto &groups : work.groups) {
    if (!std::is_sorted(groups.begin(), groups.end(), precedes)) {
      if (groups.size() < 512)
        std::sort(groups.begin(), groups.end(), precedes);
      else {
        // Distances are nonnegative IEEE floats (including +infinity for
        // opaque generated geometry). Their inverted bits sort back to
        // front. Stable byte passes preserve the original sequence at ties.
        static_assert(sizeof(float) == sizeof(std::uint32_t) &&
                      std::numeric_limits<float>::is_iec559);
        for (unsigned shift = 0; shift < 32; shift += 8) {
          const auto digit = [shift](const Group &group) {
            const float distance = group.order == 0 ? 0.f : group.order;
            return (~std::bit_cast<std::uint32_t>(distance) >> shift) & 255u;
          };
          std::array<std::size_t, 256> positions{};
          for (const auto &group : groups)
            ++positions[digit(group)];
          if (std::ranges::find(positions, groups.size()) != positions.end())
            continue;
          std::size_t offset = 0;
          for (auto &position : positions) {
            const auto count = position;
            position = offset;
            offset += count;
          }
          auto &sorted = work.sorted_groups;
          sorted.resize(groups.size());
          for (const auto &group : groups)
            sorted[positions[digit(group)]++] = group;
          groups.swap(sorted);
        }
      }
    }
    for (const auto &group : groups)
      for (const auto &sub :
           std::span(submissions).subspan(group.first, group.count)) {
        auto &list = sub.blend ? plan.transparent : plan.opaque;
        if (plan.passes.empty() || plan.passes.back().stage != group.stage ||
            plan.passes.back().blend != sub.blend)
          plan.passes.push_back({group.stage, sub.blend, list.size(), 0});
        // Merge only after per-part visibility and pass ordering. A skipped
        // index range, material override or blend transition breaks the run.
        const auto &next = sub.packet;
        const auto layer = next.draw->source.layer;
        if (!sub.blend && plan.passes.back().count &&
            (layer == Layer::Roads || layer == Layer::Scenery) &&
            list.back().draw == next.draw) {
          auto &prev = list.back();
          const auto &a = *prev.part;
          const auto &b = *next.part;
          if (a.first_index <= b.first_index &&
              b.first_index - a.first_index == a.index_count &&
              b.index_count <= 0x7fffffffu - a.index_count &&
              (a.material == b.material ||
               (prev.material() == next.material() &&
                prev.layers() == next.layers()))) {
            if (ranges.empty() || prev.part != &ranges.back()) {
              ranges.push_back(a);
              prev.part = &ranges.back();
            }
            ranges.back().index_count += b.index_count;
            continue;
          }
        }
        list.push_back(next);
        ++plan.passes.back().count;
      }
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
}

std::span<const std::uint8_t> MirrorScheduler::select(const Frame &f,
                                                      std::uint64_t now) {
  if (f.mirrors.empty()) {
    reset();
    return updates;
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
  for (const auto &item : f.ui.items) {
    require(finite(item.color) && finite(item.x) && finite(item.y) &&
                finite(item.w) && finite(item.h) && finite(item.weight) &&
                finite(item.rotation) && finite(item.third),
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
