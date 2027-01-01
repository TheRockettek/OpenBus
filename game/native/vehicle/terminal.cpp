#include "terminal.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace openbus::vehicle::detail {
namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

std::string line_text(std::string value, int number) {
  if (!number)
    return {};
  const auto first = value.find_first_not_of(" 0");
  if (first == value.npos)
    return std::to_string(number);
  value.erase(0, first);
  value.erase(std::remove(value.begin(), value.end(), ' '), value.end());
  return value;
}

std::string fare_text(const VehicleHost &host, int index,
                      std::string title = {}) {
  if (!host.tickets || index < 0 ||
      static_cast<std::size_t>(index) >= host.tickets->size())
    return title;
  const auto &fare = host.tickets->at(static_cast<std::size_t>(index));
  if (title.empty())
    title = to_utf8(fare.display_name);
  while (!title.empty() && title.back() == ' ')
    title.pop_back();
  std::array<char, 64> price{};
  const auto [end, ec] =
      std::to_chars(price.data(), price.data() + price.size(), fare.value,
                    std::chars_format::fixed, 2);
  if (ec == std::errc{})
    title += ' ' + std::string(price.data(), end);
  return title;
}

} // namespace

TerminalController::TerminalController(const Program &program_,
                                       Machine &machine, VehicleHost &host_,
                                       State &state_)
    : program(program_), vm(machine), host(host_), state(state_) {
  const auto &blocks = program.blocks;
  const auto uses = [&](const char *name, std::string_view field) {
    const auto b = blocks.find(name);
    return b != blocks.end() &&
           std::ranges::any_of(
               b->second.instructions,
               [field](const Instruction &op) { return op.name == field; });
  };
  ibis = blocks.contains("trigger:ibis_setmode_linie_kurs") &&
         blocks.contains("trigger:ibis_eingabe");
  efad = blocks.contains("trigger:efad_kok") &&
         blocks.contains("trigger:efad_toggleticket") &&
         blocks.contains("macro:efad_frame");
  printer = blocks.contains("trigger:ticketprinter_button_enter") &&
            blocks.contains("trigger:ticketprinter_button_ticket_0");
  vix = printer &&
        uses("trigger:ticketprinter_power", "ticketprinter_elec_main") &&
        uses("trigger:ticketprinter_ident", "ticketprinter_agentcard") &&
        uses("trigger:ticketprinter_button_ticket_4",
             "ticketprinter_screen_index");
  ycv = !blocks.contains("macro:t_ticketprinter") &&
        uses("macro:ticketerinitialisedframe", "giventicket") &&
        uses("trigger:clickedlogoncard", "t_iscardonpad") &&
        blocks.contains("trigger:clickedscanpromptskip") &&
        uses("init", "t_driverloginpin") &&
        uses("macro:processinput", "t_driverloginpin");
  ticketer = blocks.contains("trigger:t_issuetickettapped") &&
             blocks.contains("trigger:t_getticket") &&
             (blocks.contains("macro:t_ticketprinter") || ycv);
  atron = uses("macro:atron_frame", "atron_printer") &&
          uses("trigger:atron_t_r3", "atron_tickettyp") &&
          blocks.contains("trigger:atron_t_ok") &&
          blocks.contains("trigger:atron_toggleticket");
  // Non-London Gen 3 lists both machines but operates the Ticketer.
  wayfarer =
      !ticketer &&
      uses("macro:wf150_processticketinput", "wf150_ticketpreselection") &&
      uses("macro:wf150_processinput", "wf150_driverid") &&
      blocks.contains("trigger:wf150_getticket") &&
      blocks.contains("trigger:wf150_num_ent");
  afr4 = blocks.contains("trigger:afr4_bt_ok_klein") &&
         blocks.contains("trigger:afr4_bt_ticket") &&
         blocks.contains("trigger:afr4_bt_ticket_4");
  if (printer) {
    for (std::size_t i = 0; i < fare_keys.size(); ++i) {
      const auto name = "ticketprinter_button_ticket_" + std::to_string(i);
      if (blocks.contains("trigger:" + name))
        fare_keys[i] = name;
    }
  } else if (ticketer) {
    for (std::size_t i = 0; i < fare_keys.size(); ++i) {
      const auto name = "t_ticket" + std::to_string(i) + "tapped";
      if (blocks.contains("trigger:" + name))
        fare_keys[i] = name;
    }
  } else if (atron) {
    constexpr std::array<unsigned, 9> slots{3, 4, 5, 12, 15, 2, 0, 13, 14};
    for (std::size_t i = 0; i < slots.size(); ++i)
      if (slots[i])
        fare_keys[i] = std::string("atron_t_") + (slots[i] > 10 ? "l" : "r") +
                       std::to_string(slots[i] % 10);
  } else if (afr4) {
    // In category zero the five physical keys are ordered normal,
    // reduced, short, short reduced, day. The fare pack uses indices
    // 0, 3, 1, 4, 2 for those slots.
    constexpr std::array<unsigned, 5> slots{0, 2, 4, 1, 3};
    for (std::size_t i = 0; i < slots.size(); ++i)
      fare_keys[i] = "afr4_bt_ticket_" + std::to_string(slots[i]);
  } else if (efad) {
    // Map each EFAD sale button by its literal assignment. This
    // follows the pack's index regardless of caption or language.
    using K = Instruction::Kind;
    for (const auto &[name, block] : blocks) {
      if (!name.starts_with("trigger:efad_k") || name.ends_with("_off"))
        continue;
      const auto &code = block.instructions;
      for (std::size_t i = 1; i < code.size(); ++i) {
        if (code[i].kind != K::Store || code[i].name != "efad_tickettyp" ||
            code[i - 1].kind != K::Number)
          continue;
        const float n = code[i - 1].number;
        if (!(n >= 0 && n < static_cast<float>(fare_keys.size()) &&
              std::trunc(n) == n))
          continue;
        auto &key = fare_keys[static_cast<std::size_t>(n)];
        if (key.empty() || name.substr(8) < key)
          key = name.substr(8);
      }
    }
  }
  for (std::size_t i = 0; i < fare_keys.size(); ++i) {
    bool available =
        !fare_keys[i].empty() && blocks.contains("trigger:" + fare_keys[i]);
    if (wayfarer) {
      // The fourth visible row is also the selection key after
      // each downward scroll. No scrolling is needed for 0..3.
      const auto slot = std::min<std::size_t>(i, 3) + 2;
      available = blocks.contains("trigger:wf150_t_" + std::to_string(slot)) &&
                  (i < 4 || (blocks.contains("trigger:wf150_num_up") &&
                             blocks.contains("trigger:wf150_num_down")));
    }
    if (available)
      fare_mask |= static_cast<std::uint16_t>(1u << i);
  }
}

