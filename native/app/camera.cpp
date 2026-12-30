#include "camera.hpp"
#include "render/sampling.hpp"

#include <limits>
#include <numbers>
#include <unordered_map>

namespace openbus::app {
namespace {
Point3 aim(float yaw, float pitch) {
  const float h = std::cos(pitch);
  return {std::sin(yaw) * h, std::sin(pitch), std::cos(yaw) * h};
}
Point3 to_local(const Mat4 &world, Point3 v) {
  return {dot(v, world.vector({1, 0, 0})), dot(v, world.vector({0, 1, 0})),
          dot(v, world.vector({0, 0, 1}))};
}
} // namespace

// Most cab sections have ordinary textures. Check the fixed ASCII suffix
// in native path storage before extracting or transcoding any filenames.
std::optional<std::size_t> mirror_index(const Material &m) {
  constexpr std::string_view pattern = "reflexion0.bmp";
  const auto match = [&](const auto &name) -> std::optional<std::size_t> {
    if (name.size() < pattern.size())
      return {};
    const auto start = name.size() - pattern.size();
    for (std::size_t i = 0; i < pattern.size(); ++i) {
      auto c = name[start + i];
      if (i == 9) {
        if (c < '0' || c > '5')
          return {};
      } else {
        if (c >= 'A' && c <= 'Z')
          c += 'a' - 'A';
        if (c != pattern[i])
          return {};
      }
    }
    return static_cast<std::size_t>(name[start + 9] - '0');
  };
  if (!m.texture.has_filename())
    return m.name.size() == pattern.size() ? match(m.name) : std::nullopt;
  const auto index = match(m.texture.native());
  if (index && m.texture.filename().native().size() == pattern.size())
    return index;
  return {};
}
Point3 local_listener(const Mat4 &world, Point3 position) {
  return to_local(world, position - world.point({}));
}

render::Camera mirror_camera(const vehicle::Camera &settings,
                             const Mat4 &vehicle, Point3 eye) {
  // TProgMan 006f697f passes the global vector from the current eye to
  // the mirror. TCamera.SetReflexionAngle reflects it in local space.
  // The rigid vehicle transform lets us reflect in global space instead.
  const auto anchor = vehicle.point(settings.position);
  const auto normal =
      normalized(vehicle.vector(aim(settings.yaw, settings.pitch)), {0, 0, -1});
  const auto incident = normalized(anchor - eye, -normal);
  render::Camera result;
  result.forward =
      normalized(incident - 2 * dot(incident, normal) * normal, normal);
  result.up = normalized(vehicle.vector({0, 1, 0}), {0, 1, 0});
  if (std::abs(dot(result.up, result.forward)) > .9999f)
    result.up = vehicle.vector({0, 0, 1});
  result.position = anchor - result.forward * settings.near_offset;
  result.vertical_fov = std::clamp(settings.fov, 1.f, 175.f);
  // Original setup arguments at 006f6984. The optional radius in the
  // extended record participates in visibility, not the depth range.
  result.aspect = 1.6f;
  result.near_plane = .1f;
  result.far_plane = 100000.f;
  return result;
}

vehicle::Camera fit_side_mirror(const vehicle::Camera &settings,
                                const vehicle::Camera &driver, float crop) {
  // Unlike authored mirror meshes a replacement only has one centred crop.
  // Calibrate its normal once relative to the neutral driver seat. Preserve
  // an existing view when it shows the side and the lane beside the bus.
  if (std::abs(settings.position.x) < .5f || !(crop > 0 && crop <= 1))
    return settings;
  const auto eye =
      driver.position - aim(driver.yaw, driver.pitch) * driver.near_offset;
  const auto base = mirror_camera(settings, {}, eye);
  const float side = std::copysign(1.f, settings.position.x);
  const float outward = std::atan2(side * base.forward.x, -base.forward.z);
  constexpr auto radians = std::numbers::pi_v<float> / 180.f;
  const float half = std::atan(base.aspect * crop *
                               std::tan(.5f * radians * base.vertical_fov));
  if (outward >= 0 && outward <= .8f * half)
    return settings;
  const auto vertical = std::asin(std::clamp(base.forward.y, -1.f, 1.f));
  if (std::abs(vertical) > 1.f)
    return settings;
  const auto rear =
      aim(side * (std::numbers::pi_v<float> - .5f * half), vertical);
  const auto incident = normalized(settings.position - eye);
  const auto normal = normalized(rear - incident);
  if (length(normal) < .99f)
    return settings;
  auto fitted = settings;
  fitted.yaw = std::atan2(normal.x, normal.z);
  fitted.pitch = std::atan2(normal.y, std::hypot(normal.x, normal.z));
  return fitted;
}

int mirror_resolution(const render::Frame &frame, const render::Draw &draw,
                      const Primitive &section, int maximum,
                      MirrorPanel *panel) {
  if (panel)
    *panel = {};
  const auto view = frame.camera.view() * draw.world;
  const float vertical =
      std::tan(frame.camera.vertical_fov * std::numbers::pi_v<float> / 360.f);
  const float horizontal = vertical * frame.camera.aspect;
  float left = std::numeric_limits<float>::infinity(), right = -left;
  float bottom = left, top = -left, u0 = left, u1 = -left, v0 = left,
        v1 = -left;
  bool behind = false, in_front = false;
  const auto project = [&](Point3 p) {
    const float x = p.x / (horizontal * p.z);
    const float y = p.y / (vertical * p.z);
    left = std::min(left, x);
    right = std::max(right, x);
    bottom = std::min(bottom, y);
    top = std::max(top, y);
  };
  const auto end = std::size_t(section.first_index) + section.index_count;
  for (auto i = std::size_t(section.first_index); i < end; ++i) {
    const auto &vertex = draw.mesh->vertices.at(draw.mesh->indices.at(i));
    const auto p = view.point(vertex.position);
    if (p.z <= frame.camera.near_plane) {
      behind = true;
      continue;
    }
    in_front = true;
    project(p);
    u0 = std::min(u0, vertex.u);
    u1 = std::max(u1, vertex.u);
    v0 = std::min(v0, vertex.v);
    v1 = std::max(v1, vertex.v);
  }
  // Near-plane intersections can have a large footprint. Keep the maximum
  // rather than guessing the projected extent of clipped triangles.
  if (!in_front ||
      (!behind && (right < -1 || left > 1 || top < -1 || bottom > 1)))
    return 0;
  if (panel) {
    // Include the clipped edge of a panel crossing the driver's near plane.
    // Never project a vertex on the wrong side of the eye.
    if (behind) {
      const auto position = [&](std::size_t i) {
        return view.point(
            draw.mesh->vertices.at(draw.mesh->indices.at(i)).position);
      };
      const float z = frame.camera.near_plane;
      for (std::size_t i = section.first_index; i + 2 < end; i += 3) {
        auto a = position(i + 2);
        for (std::size_t j = i; j < i + 3; ++j) {
          const auto b = position(j);
          if ((a.z > z) != (b.z > z)) {
            auto p = a + (b - a) * ((z - a.z) / (b.z - a.z));
            p.z = z;
            project(p);
          }
          a = b;
        }
      }
    }
    const auto screen = [](float v) {
      return std::clamp(.5f * (1 + v), 0.f, 1.f);
    };
    // The lens warp is monotonic horizontally; bound its vertical stretch
    // over the full rectilinear glass interval, including the optical axis.
    *panel = {screen(left), screen(-top), screen(right), screen(-bottom)};
    if (frame.effects.panini > 0 && !frame.motion_vectors) {
      const render::PaniniProjection panini(frame.camera, frame.effects.panini,
                                            frame.effects.panini_squeeze);
      const float l = std::clamp(left, -1.f, 1.f);
      const float r = std::clamp(right, -1.f, 1.f);
      const float closest = std::clamp(0.f, l, r);
      const float largest = panini.vertical_scale_at(closest);
      const float smallest =
          std::min(panini.vertical_scale_at(l), panini.vertical_scale_at(r));
      const float projected_top = std::max(top * largest, top * smallest);
      const float projected_bottom =
          std::min(bottom * largest, bottom * smallest);
      *panel = {screen(panini.project(l, 0)[0]), screen(-projected_top),
                screen(panini.project(r, 0)[0]), screen(-projected_bottom)};
    }
  }
  if (behind || u1 - u0 < .01f || v1 - v0 < .01f)
    return maximum;
  // Mirror panels often show only a crop of the target. Account for that UV
  // coverage so reducing the attachment does not undersample visible glass.
  const float pixels =
      std::max((right - left) * static_cast<float>(frame.width) * .5f,
               (top - bottom) * static_cast<float>(frame.height) * .5f);
  const float coverage = std::min({1.f, u1 - u0, v1 - v0});
  const float needed = pixels / coverage;
  int size = std::min(64, maximum);
  while (size < maximum && static_cast<float>(size) < needed)
    size = std::min(maximum, size * 2);
  return size;
}

int MirrorScale::update(int desired, int maximum) {
  desired = std::min(desired, maximum);
  if (size == 0 || desired >= size || size > maximum) {
    size = desired;
    pending = frames = 0;
  } else {
    if (pending != desired) {
      pending = desired;
      frames = 0;
    }
    if (++frames >= 8) {
      size = desired;
      pending = frames = 0;
    }
  }
  return size;
}

bool mirror_reversed(const Mesh &mesh, const Primitive &section,
                     const Mat4 &placement, Point3 right) {
  // On some authored glass the U axis itself already supplies a horizontal
  // reflection. Measure its tangent, weighted by visible triangle area.
  // The generated panels have ordinary U and use the backend's reflection.
  const std::size_t begin = section.first_index;
  if (begin >= mesh.indices.size())
    return false;
  const auto count = std::min<std::size_t>(
      {section.index_count, mesh.indices.size() - begin, 384});
  float score = 0;
  const auto &vertices = mesh.vertices;
  for (auto i = begin; i + 2 < begin + count; i += 3) {
    const auto &a = vertices.at(mesh.indices[i]);
    const auto &b = vertices.at(mesh.indices[i + 1]);
    const auto &c = vertices.at(mesh.indices[i + 2]);
    const float det = (b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u);
    if (std::abs(det) < 1e-12f)
      continue;
    const auto ab = placement.vector(b.position - a.position),
               ac = placement.vector(c.position - a.position);
    const auto du = (ab * (c.v - a.v) - ac * (b.v - a.v)) / det;
    score += length(cross(ab, ac)) * dot(normalized(du), right);
  }
  return score < 0;
}

Cameras::Cameras(const Session &s)
    : view(s.options.view), driver(s.bus->spec().default_camera) {
  select(view, s);
  if (s.options.reference_view) {
    select(View::Free, s);
    reference = s.options.reference_view;
    if (reference->space == ReferenceView::Space::Tile) {
      const auto ix =
          s.landscape.map.find(reference->tile_x, reference->tile_z);
      const auto origin = s.landscape.origins.at(ix);
      reference->eye += origin;
      reference->target += origin;
      reference->space = ReferenceView::Space::World;
    }
  }
}
void Cameras::select(View value, const Session &s,
                     InteriorCameraTransition::Clock::time_point now) {
  std::optional<InteriorCameraTransition> next;
  if (inside() && value != view &&
      (value == View::Cab || value == View::Passenger) &&
      s.options.camera_transition_ms > 0)
    next = InteriorCameraTransition{
        interior_pose(s, now), now,
        std::chrono::milliseconds(s.options.camera_transition_ms)};
  if (value == View::Free && view != View::Free)
    return_view =
        ReturnView{view,       yaw,      pitch,        fov_offset,  distance,
                   map_offset, observed, framed_reset, manual_orbit};
  else if (value != View::Free)
    return_view.reset();
  view = value;
  interior_transition = next;
  reference.reset();
  observed.reset();
  framed_reset.reset();
  manual_orbit = false;
  yaw = pitch = fov_offset = 0;
  if (view == View::Exterior) {
    yaw = .65f;
    pitch = .15f;
    distance = 14.f + 5.7f * static_cast<float>(s.bus->trailers().size());
  }
  if (view == View::Map) {
    distance = 145;
    map_offset = {};
  }
  if (view == View::Free) {
    free_position = s.state().transform().point({-4, 4, -14});
    yaw = s.state().heading + .22f;
    pitch = -.08f;
  }
}
const ScheduledBus *Cameras::followed(const Session &s) const {
  if (!observed || view != View::Exterior)
    return nullptr;
  for (const auto &bus : s.scheduled.buses())
    if (bus.id == *observed)
      return &bus;
  return nullptr;
}
bool Cameras::follow(const Session &s, std::uint32_t id) {
  for (const auto &bus : s.scheduled.buses())
    if (bus.id == id) {
      select(View::Exterior, s);
      observed = id;
      distance = 15.f;
      pitch = .21f;
      return true;
    }
  return false;
}
void Cameras::rotate(float dx, float dy) {
  if (view == View::Map) {
    // With north at the top drag the ground under the pointer.
    map_offset.x =
        std::clamp(map_offset.x - dx * distance * .45f, -500.f, 500.f);
    map_offset.z =
        std::clamp(map_offset.z + dy * distance * .45f, -500.f, 500.f);
    return;
  }
  if (view == View::Exterior && (dx != 0 || dy != 0))
    manual_orbit = true;
  yaw += dx;
  pitch =
      std::clamp(pitch - dy, view == View::Exterior ? -.08f : -1.44f, 1.44f);
}
void Cameras::zoom(float steps) {
  if (view == View::Exterior && steps != 0)
    manual_orbit = true;
  if (view == View::Exterior || view == View::Map)
    distance = std::clamp(distance * std::pow(.898f, steps),
                          view == View::Map ? 30.f : 2.7f,
                          view == View::Map ? 690.f : 75.f);
  else
    fov_offset = std::clamp(fov_offset - steps * 3, -35.f, 42.f);
}
void Cameras::cycle(int direction, const Session &s,
                    InteriorCameraTransition::Clock::time_point now) {
  auto &id = view == View::Cab ? driver : passenger;
  auto &cameras = view == View::Cab ? s.bus->spec().driver_cameras
                                    : s.bus->spec().passenger_cameras;
  if (inside() && !cameras.empty()) {
    if (s.options.camera_transition_ms > 0)
      interior_transition = InteriorCameraTransition{
          interior_pose(s, now), now,
          std::chrono::milliseconds(s.options.camera_transition_ms)};
    else
      interior_transition.reset();
    id = (id + (direction > 0 ? 1 : cameras.size() - 1)) % cameras.size();
    yaw = pitch = fov_offset = 0;
  } else
    rotate(.35f * static_cast<float>(direction), 0);
}

vehicle::Camera InteriorCameraTransition::sample(const vehicle::Camera &target,
                                                 Clock::time_point now) const {
  if (duration.count() <= 0 || now - start >= duration)
    return target;
  if (now <= start)
    return from;
  const float fraction = std::chrono::duration<float>(now - start).count() /
                         std::chrono::duration<float>(duration).count();
  const float t = fraction * fraction * (3.f - 2.f * fraction);
  auto result = target;
  result.position = from.position + (target.position - from.position) * t;
  result.near_offset = std::lerp(from.near_offset, target.near_offset, t);
  result.fov = std::lerp(from.fov, target.fov, t);
  result.pitch = std::lerp(from.pitch, target.pitch, t);
  result.yaw =
      from.yaw +
      std::remainder(target.yaw - from.yaw, 2 * std::numbers::pi_v<float>) * t;
  return result;
}

vehicle::Camera
Cameras::interior_pose(const Session &s,
                       InteriorCameraTransition::Clock::time_point now) const {
  const auto &spec = s.bus->spec();
  const auto &list =
      view == View::Cab ? spec.driver_cameras : spec.passenger_cameras;
  const auto index = view == View::Cab ? driver : passenger;
  auto target =
      index < list.size() ? list[index] : vehicle::Camera{{-.62f, 1.85f, 4}};
  target.yaw += yaw;
  target.pitch = std::clamp(pitch + target.pitch, -1.53f, 1.53f);
  target.fov = std::clamp(target.fov + fov_offset, 20.f, 112.f);
  return interior_transition && s.options.camera_transition_ms > 0
             ? interior_transition->sample(target, now)
             : target;
}
void Cameras::toggle_free(const Session &s) {
  if (view != View::Free) {
    select(View::Free, s);
    return;
  }
  const auto previous = return_view;
  select(previous ? previous->view : View::Exterior, s);
  if (previous) {
    yaw = previous->yaw;
    pitch = previous->pitch;
    fov_offset = previous->fov_offset;
    distance = previous->distance;
    map_offset = previous->map_offset;
    observed = previous->observed;
    framed_reset = previous->framed_reset;
    manual_orbit = previous->manual_orbit;
  }
}

void Cameras::fly(Point3 input, float seconds, int speed, bool boost) {
  if (view != View::Free || reference || seconds <= 0)
    return;
  // Normalize in world space because pitched forward and vertical can overlap.
  const auto motion =
      aim(yaw, pitch) * input.z +
      Point3{std::cos(yaw) * input.x, input.y, -std::sin(yaw) * input.x};
  const float magnitude = length(motion);
  if (magnitude > .0001f)
    free_position += motion * (seconds * static_cast<float>(speed) *
                               (boost ? 40.f / 9.f : 1.f) / magnitude);
}

render::Camera
Cameras::camera(const Session &s, float aspect, float fraction,
                InteriorCameraTransition::Clock::time_point now) const {
  const auto &state = s.state();
  const auto &vehicle = s.bus->spec();
  render::Camera c;
  c.aspect = aspect;
  c.far_plane = s.options.range + 220;
  c.near_plane = .075f;
  const auto transform = s.presentation_pose(fraction);
  const auto mid = transform.point(vehicle.outside_centre);
  if (inside()) {
    const auto cam = interior_pose(s, now);
    c.forward = transform.vector(aim(cam.yaw, cam.pitch));
    c.up = transform.vector({0, 1, 0});
    c.position = transform.point(cam.position) - c.forward * cam.near_offset;
    c.vertical_fov = cam.fov;
    c.near_plane = .035f;
  } else if (view == View::Exterior) {
    const auto direction = transform.vector({0, 0, 1});
    const auto heading =
        fraction >= 1 ? state.heading : std::atan2(direction.x, direction.z);
    c.forward = -aim(heading + yaw, pitch);
    auto target =
        mid +
        Point3{0,
               std::max(0.f, vehicle.size.y * .47f - vehicle.outside_centre.y),
               0};
    if (auto sections = s.bus->trailers(); !sections.empty()) {
      const auto &trailer = sections.back();
      const auto rear = s.presentation_pose(fraction, sections.size())
                            .point(trailer.spec.centre);
      target = target + (rear - target) * .38f;
    }
    target += transform.vector({0, 0, 1.42f});
    if (const auto *actor = followed(s)) {
      const auto ahead = actor->transform.vector({0, 0, 1});
      c.forward = -aim(std::atan2(ahead.x, ahead.z) + yaw, pitch);
      target = actor->transform.point({0, 1.5f, .6f});
    }
    c.position = target - c.forward * distance;
    if (auto surface = s.landscape.sample(c.position.x, c.position.z)) {
      c.position.y = std::max(c.position.y, surface->elevation + .45f);
      c.forward = normalized(target - c.position);
    }
    c.vertical_fov = 43;
  } else if (view == View::Map) {
    c.forward = {0, -1, 0};
    c.up = {0, 0, 1};
    c.position = mid + Point3{0, distance, 0} + map_offset;
    c.near_plane = 1;
    c.far_plane += distance;
    c.vertical_fov = 63;
  } else if (reference) {
    const bool follow_body = reference->space == ReferenceView::Space::Bus;
    c.position = follow_body ? transform.point(reference->eye) : reference->eye;
    const auto axis = reference->target - reference->eye;
    c.forward = normalized(follow_body ? transform.vector(axis) : axis);
    c.up = follow_body ? transform.vector({0, 1, 0}) : Point3{0, 1, 0};
    if (std::abs(dot(c.up, c.forward)) > .9999f)
      c.up = follow_body ? transform.vector({0, 0, 1}) : Point3{0, 0, 1};
    c.vertical_fov = reference->fov;
  } else {
    c.forward = aim(yaw, pitch);
    c.position = free_position;
    c.vertical_fov = std::clamp(56 + fov_offset, 15.f, 110.f);
  }
  return c;
}

namespace {
struct ScreenTriangle {
  Point3 a, ab, ac;
  float strength;
  std::size_t first;
  std::uint32_t material;
};
struct Blocker {
  render::Bounds sphere;
  const render::Draw *source;
  std::vector<ScreenTriangle> triangles;
};

// Reduce the nearby static geometry once, before trying the different eyes.
// Only triangles in the prism between the camera arc and the body can matter.
std::vector<Blocker>
framing_geometry(std::span<const render::Camera> candidates,
                 std::span<const FramingBox> vehicles,
                 std::span<const render::Draw *const> scenery) {
  const auto origin = vehicles.front().transform.point({});
  float radius = 0;
  auto lo = origin, hi = origin;
  auto include = [&](Point3 p, float margin) {
    radius = std::max(radius, length(p - origin) + margin);
    lo = {std::min(lo.x, p.x - margin), std::min(lo.y, p.y - margin),
          std::min(lo.z, p.z - margin)};
    hi = {std::max(hi.x, p.x + margin), std::max(hi.y, p.y + margin),
          std::max(hi.z, p.z + margin)};
  };
  for (const auto &cam : candidates)
    include(cam.position, .03f);
  for (const auto &box : vehicles) {
    const auto half = box.size * .5f;
    for (float x : {-1.f, 1.f})
      for (float z : {-1.f, 1.f})
        for (float y : {-.83f, .83f})
          include(box.transform.point({x * half.x, y * half.y, z * half.z}),
                  .04f);
  }
  std::vector<Blocker> blocks;
  std::unordered_map<const Mesh *, render::Bounds> local;
  for (auto *draw : scenery) {
    if (!draw || !draw->mesh)
      continue;
    const auto &mesh = *draw->mesh;
    auto [pos, fresh] = local.try_emplace(&mesh);
    if (fresh)
      pos->second = render::bounds(mesh);
    const auto sphere = render::transform(pos->second, draw->world);
    if (length(sphere.center - origin) > radius + sphere.radius)
      continue;
    Blocker block{sphere, draw, {}};
    auto vertex = [&](std::size_t i) {
      return draw->world.point(mesh.vertices.at(mesh.indices.at(i)).position);
    };
    for (const auto &part : mesh.parts) {
      const auto &mat = draw->material(part.material);
      if (mat.alpha_test && mat.diffuse[3] <= render::cutout_reference)
        continue;
      const bool blend =
          !mat.alpha_test && (mat.blend || mat.diffuse[3] < .999f);
      const float weight =
          blend ? .48f * std::clamp(mat.diffuse[3], 0.f, 1.f) : 1.f;
      if (weight < .10f)
        continue;
      const auto end = std::size_t(part.first_index) + part.index_count;
      for (std::size_t j = part.first_index; j + 2 < end; j += 3) {
        const auto a = vertex(j), b = vertex(j + 1), c = vertex(j + 2);
        if (std::max({a.y, b.y, c.y}) < lo.y ||
            std::min({a.y, b.y, c.y}) > hi.y ||
            std::max({a.x, b.x, c.x}) < lo.x ||
            std::min({a.x, b.x, c.x}) > hi.x ||
            std::max({a.z, b.z, c.z}) < lo.z ||
            std::min({a.z, b.z, c.z}) > hi.z)
          continue;
        block.triangles.push_back({a, b - a, c - a, weight, j, part.material});
      }
    }
    if (!block.triangles.empty())
      blocks.push_back(std::move(block));
  }
  return blocks;
}

float blocked(const render::Camera &eye, Point3 target,
              std::span<const Blocker> obstacles, const FramingAlpha &alpha) {
  const auto segment = target - eye.position;
  const auto limit = length(segment) - .05f;
  if (limit <= eye.near_plane)
    return 0;
  const auto ray = normalized(segment);
  float worst = 0;
  for (const auto &block : obstacles) {
    const auto offset = block.sphere.center - eye.position;
    const auto closest =
        offset - ray * std::clamp(dot(offset, ray), 0.f, limit);
    if (dot(closest, closest) > block.sphere.radius * block.sphere.radius)
      continue;
    for (const auto &tri : block.triangles) {
      if (tri.strength <= worst)
        continue;
      const auto p = cross(ray, tri.ac);
      const auto det = dot(tri.ab, p);
      if (std::abs(det) < 1e-9f)
        continue;
      const auto q = eye.position - tri.a;
      const auto u = dot(q, p) / det;
      if (u < 0 || u > 1)
        continue;
      const auto r = cross(q, tri.ab);
      const auto v = dot(ray, r) / det;
      if (v < 0 || u + v > 1)
        continue;
      const auto t = dot(tri.ac, r) / det;
      if (t <= eye.near_plane || t >= limit)
        continue;
      auto weight = tri.strength;
      const auto &mat = block.source->material(tri.material);
      if (mat.alpha_test) {
        // Tree card triangles include substantial clear areas. Use the
        // actual local texture when available, otherwise a soft cost.
        weight = .58f;
        const auto *layer =
            block.source->material_bindings().empty()
                ? nullptr
                : &block.source->material_bindings().at(tri.material);
        if (alpha || (layer && layer->border)) {
          const auto &mesh = *block.source->mesh;
          const auto vertex = [&](std::size_t i) -> const Vertex & {
            return mesh.vertices[mesh.indices[tri.first + i]];
          };
          const auto a =
              (1 - u - v) * vertex(0).u + u * vertex(1).u + v * vertex(2).u;
          const auto b =
              (1 - u - v) * vertex(0).v + u * vertex(1).v + v * vertex(2).v;
          const auto uv = render::nearest_uv(layer, a, b);
          auto value = uv.border_alpha;
          if (!value && alpha) {
            if (layer && !layer->transparency.empty()) {
              auto mask = mat;
              mask.texture = layer->transparency;
              value = alpha(mask, uv.u, uv.v);
            } else
              value = alpha(mat, uv.u, uv.v);
          }
          if (value)
            weight =
                *value * mat.diffuse[3] > render::cutout_reference ? 1.f : 0.f;
        }
      }
      worst = std::max(worst, weight);
      if (worst == 1)
        return worst;
    }
  }
  return worst;
}
} // namespace

std::size_t exterior_choice(std::span<const render::Camera> candidates,
                            std::span<const FramingBox> vehicles,
                            std::span<const render::Draw *const> scenery,
                            const FramingAlpha &alpha) {
  if (candidates.size() < 2 || scenery.empty() || vehicles.empty())
    return 0;
  const auto obstacles = framing_geometry(candidates, vehicles, scenery);
  if (obstacles.empty())
    return 0;
  std::size_t best = 0;
  float score = 2;
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const float cost = i == 0 ? 0.f : .002f + .0005f * float(i);
    if (cost >= score)
      break;
    const auto &eye = candidates[i];
    float loss = 0, total = 0;
    const auto view = eye.view();
    const float slope =
        std::tan(eye.vertical_fov * std::numbers::pi_v<float> / 360);
    for (const auto &box : vehicles) {
      const auto sample = [&](Point3 local, float weight) {
        const auto target = box.transform.point(local);
        const auto p = view.point(target);
        // Avoid trading an obstructed window for a cropped body.
        const bool outside = p.z <= eye.near_plane ||
                             std::abs(p.x) > p.z * slope * eye.aspect * .985f ||
                             std::abs(p.y) > p.z * slope * .985f;
        loss +=
            weight * (outside ? 1.f : blocked(eye, target, obstacles, alpha));
        total += weight;
      };
      const auto h = box.size * .5f;
      const auto from =
          to_local(box.transform, eye.position - box.transform.point({}));
      const auto x = std::copysign(h.x, from.x), z = std::copysign(h.z, from.z);
      // Stagger the rows. A narrow post between the side samples on
      // the top row should still be seen by one of the remaining rows.
      static constexpr std::array<float, 4> levels{-.69f, -.16f, .28f, .71f};
      static constexpr std::array<float, 4> shifts{-.125f, .375f, -.375f,
                                                   .125f};
      for (std::size_t row = 0; row < levels.size(); ++row) {
        const float y = levels[row] * h.y;
        if (std::abs(from.x) > h.x)
          for (int j = -18; j <= 18; ++j)
            sample({x, y, h.z * (float(j) + shifts[row]) * .054f}, 1);
        if (std::abs(from.z) > h.z)
          for (int j = -6; j <= 6; ++j)
            sample({h.x * (float(j) + shifts[row]) * .154f, y, z}, 1.37f);
      }
    }
    const auto value = cost + loss / std::max(total, 1.f);
    if (value < score) {
      score = value;
      best = i;
    }
  }
  return best;
}

