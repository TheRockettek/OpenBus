#include "equipment.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::vehicle::detail {
using Kind = Instruction::Kind;

bool EquipmentController::uses(const char *button, const char *name,
                               Kind kind) const {
  const auto block = program.blocks.find(std::string("trigger:") + button);
  return block != program.blocks.end() &&
         std::ranges::any_of(block->second.instructions,
                             [&](const Instruction &op) {
                               return op.kind == kind && op.name == name;
                             });
}

EquipmentController::EquipmentController(const Program &p, Machine &m,
                                         const State &s, ScriptPolicy policy)
    : program(p), vm(m), state(s) {
  const auto macro = [&](const char *block, const char *variable,
                         Kind kind = Kind::Load) {
    const auto it = program.blocks.find(std::string("macro:") + block);
    return it != program.blocks.end() &&
           std::ranges::any_of(it->second.instructions,
                               [&](const Instruction &op) {
                                 return op.kind == kind && op.name == variable;
                               });
  };
  // The same named buttons may be empty on other variants of a model.
  // Require a store to the expected electrical or suspension request.
  const auto pair = [&](const char *down, const char *up, const char *variable,
                        int ticks = 5, int value = 1) {
    if (lower || !uses(down, variable, Kind::Store) ||
        (up && !program.blocks.contains(std::string("trigger:") + up)))
      return;
    lower = down;
    raise = up ? up : down;
    request = variable;
    pressed_value = value;
    hold_ticks = ticks;
  };
  pair("kneeldownswitch", "kneelupswitch", "kneelswitchdown", 125);
  pair("kneelswitch", nullptr, "kneel_mode");
  // Some variants wire this switch to a lamp only.
  if (macro("bremse_levelcontrol", "cp_kneeling_sw"))
    pair("cp_kneeling_toggle", nullptr, "cp_kneeling_sw");
  pair("c2_cp_bt_kneeling", nullptr, "c2_cp_kneeling");
  pair("cp_kneeling_toggleon", "cp_kneeling_toggleoff", "kneeling");
  pair("cp_kneel_down", "cp_kneel_up", "bremse_kneeling", 125);
  pair("cp_kneel_down", "cp_kneel_up", "cp_kneel_sw", 125, -1);
  pair("cp_kneel_down_toggle", nullptr, "cp_kneel_down_sw");
  pair("cp_kneel_down_toggle", "cp_kneel_up_toggle", "cp_kneel_down_mode", 125);
  pair("cp_kneeling_down", "cp_kneeling_up", "cp_kneel_down_mode", 125);
  pair("cockpit_kneel_down", "cockpit_kneel_up", "cockpit_kneeling_down", 125);
  pair("cp_kneeldn", "cp_kneelup", "buskneeling", 125, 2);
  sliding = uses("cp_kneel_down_toggle_drag", "cp_kneel_down_mode_pos",
                 Kind::Store) &&
            macro("bremse_levelcontrol", "cp_kneel_down_mode_pos");

  // A two-reservoir brake model has a fourth-tank input in its
  // ancillary controls and reads an independent VDV button. Require
  // the actual two-line plumbing and reject an existing button writer.
  if (policy == ScriptPolicy::Installed &&
      uses("cp_kneel_down_toggle", "cp_kneel_down_mode", Kind::Store) &&
      uses("cp_kneel_up_toggle", "cp_kneel_down_mode", Kind::Store) &&
      macro("trg_bus_20h-switch", "door_20h_sw", Kind::Store) &&
      macro("bremse_frame", "vdv_kneeling_man") &&
      macro("bremse_frame", "bremse_p_tank04") &&
      macro("bremse_frame", "vorratsdruck_kreis1", Kind::Store) &&
      macro("bremse_frame", "vorratsdruck_kreis2", Kind::Store) &&
      !macro("bremse_frame", "bremse_p_tank04", Kind::Store)) {
    auxiliary = std::ranges::none_of(program.blocks, [](const auto &block) {
      return std::ranges::any_of(
          block.second.instructions, [](const Instruction &op) {
            return op.kind == Kind::Store && op.name == "vdv_kneeling_man";
          });
    });
  }

  const auto switch_type = [&](Retarder type, int levels, const char *button,
                               const char *variable) {
    if (!lever && uses(button, variable, Kind::Store)) {
      retarder = type;
      stages = levels;
      lever = variable;
    }
  };
  switch_type(Retarder::Lever, 6, "retarder_aufschalten", "cp_retarder_sw");
  switch_type(Retarder::Electric, 3, "retarder_aufschalten",
              "cockpit_retarderhebel");
  switch_type(Retarder::LeverJp, 3, "retarder_wiecej", "hebel_ratardera");
  switch_type(Retarder::Rocker, 1, "cp_retarder1_toggleon",
              "cp_retarder1_targeton");
  switch_type(Retarder::Direct, 1, "cp_retarder_direkt_toggle",
              "cp_retarder_sw_direkt");

  // Distinguish selector buttons that write a forward range from
  // cosmetic buttons on D-only, rotary or old 2/D toggle selectors.
  for (const auto *name : {"automatic_1", "automatic_2", "automatic_3"}) {
    const auto option = [&](const char *key, bool expected) {
      if (!uses(name, key, Kind::Constant))
        return true;
      const auto option = program.constants.find(key);
      return (option != program.constants.end() && option->second != 0) ==
             expected;
    };
    if (!uses(name, "antrieb_getr_gangvorwahl", Kind::Store) ||
        !option("cockpit_gear_d_only", false) ||
        !option("cockpit_gangwahltaster_alt", false) ||
        (ranges == 2 && !option("cockpit_gear_3", true)))
      break;
    ++ranges;
  }
  selectable = uses("automatic_1", "cp_geartype_123", Kind::Load);
}

