#include "traffic_audio.hpp"
#include "depot.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openbus::audio::detail {

Text variation_number(std::uint32_t actor_id) {
  // Timetable actors use the upper bits as ID namespaces. Five decimal
  // digits fit the original character-code arithmetic in NrSpecRandom
  // even after its final multiplication by 1,000.
  return from_utf8(std::to_string(actor_id % 100000u));
}

std::size_t Gait::contacts(std::span<const Walker> walkers, Point3 listener,
                           double now, std::span<Point3> hits) {
  decltype(tracks) next{};
  std::array<float, std::tuple_size_v<decltype(tracks)>> distance{};
  distance.fill(14 * 14);
  std::size_t selected = 0;
  for (const auto &actor : walkers) {
    if (!std::isfinite(actor.cycle) || actor.cycle >= 1)
      continue;
    const auto delta = actor.feet - listener;
    const float d = dot(delta, delta);
    if (!(d < distance.back()))
      continue;
    if (std::any_of(
            next.begin(), next.begin() + static_cast<std::ptrdiff_t>(selected),
            [&](const Track &slot) { return slot.actor.id == actor.id; }))
      continue;
    auto index = std::min(selected, distance.size() - 1);
    while (index && d < distance[index - 1]) {
      distance[index] = distance[index - 1];
      next[index] = next[index - 1];
      --index;
    }
    distance[index] = d;
    next[index] = {actor, std::max(0.f, actor.cycle)};
    selected = std::min(next.size(), selected + 1);
  }
  const auto dt = static_cast<float>(now - time);
  std::size_t steps = 0;
  for (std::size_t i = 0; i < selected && dt >= 0 && dt <= .25f; ++i) {
    auto &current = next[i];
    for (std::size_t j = 0; j < count; ++j) {
      const auto &prior = tracks[j];
      if (current.actor.id != prior.actor.id)
        continue;
      const bool estimated = current.actor.cycle < 0;
      if (estimated != (prior.actor.cycle < 0))
        break;
      if (dt < .001f) {
        current = prior;
        break;
      }
      const auto delta = current.actor.feet - prior.actor.feet;
      const float travel = std::hypot(delta.x, delta.z);
      if (travel > 3 * dt + .004f)
        break;
      if (estimated)
        current.phase = std::fmod(prior.phase + travel / 1.38f, 1.f);
      const float advance = current.phase - prior.phase +
                            (current.phase < prior.phase ? 1.f : 0.f);
      // Two contacts per stride. Ignore animation resets, curb
      // height changes and stationary idle loops.
      if (steps < hits.size() && travel > .0005f && advance <= .5f &&
          ((prior.phase < .5f) != (current.phase < .5f)))
        hits[steps++] = current.actor.feet;
      break;
    }
  }
  tracks = next;
  count = selected;
  time = now;
  return steps;
}

Nearest nearest(std::span<const Mobile> actors, Point3 listener, bool cars,
                bool buses, std::size_t profiles) {
  Nearest result{};
  std::array<float, mobile_limit> distance{};
  distance.fill(mobile_audible_distance * mobile_audible_distance);
  for (const auto &actor : actors) {
    const bool available = actor.profile && actor.profile <= profiles;
    if ((!available && (actor.rail || !(actor.bus ? buses : cars))) ||
        !std::isfinite(actor.speed) || !std::isfinite(actor.doors))
      continue;
    const auto delta = actor.transform.point({}) - listener;
    const float d = dot(delta, delta);
    if (!(d < distance.back()))
      continue;
    std::size_t index = distance.size() - 1;
    while (index && d < distance[index - 1]) {
      distance[index] = distance[index - 1];
      result[index] = result[index - 1];
      --index;
    }
    distance[index] = d;
    result[index] = &actor;
  }
  return result;
}

bool MobileState::matches(const Mobile &actor) const {
  return assigned && bus == actor.bus && rail == actor.rail &&
         profile == actor.profile && id == actor.id;
}

bool MobileState::warn(const Mobile &actor, float standard_brake) {
  // TRoadVehicleInst, 007dccf4. The traffic scheduler owns permission
  // to warn and computes the actual bumper-to-obstruction clearance.
  if (actor.bus || actor.rail || !(actor.horn_distance >= 0) ||
      actor.speed * 3.6f <= 10 || sample_time - last_horn <= 1)
    return false;
  const double v = speed;
  const double normal = v * v / standard_brake + v;
  if (actor.horn_distance >= .3 * normal)
    return false;
  last_horn = sample_time;
  return true;
}

