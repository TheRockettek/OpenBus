#include "following.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::world {

Motion Driver::advance(float speed, Following ahead, float preference,
                       float dt) {
  // Derive driving style from the existing seeded speed preference. No
  // extra random draws may change the map's traffic or route selection.
  const float style = std::clamp((preference - .8f) * 5.f, 0.f, 1.f);
  const float headway = 1.8f - .65f * style;
  const float propulsion = 1.35f + .8f * style;
  const float comfort = 1.7f + .8f * style;
  constexpr float emergency = 7.5f;
  constexpr float standstill = 1.3f;

  if (speed < .1f && (ahead.speed_limit <= 0 ||
                      (ahead.room < .12f && ahead.leader_speed < .1f))) {
    acceleration = 0;
    braking = true;
    release_delay = .58f - .3f * style;
    return {};
  }
  if (speed == 0 && release_delay > 0) {
    release_delay -= dt;
    return {};
  }

  // Intelligent Driver Model (Treiber, Hennecke & Helbing, 2000).
  // A receding leader reduces closing pressure. A more distant red light
  // must still be anticipated even when the closer vehicle is moving.
  const float ratio = speed / std::max(.1f, ahead.speed_limit);
  const float squared = ratio * ratio;
  const auto pressure = [&](float room, float leader) {
    if (!std::isfinite(room))
      return 0.f;
    const float closing =
        (speed - leader) / (2 * std::sqrt(propulsion * comfort));
    const float gap = standstill + speed * std::max(0.f, headway + closing);
    return gap / (standstill + std::max(0.f, room));
  };
  float demand = pressure(ahead.room, ahead.leader_speed);
  if (ahead.leader_speed > 0)
    demand = std::max(demand, pressure(ahead.stop_room, 0));
  const float target = propulsion * (1 - squared * squared - demand * demand);

  // Limit normal jerk. Override comfort for a sudden incursion. The solver
  // still clips travel to available room and checks both oriented bodies.
  acceleration =
      std::clamp(target, acceleration - 3.5f * dt, acceleration + 2.f * dt);
  const float closing = speed * speed - ahead.leader_speed * ahead.leader_speed;
  const float required =
      std::max(closing / (2 * std::max(.05f, ahead.room)),
               speed * speed / (2 * std::max(.05f, ahead.stop_room)));
  if (required > 3.f)
    acceleration = std::min(acceleration, -required);
  acceleration = std::clamp(acceleration, -emergency, propulsion);
  braking = acceleration < (braking ? -.2f : -.65f);

  // Integrate only up to standstill when it occurs within the step.
  const float next = speed + acceleration * dt;
  if (next <= 0) {
    const float distance =
        acceleration < 0 ? -.5f * speed * speed / acceleration : 0.f;
    acceleration = 0;
    return {0, std::min(ahead.room, distance)};
  }
  return {next, std::min(ahead.room, .5f * (speed + next) * dt)};
}
} // namespace openbus::world
