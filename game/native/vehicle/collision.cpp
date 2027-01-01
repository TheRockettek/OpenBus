#include "dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::vehicle::detail {
namespace {
bool valid(Point3 p) {
  return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

Mat4 relocate(const Mat4 &from, float turn, Point3 origin) {
  auto pose = Mat4::rotation({0, 1, 0}, turn) * from;
  pose.m[12] = origin.x;
  pose.m[13] = origin.y;
  pose.m[14] = origin.z;
  return pose;
}
} // namespace

float Dynamics::sweep(float next_x, float next_z, float heading, float dt,
                      float distance) {
  const auto from = state.transform();
  const auto to = relocate(from, heading - state.heading,
                           {next_x, state.position.y, next_z});
  state.contact.reset();
  state.trailer_contact = false;
  state.contact_section = 0;
  state.impact_speed = state.impact_energy = 0;
  float normal_speed = 0;
  auto test = [&](const Mat4 &a, const Mat4 &b, const Spec &body,
                  std::size_t section) {
    auto hit = collision(a, b, body.size, body.centre, section != 0, dt);
    if (!hit)
      return;
    if (!std::isfinite(hit->fraction) || hit->fraction < 0 ||
        hit->fraction > 1 || !valid(hit->point) || !valid(hit->velocity) ||
        !valid(hit->normal) || length(hit->normal) < 1e-6f)
      throw std::invalid_argument("invalid swept contact");
    if (state.contact && hit->fraction >= state.contact->fraction)
      return;
    hit->normal = normalized(hit->normal);
    state.contact = hit;
    state.trailer_contact = section != 0;
    state.contact_section = section;
    // First-order world velocity at a point of the moving footprint.
    // The angular component matters for a rear overhang sweeping out.
    const auto right = a.vector({1, 0, 0}), next_right = b.vector({1, 0, 0});
    const float turn =
        std::atan2(cross(right, next_right).y, dot(right, next_right));
    const auto v = (b.point({}) - a.point({}) +
                    cross({0, turn, 0}, hit->point - a.point({}))) /
                   dt;
    normal_speed = dot(v, hit->normal);
  };
  test(from, to, spec, 0);
  auto parent = from;
  Projection next{to, heading};
  for (std::size_t i = 0; i < tails.size(); ++i) {
    next = project_trailer(i, parent, next);
    parent = tails[i].transform();
    test(parent, next.pose, tails[i].spec, i + 1);
  }
  if (!state.contact)
    return 1;
  const auto &hit = *state.contact;
  const auto obstacle = dot(hit.velocity, hit.normal);
  state.impact_speed = std::max(0.0f, obstacle - normal_speed);
  state.impact_energy =
      .0005f * total_mass * state.impact_speed * state.impact_speed;
  // Project the permitted velocity onto the chassis' single degree of
  // freedom. Never accelerate into contact or reverse from an impulse.
  float cap = 0;
  if (std::abs(normal_speed) > 1e-5f)
    cap = obstacle * (distance / dt) / normal_speed;
  state.speed =
      std::clamp(cap, std::min(0.0f, state.speed), std::max(0.0f, state.speed));
  for (auto &wheel : wheels)
    wheel.slip = 0;
  // Leave a 0.1 mm separation along the path to reduce edge chatter.
  const float clearance = .0001f / std::max(.0001f, std::abs(distance));
  return std::max(0.0f, hit.fraction - clearance);
}

} // namespace openbus::vehicle::detail