MobileState::Edge MobileState::update(const Mobile &actor, double time,
                                      float street, Point3 listener) {
  const bool first = !matches(actor);
  if (first)
    last_horn = 0;
  else if (time < sample_time)
    last_horn = time;
  if (first) {
    vm.reset();
    variables.clear();
    failed = false;
  }
  const float current = std::clamp(std::abs(actor.speed), 0.0f, 100.0f);
  const double dt = time - sample_time;
  const bool contiguous = !first && dt >= .001 && dt < 1;
  const auto source = actor.transform.point({});
  if (first || dt != 0) {
    doppler = 1;
    if (contiguous && dt <= .25) {
      const auto seconds = static_cast<float>(dt);
      const auto vs = (source - source_position) / seconds;
      const auto vl = (listener - listener_position) / seconds;
      const auto delta = source - listener;
      const auto distance = length(delta);
      // Use relative radial motion in still air at approximately
      // 20 C. Reset the estimate on camera cuts and spawn jumps.
      if (distance >= 1 && length(vs) <= 80 && length(vl) <= 80) {
        const auto unit = delta / distance;
        const float ratio = (343 + dot(vl, unit)) / (343 + dot(vs, unit));
        if (std::isfinite(ratio))
          doppler = std::clamp(ratio, .8f, 1.25f);
      }
    }
  }
  source_position = source;
  listener_position = listener;
  const float accel =
      contiguous
          ? std::clamp((current - speed) / static_cast<float>(dt), -6.0f, 4.0f)
          : 0;
  const float door = std::clamp(actor.doors, 0.0f, 1.0f);
  const float door_speed =
      contiguous
          ? std::clamp((door - doors) / static_cast<float>(dt), -2.0f, 2.0f)
          : 0;
  const bool braking = actor.braking || accel < -.25f;
  const float throttle =
      braking
          ? 0
          : std::clamp((current > .1f ? .22f : 0) + accel * .3f, 0.0f, 1.0f);
  Edge edge = Edge::None;
  if ((actor.bus || actor.rail) && contiguous) {
    if (door > .02f && doors <= .02f)
      edge = Edge::Open;
    else if (door < .98f && doors >= .98f)
      edge = Edge::Close;
    else if (door <= .02f && doors > .02f)
      edge = Edge::Shut;
  }
  id = actor.id;
  assigned = true;
  bus = actor.bus;
  rail = actor.rail;
  profile = actor.profile;
  speed = current;
  doors = door;
  sample_time = time;
  auto &vars = variables;
  vars["velocity"] = speed * 3.6f;
  vars["abs_velocity"] = vars["velocity"];
  vars["ai"] = 1;
  vars["brake"] = braking ? .65f : 0;
  vars["ai_brakelights"] = braking ? 1.f : 0;
  vars["ai_blinker_l"] = actor.blinker == 1 ? 1.f : 0;
  vars["ai_blinker_r"] = actor.blinker == 2 ? 1.f : 0;
  vars["trafficprioritywarningneeded"] = actor.priority_warning ? 1.f : 0;
  vars["streetcond"] = street;
  vars["throttle"] = throttle;
  if (rail) {
    const bool entering = doors > .01f && door_speed >= 0;
    vars["ai_engine"] = 1;
    vars["ai_scheduled_atstation_side"] = actor.left ? 1.f : 0;
    vars["ccr_throttle"] = vars["ccr_thr_forward"] = throttle;
    vars["ccr_bremse"] = vars["brake"];
    vars["ccr_tueroeffnen_l"] = entering && actor.left ? 1.f : 0;
    vars["ccr_tueroeffnen_r"] = entering && !actor.left ? 1.f : 0;
    vars["ccr_tuerschliessen"] = entering ? 0.f : 1.f;
    vars["ccr_750v"] = 750;
    vars["ccr_800v"] = 800;
    vars["contactshoe_0_volt_veh"] = vars["contactshoe_1_volt_veh"] = 750;
    vars["velocityx4"] = std::sqrt(std::sqrt(vars["abs_velocity"]));
    vars["bremse_druck"] = vars["brake"];
    vars["relmoment"] = throttle;
    vars["engine_rel_n"] = .24f + .76f * throttle;
    vars["motordrehzahl"] = .7f + .3f * throttle;
    vars["luefter"] = throttle > 0 ? 1.f : 0;
    for (int i = 1; i <= 4; ++i) {
      const auto index = std::to_string(i);
      vars["door_" + index + "l"] = actor.left ? doors : 0;
      vars["door_" + index + "r"] = actor.left ? 0 : doors;
      vars["doorspeed_" + index + "l"] = actor.left ? door_speed : 0;
      vars["doorspeed_" + index + "r"] = actor.left ? 0 : door_speed;
    }
    return edge;
  }
  // The scheduler supplies velocity, brake lights and door fraction.
  // Estimate engine speed with shift bands to avoid pitching one idle
  // loop monotonically across the full road-speed range.
  const auto gear = std::clamp(
      1 + static_cast<int>(speed / (bus ? 6.0f : 8.0f)), 1, bus ? 3 : 5);
  const float idle = bus ? 575.0f : 774.0f;
  const float rpm = std::clamp(
      idle + speed * (bus ? 174.0f : 248.0f) / static_cast<float>(gear) +
          throttle * 270,
      idle, bus ? 2300.0f : 4200.0f);
  vars["ai_engine"] = std::clamp(rpm / 4000, 0.0f, 1.0f);
  vars["ai_motor"] = std::max(throttle, .7f) * vars["ai_engine"];
  vars["engine_n"] = rpm;
  vars["antrieb_eng_n"] = rpm;
  vars["antrieb_eng_on"] = 1;
  vars["engine_on"] = 1;
  vars["engine_throttle_injection"] = throttle;
  vars["antrieb_getr_aktugang"] = static_cast<float>(gear);
  vars["antrieb_wendesatz"] = 1;
  vars["antrieb_retarder"] = braking ? .6f : 0;
  vars["bremse_p_brzyl_va"] = braking ? 260000.0f : 0;
  vars["m_wheel"] = throttle * 11000;
  const float wheel =
      speed * 30 / ((bus ? .51f : .31f) * std::numbers::pi_v<float>);
  vars["wheel_rotationspeed_0_r"] = wheel;
  vars["wheel_rotationspeed_0_l"] = wheel;
  vars["wheel_rotationspeed_1_r"] = wheel;
  vars["wheel_rotationspeed_1_l"] = wheel;
  vars["n_wheel"] = wheel;
  vars["antrieb_n_kardanwelle"] = wheel * 5.2f;
  vars["door_0"] = vars["door_1"] = vars["door_2"] = vars["door_3"] = doors;
  vars["doorspeed_0"] = vars["doorspeed_1"] = vars["doorspeed_2"] =
      vars["doorspeed_3"] = door_speed;
  return edge;
}

