#include "terminal.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::vehicle::detail {

// Run only for a service-ready start. All fields below belong to the
// local simulation scripts. Real input and cold starts use raw controls.
void TerminalController::warm_start(const Config &cfg,
                                    const std::function<void()> &tick) {
  if (!host.tickets)
    return;
  const auto press = [&](const std::string &key) {
    const auto action = "trigger:" + key;
    if (!program.blocks.contains(action))
      return false;
    vm.run(program, action);
    if (program.blocks.contains(action + "_off"))
      vm.run(program, action + "_off");
    return true;
  };
  const auto wait = [&](const char *flag, int limit) {
    for (int i = 0; i < limit && number(flag) == 0; ++i)
      tick();
    return number(flag) != 0;
  };
  const auto enter = [&](const std::string &prefix, const std::string &digits,
                         const std::string &suffix = "") {
    if (digits.empty() || digits.size() > 12 ||
        digits.find_first_not_of("0123456789") != digits.npos)
      return false;
    for (const char digit : digits)
      if (!press(prefix + digit + suffix))
        return false;
    return true;
  };
  const auto field = [&](const char *name) {
    const auto found = program.constants.find(name);
    if (found == program.constants.end())
      return std::string{};
    const auto n = found->second;
    if (!(n >= 0 && n <= 999999 && n == std::trunc(n)))
      return std::string{};
    return std::to_string(static_cast<int>(n));
  };
  if (vix) {
    // VIX has its own power switch and a simulated agent card.
    auto &v = vm.locals;
    if (v["elec_busbar_main"] <= .3f)
      return;
    if (v["ticketprinter_elec_main"] == 0)
      press("ticketprinter_power");
    auto &screen = v["ticketprinter_screen_index"];
    for (int i = 0; i < 150 && screen == 0; ++i)
      tick();
    if (screen == 1)
      press("ticketprinter_ident");
    for (int i = 0; i < 100 && screen == 1; ++i)
      tick();
    if (screen == 2) {
      press("ticketprinter_button_ticket_4");
      // One label per frame, plus a probe after the twelfth key.
      for (int i = 0;
           i < 13 && screen == 3 && v["ticketprinter_tickets_all"] == 0; ++i)
        tick();
    }
  } else if (atron) {
    // ATRON declines duty selection when the timetable is more than
    // two hours away. Preserve that page instead of forcing a sale.
    if (number("atron_ein") == 0 || number("atron_modus") != 0)
      return;
    if (number("atron_modul") == 0)
      press("atron_modul");
    if (!wait("atron_verkaufsbereit", 130) || !host.schedule ||
        host.schedule->stops.empty() || std::abs(host.delay_seconds) > 7200 ||
        cfg.selection.tour >= 999)
      return;
    if (!press("atron_t_ok"))
      return;
    tick();
    if (mode() != 7 ||
        !enter("atron_t_", std::to_string(cfg.selection.tour + 1)) ||
        !press("atron_t_r5"))
      return;
    // The route lookup first shows a short progress screen and
    // may briefly pass through selling mode before confirming duty.
    for (int i = 0; i < 350; ++i) {
      tick();
      if (mode() == 10 && number("atron_kurs_aktiviert") != 0) {
        press("atron_t_r5");
        tick();
        return;
      }
    }
  } else if (ycv) {
    // The local model declares a fictional card and a matching
    // keypad value in its own init. No external account or state.
    const auto pin = display("t_driverloginpin");
    if (pin.empty() || !wait("t_isloginentry", 1200) ||
        !press("clickedlogoncard") ||
        !wait("t_istotalsscanpromptvisible", 200) ||
        !press("clickedscanpromptskip") || !number("t_ispinentry") ||
        !enter("t_", pin, "pressed"))
      return;
    press("t_okpressed");
    tick();
  } else if (wayfarer) {
    // This generation of Wayfarer uses four scrolling product keys.
    // Use the authored simulator operator fields and selected trip.
    const auto id = field("wf150_driverid");
    const auto pin = field("wf150_driverpin");
    if (id.size() != 6 || pin.size() != 4 || cfg.selection.tour >= 999 ||
        cfg.selection.trip >= 999 || !wait("wf150_ismainmenu", 650) ||
        number("wf150_isaol"))
      return;
    const auto submit = [&](const std::string &value) {
      return enter("wf150_num_", value) && press("wf150_num_ent");
    };
    const auto route = std::to_string(std::max(number("ibis_liniekurs"), 0));
    if (!press("wf150_num_ent") || !submit(id) || !submit(pin) ||
        !number("wf150_garagepinentry") || !press("wf150_num_ent") ||
        !number("wf150_checkedbusentry") || !press("wf150_num_ent") ||
        !number("wf150_operatorentry") || !submit("0") ||
        !submit(std::to_string(cfg.selection.tour + 1)) || !submit(route) ||
        !submit(std::to_string(cfg.selection.trip + 1)))
      return;
    wait("wf150_issellingtickets", 280);
  }
}

} // namespace openbus::vehicle::detail
