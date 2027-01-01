#include "autodrive.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::navigation {
namespace {

struct Prediction {
  Mat4 pose;
  std::optional<world::Contact> hit;
};

// Over one short turn assume constant forward speed and road pitch. Advance
// about the actual steering pivot and sweep each arc chord, including yaw.
Prediction predict(const world::CollisionIndex &index, const vehicle::Spec &bus,
                   const vehicle::State &state, float requested, Point3 size,
                   Point3 centre, float horizon, float trend) {
  constexpr int steps = 5;
  const float dt = horizon / steps;
  const float distance = state.speed * dt;
  float steer = state.steer;
  auto pose = state.transform();
  for (int n = 0; n < steps; ++n) {
    // At the exit of a bend the driver may already be unwinding the wheel.
    // Extrapolate that motion for at most half a second.
    const float aim = std::clamp(
        requested + trend * std::min(.5f, (static_cast<float>(n) + .5f) * dt),
        -1.f, 1.f);
    const float change = vehicle::steering_rate(state.speed, steer, aim) * dt;
    const float next = steer + std::clamp(aim - steer, -change, change);
    const float yaw = .5f * (next + steer) * bus.max_curvature * distance;
    const auto turn = Mat4::rotation({0, 1, 0}, yaw);
    const Point3 pivot{0, 0, bus.pivot};
    const Point3 movement{distance * std::sin(.5f * yaw), 0,
                          distance * std::cos(.5f * yaw)};
    const auto end =
        pose * Mat4::translation(pivot + movement - turn.vector(pivot)) * turn;
    if (auto hit = index.sweep(pose, end, size, centre))
      return {end, hit};
    pose = end;
    steer = next;
  }
  return {pose, {}};
}

} // namespace

float corner_clearance(const world::CollisionIndex &index,
                       const world::Traffic *traffic, const vehicle::Spec &bus,
                       const vehicle::State &state, float target, float trend) {
  if (state.speed < .5f || state.speed > 6.f ||
      (std::max(std::abs(state.steer), std::abs(target)) < .06f &&
       std::abs(trend) < .1f) ||
      bus.size.x <= 0 || bus.size.y <= .3f || bus.size.z <= 0 ||
      bus.max_curvature <= 0)
    return 0;
  // Give the mirrors some room. Ignore low kerbs in the forecast only.
  const auto size = bus.size + Point3{.3f, -.25f, .1f};
  const auto centre = bus.centre + Point3{0, .125f, 0};
  const auto horizon = std::min(1.25f, 5.f / state.speed);
  trend = std::clamp(trend, -1.f, 1.f);
  const auto path =
      predict(index, bus, state, target, size, centre, horizon, trend);
  if (!path.hit || path.hit->kind != world::ContactKind::scenery)
    return 0;

  const auto point = path.hit->point - path.pose.point(centre);
  const float side = dot(point, path.pose.vector({1, 0, 0}));
  const float along = dot(point, path.pose.vector({0, 0, 1}));
  if (std::abs(side) < .3f * bus.size.x || along < .3f * bus.size.z)
    return 0;

  // Do not swerve at a wall or abandon the lane to clear a corner. Use
  // the smallest available input and leave braking to the normal driver.
  for (const auto amount : {.08f, .16f, .26f, .36f}) {
    const float input =
        std::clamp(target - std::copysign(amount, side), -1.f, 1.f);
    if (input == target)
      break;
    const auto trial =
        predict(index, bus, state, input, size, centre, horizon, trend);
    if (trial.hit)
      continue;
    if (traffic && index.sweep(state.transform(), trial.pose, size, centre,
                               traffic, horizon))
      continue;
    return input - target;
  }
  return 0;
}

} // namespace openbus::navigation