MobileProgram::MobileProgram(Program input) : program(std::move(input)) {
  frame = program.blocks.contains("frame_ai") ? "frame_ai" : "frame";
  for (const auto &[_, block] : program.blocks)
    for (const auto &op : block.instructions)
      if (op.kind == Instruction::Kind::Store)
        outputs.emplace(op.name);
}

bool MobileState::run(
    const MobileProgram &controller, const Numbers &system, unsigned interval,
    std::uint64_t &calls,
    std::function<void(std::string_view, std::string_view)> receiver) {
  if (failed)
    return false;
  const bool first = !vm || sample_time < last_script_sample - .001 ||
                     sample_time - last_script_sample > .25;
  last_script_sample = sample_time;
  try {
    if (first) {
      vm = std::make_unique<Machine>();
      vm->seed = id + 1;
      vm->string_vars["number"] = from_utf8(std::to_string(id));
      vm->callback = [number = variation_number(id)](std::string_view name,
                                                     Machine &machine) {
        // There is no leg, display or depot assigned to this
        // sound-only actor. Preserve the free-drive stack effects
        // of an empty host and use the actor's own number.
        if (name == "nrspecrandom") {
          machine.stack[0] = machine.vehicle_random(number, machine.stack[0]);
          return true;
        }
        static const VehicleHost empty;
        return empty.handle(name, machine);
      };
      script_time = sample_time - .02;
    }
    auto &vars = vm->locals;
    for (const auto &[key, value] : variables)
      if (!controller.outputs.contains(key))
        vars[key] = value;
    if (controller.outputs.contains("ccw_800v")) {
      vars["contactshoe_0_volt_veh"] = 800;
      vars["contactshoe_1_volt_veh"] = 800;
    }
    const double period = .02 * interval;
    double step = first ? .02 : period;
    if (first || script_time + step - .00001 <= sample_time) {
      vm->system = system;
      vm->system["timegap"] = .02f;
      if (first && controller.program.blocks.contains("init"))
        vm->run(controller.program, "init", 50000);
      vm->event = std::move(receiver);
      // Catch up simulated time at the selected cadence, never at draw rate.
      for (int i = 0; i < 13 && script_time + step - .00001 <= sample_time;
           ++i) {
        script_time += step;
        vm->system["timegap"] = static_cast<float>(step);
        vm->system["gettime"] = static_cast<float>(script_time);
        ++calls;
        vm->run(controller.program, controller.frame, 20000);
        step = period;
      }
      vm->event = {};
    }
    if (vm->unhandled.empty())
      return true;
  } catch (const std::runtime_error &) {
    // A script with unavailable services must leave the player bus and
    // the other traffic channels usable.
  }
  vm.reset();
  failed = true;
  return false;
}
} // namespace openbus::audio::detail