int TerminalController::number(const char *id, int fallback) const {
  const auto it = vm.locals.find(id);
  if (it == vm.locals.end() ||
      !(it->second >= -0x1p31f && it->second < 0x1p31f))
    return fallback;
  return static_cast<int>(it->second);
}

std::string TerminalController::display(const char *id) const {
  const auto it = vm.string_vars.find(id);
  if (it == vm.string_vars.end())
    return {};
  auto s = to_utf8(it->second);
  std::replace(s.begin(), s.end(), '@', '\n');
  while (!s.empty() &&
         (s.back() == ' ' || s.back() == '\n' || s.back() == '\r'))
    s.pop_back();
  return s;
}

int TerminalController::mode() const {
  return number(efad    ? "efad_modus"
                : atron ? "atron_modus"
                : afr4  ? "afr4_display_panel"
                        : "ibis_mode");
}

Terminal TerminalController::snapshot() const {
  Terminal t;
  t.ibis = ibis;
  t.efad = efad;
  t.ticketer = ticketer;
  t.afr4 = afr4;
  t.atron = atron;
  t.wayfarer = wayfarer;
  t.printer = printer || efad || ticketer || afr4 || atron ||
              (wayfarer && !number("wf150_isaol"));
  t.fare_mask = t.printer ? fare_mask : 0;
  t.mode = mode();
  t.line = number(efad ? "efad_int_linie" : "ibis_liniekurs");
  t.route = number("ibis_route");
  t.destination = number("ibis_terminuscode");
  if (atron) {
    const auto buffer = display("atron_input");
    t.digits = static_cast<int>(std::min<std::size_t>(buffer.size(), 32));
    if (t.digits)
      std::from_chars(buffer.data(), buffer.data() + buffer.size(), t.input);
    t.panel = display("atron_d_zeile2");
    t.interior = display("atron_d_stop");
    if (t.panel.empty())
      t.panel = t.interior;
    if (t.panel.empty())
      t.panel = display("atron_d_datumuhr");
    t.printing =
        number("atron_printer") || (t.mode == 3 && number("atron_t_ok"));
    t.fare = t.mode == 3 || t.printing ? number("atron_tickettyp", -1)
                                       : number("giventicket", -1);
    t.ticket_display = display("atron_d_zeile3");
    if (t.ticket_display.empty() && t.fare >= 0)
      t.ticket_display = fare_text(host, t.fare);
  } else if (afr4) {
    t.printing = number("afr4_ticket_druckt") != 0;
    t.fare = t.mode == 12 || t.printing ? number("afr4_ticket_index", -1)
                                        : number("giventicket", -1);
    t.panel = display("afr4_ticket_name");
    if (t.fare >= 0)
      t.ticket_display = fare_text(host, t.fare, t.panel);
    else
      t.panel.clear();
  } else if (efad) {
    const auto buffer = display("efad_numinput");
    t.digits = static_cast<int>(std::min<std::size_t>(buffer.size(), 32));
    if (t.digits)
      std::from_chars(buffer.data(), buffer.data() + buffer.size(), t.input);
    const auto lower = display("efad_dzeile2");
    t.panel = display("efad_dzeile1");
    t.interior = display("efad_dstop");
    if (t.panel.empty())
      t.panel = t.interior;
    if (!lower.empty()) {
      if (!t.panel.empty())
        t.panel += '\n';
      t.panel += lower;
    }
    t.printing =
        number("efad_printer") != 0 || (t.mode == 9 && number("efad_kok") != 0);
    t.fare =
        t.mode == 9 ? number("efad_tickettyp", -1) : number("giventicket", -1);
    t.ticket_display = display("efad_drow2s");
    const auto price = display("efad_dpreis");
    if (!price.empty())
      t.ticket_display += ' ' + price;
    if (t.ticket_display.empty())
      t.ticket_display = lower;
  } else {
    t.input = number("ibis_input");
    t.digits = number("ibis_input_count");
    t.panel = display("ibis");
    t.interior = display("ibis_cabindisplay");
    if (wayfarer) {
      t.printing = number("wf150_isprintingticket") != 0;
      t.fare = number("wf150_ticketpreselection", -1);
      if (t.fare < 0)
        t.fare = number("wf150_ticketselection", -1);
      t.ticket_display = fare_text(host, t.fare);
      if (t.ticket_display.empty())
        t.ticket_display = display("150_line1");
    } else if (printer || ticketer) {
      t.fare = number("ticketprinter_ticket_preselection", -1);
      if (t.fare < 0)
        t.fare = number("ticketprinter_ticket_selection", -1);
      t.printing = number("ticketprinter_druckt") != 0;
      t.ticket_display = display("ticketprinter_display");
      if (ticketer) {
        if (!ibis)
          t.panel = display("t_miniscreen");
        t.ticket_display = fare_text(host, t.fare);
      } else if (vm.locals.contains("almex_ticketprinting")) {
        // ALMEX uses -1 for idle. Fare zero is a live paper job.
        const int job = number("almex_ticketprinting", -1);
        t.fare = number("giventicket", -1);
        if (t.fare < 0)
          t.fare = job;
        if (t.fare < 0)
          t.fare = number("almex_ticketselected", -1);
        if (t.fare < 0 && number("almex_mainmode") == 1)
          t.fare = number("almex_ticketdisplayed", -1);
        t.printing =
            job >= 0 || (t.fare >= 0 && number("almex_taste_enter") != 0);
      }
    }
  }
  return t;
}

