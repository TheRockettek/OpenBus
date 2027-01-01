#include "climate.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::vehicle::detail {
namespace {
// Omsi.exe 007526e8 selects both coefficients from the air temperature
// and uses them for the air and dew point. 007527a4 and 0075283c are
// the forward/inverse conversions between relative and absolute humidity.
float saturation_factor(float reference, float temperature) {
  const float a = reference < 0 ? 7.6f : 7.5f;
  const float b = reference < 0 ? 240.7f : 237.3f;
  const float t = std::clamp(temperature, -100.f, 120.f);
  return std::pow(10.f, (a * t) / (b + t));
}

float saturation(float temperature) {
  const float t = std::clamp(temperature, -100.f, 120.f);
  return 1323.4803266661054f * saturation_factor(t, t) / (273.15f + t);
}
} // namespace

ClimateController::ClimateController(const Program &p, Machine &m,
                                     const State &s)
    : program(p), vm(m), state(s) {
  for (const auto &[_, block] : program.blocks) {
    for (const auto &op : block.instructions) {
      if (op.kind != Instruction::Kind::Store)
        continue;
      if (op.name == "cabinair_relhum")
        owns_ratio = false;
      if (op.name == "preciprate")
        owns_precipitation = false;
    }
  }
  identify();
}

float ClimateController::read(const char *key) const {
  auto it = vm.locals.find(key);
  return it == vm.locals.end() || !std::isfinite(it->second) ? 0 : it->second;
}

bool ClimateController::writes(const char *trigger, const char *field) const {
  const auto it = program.blocks.find(std::string("trigger:") + trigger);
  return it != program.blocks.end() &&
         std::ranges::any_of(
             it->second.instructions, [&](const Instruction &op) {
               return op.kind == Instruction::Kind::Store && op.name == field;
             });
}

void ClimateController::atmosphere() {
  const float outside = vm.system.at("weather_temperature");
  if (dewpoint)
    outside_ratio = saturation_factor(outside, *dewpoint) /
                    saturation_factor(outside, outside);
  vm.system["weather_abshum"] = outside_ratio * saturation(outside);
}

void ClimateController::weather(float temperature, float rain, int condition) {
  if (!std::isfinite(temperature))
    throw std::invalid_argument("temperature must be finite");
  vm.system["weather_temperature"] = temperature;
  amount = std::isfinite(rain) ? std::clamp(rain, 0.f, 1.f) : 0.f;
  vm.system["weather_precipitation"] = amount;
  vm.locals["preciptype"] = amount > 0 ? (temperature > 0 ? 1.f : 2.f) : 0.f;
  vm.locals["streetcond"] = static_cast<float>(std::clamp(condition, 0, 2));
  atmosphere();
  exposure();
}

void ClimateController::humidity(float fraction) {
  if (!std::isfinite(fraction))
    throw std::invalid_argument("humidity must be finite");
  dewpoint.reset();
  outside_ratio = std::clamp(fraction, 0.f, 1.f);
  atmosphere();
}

void ClimateController::dew(float temperature) {
  if (!std::isfinite(temperature))
    throw std::invalid_argument("dew point must be finite");
  dewpoint = temperature;
  atmosphere();
}

void ClimateController::wind(float x, float z) {
  if (!std::isfinite(x) || !std::isfinite(z))
    throw std::invalid_argument("wind must be finite");
  wind_x = std::clamp(x, -100.f, 100.f);
  wind_z = std::clamp(z, -100.f, 100.f);
  exposure();
}

void ClimateController::exposure() {
  if (!owns_precipitation)
    return;
  const auto type = read("preciptype");
  if (type == 0 || amount == 0) {
    vm.locals["preciprate"] = -.05f;
    return;
  }
  // TRoadVehicle::front_window_vector is defined in authored X,Y,Z
  // (right, forward, above). Rotate into the native Y-up frame.
  const auto pose = state.transform();
  const Point3 normal = normalized(pose.vector({0, .174f, .985f}), {0, 0, 1});
  const Point3 velocity = pose.vector({0, 0, state.speed});
  const Point3 precipitation{
      wind_x, type == 1 ? -2.f - 3.f * amount : -1.1111112f, wind_z};
  const float incoming = std::max(0.f, dot(velocity - precipitation, normal));
  vm.locals["preciprate"] = .2f * incoming * amount * amount;
}

