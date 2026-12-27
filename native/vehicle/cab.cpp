#include "climate.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::vehicle::detail {

bool ClimateController::send(const std::string &button) {
  const auto name = "trigger:" + button;
  if (!program.blocks.contains(name))
    return false;
  vm.run(program, name);
  return true;
}

bool ClimateController::pulse(const std::string &button, int ticks) {
  if (!send(button))
    return false;
  const auto release = button + "_off";
  if (!program.blocks.contains("trigger:" + release))
    return true;
  if (!ticks)
    return send(release);
  for (auto &[key, n] : held)
    if (key == release) {
      n = ticks;
      return true;
    }
  held.emplace_back(release, ticks);
  return true;
}

ClimateController::Dial ClimateController::dial(const char *trigger,
                                                const char *field) const {
  using K = Instruction::Kind;
  if (!writes(trigger, field))
    return {};
  const auto &code =
      program.blocks.at(std::string("trigger:") + trigger).instructions;
  for (std::size_t i = 0; i + 4 < code.size(); ++i) {
    if (code[i].kind != K::System ||
        (code[i].name != "mouse_x" && code[i].name != "mouse_y") ||
        code[i + 1].kind != K::Number || !std::isfinite(code[i + 1].number) ||
        code[i + 1].number == 0 || code[i + 2].kind != K::Builtin ||
        code[i + 2].op != Op::Div || code[i + 3].kind != K::Load ||
        code[i + 4].kind != K::Builtin || code[i + 4].op != Op::Add)
      continue;
    return {trigger, field, code[i + 3].name, code[i].name == "mouse_x",
            code[i + 1].number};
  }
  return {};
}

bool ClimateController::drag(const char *button, float x, float y) {
  // Never leave synthetic movement for the next real pointer event,
  // including when an installed event handler throws an exception.
  auto &system = vm.system;
  struct Restore {
    Numbers &values;
    std::string name;
    bool present;
    float prior;
    Restore(Numbers &v, const char *id, float value)
        : values(v), name(id), present(v.contains(name)), prior(v[name]) {
      values[name] = value;
    }
    ~Restore() {
      if (present)
        values[name] = prior;
      else
        values.erase(name);
    }
  };
  Restore dx(system, "mouse_x", x), dy(system, "mouse_y", y);
  if (!send(button))
    return false;
  const std::string_view name = button;
  if (name.ends_with("_drag"))
    send(std::string(name.substr(0, name.size() - 5)) + "_off");
  return true;
}

bool ClimateController::turn(const Dial &knob, float adjustment) {
  if (!knob.button)
    return false;
  const float old = read(knob.field.c_str());
  const float low = knob.field == "cp_heat_temp" ? -1.f : 0.f;
  const float desired = std::clamp(old + adjustment * (1 - low), low, 1.f);
  if (desired == old)
    return false;
  const float motion = (desired - read(knob.base.c_str())) * knob.units;
  if (!drag(knob.button, knob.horizontal ? motion : 0,
            knob.horizontal ? 0 : motion))
    return false;
  return (read(knob.field.c_str()) - old) * adjustment > 0;
}

