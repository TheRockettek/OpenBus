#include "vehicle/dynamics.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

void check(bool valid, const char *reason) {
  if (!valid)
    throw std::runtime_error(reason);
}

void near(float actual, float expected, float tolerance = .0001f) {
  if (!(std::abs(actual - expected) <= tolerance))
    throw std::runtime_error("expected " + std::to_string(expected) + ", got " +
                             std::to_string(actual));
}

// Saturate the contact patches without going through a particular bus's
// ABS controller. The symmetric test vehicle starts at equal corner loads.
float braking(const Spec &spec, Config config, unsigned strength, float surface,
              float speed, bool transfer = false) {
  Machine vm;
  State state;
  config.tyre_response = strength;
  detail::Dynamics dynamics(spec, state, vm, config);
  vm.locals["streetcond"] = surface;
  vm.locals["brakeforce"] = 1e6f;
  dynamics.startup_speed(speed);
  dynamics.update(.02f, 0);
  if (transfer)
    dynamics.update(.02f, 0);
  check(state.speed * speed >= 0, "braking reversed motion");
  return state.brake_force / (spec.mass_kg * 9.81f);
}

void tyres(const Spec &spec, Config config) {
  near(braking(spec, config, 0, 0, 25), .85f);
  near(braking(spec, config, 0, 1, 25), .55f);
  near(braking(spec, config, 0, 2, 25), .25f);
  near(braking(spec, config, 100, 0, 25), .85f);
  near(braking(spec, config, 100, 1, 0), .55f);
  near(braking(spec, config, 100, 1, 25), .4125f);
  near(braking(spec, config, 100, 1, -25), .4125f);
  near(braking(spec, config, 100, 2, 50), .2125f);
  near(braking(spec, config, 50, 1, 25), .48125f);
  check(braking(spec, config, 100, 0, 20, true) <
            braking(spec, config, 0, 0, 20, true),
        "load transfer did not affect available grip");
}

float bump(const Spec &spec, Config config, unsigned strength) {
  Machine vm;
  State state;
  float level = 0;
  bool available = true;
  config.suspension_response = strength;
  config.surface = [&](float, float) -> std::optional<Surface> {
    if (!available)
      return {};
    return Surface{level, {0, 1, 0}};
  };
  detail::Dynamics dynamics(spec, state, vm, config);
  const float start = state.position.y;
  level = .01f;
  dynamics.update(.02f, 0);
  const auto lift = state.position.y - start;
  for (const auto &patch : dynamics.wheel_contacts()) {
    near(patch.patch.y, level);
    check(patch.load > 0, "wheel lost contact on a small bump");
  }
  for (int i = 0; i < 200; ++i)
    dynamics.update(.02f, 0);
  near(state.position.y, start + level);
  available = false;
  dynamics.update(.02f, 0);
  check(state.surface_missing, "unavailable surface accepted");
  available = true;
  level = 1;
  dynamics.update(.02f, 0);
  near(state.position.y, start + level);
  level = -2;
  dynamics.place({0, level, 0}, 0);
  dynamics.update(.02f, 0);
  near(state.position.y, start + level);
  return lift;
}
// Reconstruct the static body load and first moments from individual
// contact forces. This is independent of how the springs were integrated.
void passenger_loads(const Spec &spec, Config config) {
  for (unsigned strength : {0u, 50u, 100u}) {
    Machine vm;
    State state;
    config.passenger_balance = strength;
    detail::Dynamics dynamics(spec, state, vm, config);
    const float fraction = float(strength) / 100;
    auto expect = [&](float x, float z, unsigned riders) {
      float weight = 0, lateral = 0, longitudinal = 0;
      for (const auto &c : dynamics.wheel_contacts()) {
        weight += c.load;
        lateral += c.load * c.patch.x;
        longitudinal += c.load * c.patch.z;
      }
      const float payload = 75 * float(riders);
      near(weight / 9.81f, spec.mass_kg + payload, .05f);
      near(lateral / 9.81f, fraction * payload * x, .1f);
      near(longitudinal / 9.81f, fraction * payload * z, .1f);
      near(vm.locals.at("humans_count"), float(riders));
    };
    std::array<PassengerLoad, 1> loads{};
    for (int i = 0; i < 4; ++i)
      loads[0].add({.7f, 1, 1.5f});
    dynamics.set_passengers(4, loads);
    dynamics.place({}, 0);
    expect(.7f, 1.5f, 4);
    loads[0] = {4, -2, -4};
    dynamics.set_passengers(4, loads);
    for (int i = 0; i < 300; ++i)
      dynamics.update(.02f, 0);
    expect(-.5f, -1, 4);
    dynamics.set_passengers(3, loads);
    dynamics.place({}, 0);
    expect(0, 0, 3);
    loads[0].sum_x = std::numeric_limits<float>::quiet_NaN();
    dynamics.set_passengers(4, loads);
    dynamics.place({}, 0);
    expect(0, 0, 4);
    dynamics.set_passengers(0);
    dynamics.place({}, 0);
    expect(0, 0, 0);
  }
}
} // namespace

int main(int argc, char **argv) try {
  check(argc == 2, "missing fixture");
  Config config;
  config.bus = argv[1];
  const auto spec = Spec::load(config.bus);
  tyres(spec, config);
  passenger_loads(spec, config);
  const float vanilla = bump(spec, config, 0);
  const float middle = bump(spec, config, 50);
  const float full = bump(spec, config, 100);
  check(vanilla > middle && middle > full && full > 0,
        "progressive road input did not soften the initial rise");
  std::cout << "First tick lift (m) " << vanilla << ' ' << middle << ' ' << full
            << '\n';
  return 0;
} catch (const std::exception &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