std::string TerminalController::button(std::string_view id) {
  if (atron) {
    if (id.size() == 1 && digit(id.front()))
      return "atron_t_" + std::string(id);
    if (id == "cancel" || id == "clear")
      return "atron_t_c";
    if (id == "enter")
      return mode() >= 7 && mode() <= 10 ? "atron_t_r5" : "atron_t_ok";
    if (id == "print") {
      if (mode() != 3 || number("atron_printer") ||
          number("giventicket", -1) >= 0)
        return {};
      return "atron_t_ok";
    }
    if (id == "take" && number("giventicket", -1) >= 0)
      return "atron_toggleticket";
  }
  if (wayfarer) {
    if (id == "cancel")
      return "wf150_num_cancel";
    if (id == "print") {
      if (!number("wf150_issellingtickets") ||
          number("wf150_ticketpreselection", -1) < 0 ||
          number("wf150_isprintingticket") || number("giventicket", -1) >= 0)
        return {};
      return "wf150_num_ent";
    }
    if (id == "take" && number("giventicket", -1) >= 0)
      return "wf150_getticket";
  }
  if (afr4) {
    if (id.size() == 1 && digit(id.front()))
      return "afr4_bt_" + std::string(id);
    if (id == "destination")
      return "afr4_bt_ziel";
    if (id == "route")
      return "afr4_bt_routenauswahl";
    if (id == "enter")
      return "afr4_bt_ok_klein";
    if (id == "cancel" || id == "clear")
      return "afr4_bt_zurueck";
    if (id == "take" && number("giventicket", -1) >= 0)
      return "afr4_bt_ticket";
    if (id == "print") {
      if (mode() != 12 || number("afr4_ticket_druckt") ||
          number("afr4_ticket_pos"))
        return {};
      return "afr4_bt_ok_klein";
    }
  }
  if (ticketer) {
    if (ycv && id == "cancel") {
      const int i = number("ticketprinter_ticket_preselection", -1);
      if (i < 0 || static_cast<std::size_t>(i) >= fare_keys.size())
        return {};
      return fare_keys[static_cast<std::size_t>(i)];
    }
    if (ycv && id == "print" && !number("t_isinitialised"))
      return {};
    if (id == "cancel")
      return "t_ticketcleartapped";
    if (id == "print")
      return "t_issuetickettapped";
    if (id == "take" && number("giventicket", -1) >= 0)
      return "t_getticket";
    if (!ibis) {
      if (id.size() == 1 && digit(id.front()))
        return "t_" + std::string(id) + "pressed";
      if (id == "enter")
        return "t_okpressed";
      if (id == "clear")
        return "t_cpressed";
    }
  }
  if (id.size() == 1 && digit(id.front()))
    return (efad ? "efad_k" : "ibis_") + std::string(id);
  if (id == "line")
    return efad ? "efad_klikrs" : "ibis_setmode_linie_kurs";
  if (id == "route")
    return "ibis_setmode_route";
  if (id == "destination")
    return efad ? "efad_ksonderz" : "ibis_setmode_ziel";
  if (id == "enter")
    return efad ? "efad_kok" : "ibis_eingabe";
  if (id == "clear")
    return efad ? "efad_kentf" : "ibis_loeschen";
  if (id == "next")
    return efad ? "efad_kup" : "ibis_vor";
  if (id == "previous")
    return efad ? "efad_kdown" : "ibis_rueck";
  if (id == "silent")
    return "ibis_vor_stumm";
  if (id == "cancel")
    return efad ? "efad_knein" : "ticketprinter_button_cancel";
  if (id == "take") {
    if (number("giventicket", -1) < 0)
      return {};
    if (!program.blocks.contains("trigger:ticketprinter_getticket") &&
        program.blocks.contains("trigger:ticketer_taketicket"))
      return "ticketer_taketicket";
    return efad ? "efad_toggleticket" : "ticketprinter_getticket";
  }
  if (id == "print") {
    if (efad && (mode() != 9 || number("efad_printer")))
      return {};
    return efad ? "efad_kok" : "ticketprinter_button_enter";
  }
  if (id.starts_with("fare_") && (id.size() == 6 || id.size() == 7)) {
    std::size_t index = 0;
    const auto end = id.data() + id.size();
    const auto [ptr, ec] = std::from_chars(id.data() + 5, end, index);
    if (ec != std::errc{} || ptr != end || index >= fare_keys.size() ||
        (host.tickets && index >= host.tickets->size()) ||
        (afr4 && (number("afr4_ticket_kategorie") != 0 ||
                  number("afr4_ticket_druckt"))) ||
        (efad && ((mode() != 9 && mode() != 0) || number("efad_printer"))))
      return {};
    if (atron) {
      if (fare_keys[index].empty() || !number("atron_verkaufsbereit") ||
          number("atron_printer") || number("giventicket", -1) >= 0)
        return {};
      if (mode() == 2 && program.blocks.contains("trigger:atron_t_r2"))
        vm.run(program, "trigger:atron_t_r2");
      if (mode() != 1)
        return {};
    }
    if (wayfarer) {
      if (!number("wf150_issellingtickets") || number("wf150_isaol") ||
          number("wf150_isprintingticket") || number("giventicket", -1) >= 0)
        return {};
      // Locate a product in the four visible slots. Use real scroll
      // buttons and stop if the pack or this screen rejects a step.
      for (std::size_t k = 0; k < fare_keys.size(); ++k) {
        const int offset = number("wf150_ticketselectionoffset");
        if (offset < 0 || offset >= static_cast<int>(fare_keys.size()))
          return {};
        const int slot = static_cast<int>(index) - offset;
        if (slot >= 0 && slot < 4)
          return "wf150_t_" + std::to_string(slot + 2);
        const std::string scroll =
            slot < 0 ? "trigger:wf150_num_up" : "trigger:wf150_num_down";
        if (!program.blocks.contains(scroll))
          return {};
        vm.run(program, scroll);
        if (program.blocks.contains(scroll + "_off"))
          vm.run(program, scroll + "_off");
        if (offset == number("wf150_ticketselectionoffset"))
          return {};
      }
      return {};
    }
    return fare_keys[index];
  }
  return {};
}