void ClimateController::identify() {
  const auto has = [&](const char *name) {
    return program.blocks.contains(std::string("trigger:") + name);
  };
  // The AC-equipped two-line panel's old blower trigger steps through
  // every state back to zero on one press. Its auxiliary heater key
  // operates a real latched input read by the heating frame.
  if (writes("cp_heizluefter_toggle", "cp_heizluefter_sw") &&
      !writes("ac_drv_power", "ac_power")) {
    heater = "cp_heizluefter_sw";
    heater_control = "cp_heizluefter_toggle";
  } else if (writes("taster_standheizung", "cp_taster_standheizung_target")) {
    heater = "cp_taster_standheizung_target";
    heater_control = "taster_standheizung";
  } else if (writes("cp_zusatzheizung_toggleon", "cp_zusatzheizung_targeton")) {
    heater = "cp_zusatzheizung_targeton";
    heater_control = "cp_zusatzheizung_toggleon";
  } else if (writes("cp_switch_preheat", "cp_zusatzheizung_targeton")) {
    heater = "cp_zusatzheizung_targeton";
    heater_control = "cp_switch_preheat";
  } else if (writes("cp_cabheating_sw", "cp_cabheating_sw")) {
    heater = "cp_cabheating_sw";
    heater_control = "cp_cabheating_sw";
  }
  panel = has("taster_heiz_l3") && has("taster_heiz_l0") &&
          has("taster_heiz_def") && has("taster_heiz_tp") &&
          has("taster_heiz_tm") &&
          program.blocks.contains("macro:heater_bedienfeld_frame");
  fan = dial("cp_klimator_sw_drag", "cp_klimator_sw");
  temperature = dial("cp_heizregler_temp_drag", "cockpit_heizregler_temp");
  if (!fan.button)
    fan = dial("cp_heavacknob1_drag", "cp_driver_ac_fan");
  if (!temperature.button)
    temperature = dial("cp_heavacknob2_drag", "cp_driver_ac_t");
  if (!fan.button)
    fan = dial("cp_heat_fandriver_drag", "cp_heat_fandriver");
  if (!temperature.button)
    temperature = dial("cp_heat_temp_drag", "cp_heat_temp");
  if (!temperature.button)
    temperature = dial("cp_clayton_temperature_drag", "cp_clayton_temperature");
  chicago = temperature.field == "cp_heat_temp";
  screen = has("cp_heating_fan_up") && has("cp_heating_temp_up") &&
           program.blocks.contains("macro:heating_fan_up") &&
           program.blocks.contains("macro:heating_temp_up");
  front_vent =
      writes("cp_frontventsw1_toggleon", "cp_frontventsw1_targeton") &&
      writes("cp_windshieldheat_toggleon", "cp_windshieldheat_targeton");
  clayton = writes("cp_cabfan_up_sw", "cp_cabfan_sw");
  defrost = dial("cp_heizregler_defrost_drag", "cockpit_heizregler_defrost");
  mmc = panel && writes("mmc_fanspeedswitch_up", "hvac_fanspeed_uppressed") &&
        writes("mmc_tempswitch_up", "hvac_temp_uppressed");
  fan_switch = writes("fanswitch", "driversfanmasterswitchstate") &&
               writes("fanspeedswitch", "driversfanspeedswitchstate");
  const auto cooler = [&](const char *button, const char *field) {
    if (!aircon && writes(button, field)) {
      aircon = field;
      aircon_control = button;
    }
  };
  cooler("cp_aircon_toggle", "cp_aircon");
  cooler("ac_drv_power", "ac_power");
  cooler("cp_heavac_driversac", "cp_driver_ac");
  cooler("cp_klima_toggleon", "cp_klima_targeton");
  if (writes("cp_stopbrake_toggleon", "bremse_halte_sw"))
    stop = "bremse_halte_sw";
  else if (has("bus_20h-switch")) {
    const auto enabled = program.constants.find("cockpit_has_20h_switch");
    if (writes("bus_20h-switch", "door_20h_sw") ||
        (enabled != program.constants.end() && enabled->second != 0 &&
         program.blocks.contains("macro:trg_bus_20h-switch")))
      stop = "door_20h_sw";
  }
  identify_wipers();
}

int ClimateController::vent_selector() const {
  // The three key targets describe the selected level even while an
  // electrical interlock holds the actual frontvent_mode below it.
  if (read("cp_frontventsw3_targeton") != 0)
    return 3;
  if (read("cp_frontventsw2_targeton") != 0)
    return 2;
  return read("cp_frontventsw1_targeton") != 0 ? 1 : 0;
}

bool ClimateController::ventilate(int direction) {
  if (screen || clayton) {
    const float old = snapshot().fan_setting;
    if (screen)
      pulse(direction > 0 ? "cp_heating_fan_up" : "cp_heating_fan_dn");
    else
      pulse(direction > 0 ? "cp_cabfan_up_sw" : "cp_cabfan_down_sw");
    return (snapshot().fan_setting - old) * static_cast<float>(direction) > 0;
  }
  if (front_vent) {
    const int target = vent_selector() + direction;
    if (target < 0 || target > 3)
      return false;
    for (int i = 1; i <= 3; ++i) {
      const auto key = "cp_frontventsw" + std::to_string(i);
      if (i != target && read((key + "_targeton").c_str()) != 0)
        pulse(key + "_toggleoff");
    }
    if (target != 0)
      pulse("cp_frontventsw" + std::to_string(target) + "_toggleon");
    return vent_selector() == target;
  }
  if (panel) {
    if (mmc)
      return pulse(direction > 0 ? "mmc_fanspeedswitch_up"
                                 : "mmc_fanspeedswitch_down",
                   25);
    const int next =
        static_cast<int>(std::clamp(read("heater_speedmode_sel"), 0.f, 3.f)) +
        direction;
    if (next < 0 || next > 3 || read("heater_def") != 0)
      return false;
    return pulse("taster_heiz_l" + std::to_string(next), 1);
  }
  if (fan.button)
    return turn(fan, .2f * static_cast<float>(direction));
  if (!fan_switch)
    return false;
  const auto before = snapshot().fan_setting;
  if ((direction > 0 && before >= 1) || (direction < 0 && before <= 0))
    return false;
  if (before == 0 || (before == .5f && direction < 0)) {
    if (before == 0 && read("driversfanspeedswitchstate") != 0)
      pulse("fanspeedswitch");
    pulse("fanswitch", 1);
  } else
    pulse("fanspeedswitch");
  return (snapshot().fan_setting - before) * static_cast<float>(direction) > 0;
}

