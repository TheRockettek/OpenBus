#include "dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace openbus::vehicle::detail {
namespace {
constexpr float tau = 2 * std::numbers::pi_v<float>;

Point3 forward(float heading) {
  return {std::sin(heading), 0, std::cos(heading)};
}
Point3 planar(Point3 p) { return {p.x, 0, p.z}; }

bool lane_frame(const Mat4 &p) {
  for (const auto v : p.m)
    if (!std::isfinite(v))
      return false;
  const auto right = p.vector({1, 0, 0}), up = p.vector({0, 1, 0}),
             along = p.vector({0, 0, 1});
  return p.m[3] == 0 && p.m[7] == 0 && p.m[11] == 0 && p.m[15] == 1 &&
         up.y > .7f && std::abs(length(right) - 1) < .001f &&
         std::abs(length(up) - 1) < .001f &&
         std::abs(length(along) - 1) < .001f &&
         std::abs(dot(right, up)) < .001f &&
         length(cross(right, up) - along) < .001f;
}

float separation(Point3 centre, Point3 a, Point3 b) {
  const auto dir = b - a;
  const auto t = std::clamp(dot(centre - a, dir) / dot(dir, dir), 0.f, 1.f);
  return length(centre - a - dir * t);
}
} // namespace

// The lightweight duty actor has a single lane transform. Reconstruct the
// missing joint angles in plan view, then fit to current road contacts. The
// oldest observation only seeds the solver. No invented path before it.
std::string Dynamics::startup_approach(std::span<const Mat4> path,
                                       float speed) {
  if (tails.empty())
    return state.surface_missing ? "No road support under the bus" : "";
  if (path.size() > 161)
    return "The approach exceeds the 80 m history limit";

  float origin = 0, extent = 0;
  for (std::size_t i = 0; i < tails.size(); ++i) {
    const auto &body = tails[i].spec;
    origin += body.coupling_front->z - joints[i].pin.z;
    extent =
        std::max(extent, origin + std::max(-body.axles.front().longitudinal,
                                           body.size.z * .5f - body.centre.z));
  }
  if (extent > 80)
    return "The coupled vehicle needs more than 80 m of approach history";
  if (path.size() < 2 || .5f * static_cast<float>(path.size() - 1) < extent)
    return "Not enough continuous lane behind the bus for the last section "
           "(need " +
           std::to_string(static_cast<int>(std::ceil(extent))) + " m)";

  // Rebase the lane against the requested start, which may use a different
  // tile origin. The terrain callback supplies elevations in that frame.
  std::vector<Projection> track;
  track.reserve(path.size());
  const auto end = path.back().point({});
  for (std::size_t n = 0; n < path.size(); ++n) {
    const auto &p = path[n];
    if (!lane_frame(p))
      return "An approach pose is invalid";
    const auto along = p.vector({0, 0, 1});
    auto heading = std::atan2(along.x, along.z);
    if (n + 1 == path.size()) {
      if (std::abs(std::remainder(heading - state.heading, tau)) > .025f)
        return "The bus heading does not match the lane at takeover";
      heading = state.heading;
    }
    const auto point = planar(state.position + (p.point({}) - end));
    if (n) {
      const auto delta = point - track.back().pose.point({});
      const auto angle =
          std::abs(std::remainder(heading - track.back().heading, tau));
      if (!(dot(delta, along) > .1f && length(delta) < .95f && angle < .15f &&
            std::abs(p.m[13] - path[n - 1].m[13]) < .4f))
        return "The approach changes direction or position too abruptly for "
               "the trailer";
    }
    track.push_back(
        {Mat4::translation(point) * Mat4::rotation({0, 1, 0}, heading),
         heading});
  }

  // The duty actor follows the lane tangent at its centre. The playable
  // head rolls without lateral slip at spec.pivot. Carry the same relative
  // lane displacements at that pivot, preserving the exact final origin.
  const auto chassis = [&](const Projection &lane) {
    const auto shift =
        (forward(state.heading) - forward(lane.heading)) * spec.pivot;
    return Projection{Mat4::translation(shift) * lane.pose, lane.heading};
  };
  auto parent = chassis(track.front()).pose;
  for (std::size_t i = 0; i < tails.size(); ++i) {
    auto &t = tails[i];
    t.heading = track.front().heading;
    t.pitch = t.roll = t.speed = 0;
    t.position = parent.point(joints[i].pin) -
                 t.transform().vector(*t.spec.coupling_front);
    parent = t.transform();
  }
  const auto prefix = [](std::size_t i) {
    return "Trailer " + std::to_string(i + 1) + " ";
  };
  for (std::size_t n = 1; n < track.size(); ++n) {
    auto previous = chassis(track[n - 1]).pose;
    auto next = chassis(track[n]);
    for (std::size_t i = 0; i < tails.size(); ++i) {
      auto &t = tails[i];
      const auto before = t.transform();
      const auto projected = project_trailer(i, previous, next);
      const auto angle =
          std::abs(std::remainder(next.heading - projected.heading, tau));
      if (angle >= t.spec.max_joint_yaw - .0001f &&
          .5f * static_cast<float>(track.size() - 1 - n) <= extent)
        return prefix(i) + "would reach its steering limit on the approach";
      t.heading = projected.heading;
      t.position = projected.pose.point({});
      previous = before;
      next = projected;
    }
  }
  const auto window = std::min<std::size_t>(6, track.size() - 1);
  const auto turn = std::remainder(
      state.heading - track[track.size() - 1 - window].heading, tau);
  const auto curvature = turn / (.5f * static_cast<float>(window));
  if (std::abs(curvature) > spec.max_curvature)
    return "The lane turns too sharply for this bus";
  if (speed * speed * std::abs(curvature) > .9f * friction() * 9.81f)
    return "The lane turns too sharply at the scheduled speed";
  state.curvature = curvature;
  state.steer = spec.max_curvature > 0 ? curvature / spec.max_curvature : 0;

  // Changing road pitch displaces the wheel patches. Iterate at fixed head
  // coordinates until the pin and terrain projections agree to road accuracy.
  state.surface_missing = false;
  for (int pass = 0; pass < 3; ++pass) {
    if (!survey(state.position.x, state.position.z, state.heading))
      return "Road support is missing under the projected bus or trailer";
    settle();
  }
  if (!(std::abs(state.pitch) < .4f && std::abs(state.roll) < .4f))
    return "The bus cannot settle on the road at this position";
  propagate_rates(curvature);
  for (std::size_t i = 0; i < tails.size(); ++i) {
    const auto &t = tails[i];
    const auto &j = joints[i];
    const auto axle_z = t.spec.axles.front().longitudinal;
    const auto centre = planar(t.transform().point({0, 0, axle_z}));
    float nearest = std::numeric_limits<float>::infinity();
    for (std::size_t n = track.size() - 1;
         n > 0 && .5f * static_cast<float>(track.size() - 1 - n) < extent + 5;
         --n)
      nearest =
          std::min(nearest, separation(centre, track[n - 1].pose.point({}),
                                       track[n].pose.point({})));
    if (nearest > 1.75f)
      return prefix(i) + "would track outside the approach lane";
    const auto axle = 2 * (spec.axles.size() + i);
    if (!(wheels[axle].load > 0 && wheels[axle + 1].load > 0 &&
          std::abs(t.roll) < .4f && wheels[axle].displacement > -.5f &&
          wheels[axle + 1].displacement > -.5f &&
          t.joint_pitch >= t.spec.min_joint_pitch &&
          t.joint_pitch <= t.spec.max_joint_pitch))
      return prefix(i) + "cannot settle on the road at this position";
    if (!(j.ratio > .4f && j.ratio < 1.5f && std::isfinite(j.turn_ratio)))
      return prefix(i) + "would have an inconsistent axle speed";
  }
  // Check the small initial swept volume, never the historical journey.
  if (collision) {
    constexpr float dt = .02f;
    const float ds = speed * dt, dtheta = ds * curvature;
    const auto heading = state.heading + dtheta;
    const auto p = state.position + forward(state.heading + dtheta * .5f) * ds -
                   (forward(heading) - forward(state.heading)) * spec.pivot;
    if (sweep(p.x, p.z, heading, dt, ds) < 1)
      return (state.contact_section ? prefix(state.contact_section - 1)
                                    : "The bus ") +
             "would immediately hit an obstacle";
  }
  return {};
}

void Dynamics::startup_speed(float speed) {
  state.speed = speed;
  state.speed_kmh = speed * 3.6f;
  for (std::size_t i = 0; i < tails.size(); ++i) {
    auto &t = tails[i];
    auto &j = joints[i];
    t.speed = j.last_speed = j.ratio * speed;
    j.last_rate = j.turn_ratio * speed;
    j.yaw_step = 0;
    // Force readings become meaningful once the first road tick supplies
    // actual tyre efforts. Seed the derivative history to prevent a spike.
    t.coupling = {};
    t.coupling.yaw_rate = j.last_rate;
  }
  publish(0, state.curvature, speed * speed * state.curvature, 0);
}

} // namespace openbus::vehicle::detail
