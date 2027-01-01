#include "maintenance.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace openbus::vehicle::detail {
namespace {
using Kind = Instruction::Kind;
constexpr auto tank = "engine_tank_content";
constexpr auto fill = "trigger:veh_tank";
constexpr auto reset = "trigger:malfunction_reset";
constexpr auto gettime = "trigger:malfunction_gettime";

float limit_of(const Program &program, const Instruction &op) {
  if (op.kind == Kind::Number)
    return op.number;
  if (op.kind == Kind::Constant) {
    const auto it = program.constants.find(op.name);
    if (it != program.constants.end())
      return it->second;
  }
  return 0;
}

// A few engine folders provide a nominal engine_tank_capacity which
// differs from the literal used by the pump and gauge. Read the upper
// bound applied by the actual veh_tank block. Do not run it as a probe.
float tank_size(const Program &program, bool &pump) {
  float result = 0;
  const auto entry = program.blocks.find(fill);
  if (entry != program.blocks.end()) {
    const auto &ops = entry->second.instructions;
    for (std::size_t i = 0; i < ops.size(); ++i) {
      if (ops[i].kind != Kind::Store || ops[i].name != tank)
        continue;
      pump = true;
      if (i >= 2 && ops[i - 1].kind == Kind::Builtin &&
          ops[i - 1].op == Op::Min) {
        const auto volume = limit_of(program, ops[i - 2]);
        if (volume > 0)
          result = volume;
      }
    }
  }
  if (result == 0) {
    const auto it = program.constants.find("engine_tank_capacity");
    if (it != program.constants.end())
      result = it->second;
  }
  if (!(result > 0 && result <= 100000))
    return 0;
  return result;
}

std::vector<std::string> operands(const Program &program, const char *entry,
                                  Kind kind) {
  std::set<std::string> visited, inputs;
  std::vector<std::string> pending{entry};
  while (!pending.empty()) {
    auto name = std::move(pending.back());
    pending.pop_back();
    if (!visited.insert(name).second)
      continue;
    const auto block = program.blocks.find(name);
    if (block == program.blocks.end())
      continue;
    for (const auto &op : block->second.instructions) {
      if (op.kind == kind)
        inputs.insert(op.name);
      else if (op.kind == Kind::Macro)
        pending.push_back("macro:" + op.name);
    }
  }
  return {inputs.begin(), inputs.end()};
}
} // namespace

MaintenanceController::MaintenanceController(const Program &p, Machine &m,
                                             const State &s, const Spec &spec_,
                                             const Config &cfg)
    : program(p), vm(m), state(s), spec(spec_), depot(cfg.on_depot),
      callout(cfg.repair_time_min) {
  if (!(callout >= 0 && callout < 100000))
    throw std::invalid_argument("repair_time_min must be finite in [0,100000)");
  capacity = tank_size(program, pump);
  wash_script = program.blocks.contains("trigger:veh_wash");
  vm.locals.try_emplace("dirt_norm", 0);
  vm.locals.try_emplace("dirtrate", 0);
  vm.locals.try_emplace("vehicle_washing", 0);
  repair_vars = operands(program, reset, Kind::Store);
  repair = !repair_vars.empty();
  quote = repair && program.blocks.contains(gettime);
  std::set<std::string> lamps;
  for (const auto &[_, block] : program.blocks) {
    bool contents = false, consumption = false, total = false;
    for (const auto &op : block.instructions)
      if (op.kind == Kind::Store) {
        if (op.name.starts_with("lights_") && op.name.ends_with("_lifetime"))
          lamps.insert(op.name);
        if (op.name == tank)
          contents = true;
        if (op.name == "engine_consumption_h")
          consumption = true;
        if (op.name == "engine_fuel_used")
          total = true;
      }
    if (contents && consumption && total &&
        cfg.script_policy == ScriptPolicy::Installed)
      account = true;
  }
  bulbs.assign(lamps.begin(), lamps.end());

  // Only copy the variables reachable from the estimate. This keeps a
  // dashboard refresh independent of an entire depot and all its strings.
  if (quote)
    quote_vars = operands(program, gettime, Kind::Load);
  if (repair)
    frame_inputs = operands(program, "frame", Kind::Load);
}

bool MaintenanceController::on_depot() const {
  return depot && depot(state.transform(), spec.size, spec.centre);
}

bool MaintenanceController::stationary() const {
  return std::abs(state.speed) < .1f;
}

float MaintenanceController::value(const std::string &name) const {
  const auto it = vm.locals.find(name);
  return it == vm.locals.end() || !std::isfinite(it->second) ? 0 : it->second;
}