void ClimateController::before_frame() { exposure(); }

void ClimateController::after_frame(int elapsed) {
  if (owns_ratio) {
    const auto temp = read("cabinair_temp");
    vm.locals["cabinair_relhum"] = read("cabinair_abshum") / saturation(temp);
  }
  for (auto &[key, ticks] : held) {
    ticks = std::max(0, ticks - elapsed);
    if (ticks == 0)
      send(key);
  }
  std::erase_if(held, [](const auto &key) { return key.second == 0; });
  if (washer_ticks > 0) {
    washer_ticks = std::max(0, washer_ticks - elapsed);
    if (washer_ticks == 0)
      send("cp_wischer_wascher_button_off");
  }
}

Climate ClimateController::snapshot() const {
  Climate c;
  c.cabin_temperature = read("cabinair_temp");
  c.absolute_humidity = read("cabinair_abshum");
  c.relative_humidity = read("cabinair_relhum");
  c.outside_temperature = vm.system.at("weather_temperature");
  c.outside_absolute_humidity = vm.system.at("weather_abshum");
  c.outside_relative_humidity = outside_ratio;
  c.precipitation_rate = read("preciprate");
  c.heater = heater != nullptr;
  c.heater_on = heater && read(heater) != 0;
  c.fan = panel || fan.button || fan_switch || screen || front_vent || clayton;
  c.temperature_control = panel || temperature.button || screen;
  c.defrost = panel || defrost.button || front_vent;
  c.defrost_on = front_vent ? read("cp_windshieldheat_targeton") != 0
                 : panel    ? read("heater_def") != 0
                            : c.defrost && read(defrost.field.c_str()) > .5f;
  if (panel) {
    c.fan_setting = read("heater_speedmode_sel") / (mmc ? 2.5f : 3.f);
    c.temperature_setting = read("heater_temp_sel");
  } else if (screen) {
    c.fan_setting = read("heating_fan");
    c.temperature_setting = read("heating_radiator");
  } else {
    if (front_vent)
      c.fan_setting = static_cast<float>(vent_selector()) / 3;
    else if (clayton)
      c.fan_setting = read("cp_cabfan_sw") / 2;
    else if (fan.button)
      c.fan_setting = read(fan.field.c_str());
    else if (fan_switch && read("driversfanmasterswitchstate") != 0)
      c.fan_setting = read("driversfanspeedswitchstate") != 0 ? 1.f : .5f;
    if (temperature.button)
      c.temperature_setting = read(temperature.field.c_str());
    if (chicago)
      c.temperature_setting = .5f * (c.temperature_setting + 1);
  }
  c.fan_setting = std::clamp(c.fan_setting, 0.f, 1.f);
  c.temperature_setting = std::clamp(c.temperature_setting, 0.f, 1.f);
  c.aircon = aircon != nullptr;
  c.aircon_on = aircon && read(aircon) != 0;
  c.stop_brake = stop != nullptr;
  c.stop_brake_on = stop && read(stop) != 0;
  c.stop_brake_active = read("bremse_halte") != 0 ||
                        read("c2_bremse_haltestellenbremse") != 0 ||
                        read("bremse_small_handbrake_on") != 0;
  c.wiper_modes = wipers == Wipers::None ? 0 : 3;
  c.wiper_mode = mode();
  c.washer = washer != nullptr;
  c.washing = washer && read(washer) != 0;
  c.wiper_position = std::clamp(
      std::max({read("wiperpos"), read("wiperpos_1"), read("wiperpos_2"),
                read("wiperpos_l"), read("wiperpos_r"), read("wiper_anim_l"),
                read("wiper_anim_r")}),
      0.f, 1.f);
  return c;
}
} // namespace openbus::vehicle::detail
