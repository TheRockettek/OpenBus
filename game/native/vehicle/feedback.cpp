#include "dynamics.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::vehicle::detail {
namespace {
// Delphi Round of a nonnegative normalized actuator value. Use explicit
// half-to-even treatment so the result is independent of a host's FPU mode.
std::uint32_t rounded(double x) {
  const auto whole = static_cast<std::uint32_t>(x);
  const auto rest = x - whole;
  return whole + (rest > .5 || (rest == .5 && (whole & 1)));
}

float channel(double x) {
  if (!(x > 0))
    return 0;
  return static_cast<float>(rounded(std::min(1., x) * 10000.)) / 10000.f;
}
} // namespace

Feedback Dynamics::feedback(float spring_scale, float effects_scale) const {
  Feedback output;
  if (state.surface_missing)
    return output;
  const auto value = [&](const char *key) {
    const auto it = vars.find(key);
    return it != vars.end() && std::isfinite(it->second) ? it->second : 0.f;
  };
  if (spring_scale > 0 && std::isfinite(spring_scale)) {
    // TInputMan.Calculate applies the first axle's surface coefficient.
    // This native solver currently has a single road condition per bus.
    const auto kmh = std::abs(state.speed) * 3.6;
    const auto spring = .6 * std::min(1., kmh / 80.);
    output.spring = channel(spring * spring_scale);
    output.saturation = channel(spring);
    output.friction = channel(.5 * std::max(0., 1. - kmh / 10.) * friction() /
                              .8 * spring_scale);
    if (new_impact && state.contact && !state.trailer_contact &&
        spec.max_curvature > 0) {
      const auto pose = state.transform();
      const auto side = pose.vector({1, 0, 0}), along = pose.vector({0, 0, 1});
      const auto point = state.contact->point - state.position;
      const auto normal = state.contact->normal;
      const auto x = dot(point, side), y = dot(point, pose.vector({0, 1, 0})),
                 z = dot(point, along);
      const auto nx = dot(normal, side), nz = dot(normal, along);
      // A hull contact is only a proxy for the original lateral tyre
      // probe. Ignore frontal, roof, pivot and wrong-side contacts.
      for (const auto &axle : spec.axles) {
        const auto arm = axle.longitudinal - spec.pivot;
        if (std::abs(arm) <= 1 || x * nx >= 0 || std::abs(nx) < .25f ||
            std::abs(nz) < .001f ||
            std::abs(z - axle.longitudinal) > axle.diameter * .5f ||
            std::abs(x) < axle.track * .4f || y < -.2f || y > axle.diameter)
          continue;
        const auto offset = -nz / (arm * nx * spec.max_curvature);
        output.centre = std::copysign(channel(std::abs(offset)), offset);
        output.spring = channel(spring_scale);
        output.saturation = .5f;
        break;
      }
    }
  }
  const auto period = value("ff_vib_period");
  if (effects_scale > 0 && std::isfinite(effects_scale) && period > 0) {
    // DirectInput periodic effects take microseconds. Limit requests
    // to the range representable by the SDL millisecond counterpart.
    output.period_us = rounded(std::clamp(period * 10000., 1., 65535000.));
    output.vibration =
        channel(static_cast<double>(value("ff_vib_amp")) * effects_scale);
  }
  return output;
}

} // namespace openbus::vehicle::detail