bool ClimateController::command(std::string_view id) {
  if (id == "heater" && heater) {
    const auto previous = snapshot().heater_on;
    return pulse(previous && std::string_view(heater_control) ==
                                 "cp_zusatzheizung_toggleon"
                     ? "cp_zusatzheizung_toggleoff"
                     : heater_control) &&
           previous != snapshot().heater_on;
  }
  if (id == "fan_more" || id == "fan_less")
    return ventilate(id == "fan_more" ? 1 : -1);
  if (id == "temp_more" || id == "temp_less") {
    if (screen) {
      const float old = read("heating_radiator");
      return pulse(id == "temp_more" ? "cp_heating_temp_up"
                                     : "cp_heating_temp_dn") &&
             read("heating_radiator") != old;
    }
    if (mmc)
      return pulse(
          id == "temp_more" ? "mmc_tempswitch_up" : "mmc_tempswitch_down", 20);
    if (panel) {
      if (read("heater_speedmode") <= .5f || read("heater_def") != 0)
        return false;
      return pulse(id == "temp_more" ? "taster_heiz_tp" : "taster_heiz_tm", 25);
    }
    return turn(temperature, id == "temp_more" ? .2f : -.2f);
  }
  if (id == "defrost" && front_vent)
    return pulse(snapshot().defrost_on ? "cp_windshieldheat_toggleoff"
                                       : "cp_windshieldheat_toggleon");
  if (id == "defrost")
    return panel ? pulse("taster_heiz_def", 1)
                 : turn(defrost, snapshot().defrost_on ? -1.f : 1.f);
  if (id == "aircon" && aircon)
    return pulse(snapshot().aircon_on &&
                         std::string_view(aircon_control) == "cp_klima_toggleon"
                     ? "cp_klima_toggleoff"
                     : aircon_control);
  if (id == "stop_brake" && stop) {
    const bool on = read(stop) != 0;
    if (!on && std::abs(state.speed) > .2f)
      return false;
    if (std::string_view(stop) == "bremse_halte_sw")
      pulse(on ? "cp_stopbrake_toggleoff" : "cp_stopbrake_toggleon");
    else
      pulse("bus_20h-switch");
    return (read(stop) != 0) != on;
  }
  if (id == "washer" && washer) {
    if (!washer_ticks && !send("cp_wischer_wascher_button"))
      return false;
    washer_ticks = 35;
    return true;
  }
  if (id == "wiper_more" || id == "wiper_less" || id == "wiper_off")
    return wipe(id == "wiper_off" ? 0 : mode() + (id == "wiper_more" ? 1 : -1));
  return false;
}

void ClimateController::identify_wipers() {
  const auto has_number = [&](float n) {
    const auto it = program.blocks.find("trigger:kw_wipermode_up");
    return it != program.blocks.end() &&
           std::ranges::any_of(
               it->second.instructions, [n](const Instruction &op) {
                 return op.kind == Instruction::Kind::Number && op.number == n;
               });
  };
  if (writes("kw_wipermode_up", "wiper_mode_count"))
    wipers = Wipers::Step;
  else if (writes("kw_wipermode_up", "wipermode"))
    wipers = has_number(4) ? Wipers::Positive : Wipers::Signed;
  else if (writes("kw_wipermode_up", "c2_cp_scheibenwischerstufe_pos"))
    wipers = Wipers::C2;
  else if (writes("kw_wipermode_up", "cockpit_indicatorstalk_wiper_rot"))
    wipers = Wipers::Stalk;
  else if (writes("kw_wipermode_up", "cp_switch_wiper"))
    wipers = Wipers::Chicago;
  else if (writes("kw_wipermode_up", "cockpit_wischer_drehschalter_lastmode"))
    wipers = Wipers::Hamburg;
  else if (writes("kw_wipermode_up", "cp_wischer_einaus_sw"))
    wipers = has_number(-1) ? Wipers::Sequenced : Wipers::Switches;
  else if (writes("kw_wipermode_up", "cockpit_wischer_drehschalter_mode"))
    wipers = Wipers::Rotary;
  coupled_interval =
      writes("cp_wischer_intervall_toggle", "cp_wischer_schnell_sw");
  rotary_wiper =
      !writes("cp_wischer_schnell_toggle", "cp_wischer_schnell_sw") &&
      writes("cp_wiper_turnswitch_drag", "cp_wischer_schnell_sw");
  for (const auto *name :
       {"screenwash_toggle", "wiper_wet", "cp_wischer_wascher_sw",
        "wiper_wascher_sw", "c2_cp_bt_wischwasser", "cp_switch_wiper_push"}) {
    if (writes("cp_wischer_wascher_button", name)) {
      washer = name;
      break;
    }
  }
}

