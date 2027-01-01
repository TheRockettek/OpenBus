#include "dynamics.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace openbus::vehicle {
float steering_rate(float speed, float actual, float requested) {
  return std::abs(requested) < std::abs(actual)
             ? 1.4f
             : 0.85f / (1 + std::abs(speed) * 0.055f);
}
} // namespace openbus::vehicle

namespace openbus::vehicle::detail {

namespace {
constexpr float gravity = 9.81f;
constexpr float pi = std::numbers::pi_v<float>;
constexpr float tau = 2 * pi;

float finite(float value, float fallback = 0) {
  return std::isfinite(value) ? value : fallback;
}

float approach(float x, float target, float amount) {
  return x + std::clamp(target - x, -amount, amount);
}

float response(unsigned percent) {
  if (percent > 100)
    throw std::out_of_range("vehicle response exceeds 100 percent");
  return static_cast<float>(percent) / 100.f;
}

double initial_odometer(const Spec &spec, const Config &config) {
  if (!config.instruments.valid())
    throw std::invalid_argument("invalid initial cab instruments");
  if (config.instruments.odometer_km)
    return *config.instruments.odometer_km;
  if (!config.date.ok())
    throw std::invalid_argument("invalid date for initial odometer");
  using namespace std::chrono;
  const auto year = config.date.year();
  const auto day =
      (sys_days(config.date) - sys_days(year / January / 1)).count() + 1;
  const double age = std::max(0., int(year) - spec.odometer_year +
                                      static_cast<double>(day) / 365.);
  // 007d1eb3 and 007d1ed3 draw from a shared Delphi generator. Give
  // each vehicle a repeatable stream independent of script random calls.
  auto seed = config.seed;
  for (char c : config.number)
    seed = seed * 31u + static_cast<unsigned char>(c);
  auto draw = [&] {
    seed = seed * 0x08088405u + 1u;
    return static_cast<int>((std::uint64_t{seed} * 100u) >> 32);
  };
  const double delivery = 8. + draw() / 10.;
  const double variation = 1. + .2 * (draw() - 50) / 50.;
  return delivery + age * spec.odometer_per_year * variation;
}
} // namespace

Dynamics::Dynamics(const Spec &s, State &v, Machine &vm, const Config &c)
    : spec(s), state(v), vars(vm.locals), surface(c.surface),
      collision(c.collision_query), tyre_response(response(c.tyre_response)),
      suspension_response(response(c.suspension_response)),
      passenger_balance(response(c.passenger_balance)), mass(s.mass_kg),
      level(c.position.y), odometer_km(initial_odometer(s, c)) {
  attach(c.bus);
  balance(0);
  const auto count = spec.axles.size() + tails.size();
  for (std::size_t index = 0; index < count; ++index) {
    const auto &a = index < s.axles.size()
                        ? s.axles[index]
                        : tails[index - s.axles.size()].spec.axles.front();
    if (a.driven)
      ++driven;
    for (int side : {-1, 1}) {
      const auto id = std::to_string(index) + (side == -1 ? "_l" : "_r");
      wheels.push_back({index, side == -1 ? -a.track / 2 : a.track / 2,
                        "wheel_rotation_" + id, "wheel_rotationspeed_" + id,
                        "axle_steering_" + id, "axle_suspension_" + id,
                        "axle_springfactor_" + id, "axle_brakeforce_" + id});
      vars[wheels.back().spring] = 1;
    }
  }
  place(c.position, c.heading);
}

const Axle &Dynamics::axle(const Wheel &w) const {
  return rear(w) ? tails[w.axle - spec.axles.size()].spec.axles.front()
                 : spec.axles[w.axle];
}

std::optional<Surface> Dynamics::sample(float sx, float sz) const {
  if (!surface)
    return Surface{level, {0, 1, 0}};
  auto result = surface(sx, sz);
  if (!result || !std::isfinite(result->elevation))
    return std::nullopt;
  result->normal = normalized(result->normal, {0, 1, 0});
  if (result->normal.y < 0)
    result->normal = -result->normal;
  return result;
}

float Dynamics::clearance(Point3 local) const {
  const auto world = state.transform().point(local);
  const auto road = sample(world.x, world.z);
  return road ? world.y - road->elevation : 1024;
}

std::vector<WheelContact> Dynamics::wheel_contacts() const {
  std::vector<WheelContact> result;
  if (state.surface_missing)
    return result;
  result.reserve(wheels.size());
  for (const auto &w : wheels) {
    const auto section = rear(w) ? 1 + w.axle - spec.axles.size() : 0;
    result.push_back({section,
                      w.axle,
                      w.x > 0,
                      {w.patch_x, w.ground.elevation, w.patch_z},
                      w.ground.normal,
                      w.ground.source,
                      w.displacement,
                      w.load,
                      w.slip});
  }
  return result;
}

bool Dynamics::survey(float next_x, float next_z, float heading) {
  // Commit all contact samples together. A streamed-out tile must not
  // leave half of an axle at the new position and half at the old one.
  struct Patch {
    Surface ground;
    float x, z;
  };
  std::array<Patch, 64> samples;
  const auto read = [&](std::size_t index, float px, float pz) {
    const auto ground = sample(px, pz);
    if (!ground)
      return false;
    samples[index] = {*ground, px, pz};
    return true;
  };
  const float c = std::cos(heading), s = std::sin(heading);
  for (std::size_t i = 0; i < head().size(); ++i) {
    const auto &wheel = wheels[i];
    const float f = spec.axles[wheel.axle].longitudinal;
    if (!read(i, next_x + c * wheel.x + s * f, next_z + c * f - s * wheel.x))
      return false;
  }
  if (!tails.empty()) {
    std::array<float, 32> headings{};
    Mat4 parent = state.transform();
    Projection next{Mat4::rotation({0, 1, 0}, heading - state.heading) * parent,
                    heading};
    next.pose.m[12] = next_x;
    next.pose.m[13] = state.position.y;
    next.pose.m[14] = next_z;
    for (std::size_t i = 0; i < tails.size(); ++i) {
      next = project_trailer(i, parent, next);
      headings[i] = next.heading;
      for (std::size_t side = 0; side < 2; ++side) {
        const auto index = 2 * (spec.axles.size() + i) + side;
        const auto &wheel = wheels[index];
        const auto p = next.pose.point({wheel.x, 0, axle(wheel).longitudinal});
        if (!read(index, p.x, p.z))
          return false;
      }
      parent = tails[i].transform();
    }
    for (std::size_t i = 0; i < tails.size(); ++i) {
      joints[i].yaw_step = std::remainder(headings[i] - tails[i].heading, tau);
      tails[i].heading = headings[i];
    }
  }
  for (std::size_t i = 0; i < wheels.size(); ++i) {
    wheels[i].previous_height = wheels[i].ground.elevation;
    wheels[i].ground = samples[i].ground;
    wheels[i].patch_x = samples[i].x;
    wheels[i].patch_z = samples[i].z;
  }
  return true;
}

void Dynamics::place(Point3 position, float heading) {
  if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
      !std::isfinite(position.z) || !std::isfinite(heading))
    throw std::invalid_argument("placement must be finite");
  state.position = position;
  x = position.x;
  z = position.z;
  yaw = state.heading = std::remainder(heading, tau);
  state.pitch = state.roll = 0;
  auto parent = state.transform();
  for (std::size_t i = 0; i < tails.size(); ++i) {
    auto &t = tails[i];
    t.heading = state.heading;
    t.pitch = t.roll = t.speed = joints[i].yaw_step = 0;
    t.position = parent.point(joints[i].pin) -
                 t.transform().vector(*t.spec.coupling_front);
    parent = t.transform();
  }
  level = position.y;
  state.speed = state.speed_kmh = state.acceleration = 0;
  state.contact.reset();
  state.trailer_contact = false;
  state.contact_section = 0;
  state.impact_speed = state.impact_energy = 0;
  state.drive_force = state.brake_force = state.steer = state.curvature = 0;
  for (auto &w : wheels) {
    w.slip = 0;
    w.ground = {level, {0, 1, 0}};
  }
  state.surface_missing = !survey(position.x, position.z, state.heading);
  settle();
  publish(0, 0, 0, 0);
}

