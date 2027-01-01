#include "live.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace openbus::actors {
namespace {
constexpr Point3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};

Point3 in_seat(const Mat4 &seat, Point3 v) {
  return {dot(seat.vector(x), v), dot(seat.vector(y), v),
          dot(seat.vector(z), v)};
}
struct Interval {
  float low = std::numeric_limits<float>::max(),
        high = std::numeric_limits<float>::lowest();
  void add(float v) {
    low = std::min(low, v);
    high = std::max(high, v);
  }
  float centre() const { return (low + high) * .5f; }
  float radius() const { return (high - low) * .5f; }
};

std::optional<Wheel> measure(const Mat4 &seat, const assets::Instance &at_rest,
                             const assets::Instance &turned) {
  if (!at_rest.mesh || at_rest.mesh != turned.mesh ||
      at_rest.mesh->vertices.size() < 16)
    return {};
  // The cross sum of the three corresponding basis vectors gives the
  // signed rotation axis, independent of the mesh's authored origin.
  Point3 axis{};
  for (auto basis : {x, y, z})
    axis +=
        cross(at_rest.transform.vector(basis), turned.transform.vector(basis));
  if (length(axis) < .005f)
    return {};
  axis = normalized(in_seat(seat, axis));
  if (axis.z < 0)
    axis = -axis;
  if (std::abs(axis.x) > .6f || axis.y > .35f)
    return {};
  const auto right = normalized(x - axis * axis.x),
             up = normalized(cross(axis, right));
  const auto local = [&](Point3 v) {
    return in_seat(seat, at_rest.transform.point(v) - seat.point({}));
  };
  Interval across, vertical;
  for (const auto &vertex : at_rest.mesh->vertices) {
    const auto p = local(vertex.position);
    across.add(dot(p, right));
    vertical.add(dot(p, up));
  }
  const float rx = across.radius(), ry = vertical.radius(),
              radius = .5f * (rx + ry);
  if (!(radius >= .14f && radius <= .31f && std::abs(rx - ry) < .045f))
    return {};
  const auto mid = right * across.centre() + up * vertical.centre();
  // Ignore the horn boss and steering column when determining rim depth.
  float total = 0;
  int count = 0;
  for (const auto &vertex : at_rest.mesh->vertices) {
    const auto p = local(vertex.position);
    const auto planar = p - mid - axis * dot(p, axis);
    if (dot(planar, planar) < .71f * radius * radius)
      continue;
    total += dot(p, axis);
    ++count;
  }
  if (count < 8)
    return {};
  const auto centre = mid + axis * (total / static_cast<float>(count));
  if (!(std::abs(centre.x) < .28f && centre.y > .05f && centre.y < .82f &&
        centre.z > .15f && centre.z < .96f))
    return {};
  return Wheel{centre, right, up, radius - .014f};
}
} // namespace

std::optional<Wheel> Wheel::locate(const assets::Model &model,
                                   const Mat4 &seat) {
  // The model sampler is stateless here. Do not alter a driving script
  // machine or vehicle animation history to find the moving component.
  Numbers vars{{"cp_lenkrad_visible", 1}, {"steering_wheel_visible", 1}};
  const auto rest = model.instances(vars, 1, assets::View::Cab);
  vars["axle_steering_0_l"] = vars["axle_steering_0_r"] = .015f;
  vars["steering"] = vars["lenkrad"] = .015f;
  const auto turn = model.instances(vars, 1, assets::View::Cab);
  std::optional<Wheel> best;
  for (std::size_t i = 0; i < std::min(rest.size(), turn.size()); ++i) {
    if (auto wheel = measure(seat, rest[i], turn[i]);
        wheel && (!best || wheel->radius > best->radius))
      best = wheel;
  }
  return best;
}

std::array<Point3, 2> Wheel::grips(float steer) const {
  if (!std::isfinite(steer))
    throw std::invalid_argument("nonfinite steering input");
  // Approximate regripping at large lock. Both hands stay on their
  // own sides of the wheel rather than winding around each other.
  const float turn = .65f * std::tanh(4 * std::clamp(steer, -1.f, 1.f));
  const auto point = [&](float side) {
    const auto angle = .19f - .54f * up.z - side * turn;
    return centre +
           radius * (right * (side * std::cos(angle)) + up * std::sin(angle));
  };
  return {point(-1), point(1)};
}
} // namespace openbus::actors
