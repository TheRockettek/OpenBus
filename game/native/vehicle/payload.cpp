#include "dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::vehicle::detail {
namespace {
constexpr float passenger_kg = 75;

// An incomplete cabin (e.g. during a handover) still carries the correct
// mass. Use the centred distribution until every rider has a valid position.
bool complete(std::span<const PassengerLoad> loads, unsigned count) {
  for (const auto &load : loads) {
    if (load.count > count || !std::isfinite(load.sum_x) ||
        !std::isfinite(load.sum_z))
      return false;
    count -= load.count;
  }
  return count == 0;
}

Point3 moments(const Spec &body, const PassengerLoad &load, float kg) {
  if (!load.count)
    return {};
  // An entry or gangway node can sit beyond the body. Keep the centre of
  // the applied weight inside this section while the rider crosses it.
  const auto n = static_cast<float>(load.count);
  auto width = body.size.x, length = body.size.z;
  auto centre = body.centre;
  if (width <= 0 || length <= 0) {
    // Some linked bodies omit a bounding box. Their support points still
    // define a conservative range without guessing the vehicle overhang.
    if (width <= 0) {
      width = body.axles.front().track;
      centre.x = 0;
    }
    if (length <= 0) {
      auto lo = body.axles.front().longitudinal, hi = lo;
      for (const auto &axle : body.axles) {
        lo = std::min(lo, axle.longitudinal);
        hi = std::max(hi, axle.longitudinal);
      }
      if (body.coupling_front)
        hi = std::max(hi, body.coupling_front->z);
      length = hi - lo;
      centre.z = (lo + hi) / 2;
    }
  }
  return {kg * std::clamp(load.sum_x, n * (centre.x - width / 2),
                          n * (centre.x + width / 2)),
          0,
          kg * std::clamp(load.sum_z, n * (centre.z - length / 2),
                          n * (centre.z + length / 2))};
}
} // namespace

void Dynamics::set_passengers(unsigned count,
                              std::span<const PassengerLoad> sections) {
  if (count > 1000)
    throw std::out_of_range("passenger count exceeds 1000");
  vars["humans_count"] = static_cast<float>(count);
  if (!uses_passenger_balance() || count == 0 ||
      sections.size() != tails.size() + 1 || !complete(sections, count))
    sections = {};
  balance(passenger_kg * static_cast<float>(count), sections);
}

void Dynamics::balance(float passengers_kg,
                       std::span<const PassengerLoad> sections) {
  float empty = spec.mass_kg;
  for (const auto &t : tails)
    empty += t.spec.mass_kg;
  total_mass = empty + passengers_kg;
  // Retain the unlocated share in proportion to each unladen body mass.
  // Moving riders should never change the gross mass used by traction.
  const float strength = sections.empty() ? 0 : passenger_balance;
  const float kg = passenger_kg * strength;
  const float factor = sections.empty()
                           ? total_mass / empty
                           : (empty + passengers_kg * (1 - strength)) / empty;
  pin_mass = 0;
  for (std::size_t i = tails.size(); i > 0;) {
    auto &j = joints[--i];
    const auto &section = tails[i].spec;
    float own = section.mass_kg * factor;
    float payload = 0;
    j.lateral_moment = 0;
    if (!sections.empty()) {
      const auto &load = sections[i + 1];
      own += kg * static_cast<float>(load.count);
      const auto first = moments(section, load, kg);
      payload = first.z;
      j.lateral_moment = first.x;
    }
    j.section_mass = own;
    // Compute vertical reactions from the back forward. A passenger near the
    // hitch is supported mostly by the parent, one over the axle by its tyres.
    const float hitch = section.coupling_front->z;
    const float rear = i + 1 < tails.size() ? joints[i + 1].pin.z : 0;
    j.load_mass =
        (own * hitch + pin_mass * (hitch - rear) - payload) / j.drawbar;
    if (!std::isfinite(j.load_mass) || j.load_mass <= 0) {
      if (!sections.empty())
        return balance(passengers_kg);
      throw std::runtime_error("trailer axle has no supported load");
    }
    pin_mass += own - j.load_mass;
  }
  mass = spec.mass_kg * factor + pin_mass;
  payload_x = payload_z = 0;
  if (!sections.empty()) {
    const auto &load = sections.front();
    mass += kg * static_cast<float>(load.count);
    const auto first = moments(spec, load, kg);
    payload_x = first.x;
    payload_z = first.z;
    if (mass < 50 || !std::isfinite(mass))
      return balance(passengers_kg);
  }
  if (mass < 50 || !std::isfinite(mass))
    throw std::runtime_error("trailer lifts the head off its axles");
}
} // namespace openbus::vehicle::detail
