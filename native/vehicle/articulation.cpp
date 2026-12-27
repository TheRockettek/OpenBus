#include "content.hpp"
#include "dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <stdexcept>

namespace openbus::vehicle::detail {
namespace {
constexpr float gravity = 9.81f;
constexpr float pi = std::numbers::pi_v<float>;
constexpr float tau = 2 * pi;

Point3 forward(float heading) {
  return {std::sin(heading), 0, std::cos(heading)};
}
Point3 right(float heading) {
  return {std::cos(heading), 0, -std::sin(heading)};
}
} // namespace

void Dynamics::attach(const std::filesystem::path &file) {
  if (spec.couple_back.empty())
    return;
  const auto head_file = std::filesystem::canonical(file);
  const Content local(head_file.parent_path());
  std::set<std::filesystem::path> visited{head_file};
  while (true) {
    const auto &parent = tails.empty() ? spec : tails.back().spec;
    if (parent.couple_back.empty())
      break;
    if (!parent.coupling_back || parent.reverse_back)
      throw std::runtime_error(
          "a forward-facing [couple_back] and [coupling_back] are required");
    if (spec.axles.size() + tails.size() >= 32)
      throw std::runtime_error("coupled axle limit exceeded");
    Trailer t;
    const auto folder = tails.empty() ? head_file.parent_path()
                                      : tails.back().bus.parent_path();
    t.bus = local.require(folder, parent.couple_back);
    if (!visited.insert(t.bus).second)
      throw std::runtime_error(t.bus.string() + ": cyclic trailer link");
    auto &s = t.spec;
    s = Spec::load(t.bus);
    if (!s.script_shared || !s.coupling_front || s.axles.size() != 1)
      throw std::runtime_error(
          t.bus.string() +
          ": expected a single linked axle with [scriptshare]");
    if (s.joint_type != 1 || s.max_joint_yaw <= 0 || s.max_joint_yaw >= pi ||
        s.min_joint_pitch > 0 || s.max_joint_pitch < 0 ||
        s.min_joint_pitch < -pi / 2 || s.max_joint_pitch > pi / 2)
      throw std::runtime_error(t.bus.string() +
                               ": unsupported [coupling_front_character]");
    auto &joint = joints.emplace_back();
    joint.pin = *parent.coupling_back;
    joint.drawbar = s.coupling_front->z - s.axles.front().longitudinal;
    if (joint.drawbar < 0.2f || s.coupling_front->z <= 0 ||
        s.coupling_front->z > 1.25f * joint.drawbar)
      throw std::runtime_error(t.bus.string() +
                               ": invalid trailer axle or hitch position");
    const auto prefix = "articulation_" + std::to_string(tails.size());
    joint.alpha = prefix + "_alpha";
    joint.beta = prefix + "_beta";
    tails.push_back(std::move(t));
  }
  pin = joints.front().pin;
}

void Dynamics::balance(float passengers_kg) {
  // Distribute payload by unladen mass. Resolve the vertical reactions
  // from the last section forward, including each following pin load.
  float empty = spec.mass_kg;
  for (const auto &t : tails)
    empty += t.spec.mass_kg;
  total_mass = empty + passengers_kg;
  const float factor = total_mass / empty;
  pin_mass = 0;
  for (std::size_t i = tails.size(); i > 0;) {
    auto &j = joints[--i];
    const auto &section = tails[i].spec;
    const float own = section.mass_kg * factor;
    j.section_mass = own;
    const float hitch = section.coupling_front->z;
    const float rear = i + 1 < tails.size() ? joints[i + 1].pin.z : 0;
    j.load_mass = (own * hitch + pin_mass * (hitch - rear)) / j.drawbar;
    if (!std::isfinite(j.load_mass) || j.load_mass <= 0)
      throw std::runtime_error("trailer axle has no supported load");
    pin_mass += own - j.load_mass;
  }
  mass = spec.mass_kg * factor + pin_mass;
  if (mass < 50 || !std::isfinite(mass))
    throw std::runtime_error("trailer lifts the head off its axles");
}

Dynamics::Projection Dynamics::project_trailer(std::size_t section,
                                               const Mat4 &parent,
                                               const Projection &next) const {
  const auto &t = tails[section];
  const auto &j = joints[section];
  const auto delta = next.pose.point({}) - parent.point({}) +
                     (next.pose.vector(j.pin) - parent.vector(j.pin));
  // Constrain displacement normal to the axle at the midpoint heading.
  // The same finite step works for both forward and reverse travel.
  const float old = t.heading;
  const float arm = j.drawbar * std::cos(t.pitch);
  const float step = 2 * std::atan2(dot(delta, right(old)),
                                    2 * arm + dot(delta, forward(old)));
  const float limit = t.spec.max_joint_yaw;
  const float angle =
      std::clamp(std::remainder(next.heading - old - step, tau), -limit, limit);
  Projection result;
  result.heading = std::remainder(next.heading - angle, tau);
  result.pose = Mat4::rotation({0, 1, 0}, result.heading - old) * t.transform();
  const auto p =
      next.pose.point(j.pin) - result.pose.vector(*t.spec.coupling_front);
  result.pose.m[12] = p.x;
  result.pose.m[13] = p.y;
  result.pose.m[14] = p.z;
  return result;
}

// Propagate pin velocity in each axle frame per metre of head-pivot travel.
// The same ratios project tyre work and initialize a moving consist.
void Dynamics::propagate_rates(float curvature) {
  float forward_ratio = 1, turn_ratio = curvature, pivot = spec.pivot;
  for (std::size_t i = 0; i < tails.size(); ++i) {
    const auto &t = tails[i];
    auto &j = joints[i];
    const auto vf = forward_ratio - turn_ratio * j.pin.x;
    const auto vx = turn_ratio * (j.pin.z - pivot);
    const auto c = std::cos(t.joint_yaw), s = std::sin(t.joint_yaw);
    j.turn_ratio = turn_ratio = (vf * s + vx * c) / j.drawbar;
    j.ratio = forward_ratio =
        vf * c - vx * s + turn_ratio * t.spec.coupling_front->x;
    pivot = t.spec.axles.front().longitudinal;
  }
}

// Passive estimate, using the same mass split, axle reactions and rolling
// impulse as the kinematic solver. A trailer can itself tow the next one.
// Work backwards so that each front pin includes the load from its rear pin.
void Dynamics::observe_couplings(float dt, float wheel_torque,
                                 float drag_share) {
  Point3 rear_force{};
  for (std::size_t i = tails.size(); i > 0;) {
    auto &t = tails[--i];
    auto &j = joints[i];
    const auto rate = dt > 0 ? j.yaw_step / dt : 0;
    const auto angular = dt > 0 ? (rate - j.last_rate) / dt : 0;
    const auto accel = dt > 0 ? (t.speed - j.last_speed) / dt : 0;
    j.last_speed = t.speed;
    j.last_rate = rate;
    t.coupling = {};
    if (state.surface_missing)
      continue;
    const auto wi = 2 * (spec.axles.size() + i);
    const auto up = normalized(
        wheels[wi].ground.normal + wheels[wi + 1].ground.normal, {0, 1, 0});
    const auto side =
        normalized(cross(up, forward(t.heading)), right(t.heading));
    const auto along = cross(side, up);
    const auto axle_z = t.spec.axles.front().longitudinal;
    const auto offset = -axle_z; // axle to vehicle origin along the road
    const auto acceleration = along * (accel - offset * rate * rate) +
                              side * (t.speed * rate + offset * angular);
    const auto gravity_load =
        (Point3{0, -gravity, 0} - acceleration) * j.section_mass;
    const auto effort =
        dt > 0 ? j.drive - j.drag * (j.ratio < 0 ? -drag_share : drag_share)
               : 0.f;
    auto pin_force = rear_force + gravity_load +
                     up * (j.load_mass * gravity * up.y) + along * effort;

    // The no-slip axle provides an unmeasured lateral reaction. Taking
    // yaw moments about it eliminates that unknown from the pin force.
    const auto hitch = *t.spec.coupling_front;
    const auto rear_pin = i + 1 < tails.size() ? joints[i + 1].pin : Point3{};
    const auto rear_moment = (rear_pin.z - axle_z) * dot(rear_force, side) -
                             rear_pin.x * dot(rear_force, along);
    const auto lateral =
        (hitch.x * dot(pin_force, along) + rear_moment +
         offset * dot(gravity_load, side) - t.spec.inertia.y * angular) /
        j.drawbar;
    pin_force += side * (lateral - dot(pin_force, side));
    const auto parent = i ? tails[i - 1].transform() : state.transform();
    Point3 local{dot(pin_force, parent.vector({1, 0, 0})),
                 dot(pin_force, parent.vector({0, 1, 0})),
                 dot(pin_force, parent.vector({0, 0, 1}))};
    t.coupling = {pin_force, local, wheel_torque, effort, rate, true};
    rear_force = pin_force;
  }
}

void Dynamics::align_trailer(float dt, float curvature) {
  if (tails.empty())
    return;
  Mat4 parent = state.transform();
  float heading = state.heading, pitch = state.pitch, pivot = spec.pivot;
  float speed = state.speed, rate = state.speed * curvature;
  const float blend = dt > 0 ? -std::expm1(-12 * dt) : 1;
  for (std::size_t i = 0; i < tails.size(); ++i) {
    auto &t = tails[i];
    auto &j = joints[i];
    const auto &a = t.spec.axles.front();
    const auto &hitch = *t.spec.coupling_front;
    const auto anchor = parent.point(j.pin);
    auto &left = wheels[2 * (spec.axles.size() + i)];
    auto &right_wheel = wheels[2 * (spec.axles.size() + i) + 1];
    t.joint_yaw = std::remainder(heading - t.heading, tau);
    const float yaw_rate = dt > 0 ? j.yaw_step / dt : 0;
    t.speed = (speed - rate * j.pin.x) * std::cos(t.joint_yaw) -
              rate * (j.pin.z - pivot) * std::sin(t.joint_yaw) +
              yaw_rate * hitch.x;

    const float load = 0.5f * j.load_mass * gravity;
    const float moment =
        t.speed * yaw_rate * j.load_mass * t.spec.centre_of_mass_height;
    const float shift = std::clamp(moment / a.track, -load, load);
    const float yl = left.ground.elevation - (load + shift) / stiffness(left);
    const float yr =
        right_wheel.ground.elevation - (load - shift) / stiffness(right_wheel);
    const float bank = std::asin(
        std::clamp((yr - yl) / (a.track * std::max(0.5f, std::cos(t.pitch))),
                   -0.48f, 0.48f));
    t.roll += (bank - t.roll) * blend;
    const float offset =
        hitch.y * std::cos(t.roll) + hitch.x * std::sin(t.roll);
    const float height = anchor.y - (yl + yr) * 0.5f;
    const float angle =
        std::asin(
            std::clamp(height / std::hypot(j.drawbar, offset), -1.0f, 1.0f)) -
        std::atan2(offset, j.drawbar);
    const float target = t.pitch + (angle - t.pitch) * blend;
    t.joint_pitch = std::clamp(pitch - target, t.spec.min_joint_pitch,
                               t.spec.max_joint_pitch);
    t.pitch = pitch - t.joint_pitch;
    t.position = anchor - t.transform().vector(hitch);
    parent = t.transform();
    for (auto *w : {&left, &right_wheel}) {
      const float travel =
          parent.point({w->x, 0, a.longitudinal}).y - w->ground.elevation;
      const float velocity = dt > 0 ? (travel - w->displacement) / dt : 0;
      w->displacement = travel;
      w->load = std::clamp(-stiffness(*w) * travel - a.damping * velocity, 0.0f,
                           a.max_force);
      vars[w->travel] = std::clamp(travel, -0.5f, 0.5f);
    }
    vars[j.alpha] = t.joint_yaw * (180 / pi);
    vars[j.beta] = t.joint_pitch * (180 / pi);
    heading = t.heading;
    pitch = t.pitch;
    speed = t.speed;
    rate = yaw_rate;
    pivot = a.longitudinal;
  }
}

} // namespace openbus::vehicle::detail
