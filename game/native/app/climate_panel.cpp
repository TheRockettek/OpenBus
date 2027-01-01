#include "climate_panel.hpp"
#include "canvas.hpp"

#include <algorithm>
#include <cstdio>

namespace openbus::app {
namespace {
using Air = vehicle::Climate;
constexpr float width = 564, height = 606, top = 148, stride = 46;
constexpr int count = 8;

struct Row {
  const char *name;
  bool available;
  std::string value;
  std::string_view less, more;
};
std::string percent(float value) {
  return std::to_string(std::lround(value * 100)) + "%";
}
std::string temperature(float degrees) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.1f °C", static_cast<double>(degrees));
  return buf;
}
std::string toggle(bool value) { return value ? "On" : "Off"; }
Row row(const Session &sim, const Air &a, int id, bool doors = false) {
  if (doors) {
    if (id < 5) {
      constexpr std::array names{"Door 1    Front", "Door 2", "Door 3",
                                 "Door 4", "Door 5"};
      constexpr std::array actions{"door_1", "door_2", "door_3", "door_4",
                                   "door_5"};
      const auto i = static_cast<std::size_t>(id);
      const auto f = sim.bus->door_opening(i + 1);
      return {names[i],
              i < sim.bus->door_count(),
              f < .01f   ? "Closed"
              : f > .99f ? "Open"
                         : percent(f),
              {},
              actions[i]};
    }
    const auto e = sim.bus->equipment();
    if (id == 5)
      return {"Body height", e.kneeling,
              e.kneeling_requested ? "Lowering" : "Standard", "kneel_down",
              "kneel_up"};
    if (id == 6)
      return {"Retarder", e.retarder,
              std::to_string(e.retarder_level) + " / " +
                  std::to_string(e.retarder_levels) +
                  (e.retarder_active ? "   •   Braking" : ""),
              "retarder_less", "retarder_more"};
    return {"Drive range",
            e.ranges > 0,
            e.range ? "D" + std::to_string(e.range) : "Full",
            {},
            "range_next"};
  }
  constexpr const char *wiper[]{"Off", "Intermittent", "Normal", "Fast"};
  switch (id) {
  case 0:
    return {"Wipers", a.wiper_modes > 0, wiper[std::clamp(a.wiper_mode, 0, 3)],
            "wiper_less", "wiper_more"};
  case 1:
    return {
        "Screen wash", a.washer, a.washing ? "Washing" : "Ready", {}, "washer"};
  case 2:
    return {"Heater", a.heater, toggle(a.heater_on), {}, "heater"};
  case 3:
    return {"Fan", a.fan, percent(a.fan_setting), "fan_less", "fan_more"};
  case 4:
    return {"Temperature", a.temperature_control,
            percent(a.temperature_setting), "temp_less", "temp_more"};
  case 5:
    return {"Defrost", a.defrost, toggle(a.defrost_on), {}, "defrost"};
  case 6:
    return {"Air conditioning", a.aircon, toggle(a.aircon_on), {}, "aircon"};
  default:
    return {"Stop brake",
            a.stop_brake,
            toggle(a.stop_brake_on) +
                (a.stop_brake_active ? "   •   Holding" : ""),
            {},
            "stop_brake"};
  }
}
bool operate(Session &sim, std::string_view command) {
  if (command == "range_next") {
    const auto e = sim.bus->equipment();
    if (!e.ranges || sim.state().manual)
      return false;
    if (e.range >= e.ranges)
      return sim.gear(vehicle::Gear::Drive);
    return sim.trigger("vehicle_range_" + std::to_string(e.range + 1));
  }
  return sim.trigger("vehicle_" + std::string(command));
}
} // namespace

void ClimatePanel::move(int rows, int columns) {
  selected = (selected + rows % count + count) % count;
  column = std::clamp(column + columns, 0, 1);
}

bool ClimatePanel::shortcut(Session &sim, std::string_view action) {
  if (action.size() == 5 && action.starts_with("door") && action[4] >= '1' &&
      action[4] <= '5') {
    const auto id = action.substr(4);
    const bool ok = operate(sim, "door_" + std::string(id));
    sim.message("Door " + std::string(id) +
                (ok ? "    Command sent" : "    Unavailable or interlocked"));
    return true;
  }
  static constexpr std::string_view commands[]{
      "wiper-more", "wiper-less", "wiper-off", "washer",
      "heater",     "fan-more",   "fan-less",  "temp-more",
      "temp-less",  "defrost",    "aircon",    "stop-brake"};
  if (std::find(std::begin(commands), std::end(commands), action) ==
      std::end(commands))
    return false;
  std::string id(action);
  std::replace(id.begin(), id.end(), '-', '_');
  const bool success = operate(sim, id);
  const auto air = sim.bus->climate();
  for (int i = 0; i < count; ++i) {
    const auto r = row(sim, air, i);
    if (id != r.more && id != r.less && !(i == 0 && id == "wiper_off"))
      continue;
    sim.message(std::string(r.name) + "    " +
                (!r.available ? "Unavailable"
                 : !success   ? "At limit or interlocked"
                              : r.value));
    break;
  }
  return true;
}

void ClimatePanel::apply(Session &sim) {
  const auto r = row(sim, sim.bus->climate(), selected, doors);
  feedback_tick = sim.frame;
  accepted =
      r.available && operate(sim, column || r.less.empty() ? r.more : r.less);
}