void Dynamics::set_surface(SurfaceQuery query) {
  surface = std::move(query);
  state.surface_missing =
      !survey(state.position.x, state.position.z, state.heading);
  if (!state.surface_missing)
    settle();
  else
    for (auto &t : tails)
      t.coupling = {};
}

void Dynamics::set_collision_query(SweepQuery query) {
  collision = std::move(query);
  state.contact.reset();
  state.trailer_contact = false;
  state.contact_section = 0;
  state.impact_speed = state.impact_energy = 0;
}

float Dynamics::stiffness(const Wheel &w) const {
  return axle(w).stiffness * std::clamp(finite(vars[w.spring], 1), 0.05f, 5.0f);
}

// Weighted equilibrium of independent springs. At rest their loads must
// sum to m*g with zero pitch and roll moments about the vehicle origin.
void Dynamics::settle() {
  float sum = 0, cx = 0, cz = 0, h = 0;
  for (const auto &w : head()) {
    const float k = stiffness(w);
    sum += k;
    cx += k * w.x;
    cz += k * spec.axles[w.axle].longitudinal;
    h += k * w.ground.elevation;
  }
  cx /= sum;
  cz /= sum;
  h /= sum;
  float xx = 0, zz = 0, xz = 0;
  float xh = gravity * (mass * cx - pin_mass * pin.x),
        zh = gravity * (mass * cz - pin_mass * pin.z);
  if (uses_passenger_balance()) {
    xh -= gravity * payload_x;
    zh -= gravity * payload_z;
  }
  for (const auto &w : head()) {
    const float k = stiffness(w);
    const float dx = w.x - cx, dz = spec.axles[w.axle].longitudinal - cz;
    xx += k * dx * dx;
    zz += k * dz * dz;
    xz += k * dx * dz;
    xh += k * dx * (w.ground.elevation - h);
    zh += k * dz * (w.ground.elevation - h);
  }
  const float det = xx * zz - xz * xz;
  state.roll = det > 1 ? (xh * zz - zh * xz) / det : 0;
  state.pitch = det > 1 ? (zh * xx - xh * xz) / det : 0;
  state.position.y =
      h - mass * gravity / sum - state.roll * cx - state.pitch * cz;
  height_speed = pitch_speed = roll_speed = 0;
  for (auto &w : head()) {
    const auto &a = spec.axles[w.axle];
    // Reacquisition and teleportation have no continuous incoming road.
    w.previous_height = w.ground.elevation;
    w.displacement = state.position.y + w.x * state.roll +
                     a.longitudinal * state.pitch - w.ground.elevation;
    vars[w.travel] = w.displacement;
    w.load = std::clamp(-stiffness(w) * w.displacement, 0.0f, a.max_force);
  }
  align_trailer(0, state.curvature);
  observe_couplings(0, 0, 0);
}