float EquipmentController::read(const char *name) const {
  const auto it = vm.locals.find(name);
  return it == vm.locals.end() || !std::isfinite(it->second) ? 0 : it->second;
}

bool EquipmentController::requested() const {
  if (aux_return)
    return false;
  return request && read(request) == static_cast<float>(pressed_value);
}

int EquipmentController::position() const {
  return lever ? static_cast<int>(
                     std::clamp(read(lever), 0.f, static_cast<float>(stages)))
               : 0;
}

Equipment EquipmentController::snapshot() const {
  Equipment result;
  result.kneeling = lower != nullptr;
  result.kneeling_requested = requested();
  result.suspension_left = read("axle_suspension_0_l");
  result.suspension_right = read("axle_suspension_0_r");
  result.retarder =
      lever && (retarder != Retarder::LeverJp || read("reczny_retarder") != 0);
  result.retarder_levels = result.retarder ? stages : 0;
  result.retarder_level = result.retarder ? position() : 0;
  result.retarder_active = read("antrieb_retarder") != 0 ||
                           read("retarder_active") != 0 ||
                           std::abs(read("antrieb_retardermoment")) > 1;
  if (ranges && !state.manual && (!selectable || read("cp_geartype_123") > 0)) {
    result.ranges = ranges;
    const auto value = read("antrieb_getr_gangvorwahl");
    if (value >= 2 && value <= static_cast<float>(ranges + 1) &&
        value == std::trunc(value))
      result.range = static_cast<int>(value) - 1;
  }
  return result;
}

bool EquipmentController::send(const std::string &name) {
  if (!program.blocks.contains(name))
    return false;
  vm.run(program, name);
  return true;
}

void EquipmentController::after_frame(int elapsed) {
  if (dragging) {
    if (std::abs(state.speed) <= .2f && state.engine_on && requested())
      send("trigger:cp_kneel_down_toggle_drag");
    if (read("cp_kneel_down_mode_pos") >= 1 || !requested() ||
        std::abs(state.speed) > .2f || !state.engine_on)
      remaining = 1;
  }
  if (aux_pressed && !aux_return &&
      (read(request) == 0 || read("elec_busbar_main") == 0 ||
       std::abs(state.speed) > .2f || (own_stop && read("door_20h_sw") == 0)))
    end_auxiliary();
  if (aux_return && (read("kneeling_locked") == 0 || aux_return <= elapsed)) {
    aux_return = 0;
    aux_pressed = false;
    send(std::string("trigger:") + raise);
    send(std::string("trigger:") + raise + "_off");
    if (own_stop && read("door_20h_sw") != 0)
      send("trigger:bus_20h-switch");
    own_stop = false;
  } else if (aux_return)
    aux_return -= elapsed;
  if (remaining > 0) {
    remaining = std::max(0, remaining - elapsed);
    if (remaining == 0) {
      dragging = false;
      send(release);
      release.clear();
    }
  }
}