void ClimatePanel::pointer(Session &sim, float x, float y, bool click) {
  x += width / 2;
  y += height / 2;
  if (x < 0 || x >= width || y < 0 || y >= height ||
      (y < 65 && x > width - 74)) {
    if (click)
      close();
    return;
  }
  if (y >= 11 && y <= 54 && x >= 231 && x <= 380) {
    if (click)
      change_page();
    return;
  }
  if (y < top || y >= top + stride * count)
    return;
  selected = static_cast<int>((y - top) / stride);
  column = x < width - 95 ? 0 : 1;
  if (click && x >= width - 169)
    apply(sim);
}

void ClimatePanel::draw(render::Frame &f, const Session &s) const {
  const auto a = s.bus->climate();
  Canvas c(f);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  c.window(x, y, width, height, true);
  c.text(x + 26, y + 17, 23, doors ? "Doors and drive" : "Cab and climate",
         theme::text, 203);
  c.box(x + 231, y + 14, 142, 36, theme::control);
  c.text(x + 246, y + 22, 15, doors ? "‹    Climate" : "Doors    ›",
         theme::accent, 119);
  c.text(x + 389, y + 25, 14, "LIVE    " + clock_string(s.state().time),
         theme::accent, 118);
  c.text(x + 515, y + 11, 28, "×", theme::text);
  auto air = [&](float left, std::string label, float temp, float rh) {
    c.box(left, y + 62, 253, 72, theme::control);
    c.text(left + 13, y + 70, 13, label, theme::muted);
    c.text(left + 13, y + 91, 22, temperature(temp), theme::text, 122);
    c.text(left + 137, y + 96, 15, percent(rh) + " RH", theme::accent, 100);
  };
  if (doors) {
    c.box(x + 24, y + 62, 516, 72, theme::control);
    const auto n = s.bus->door_count();
    c.text(x + 37, y + 73, 13, "OPENING BY DOOR", theme::muted);
    c.text(x + 37, y + 96, 16, std::to_string(s.route.onboard) + " on board",
           theme::text, 154);
    for (std::size_t i = 1; i <= n; ++i) {
      const auto v = s.bus->door_opening(i);
      const auto left = x + 209 + static_cast<float>(i - 1) * 65;
      c.text(left + 22, y + 71, 15, std::to_string(i),
             v > .05f ? theme::warning : theme::accent);
      c.box(left, y + 100, 54, 16, theme::surface, 3);
      const auto leaf = 26.f * (1 - v);
      if (leaf > 0) {
        c.box(left, y + 100, leaf, 16, theme::accent, 2);
        c.box(left + 54 - leaf, y + 100, leaf, 16, theme::accent, 2);
      }
    }
  } else {
    air(x + 24, "CABIN", a.cabin_temperature, a.relative_humidity);
    air(x + 287, "OUTSIDE", a.outside_temperature, a.outside_relative_humidity);
  }
  for (int i = 0; i < count; ++i) {
    const auto r = row(s, a, i, doors);
    const float next = y + top + stride * static_cast<float>(i);
    const bool focus = i == selected;
    if (focus || i % 2)
      c.box(x + 20, next, 524, 42, focus ? theme::control : theme::row);
    c.text(x + 34, next + 10, 16, r.name,
           r.available ? theme::text : theme::muted, 182);
    c.text(x + 227, next + 11, 15, r.available ? r.value : "Unavailable",
           r.available ? theme::accent : theme::muted, 162);
    auto button = [&](int side, float left, float size, const char *label) {
      const bool chosen = focus && (column == side || r.less.empty());
      c.box(left, next + 4, size, 34,
            chosen        ? theme::accent
            : r.available ? theme::hover
                          : theme::control);
      c.text(left + (size - (r.less.empty() ? 50.f : 15.f)) / 2, next + 9, 16,
             label,
             chosen        ? theme::surface
             : r.available ? theme::text
                           : theme::muted,
             size - 8);
    };
    if (r.less.empty())
      button(1, x + 401, 132,
             doors    ? (i == 7 ? "Cycle" : "Operate")
             : i == 1 ? "Wash"
                      : "Toggle");
    else {
      button(0, x + 401, 63, "−");
      button(1, x + 470, 63, "+");
    }
  }
  c.line(x + 25, y + 526, x + 539, y + 526, theme::control);
  std::string feedback;
  if (s.frame - feedback_tick < 75)
    feedback =
        accepted ? "Command sent" : "Unavailable, at limit or interlocked";
  else if (doors)
    feedback = std::string("Stop brake    ") +
               (a.stop_brake_active ? "Holding" : "Released") +
               "       Parking brake    " + toggle(s.state().parking_brake);
  else
    feedback = "Wiper travel    " + percent(a.wiper_position) +
               "       Stop brake    " +
               (a.stop_brake_active ? "Holding" : "Released");
  c.text(x + 27, y + 538, 15, feedback,
         !accepted && s.frame - feedback_tick < 75 ? theme::warning
                                                   : theme::text,
         512);
  c.text(
      x + 27, y + 570, 14,
      "↑ ↓   Row    ← →   Key    Enter   Apply    PgDn   Page    Esc   Close",
      theme::muted, 512);
}
} // namespace openbus::app