float MaintenanceController::estimate() const {
  if (!quote)
    return 0;
  Machine preview;
  preview.seed = vm.seed;
  preview.system = vm.system;
  for (const auto &name : quote_vars)
    preview.locals[name] = value(name);
  try {
    preview.run(program, gettime, 100000);
  } catch (const std::runtime_error &) {
    return 0;
  }
  const float minutes = preview.stack[0];
  return preview.unhandled.empty() && minutes > 0 && minutes < 100000 ? minutes
                                                                      : 0;
}

Maintenance MaintenanceController::snapshot() const {
  Maintenance m;
  m.fuel = capacity > 0 && vm.locals.contains(tank);
  m.refuel = m.fuel && pump;
  m.refuelling = refuelling;
  m.on_depot = on_depot();
  m.washing = washing;
  m.dirt = std::clamp(value("dirt_norm"), 0.f, 1.f);
  m.dirt_wiped = std::clamp(value("dirt_wiped"), 0.f, 1.f);
  m.dirt_rate = std::max(0.f, value("dirtrate"));
  if (m.fuel) {
    m.capacity = capacity;
    m.litres = std::max(0.f, value(tank));
    m.fraction = std::clamp(m.litres / capacity, 0.f, 1.f);
    m.litres_per_hour = std::max(0.f, value("engine_consumption_h"));
    m.litres_used = std::max(0.f, value("engine_fuel_used"));
  }
  m.repair = repair;
  m.engine_fault = value("engine_failure_general") != 0;
  m.transmission_fault = value("antrieb_failure_general") != 0;
  m.electrical_fault = value("elec_failure_general") != 0;
  m.door_fault = value("door_malf_autobdoor_reopen_prob") > 0 ||
                 value("door_front_failure") != 0 ||
                 value("door_back_failure") != 0 || value("door_failure") != 0;
  m.battery = vm.locals.contains("elec_battery_load");
  m.battery_fraction = std::clamp(value("elec_battery_load"), 0.f, 1.f);
  m.flat_battery = value("elec_battery_ri") > .05f && value("engine_n") < 400;
  for (const auto &lamp : bulbs)
    if (value(lamp) < 0)
      ++m.failed_lamps;
  const auto minutes = estimate();
  m.callout_minutes = !m.on_depot && minutes > 0 ? callout : 0;
  m.repair_minutes = minutes + m.callout_minutes;
  return m;
}

bool MaintenanceController::set_fraction(float amount) {
  if (!(amount >= 0 && amount <= 1) || capacity <= 0 ||
      !vm.locals.contains(tank) || !stationary())
    return false;
  refuelling = false;
  level_carry = use_carry = 0;
  const auto litres = capacity * amount;
  vm.locals[tank] = litres;
  for (const auto *previous : {"engine_tank_content_last", "engine_tank_delta"})
    if (vm.locals.contains(previous))
      vm.locals[previous] = litres;
  vm.locals["tank_percent"] = amount;
  return true;
}

bool MaintenanceController::command(MaintenanceAction action) {
  switch (action) {
  case MaintenanceAction::Refuel:
    if (washing || !pump || !stationary() || !vm.locals.contains(tank) ||
        value(tank) >= capacity || !on_depot())
      return false;
    refuelling = true;
    return true;
  case MaintenanceAction::StopRefuel:
    if (!refuelling)
      return false;
    refuelling = false;
    return true;
  case MaintenanceAction::Repair:
    if (!repair || !stationary())
      return false;
    refuelling = false;
    wash(false);
    vm.push(0.f);
    vm.run(program, reset);
    return true;
  }
  return false;
}