bool TerminalController::linked_controls() const {
  if (!host.schedule || (mode() != 0 && !(ibis && mode() == 8)))
    return false;
  if (state.line != to_utf8(host.schedule->line) ||
      state.destination != to_utf8(host.schedule->target))
    return false;
  const auto powered = [&](const char *variable) {
    auto value = vm.locals.find(variable);
    return value != vm.locals.end() && value->second > .3f;
  };
  return powered("elec_busbar_main") || powered("elfa2_initialised") ||
         powered("elfa2_powered") || (efad && powered("efad_verkaufsbereit"));
}

void TerminalController::adopt_ibis(int previous_mode) {
  // HANO waits on a status page before switching to the accepted
  // route (8) or the invalid-input page (4). Line-only input can
  // legitimately lead back to page 4 before a route has been chosen.
  if (mode() == 10) {
    if (number("ibis_next_mode", -1) != 8 &&
        !(previous_mode == 1 &&
          number("ibis_linie_complex", -1) == number("ibis_input")))
      return;
  } else if (mode() != 0 && mode() != 8)
    return;
  if (previous_mode == 1 || previous_mode == 2) {
    const int line = number("ibis_liniekurs");
    state.line = line_text(display("ibis_complex_line"), line);
    vm.string_vars["setlineto"] = from_utf8(state.line);
  }
  if (previous_mode == 1 && !number("ibis_liniekurs")) {
    state.destination.clear();
    vm.string_vars["act_route"].clear();
    return;
  }
  if (!host.depot || (previous_mode != 2 && previous_mode != 3))
    return;
  const auto &dep = *host.depot;
  if (previous_mode == 2) {
    auto &route = vm.string_vars["act_route"];
    const int index = number("ibis_routeindex", -1);
    if (index < 0 || static_cast<std::size_t>(index) >= dep.routes.size()) {
      route.clear();
      return;
    }
    route = dep.routes[static_cast<std::size_t>(index)].name;
  }
  const int index = number("ibis_terminusindex", -1);
  if (index < 0 || static_cast<std::size_t>(index) >= dep.termini.size())
    return;
  const auto &term = dep.termini[static_cast<std::size_t>(index)];
  if (term.code != number("ibis_terminuscode"))
    return;
  state.destination = to_utf8(term.name);
  vm.locals["ai_target_index"] = vm.locals["target_index_int"] =
      static_cast<float>(index);
}