void Cameras::prepare_exterior(const Session &s, float aspect) {
  if (observed) {
    if (followed(s))
      return;
    // A public service can leave the local traffic radius, terminate or
    // disappear when the clock changes. Never retain an actor pointer.
    select(View::Exterior, s);
  }
  if (view != View::Exterior || manual_orbit || framed_reset == s.resets)
    return;
  framed_reset = s.resets;
  // Keep the usual three-quarter front view whenever it is clear. Try small
  // yaw corrections first, then an elevated or opposite-side camera.
  static constexpr std::array<std::array<float, 2>, 14> angles{{{.65f, .15f},
                                                                {.83f, .15f},
                                                                {.48f, .15f},
                                                                {1.01f, .15f},
                                                                {.35f, .15f},
                                                                {.65f, .32f},
                                                                {.92f, .32f},
                                                                {1.17f, .21f},
                                                                {-.65f, .15f},
                                                                {-.85f, .15f},
                                                                {-.47f, .15f},
                                                                {-1.05f, .22f},
                                                                {-.65f, .35f},
                                                                {.76f, .48f}}};
  std::array<render::Camera, angles.size()> candidates;
  auto probe = *this;
  for (std::size_t i = 0; i < angles.size(); ++i) {
    probe.yaw = angles[i][0];
    probe.pitch = angles[i][1];
    candidates[i] = probe.camera(s, aspect);
  }
  const auto &spec = s.bus->spec();
  std::vector<FramingBox> sections{
      {s.state().transform() * Mat4::translation(spec.centre), spec.size}};
  for (const auto &tail : s.bus->trailers())
    sections.push_back({tail.transform() * Mat4::translation(tail.spec.centre),
                        tail.spec.size});
  std::vector<const render::Draw *> geometry;
  std::vector<render::Draw> attachments;
  for (const auto &[idx, region] : s.landscape.loaded) {
    for (const auto &draw : region.geometry)
      geometry.push_back(&draw);
    for (const auto &placement : region.animated) {
      if (length(placement.transform.point({}) - s.state().position) >
          distance + 24)
        continue;
      auto match = s.landscape.substitutes.find(placement.model->info().source);
      if (match != s.landscape.substitutes.end() && match->second) {
        auto &draw = attachments.emplace_back();
        draw.mesh = match->second;
        draw.world = placement.transform;
      } else {
        for (auto &part : placement.model->instances())
          attachments.push_back(
              draw_instance(placement.transform, std::move(part)));
      }
    }
  }
  for (const auto &draw : attachments)
    geometry.push_back(&draw);
  std::unordered_map<fs::path, std::shared_ptr<const Image>> masks;
  const auto sample = [&](const Material &m, float u,
                          float v) -> std::optional<float> {
    if (m.texture.empty() || !std::isfinite(u) || !std::isfinite(v))
      return {};
    auto [slot, fresh] = masks.try_emplace(m.texture);
    if (fresh) {
      try {
        slot->second = s.landscape.assets.image(m.texture, s.season);
      } catch (const std::exception &) {
        return {};
      }
    }
    if (!slot->second)
      return {};
    const auto &image = *slot->second;
    const auto x = std::min(image.width - 1,
                            int((u - std::floor(u)) * float(image.width)));
    const auto y = std::min(image.height - 1,
                            int((v - std::floor(v)) * float(image.height)));
    const auto offset =
        std::size_t(y) * std::size_t(image.width) + std::size_t(x);
    return float(image.rgba.at(4 * offset + 3)) / 255.f;
  };
  const auto index = exterior_choice(candidates, sections, geometry, sample);
  yaw = angles[index][0];
  pitch = angles[index][1];
}

std::string intersect(const render::Camera &camera,
                      std::span<const Clickable> targets, float x, float y) {
  // Möller–Trumbore against the transformed interactive triangles. The
  // camera ray starts at the eye. Ignore both behind-eye and distant hits.
  const auto direction = camera.ray(x, y);
  float best = 5;
  std::string result;
  for (auto &item : targets) {
    const auto &mesh = *item.mesh;
    auto vertex = [&](std::size_t i) {
      return item.world.point(mesh.vertices.at(mesh.indices[i]).position);
    };
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
      const Point3 a = vertex(i), e = vertex(i + 1) - a, f = vertex(i + 2) - a;
      const auto p = cross(direction, f);
      const float determinant = dot(e, p);
      if (std::abs(determinant) < 1e-10f)
        continue;
      const auto q = camera.position - a;
      const float u = dot(q, p) / determinant;
      if (u < 0 || u > 1)
        continue;
      const auto r = cross(q, e);
      const float v = dot(direction, r) / determinant;
      if (v < 0 || u + v > 1)
        continue;
      const float t = dot(f, r) / determinant;
      if (t > camera.near_plane && t < best) {
        best = t;
        result = item.event;
      }
    }
  }
  return result;
}
} // namespace openbus::app