bool MaintenanceController::fault(std::string_view component) {
  if (!stationary() || !repair || refuelling || washing)
    return false;
  const auto supported = [&](const char *name) {
    return std::binary_search(repair_vars.begin(), repair_vars.end(), name) &&
           std::binary_search(frame_inputs.begin(), frame_inputs.end(), name);
  };
  auto &v = vm.locals;
  const auto failed = [&](const char *name) {
    if (!supported(name) || value(name) != 0)
      return false;
    v[name] = 1;
    return true;
  };
  if (component == "engine")
    return failed("engine_failure_general");
  if (component == "transmission")
    return failed("antrieb_failure_general");
  if (component == "electrical")
    return failed("elec_failure_general");
  if (component == "door" && supported("door_malf_autobdoor_reopen_prob") &&
      supported("door_malf_autobdoor_remcyc") &&
      value("door_malf_autobdoor_reopen_prob") <= 0) {
    // The installed controller tests a remaining cycle count and a
    // random draw in [0,100). Leave the latch and door motion to it.
    v["door_malf_autobdoor_remcyc"] = -1;
    v["door_malf_autobdoor_reopen_prob"] = 100;
    return true;
  }
  if (component == "lamp") {
    for (const auto *name :
         {"lights_abbl_bulb_1_lifetime", "lights_mainbeam_bulb_1_lifetime",
          "lights_blinker_l_bulb_1_lifetime"}) {
      if (!supported(name))
        continue;
      if (value(name) < 0)
        return false;
      v[name] = -1;
      return true;
    }
  }
  if (component == "battery" && !state.engine_on && state.rpm < 400 &&
      supported("elec_battery_load") && supported("elec_battery_age") &&
      std::binary_search(quote_vars.begin(), quote_vars.end(),
                         "elec_battery_ri") &&
      value("elec_battery_ri") <= .05f) {
    // A discharged, aged battery requests a replacement on MAN
    // controllers. Their next electrical frame computes resistance
    // and busbar voltage from the installed temperature curves.
    v["elec_battery_load"] = 0;
    v["elec_battery_age"] = 5;
    v["elec_battery_ri"] = .096f;
    return true;
  }
  return false;
}

bool MaintenanceController::wash(bool active) {
  if (active == washing)
    return false;
  if (active &&
      (refuelling || !stationary() || !on_depot() ||
       (value("dirt_norm") <= 0 && (!wash_script || value("dirt_wiped") <= 0))))
    return false;
  washing = active;
  vm.locals["vehicle_washing"] = washing ? 1.f : 0.f;
  return true;
}

void MaintenanceController::surface_dirt() {
  // TRoadVehicleInst at 007e5da8, 007e5dc4 and 007e5dd0. Ground
  // snow, falling rain and other conditions use rates per kilometre.
  const auto cover = vm.system.find("weather_snow_cover");
  const bool snow =
      cover != vm.system.end() ? cover->second > 0 : value("streetcond") == 2;
  const auto per_km = snow ? .1f : value("preciptype") == 1 ? .02f : .005f;
  const auto rate = std::abs(state.speed) * per_km / 1000;
  const auto dt = vm.system.at("timegap");
  vm.locals["dirtrate"] = rate;
  float amount = value("dirt_norm") + rate * dt;
  if (washing && (!stationary() || !on_depot()))
    wash(false);
  if (washing) {
    const auto prior = value("dirt_wiped");
    if (wash_script)
      vm.run(program, "trigger:veh_wash");
    amount = std::max(0.f, amount - dt);
    const auto wiped = value("dirt_wiped");
    if (amount <= 0 && (!wash_script || wiped <= 0 || wiped >= prior))
      wash(false);
  }
  vm.locals["dirt_norm"] = std::clamp(amount, 0.f, 1.f);
}

void MaintenanceController::before_frame() {
  surface_dirt();
  if (refuelling) {
    const float before = value(tank);
    if (!stationary() || before >= capacity || !on_depot())
      refuelling = false;
    else {
      vm.run(program, fill);
      const float after = value(tank);
      if (after >= capacity || after <= before)
        refuelling = false;
    }
  }
  if (account) {
    starting_level = value(tank);
    starting_use = value("engine_fuel_used");
    if (starting_level != previous_level || starting_use != previous_use)
      level_carry = use_carry = 0;
  }
}

void MaintenanceController::after_frame() {
  if (!account)
    return;
  const auto level = value(tank);
  const auto used = value("engine_fuel_used");
  const auto delta = static_cast<double>(value("engine_consumption_h")) *
                     vm.system.at("timegap") / 3600;
  if (!(delta > 0 && level > 0 && used > 0))
    return;
  // At 50 Hz an idling engine can use less than half a binary32 step
  // of fuel. Keep only the rounding residual, and only while *both*
  // counters agree with the same script-supplied flow. A reset, extra
  // consumer or discontinuous change leaves the original stores alone.
  const auto agrees = [delta](float observed, double target) {
    const auto ulp = observed - std::nextafter(observed, 0.f);
    return std::abs(observed - target) <= .501 * ulp + 1e-6 * delta;
  };
  if (!agrees(level, starting_level - delta) ||
      !agrees(used, starting_use + delta)) {
    level_carry = use_carry = 0;
    return;
  }
  const auto exact_level = starting_level - delta + level_carry;
  const auto exact_use = starting_use + delta + use_carry;
  previous_level = static_cast<float>(exact_level);
  previous_use = static_cast<float>(exact_use);
  level_carry = exact_level - previous_level;
  use_carry = exact_use - previous_use;
  vm.locals[tank] = previous_level;
  vm.locals["engine_fuel_used"] = previous_use;
}

} // namespace openbus::vehicle::detail