void Dynamics::suspension(float dt, float lateral) {
  // Positive pitch raises the nose. Positive roll raises the right side.
  // Acceleration shifts load to the rear and a right turn to the left.
  constexpr int substeps = 4;
  const float h = dt / substeps;
  const float pitch_inertia = std::max(spec.inertia.x, mass * 0.5f);
  const float roll_inertia = std::max(spec.inertia.z, mass * 0.2f);
  float mean_height = 0;
  for (const auto &w : head())
    mean_height += w.ground.elevation;
  mean_height /= static_cast<float>(head().size());
  for (int step = 0; step < substeps; ++step) {
    float lift = -mass * gravity;
    float pitch_moment =
        mass * state.acceleration * spec.centre_of_mass_height -
        pin_mass * gravity * pin.z;
    float roll_moment = mass * lateral * spec.centre_of_mass_height -
                        pin_mass * gravity * pin.x;
    if (uses_passenger_balance()) {
      roll_moment -= gravity * payload_x;
      pitch_moment -= gravity * payload_z;
    }
    for (auto &w : head()) {
      const auto &a = spec.axles[w.axle];
      // The contact solver surveys once per tick. Spread the elevation
      // change over the spring substeps, reaching the exact patch on the
      // last one. Vanilla applies the entire step to the first damper.
      float road = w.ground.elevation;
      if (suspension_response > 0) {
        const float remaining = float(substeps - step - 1) / substeps;
        road += (w.previous_height - road) * remaining * suspension_response;
      }
      const float travel = state.position.y + state.pitch * a.longitudinal +
                           state.roll * w.x - road;
      const float velocity = (travel - w.displacement) / h;
      w.displacement = travel;
      w.load = std::clamp(-stiffness(w) * travel - a.damping * velocity, 0.0f,
                          a.max_force);
      lift += w.load;
      pitch_moment += w.load * a.longitudinal;
      roll_moment += w.load * w.x;
    }
    height_speed += h * lift / mass;
    pitch_speed += h * pitch_moment / pitch_inertia;
    roll_speed += h * roll_moment / roll_inertia;
    // Limit travel at bump stops. This model does not simulate rollover.
    auto integrate = [h](float &angle, float &rate, float lo, float hi) {
      angle += h * rate;
      if (angle < lo || angle > hi) {
        angle = std::clamp(angle, lo, hi);
        rate = 0;
      }
    };
    integrate(state.position.y, height_speed, mean_height - 0.5f,
              mean_height + 0.6f);
    integrate(state.pitch, pitch_speed, -0.65f, 0.65f);
    integrate(state.roll, roll_speed, -0.5f, 0.5f);
  }
}