// Physical mouse hits have their own release edge. Logical keyboard
// commands need one complete frame before releasing a latched button.
void TerminalController::pressed(const std::string &name, int previous_mode,
                                 bool logical) {
  if (ibis && name == "ibis_eingabe")
    adopt_ibis(previous_mode);
  if (efad && name == "efad_kok")
    efad_confirmation = previous_mode;
  // The SP panel retracts the paper and clears its selector. The
  // corresponding host-owned handover slot must also be emptied.
  if (name == "ticketer_taketicket" &&
      number("ticketprinter_ticket_pos", -1) == 0 &&
      number("ticketprinter_ticket_selection") == -1)
    vm.locals["giventicket"] = -1;
  if (!logical)
    return;
  const auto release = "trigger:" + name + "_off";
  if (program.blocks.contains(release) &&
      std::ranges::find(releases, release) == releases.end())
    releases.push_back(release);
}

void TerminalController::after_frame() {
  if (efad_confirmation == 14 && mode() != 14) {
    const int line = number("efad_int_linie");
    if (line >= 0) {
      state.line = line ? std::to_string(line) : "";
      vm.string_vars["setlineto"] = vm.string_vars["efad_linie_memory"] =
          from_utf8(state.line);
      vm.locals["ibis_liniekurs"] = static_cast<float>(line);
    }
  }
  if (efad_confirmation == 17 && mode() == 0 && host.depot) {
    const int index = number("ziel_neu", -1);
    if (index >= 0 &&
        static_cast<std::size_t>(index) < host.depot->termini.size()) {
      const auto &term = host.depot->termini[static_cast<std::size_t>(index)];
      state.destination = to_utf8(term.name);
      vm.locals["ibis_terminusindex"] = vm.locals["ai_target_index"] =
          vm.locals["ziel_memory"] = static_cast<float>(index);
      vm.locals["ibis_terminuscode"] = static_cast<float>(term.code);
    }
  }
  efad_confirmation = -1;
  for (const auto &release : releases)
    vm.run(program, release);
  releases.clear();
}

} // namespace openbus::vehicle::detail