int ClimateController::mode() const {
  const auto index = [&](const char *name) {
    return static_cast<int>(std::clamp(read(name), -1.f, 4.f));
  };
  const auto restored = [&] {
    return index(read("wipermode") == 5 ? "wipermode_prev" : "wipermode");
  };
  switch (wipers) {
  case Wipers::None:
    return 0;
  case Wipers::Step:
    return std::clamp(index("wiper_mode_count"), 0, 3);
  case Wipers::Positive:
    return std::clamp(restored(), 0, 3);
  case Wipers::Signed: {
    const auto n = restored();
    return n < 0 ? 1 : n ? std::min(3, n + 1) : 0;
  }
  case Wipers::C2:
    return std::clamp(index("c2_cp_scheibenwischerstufe_pos"), 0, 3);
  case Wipers::Stalk:
    return std::clamp(index("cockpit_indicatorstalk_wiper_rot"), 0, 3);
  case Wipers::Chicago:
    return index("wiper_schnell_sw")     ? 3
           : index("wiper_einaus_sw")    ? 2
           : index("wiper_intervall_sw") ? 1
                                         : 0;
  case Wipers::Sequenced:
    return index("cp_wischer_einaus_sw") > 0
               ? std::min(3, index("cp_wischer_einaus_sw") + 1)
           : index("cp_wischer_intervall_sw") ? 1
                                              : 0;
  case Wipers::Switches:
    return index("cp_wischer_einaus_sw")
               ? (index("cp_wischer_schnell_sw") ? 3 : 2)
               : (index("cp_wischer_intervall_sw") ? 1 : 0);
  case Wipers::Rotary:
  case Wipers::Hamburg:
    return std::clamp(index("cockpit_wischer_drehschalter_mode"), 0, 3);
  }
  return 0;
}

bool ClimateController::wipe(int value) {
  if (value < 0 || value > 3 || wipers == Wipers::None || washer_ticks > 0 ||
      value == mode() ||
      ((wipers == Wipers::Signed || wipers == Wipers::Positive) &&
       read("wipermode") == 5))
    return false;
  if (wipers == Wipers::Switches) {
    if (coupled_interval || rotary_wiper) {
      const int detent = coupled_interval || value > 1 ? value : 1 - value;
      drag("cp_wiper_turnswitch_drag", 0,
           (read("cockpit_wischer_drehschalter") -
            static_cast<float>(detent) / 3) *
               50);
    } else {
      if ((read("cp_wischer_intervall_sw") != 0) != (value == 1))
        pulse("cp_wischer_intervall_toggle");
      if ((read("cp_wischer_einaus_sw") != 0) != (value >= 2))
        pulse("kw_wipermode_up");
      if ((read("cp_wischer_schnell_sw") != 0) != (value == 3))
        pulse("cp_wischer_schnell_toggle");
    }
  } else if (wipers == Wipers::Sequenced) {
    const int target = std::max(value - 1, 0);
    for (int i = 0;
         i < 3 && read("cp_wischer_einaus_sw") != static_cast<float>(target);
         ++i)
      pulse("kw_wipermode_up");
    if ((read("cp_wischer_intervall_sw") != 0) != (value == 1))
      pulse("cp_wischer_intervall_toggle");
  } else if (wipers == Wipers::Chicago) {
    drag("cp_switch_wiper_rot_drag",
         (static_cast<float>(value) / 3 - read("cp_switch_wiper")) * 200, 0);
  } else {
    for (int i = 0; i < 8 && mode() != value; ++i) {
      const int before = mode();
      bool more = value > before;
      if (wipers == Wipers::Signed)
        more = (value == 1 ? -1 : value) > (before == 1 ? -1 : before);
      if (wipers == Wipers::C2 || wipers == Wipers::Hamburg)
        more = true;
      if (!pulse(more ? "kw_wipermode_up" : "cp_wischer_intervall_toggle"))
        break;
      if (mode() == before && wipers != Wipers::C2)
        break;
    }
  }
  return value == mode();
}

} // namespace openbus::vehicle::detail
