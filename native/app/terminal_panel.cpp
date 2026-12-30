#include "terminal_panel.hpp"
#include "canvas.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <string_view>

namespace openbus::app {
namespace {
using render::rgb;
constexpr auto lcdbg = rgb(0xb2cfaf);
constexpr float width = 948, height = 602, key_top = 207, stride = 56,
                key_height = 48;
constexpr int columns = 6, rows = 5;
struct Cell {
  float left, width;
};
constexpr Cell cells[columns] = {{26, 88},   {122, 88},  {218, 88},
                                 {314, 138}, {494, 275}, {777, 145}};
struct Key {
  const char *name;
  const char *label;
  const char *shortcut = "";
};
constexpr Key keys[rows][columns] = {{{"1", "1"},
                                      {"2", "2"},
                                      {"3", "3"},
                                      {"line", "Line", "L"},
                                      {"fare_0", "Ticket 1"},
                                      {"print", "Print", "P"}},
                                     {{"4", "4"},
                                      {"5", "5"},
                                      {"6", "6"},
                                      {"route", "Route", "R"},
                                      {"fare_1", "Ticket 2"},
                                      {"take", "Take", "K"}},
                                     {{"7", "7"},
                                      {"8", "8"},
                                      {"9", "9"},
                                      {"destination", "Sign", "Z"},
                                      {"fare_2", "Ticket 3"},
                                      {"cancel", "Cancel", "C"}},
                                     {{"clear", "Clear"},
                                      {"0", "0"},
                                      {"enter", "Enter"},
                                      {"next", "Next", "PgDn"},
                                      {"fare_3", "Ticket 4"},
                                      {"auto", "Sales", "T"}},
                                     {{"previous", "Back"},
                                      {"silent", "Silent"},
                                      {"code_prev", "Code ‹"},
                                      {"code_next", "Next code", "]"},
                                      {"fare_4", "Ticket 5"},
                                      {"finish", "Finish", "End"}}};
std::string clipped_text(std::string_view value, std::size_t row) {
  while (row--) {
    const auto pos = value.find('\n');
    if (pos == value.npos)
      return {};
    value.remove_prefix(pos + 1);
  }
  return std::string(value.substr(0, value.find('\n')));
}

std::string fare_name(const ticketing::Fare &fare) {
  return fare.english.empty() ? fare.name : fare.english;
}

constexpr int slots = 12;
int products(const Session &s, const vehicle::Terminal &t) {
  if (s.desk)
    return static_cast<int>(
        std::min<std::size_t>(slots, s.desk->tickets().size()));
  return std::min(slots, static_cast<int>(std::bit_width(t.fare_mask)));
}
int pages(const Session &s, const vehicle::Terminal &t) {
  return std::max(1, (products(s, t) + rows - 1) / rows);
}
bool available(const Session &s, const vehicle::Terminal &t,
               std::string_view name, int fare) {
  if (name.starts_with("code_"))
    return s.bus->host().depot && !s.bus->host().depot->routes.empty();
  if (name == "auto")
    return bool(s.desk);
  if (name == "finish")
    return s.desk && s.desk->sale() && !s.desk->automatic();
  if (name == "cancel" || name == "take" || name == "print")
    return t.printer;
  if (name.starts_with("fare_")) {
    return t.printer && fare >= 0 && fare < products(s, t) &&
           (t.fare_mask & (1u << fare));
  }
  if (t.atron || (t.ticketer && !t.ibis))
    return name.size() == 1 || name == "enter" || name == "clear";
  if (t.afr4)
    return name != "line" && name != "previous" && name != "next" &&
           name != "silent";
  if (name == "route" || name == "silent")
    return t.ibis;
  return t.ibis || t.efad;
}
} // namespace

void TerminalPanel::move(int dx, int dy) {
  column = (column + columns + dx % columns) % columns;
  row = (row + rows + dy % rows) % rows;
}
void TerminalPanel::switch_side() {
  column = fares() ? 3 : 4;
  row = 0;
}
void TerminalPanel::press(Session &sim) {
  const auto name = std::string_view(keys[row][column].name);
  press_tick = sim.frame;
  last_press = row * columns + column;
  rejected = true;
  const int fare = page * rows + row;
  if (!available(sim, sim.bus->terminal(), name, fare))
    return;
  if (name.starts_with("code_")) {
    const auto n = sim.bus->host().depot->routes.size();
    const bool next = name == "code_next";
    route_hint = route_hint ? (*route_hint + (next ? 1 : n - 1)) % n
                            : (next ? 0 : n - 1);
    rejected = false;
    return;
  }
  route_hint.reset();
  if (name.starts_with("fare_"))
    rejected = !sim.trigger("terminal_fare_" + std::to_string(fare));
  else if (name == "auto")
    rejected = !sim.fare(Session::FareAction::Automatic,
                         sim.desk->automatic() ? 0 : 1);
  else if (name == "finish")
    rejected = !sim.fare(Session::FareAction::Complete);
  else
    rejected = !sim.trigger("terminal_" + std::string(name));
}
void TerminalPanel::digit(Session &sim, unsigned n) {
  if (n > 9)
    return;
  if (fares()) {
    if (n < 1 || n > 5)
      return;
    column = 4;
    row = static_cast<int>(n - 1);
  } else {
    column = n ? static_cast<int>((n - 1) % 3) : 1;
    row = n ? static_cast<int>((n - 1) / 3) : 3;
  }
  press(sim);
}
void TerminalPanel::key(Session &sim, std::string_view key) {
  if (key == "fare_next" || key == "fare_prev") {
    const int count = pages(sim, sim.bus->terminal());
    page = (page + (key == "fare_next" ? 1 : count - 1)) % count;
    column = 4;
    row = 0;
    last_press = -1;
    rejected = false;
    return;
  }
  if (key == "coin_left" || key == "coin_right" || key == "coin") {
    if (!sim.desk || sim.desk->currency().coins.empty())
      return;
    auto count = sim.desk->currency().coins.size();
    if (key == "coin") {
      if (sim.desk->sale() && sim.desk->sale()->issued &&
          !sim.desk->automatic()) {
        rejected = !sim.fare(Session::FareAction::Coin, change_index);
        press_tick = sim.frame;
        last_press = -1;
      }
    } else
      change_index =
          (change_index + (key == "coin_left" ? count - 1 : 1)) % count;
    return;
  }
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < columns; ++j)
      if (keys[i][j].name == key) {
        row = i;
        column = j;
        press(sim);
        return;
      }
}
void TerminalPanel::pointer(Session &sim, float x, float y, bool click) {
  x += width / 2;
  y += height / 2;
  if (x >= 824 && x <= 922 && y >= 20 && y < 60 && click) {
    close();
    return;
  }
  if (click && y >= 74 && y < 106 && x >= 648 && x < 770 &&
      pages(sim, sim.bus->terminal()) > 1) {
    key(sim, x < 709 ? "fare_prev" : "fare_next");
    return;
  }
  if (y >= key_top && y < key_top + rows * stride) {
    const int i = static_cast<int>((y - key_top) / stride);
    if (i >= rows || y - key_top - static_cast<float>(i) * stride >= key_height)
      return;
    for (int j = 0; j < columns; ++j)
      if (x >= cells[j].left && x < cells[j].left + cells[j].width) {
        row = i;
        column = j;
        if (click)
          press(sim);
        return;
      }
  }
  if (click && y >= 503 && y < 548 && x >= 676 && x < 922)
    key(sim, x < 720 ? "coin_left" : x >= 878 ? "coin_right" : "coin");
}
void TerminalPanel::draw(render::Frame &frame, const Session &s) const {
  Canvas c(frame);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  const auto t = s.bus->terminal();
  const auto &state = s.state();
  c.window(x, y, width, height, true);
  const auto caption = t.atron      ? "ATRON"
                       : t.efad     ? "EFAD"
                       : t.afr4     ? "AFR4"
                       : t.ibis     ? "IBIS"
                       : t.ticketer ? "Ticketer"
                                    : "Vehicle";
  c.text(x + 26, y + 18, 25, std::string(caption) + " console", theme::text,
         203);
  c.text(x + 240, y + 25, 16, state.line + "   " + state.destination,
         theme::muted, 266);
  c.text(x + 526, y + 24, 16, clock_string(state.time), theme::text, 86);
  c.text(x + 622, y + 24, 16,
         std::to_string(std::lround(std::abs(s.display_speed(state.speed)))) +
             " " + s.speed_unit(),
         theme::text, 83);
  c.text(x + 714, y + 25, 14, state.parking_brake ? "PARK" : "LIVE",
         state.parking_brake ? theme::warning : theme::accent, 70);
  c.box(x + 824, y + 17, 98, 36, theme::control);
  c.text(x + 837, y + 25, 14, "Esc   Close", theme::text, 74);
  c.line(x + 26, y + 69, x + 922, y + 69, theme::control);
  c.line(x + 473, y + 85, x + 473, y + 548, theme::control);
  c.text(x + 26, y + 83, 13, "ON-BOARD DISPLAY",
         fares() ? theme::muted : theme::accent, 215);
  const bool screen = t.ibis || t.efad || t.afr4 || t.ticketer || t.atron;
  c.text(x + 334, y + 83, 13,
         screen ? "Mode   " + std::to_string(t.mode) : "Unavailable",
         theme::muted, 118);
  const int count = pages(s, t);
  c.text(x + 494, y + 83, 13,
         t.wayfarer   ? "WAYFARER"
         : t.ticketer ? "TICKETER"
                      : "TICKET PRINTER",
         fares() ? theme::accent : theme::muted, 150);
  if (count > 1) {
    c.box(x + 648, y + 74, 121, 30, theme::control);
    c.text(x + 658, y + 77, 18, "‹", theme::accent);
    c.text(x + 683, y + 81, 13,
           std::to_string(page + 1) + "  /  " + std::to_string(count),
           theme::text, 56);
    c.text(x + 751, y + 77, 18, "›", theme::accent);
  }
  c.text(x + 777, y + 83, 13,
         t.printing  ? "Printing"
         : t.printer ? "Connected"
                     : "Unavailable",
         t.printing ? theme::warning : theme::muted, 142);
  auto display = [&](float a, std::string first, std::string second) {
    c.box(a, y + 108, 427, 82, lcdbg);
    c.text(a + 15, y + 118, 21, first, theme::surface, 397);
    c.text(a + 15, y + 154, 16, second, theme::surface, 397);
  };
  auto lower = clipped_text(t.panel, 1);
  if (lower.empty())
    lower = clipped_text(t.interior, 0);
  const auto primary =
      screen ? clipped_text(t.panel, 0) : "No compatible console";
  const auto printed =
      t.printer ? clipped_text(t.ticket_display, 0) : "No compatible printer";
  display(x + 26, primary, lower);
  display(x + 494, printed, clipped_text(t.ticket_display, 1));
  auto sale = s.desk ? s.desk->sale() : nullptr;
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < columns; ++j) {
      const auto &k = keys[i][j];
      const float a = x + cells[j].left,
                  b = y + key_top + static_cast<float>(i) * stride,
                  w = cells[j].width;
      const int index = page * rows + i;
      const bool enabled = available(s, t, k.name, index);
      const bool selected = i == row && j == column;
      const bool activated =
          last_press == i * columns + j && s.frame - press_tick < 9;
      const bool preselected = j == 4 && t.fare == index;
      if (selected)
        c.box(a - 2, b - 2, w + 4, key_height + 4, theme::accent);
      const auto color = activated ? (rejected ? theme::warning : theme::accent)
                         : preselected ? lcdbg
                         : enabled     ? theme::control
                                       : theme::row;
      const auto fg = activated || preselected ? theme::surface
                      : enabled                ? theme::text
                                               : theme::disabled;
      c.box(a, b, w, key_height, color, 7);
      if (j == 4) {
        if (index >= products(s, t))
          continue;
        c.text(a + 12, b + 12, 16, std::to_string(i + 1), fg, 17);
        if (s.desk) {
          const auto &fare =
              s.desk->tickets().at(static_cast<std::size_t>(index));
          c.text(a + 37, b + 13, 15, fare_name(fare), fg, 140);
          c.text(a + 187, b + 13, 15, s.desk->format(fare.price), fg, 81);
        } else
          c.text(a + 37, b + 13, 15, "Ticket " + std::to_string(index + 1), fg,
                 215);
      } else if (j < 3) {
        if (std::string_view(k.name).size() == 1)
          c.text(a + 36, b + 7, 24, k.label, fg, 25);
        else
          c.text(a + 14, b + 12, 16, k.label, fg, 62);
      } else {
        std::string label = k.label;
        if (std::string_view(k.name) == "auto" && s.desk)
          label = s.desk->automatic() ? "Auto sale" : "Manual";
        c.text(a + 12, b + 12, 16, label, fg, w - 63);
        c.text(a + w - 43, b + 15, 13, k.shortcut, fg, 37);
      }
    }
  if (route_hint && s.bus->host().depot &&
      *route_hint < s.bus->host().depot->routes.size()) {
    const auto &route = s.bus->host().depot->routes.at(*route_hint);
    c.text(x + 26, y + 496, 13,
           "HOF   " + std::to_string(route.code) + "     •     Sign   " +
               std::to_string(route.terminus_code) + "     •     " +
               std::to_string(route.stops.size()) + " stops",
           theme::accent, 426);
    c.text(x + 26, y + 517, 17, to_utf8(route.name), theme::text, 426);
  } else {
    c.text(x + 26, y + 496, 13, "Line / course", theme::muted, 130);
    c.text(x + 177, y + 496, 13, "Route", theme::muted, 88);
    c.text(x + 294, y + 496, 13, "Destination code", theme::muted, 155);
    c.text(x + 26, y + 517, 19, std::to_string(t.line), theme::text, 136);
    c.text(x + 177, y + 517, 19, std::to_string(t.route), theme::text, 112);
    c.text(x + 294, y + 517, 19, std::to_string(t.destination), theme::text,
           137);
  }
  if (sale) {
    const auto &desk = *s.desk;
    c.text(x + 494, y + 493, 14, fare_name(desk.tickets().at(sale->ticket)),
           theme::accent, 174);
    c.text(x + 494, y + 515, 12, "Paid   " + desk.format(sale->paid),
           theme::muted, 171);
    c.text(x + 494, y + 533, 12, "Due    " + desk.format(sale->due()),
           theme::warning, 171);
    if (sale->issued && !desk.automatic() && !desk.currency().coins.empty()) {
      c.box(x + 676, y + 503, 246, 45, theme::control);
      c.text(x + 690, y + 509, 20, "‹", theme::accent);
      c.text(x + 730, y + 514, 14,
             "Return   " +
                 desk.format(desk.currency().coins.at(change_index).value),
             theme::text, 137);
      c.text(x + 899, y + 509, 20, "›", theme::accent);
    } else
      c.text(x + 690, y + 509, 14,
             desk.automatic() ? "Automatic sale"
                              : "Select fare, print and take",
             theme::muted, 224);
  } else {
    c.text(x + 494, y + 496, 13, "PASSENGER SALES", theme::muted);
    c.text(x + 494, y + 518, 16,
           s.desk ? "No sale in progress" : "No ticket pack loaded",
           theme::text, 407);
  }
  c.line(x + 26, y + 558, x + 922, y + 558, theme::control);
  const bool declined = rejected && s.frame - press_tick < 90;
  std::string hint =
      fares() ? (count > 1
                     ? "1–5  Fare    PgUp / PgDn  Page    P  Print    K  Take  "
                       "  , / .  Coin    Enter  Return coin    Tab  Console"
                     : "1–5  Fare     P  Print     K  Take     , / .  Choose "
                       "coin     Enter  Return coin     Tab  Console")
              : "0–9  Enter digits     Backspace  Clear     Enter  Confirm     "
                "PgUp / PgDn  Stop     Tab  Tickets";
  c.text(x + 26, y + 569, 14,
         declined ? "Control unavailable in this mode" : hint,
         declined ? theme::warning : theme::muted, 892);
}
} // namespace openbus::app