bool EquipmentController::start_auxiliary() {
  const float supply =
      std::min(read("bremse_p_tank01"), read("bremse_p_tank02"));
  if (supply <= 550000 || read("elec_busbar_main") == 0 || aux_return)
    return false;
  if (read("bremse_halte") == 0 && read("door_20h_sw") == 0 &&
      read("bremse_halte_sw") == 0) {
    if (!send("trigger:bus_20h-switch") || read("door_20h_sw") == 0)
      return false;
    own_stop = true;
  }
  vm.locals["bremse_p_tank04"] = supply;
  vm.locals["vdv_kneeling_man"] = 1;
  aux_pressed = true;
  return true;
}

void EquipmentController::end_auxiliary() {
  // The controller restores its spring targets only while its direction
  // latch is down and the VDV button is released. Allow one frame for
  // normal operation, with a bounded wait if power or pressure was lost.
  vm.locals["vdv_kneeling_man"] = 0;
  aux_return = 50;
}

bool EquipmentController::kneel(bool down) {
  if (!lower || (down && (!state.engine_on || std::abs(state.speed) > .2f)))
    return false;
  if (requested() == down && (down || lower == raise))
    return true;
  if (auxiliary) {
    if (down && !start_auxiliary())
      return false;
    if (!down && aux_pressed) {
      if (!aux_return)
        end_auxiliary();
      return true;
    }
  }
  if (remaining) {
    send(release);
    remaining = 0;
    dragging = false;
  }
  const auto button = std::string("trigger:") + (down ? lower : raise);
  if (!send(button))
    return false;
  release = button + "_off";
  if (program.blocks.contains(release)) {
    dragging = down && sliding;
    remaining = dragging ? 250 : hold_ticks;
  }
  return requested() == down;
}

bool EquipmentController::retard(int direction) {
  if (!snapshot().retarder)
    return false;
  const int old = position();
  const bool increase = direction == 0 ? old == 0 : direction > 0;
  if (increase ? old >= stages : !old)
    return false;
  std::string button;
  switch (retarder) {
  case Retarder::None:
    return false;
  case Retarder::Direct:
    button = "cp_retarder_direkt_toggle";
    break;
  case Retarder::Rocker:
    // The dedicated off action releases this rocker. Its regular
    // _off block would undo the request immediately.
    button = increase ? "cp_retarder1_toggleon" : "cp_retarder1_toggleoff";
    break;
  case Retarder::Lever:
    if (!direction) {
      button = "cp_retarder_toggle";
      break;
    }
    [[fallthrough]];
  case Retarder::Electric:
    button = increase ? "retarder_aufschalten" : "retarder_abschalten";
    break;
  case Retarder::LeverJp:
    button = increase ? "retarder_wiecej" : "retarder_mniej";
    break;
  }
  auto press = [&] {
    if (!send("trigger:" + button))
      return false;
    if (retarder != Retarder::Rocker)
      send("trigger:" + button + "_off");
    return true;
  };
  if (!press())
    return false;
  // Stepped-only controllers have no dedicated cancel. Return to zero
  // through at most one physical release per remaining lever position.
  if (!direction && old &&
      (retarder == Retarder::Electric || retarder == Retarder::LeverJp))
    for (int i = 1; i < old && position() > 0; ++i)
      if (!press())
        break;
  const int current = position();
  if (!direction)
    return old ? !current : current > 0;
  return current == old + direction;
}

bool EquipmentController::range(int selected) {
  if (!state.engine_on || state.gear == Gear::Reverse || state.speed < -.2f ||
      selected > snapshot().ranges)
    return false;
  const auto button = "trigger:automatic_" + std::to_string(selected);
  if (!send(button))
    return false;
  send(button + "_off");
  return snapshot().range == selected;
}

bool EquipmentController::command(std::string_view name) {
  if (name == "kneel_down" || name == "kneel_up")
    return kneel(name == "kneel_down");
  if (name == "retarder")
    return retard(0);
  if (name == "retarder_more")
    return retard(1);
  if (name == "retarder_less")
    return retard(-1);
  if (name.size() == 7 && name.starts_with("range_") && name.back() >= '1' &&
      name.back() <= '3')
    return range(name.back() - '0');
  return false;
}
} // namespace openbus::vehicle::detail