// From the tyre patch velocities, publish animation channels and the driven
// wheels' mean equivalent RPM. Unequal diameters use axle zero as reference.
void Dynamics::publish(float dt, float curvature, float lateral,
                       float vertical) {
  float weighted_rpm = 0;
  for (auto &w : wheels) {
    const auto &a = axle(w);
    const float dz = a.longitudinal - spec.pivot;
    const auto index = rear(w) ? w.axle - spec.axles.size() : 0;
    const float rolling =
        rear(w)
            ? tails[index].speed - (dt > 0 ? joints[index].yaw_step * w.x / dt
                                           : joints[index].last_rate * w.x)
            : state.speed * std::hypot(1 - curvature * w.x, curvature * dz);
    const float velocity = rolling + w.slip;
    const float omega = velocity * 2 / a.diameter;
    const float rpm = omega * 60 / tau;
    vars[w.rotation] = std::fmod(finite(vars[w.rotation]) + dt * omega, tau);
    vars[w.rpm] = rpm;
    vars[w.steer] =
        rear(w) ? 0
                : std::atan2(state.curvature * dz, 1 - state.curvature * w.x);
    vars[w.travel] = std::clamp(w.displacement, -0.5f, 0.5f);
    if (a.driven)
      weighted_rpm += rpm * a.diameter;
  }
  const float diameter = spec.axles.front().diameter;
  const float wheel_rpm =
      driven ? weighted_rpm / (2 * static_cast<float>(driven) * diameter) : 0;
  vars["n_wheel"] = wheel_rpm;
  vars["velocity"] =
      driven ? wheel_rpm * pi * diameter * 0.06f : state.speed_kmh;
  vars["velocity_ground"] = state.speed_kmh;
  vars["a_trans_x"] = lateral;
  vars["a_trans_y"] = state.acceleration;
  vars["a_trans_z"] = vertical;
  // The source truncates the starting and trip distances independently.
  // A sum >= 1000 m is intentional. The cockpit script carries the digits.
  vars["kmcounter_km"] = static_cast<float>(std::trunc(odometer_km) +
                                            std::floor(state.distance / 1000));
  vars["kmcounter_m"] =
      static_cast<float>((odometer_km - std::trunc(odometer_km)) * 1000. +
                         std::fmod(state.distance, 1000.));
}

float Dynamics::friction() const {
  const auto condition = vars.find("streetcond");
  const auto value = condition == vars.end() ? 0.f : condition->second;
  const float base = value >= 2 ? 0.25f : value >= 1 ? 0.55f : 0.85f;
  if (tyre_response == 0 || value < 1)
    return base;
  // Experimental speed sensitivity. Retain the authored surface class
  // and parking grip. The extra loss saturates at 90 km/h in either gear.
  const float speed = std::min(std::abs(state.speed) / 25.f, 1.f);
  const float loss = value >= 2 ? .15f : .25f;
  return base * (1 - tyre_response * loss * speed * speed);
}

// Integrate steering, axle forces and body motion for one physics substep.
// Available tyre grip is apportioned between cornering and longitudinal forces.
void Dynamics::update(float dt, float steering) {
  const float previous = state.speed;
  const float speed = std::abs(previous);
  const float slew = steering_rate(speed, state.steer, steering);
  state.steer = approach(state.steer, steering, slew * dt);
  state.curvature = spec.max_curvature * state.steer;

  Point3 normal{};
  for (const auto &wheel : head())
    normal += wheel.ground.normal;
  normal = normalized(normal, {0, 1, 0});
  const auto forward =
      Point3{std::sin(state.heading), 0, std::cos(state.heading)};
  const float grade =
      std::atan2(-dot(normal, forward), std::max(normal.y, 0.05f));
  const float mu = friction();
  const float grip = mu * gravity;
  const float lateral =
      std::clamp(speed * speed * state.curvature, -0.9f * grip, 0.9f * grip);
  const float turning =
      speed > 0.05f ? lateral / (speed * speed) : state.curvature;
  const float longitudinal =
      mu * std::sqrt(1 - (lateral / grip) * (lateral / grip));
  float incline = std::sin(grade);
  if (!tails.empty()) {
    propagate_rates(turning);
    incline *= mass;
    for (std::size_t i = 0; i < tails.size(); ++i) {
      const auto &t = tails[i];
      auto &j = joints[i];
      const auto wi = 2 * (spec.axles.size() + i);
      const auto back = normalized(
          wheels[wi].ground.normal + wheels[wi + 1].ground.normal, {0, 1, 0});
      const auto direction =
          Point3{std::sin(t.heading), 0, std::cos(t.heading)};
      const auto tail_grade =
          std::atan2(-dot(back, direction), std::max(back.y, 0.05f));
      incline += j.load_mass * j.ratio * std::sin(tail_grade);
    }
    incline /= total_mass;
  }

  const float torque = std::clamp(finite(vars["m_wheel"]), -1e6f, 1e6f);
  const float braking = std::max(0.0f, finite(vars["brakeforce"]));
  const float count = static_cast<float>(wheels.size());
  const float average_load = total_mass * gravity / count;
  state.brake_force = state.drive_force = 0;
  float resistance = 0;
  for (auto &j : joints)
    j.drag = j.drive = 0;
  for (auto &w : wheels) {
    const auto &a = axle(w);
    // Per driven axle force = 2 * M_Wheel / diameter / driven_axles.
    // Divide equally between the two contact patches on this axle.
    const float drive =
        a.driven ? torque / (a.diameter * static_cast<float>(driven)) : 0;
    const float brake = braking / count + std::max(0.0f, finite(vars[w.brake]));
    float available = longitudinal * w.load;
    if (tyre_response > 0) {
      // A loaded tyre gains force less than proportionally to load.
      // Limit the correction on bumps and never give grip to a lifted tyre.
      const float transfer = std::clamp(w.load / average_load - 1, -1.f, 2.f);
      available *= 1 - .1f * tyre_response * transfer;
    }
    const float delivered = std::clamp(drive, -available, available);
    const auto index = rear(w) ? w.axle - spec.axles.size() : 0;
    const float rolling =
        rear(w) ? tails[index].spec.rolling_force / 2
                : spec.rolling_force / static_cast<float>(head().size());
    const float ratio = rear(w) ? joints[index].ratio : 1;
    state.drive_force += delivered * ratio;
    state.brake_force += std::min(available, brake) * std::abs(ratio);
    resistance += std::min(available, brake + rolling) * std::abs(ratio);
    if (rear(w)) {
      joints[index].drive += delivered;
      joints[index].drag += std::min(available, brake + rolling);
    }
    // The equivalent rotating mass damps wheelspin and lock-up feedback
    // to the script's ABS/ASR. With traction the tyres return to rolling.
    const float spin =
        std::abs(drive) > available + brake ? drive - delivered : 0;
    const float lock =
        brake > available && speed > 0.1f ? -previous * ratio : 0;
    const float target =
        spin != 0 ? std::clamp(spin * 0.001f, -8.0f, 8.0f) : lock;
    w.slip = approach(w.slip, target, dt * 20);
  }
  // A dissipative impulse may bring the bus to rest, never push it through
  // zero. Grade and engine torque can start motion in either direction.
  const float free_speed =
      previous + dt * (state.drive_force / total_mass - gravity * incline);
  state.speed = approach(free_speed, 0, dt * resistance / total_mass);
  float ds = (previous + state.speed) * 0.5f * dt;
  double next_yaw, next_x, next_z;
  auto advance = [&] {
    const double dtheta = ds * turning;
    next_yaw = std::remainder(yaw + dtheta, 2 * std::numbers::pi);
    const double arc =
        ds * std::cos(grade) *
        (std::abs(dtheta) < 1e-6 ? 1 : 2 * std::sin(dtheta / 2) / dtheta);
    next_x = x + arc * std::sin(yaw + dtheta / 2) -
             spec.pivot * (std::sin(next_yaw) - std::sin(yaw));
    next_z = z + arc * std::cos(yaw + dtheta / 2) -
             spec.pivot * (std::cos(next_yaw) - std::cos(yaw));
  };
  advance();
  new_impact = false;
  if (collision) {
    const auto old = state.contact;
    const float fraction =
        sweep(static_cast<float>(next_x), static_cast<float>(next_z),
              static_cast<float>(next_yaw), dt, ds);
    new_impact = state.contact && state.impact_speed > .3f &&
                 (!old || old->id != state.contact->id);
    if (fraction < 1) {
      ds *= fraction;
      advance();
    }
  }
  const bool had_gap = state.surface_missing;
  state.surface_missing =
      !survey(static_cast<float>(next_x), static_cast<float>(next_z),
              static_cast<float>(next_yaw));
  float vertical = 0;
  if (state.surface_missing) {
    state.speed = state.acceleration = 0;
    for (auto &j : joints)
      j.yaw_step = 0;
    for (auto &t : tails) {
      t.speed = 0;
      t.coupling = {};
    }
    for (auto &w : wheels)
      w.slip = 0;
  } else {
    x = next_x;
    z = next_z;
    yaw = next_yaw;
    state.position.x = static_cast<float>(x);
    state.position.z = static_cast<float>(z);
    state.heading = static_cast<float>(yaw);
    state.distance += std::abs(ds);
    state.acceleration = (state.speed - previous) / dt;
    if (state.contact)
      state.acceleration = std::clamp(state.acceleration, -gravity, gravity);
    if (had_gap)
      settle();
    const float old = height_speed;
    suspension(dt, lateral);
    align_trailer(dt, turning);
    if (!tails.empty()) {
      // Use only the fraction needed to stop. Static brakes cannot
      // generate a spurious reaction by reversing a stationary axle.
      const float share =
          resistance > 0
              ? std::clamp(free_speed * total_mass / (dt * resistance), -1.f,
                           1.f)
              : 0;
      observe_couplings(dt, torque, share);
    }
    vertical = (height_speed - old) / dt;
  }
  state.speed_kmh = state.speed * 3.6f;
  publish(dt, turning, lateral, vertical);
}

} // namespace openbus::vehicle::detail
