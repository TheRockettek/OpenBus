#include "interface.hpp"
#include "canvas.hpp"
#include "hud/hud.hpp"
#include "pause.hpp"

#include <iomanip>
#include <sstream>

namespace openbus::app {
std::span<const ControlHints::Shortcut> ControlHints::defaults() {
  static constexpr Shortcut shortcuts[]{{"drive", "1", "Keypad 1"},
                                        {"neutral", "2", "N", "Keypad 2"},
                                        {"reverse", "3", "R", "Keypad 3"},
                                        {"parking", "Space"},
                                        {"engine", "I"},
                                        {"clutch", "Left Ctrl"},
                                        {"select-gear0", "N", "0", "Keypad 0"},
                                        {"select-gear1", "1", "Keypad 1"},
                                        {"select-gear2", "2", "Keypad 2"},
                                        {"select-gear3", "3", "Keypad 3"},
                                        {"select-gear4", "4", "Keypad 4"},
                                        {"select-gear5", "5", "Keypad 5"},
                                        {"select-gear6", "6", "Keypad 6"},
                                        {"select-gearR", "R"},
                                        {"throttle", "W", "Up"},
                                        {"brake", "S", "Down"},
                                        {"steer-left", "A", "Left"},
                                        {"steer-right", "D", "Right"},
                                        {"front", "F"},
                                        {"rear", "G"},
                                        {"request", "B"},
                                        {"left", "Q"},
                                        {"right", "E"},
                                        {"off", "X"},
                                        {"hazards", "Z"},
                                        {"horn", "H"},
                                        {"headlights", "L"},
                                        {"high", "K"},
                                        {"cab-light", "J"},
                                        {"lights", "U"},
                                        {"wiper", "V"},
                                        {"previous", "PageUp"},
                                        {"next", "PageDown"},
                                        {"view", "Tab"},
                                        {"cab", "F2"},
                                        {"exterior", "F3"},
                                        {"passenger", "F4"},
                                        {"map", "F5", "M"},
                                        {"free-camera", "F6"},
                                        {"camera-previous", "["},
                                        {"camera-next", "]"},
                                        {"look-center", "C"},
                                        {"aids", "F8"},
                                        {"pause", "P", "Pause"},
                                        {"help", "F1"},
                                        {"stats", "F9"},
                                        {"fullscreen", "F11"},
                                        {"reset", "Home"},
                                        {"automatic", "O"},
                                        {"tickets", "T", "Insert"},
                                        {"terminal", "`", "Keypad /"},
                                        {"destination", "Delete"},
                                        {"timetable", "Backspace"},
                                        {"climate", "Y", "Keypad ."},
                                        {"report", "/"},
                                        {"kneel-down", ";"},
                                        {"kneel-up", "'"},
                                        {"range-next", "0", "Keypad 0"},
                                        {"retarder-less", "-", "Keypad -"},
                                        {"retarder-more", "=", "Keypad +"},
                                        {"retarder", "\\"},
                                        {"doors", "G", {}, {}, 1},
                                        {"workshop", "I", {}, {}, 1},
                                        {"mouse-drive", "O", {}, {}, 1},
                                        {"settings", "F2", {}, {}, 1},
                                        {"coupling", "F3", {}, {}, 1},
                                        {"weather", "F6", {}, {}, 1},
                                        {"chart", "F9", {}, {}, 1}};
  return shortcuts;
}

ControlHints::ControlHints() {
  for (const auto &key : defaults())
    labels.emplace(key.action,
                   (key.shift ? "Shift+" : "") + std::string(key.primary));
}

std::string ControlHints::format(std::string_view pattern) const {
  std::string result;
  while (!pattern.empty()) {
    const auto start = pattern.find('{');
    result += pattern.substr(0, start);
    if (start == pattern.npos)
      break;
    pattern.remove_prefix(start + 1);
    const auto end = pattern.find('}');
    result += labels.at(pattern.substr(0, end));
    pattern.remove_prefix(end + 1);
  }
  return result;
}

long speed_limit_label(float display_speed) {
  return 5 * std::lround(display_speed / 5.f);
}

DrivingHeader DrivingHeader::fit(float width, float height, float route_height,
                                 float status_height,
                                 std::span<const MirrorPanel> glass,
                                 bool center_badge, float margin, float inset) {
  constexpr float gap = 12;
  margin = std::min(
      margin, std::max(0.f, (width - route_width - status_width - gap) / 2));
  inset = std::min(
      inset,
      std::max(0.f, (height - std::max(route_height, status_height)) / 2));
  // Search inward from each corner. Rounding outwards prevents small cab
  // movements from shifting text by a fraction of a pixel every frame.
  // The lesson badge is also a pointer target. Preserve its position and
  // move the driving aids below it if there is no space on either side.
  for (const float y : {inset, std::max(100.f, inset)}) {
    if (y != inset && !center_badge)
      break;
    for (const float scale : {1.f, .92f, .84f, .76f, .68f}) {
      float left = margin, right = width - margin;
      bool moved;
      do {
        moved = false;
        for (const auto &panel : glass) {
          if (panel.bottom * height <= y - gap)
            continue;
          const float start = panel.left * width - gap;
          const float end = panel.right * width + gap;
          if (panel.top * height < y + route_height * scale + gap &&
              start < left + route_width * scale && left < end) {
            left = 8 * std::ceil(end / 8);
            moved = true;
          }
          if (panel.top * height < y + status_height * scale + gap &&
              start < right && right - status_width * scale < end) {
            right = 8 * std::floor(start / 8);
            moved = true;
          }
        }
      } while (moved &&
               left + (route_width + status_width) * scale + gap <= right);
      const float route_end = left + route_width * scale;
      const float clock_start = right - status_width * scale;
      if (center_badge && y < 100 &&
          (route_end > width / 2 - 172 || clock_start < width / 2 + 172))
        continue;
      if (route_end + gap <= clock_start)
        return {left, clock_start, scale, y};
    }
  }
  // An extreme zoom can fill the entire viewport with one mirror. Keep both
  // instruments legible and separate at the edges until the view clears.
  return {margin, width - margin - status_width * .76f, .76f, inset};
}

namespace {
using render::rgb;
std::string metres(float distance) {
  if (distance < 1000)
    return std::to_string(std::lround(distance)) + " m";
  std::ostringstream os;
  os << std::fixed << std::setprecision(1) << distance * .001f << " km";
  return os.str();
}

std::string tenths(float value) {
  if (value < 0)
    return "—";
  std::ostringstream out;
  out << std::fixed << std::setprecision(1) << value;
  return out.str();
}

void journey_header(render::Frame &frame, const Session &sim,
                    const Presentation &scene,
                    const vehicle::Equipment &equipment,
                    std::string_view automatic, bool center_badge,
                    const Options &layout_options) {
  using Align = render::Overlay::Align;
  const auto &s = sim.state();
  const auto &rt = sim.route;
  const auto &host = sim.bus->host();
  const auto &game = sim.landscape.map;
  const bool arrival = host.schedule && !rt.complete &&
                       host.next_stop < host.schedule->stops.size();
  const bool extra = equipment.kneeling_requested || equipment.retarder_level ||
                     equipment.retarder_active;
  constexpr float base = 72, row = 28;
  const float route_height =
      base + (arrival ? row : 0) + (rt.services.empty() ? 0 : row);
  const float status_height = base + (automatic.empty() ? 0 : row) +
                              (scene.substitute() ? row : 0) +
                              (extra ? row : 0);
  Canvas c(frame, true);
  const auto first = frame.ui.items.size();
  const auto glass = scene.visible_glass();
  // Keep the standard pair together when the cab glass leaves a narrow gap.
  // Independently positioned panels use the same placement as custom labels.
  const auto unchanged = [&](std::string_view kind, int anchor) {
    const auto &items = layout_options.hud;
    const auto it = std::ranges::find(items, kind, &HudItem::kind);
    return it != items.end() && it->visible && !it->free &&
           it->width == it->default_width() &&
           it->height == it->default_height() && it->anchor == anchor &&
           it->x == 0 && it->y == 0 && it->scale == 100;
  };
  const bool paired = layout_options.hud_avoid_mirrors &&
                      unchanged("route", 0) && unchanged("status", 2);
  float x = 0, y = 0, right = 0;
  if (paired) {
    const auto layout = DrivingHeader::fit(
        c.w, c.h, route_height, status_height, glass, center_badge,
        float(layout_options.hud_padding_x) / c.scale,
        float(layout_options.hud_padding_y) / c.scale);
    c.scale *= layout.scale;
    x = layout.route_x / layout.scale;
    y = layout.y / layout.scale;
    right = layout.status_x / layout.scale;
  }
  constexpr float route_width = DrivingHeader::route_width;
  constexpr float status_width = DrivingHeader::status_width;
  const auto divider = [&](float left, float top, float width) {
    c.line(left + 14, top, left + width - 14, top, theme::line);
  };
  c.box(x, y, route_width, route_height, theme::hud);
  const bool line = !s.line.empty();
  if (line) {
    c.box(x + 14, y + 10, 53, 28, theme::accent);
    c.text(x + 17, y + 12, 19, s.line, theme::surface, 47, Align::Center);
  }
  auto destination = s.destination.empty() ? game.friendly_name : s.destination;
  if (line && destination.size() > s.line.size() + 1 &&
      destination.starts_with(s.line) && destination[s.line.size()] == ' ')
    destination.erase(0, s.line.size() + 1);
  const float indent = line ? 79.f : 14.f;
  c.text(x + indent, y + 10, 20, destination, theme::text,
         route_width - indent - 14);
  const bool distance = rt.current() && !rt.complete;
  const auto next =
      s.stop.empty()
          ? game.spawns[sim.landscape.start].name
          : (rt.complete ? "Service complete"
             : rt.waypoint(rt.index)
                 ? (rt.waypoint_halt(rt.index) ? "Halt   " : "Via   ") + s.stop
                 : "Next   " + s.stop);
  c.text(x + 14, y + 45, 15, next, theme::muted,
         distance ? 270.f : route_width - 28);
  if (distance)
    c.text(x + 290, y + 44, 16, metres(rt.distance), theme::accent, 78,
           Align::Right);
  float top = y + base;
  if (arrival) {
    const auto &stop = host.schedule->stops[host.next_stop];
    const auto delay =
        std::lround(host.delay_seconds + stop.departure - stop.arrival);
    const auto seconds = std::abs(delay);
    std::ostringstream label;
    label << (delay > 0 ? "Late " : delay < 0 ? "Early " : "On time ");
    if (seconds >= 3600)
      label << seconds / 3600 << ':' << std::setw(2) << std::setfill('0');
    label << seconds / 60 % 60 << ':' << std::setw(2) << std::setfill('0')
          << seconds % 60;
    divider(x, top, route_width);
    c.text(x + 14, top + 5, 14, "Next stop arrival", theme::muted, 168);
    c.text(x + 190, top + 5, 14, label.str(),
           delay > 0 ? theme::warning : theme::accent, 178, Align::Right);
    top += row;
  }
  if (!rt.services.empty()) {
    const auto &leg = rt.services.at(rt.service);
    divider(x, top, route_width);
    c.text(x + 14, top + 5, 14,
           "Leg " + std::to_string(rt.service + 1) + " of " +
               std::to_string(rt.services.size()) + "    •    Trip " +
               std::to_string(leg.trip),
           theme::muted, 168);
    c.text(x + 190, top + 5, 14,
           rt.layover > 0 ? "Depart in " + clock_string(std::ceil(rt.layover))
                          : "Due " + clock_string(leg.arrival),
           rt.layover > 0 ? theme::warning : theme::accent, 178, Align::Right);
  }

  if (!paired)
    place_hud(frame, layout_options, glass, "route", first,
              {x, y, route_width, route_height});
  const auto clock_start = frame.ui.items.size();
  c.box(right, y, status_width, status_height, theme::hud);
  c.text(right + 14, y + 10, 21, clock_string(s.time), theme::text, 130);
  c.text(right + 151, y + 15, 15,
         std::to_string(std::lround(sim.options.temperature)) + " °C",
         theme::accent, 75, Align::Right);
  c.text(right + 14, y + 45, 14, game.friendly_name, theme::muted, 144);
  c.text(right + 163, y + 45, 14, std::to_string(rt.onboard) + " pax",
         theme::muted, 63, Align::Right);
  top = y + base;
  const auto status = [&](const std::string &value, render::Color color) {
    divider(right, top, status_width);
    c.text(right + 14, top + 5, 14, value, color, status_width - 28);
    top += row;
  };
  if (!automatic.empty())
    status("Auto    " + std::string(automatic), theme::accent);
  if (scene.substitute())
    status(scene.body_source() == "hybrid" ? "Supplemented interior"
                                           : "Substitute vehicle body",
           theme::warning);
  if (extra) {
    const auto label =
        equipment.kneeling_requested
            ? "Kneeling requested"
            : "Retarder   " + std::to_string(equipment.retarder_level) +
                  (equipment.retarder_active ? "    Braking" : "    Set");
    status(label, equipment.retarder_active ? theme::accent : theme::warning);
  }
  if (!paired)
    place_hud(frame, layout_options, glass, "status", clock_start,
              {right, y, status_width, status_height});
}

void gauges(render::Frame &frame, Minimap &map, const ControlHints &k,
            const Session &sim, const Presentation &scene,
            std::string_view automatic, bool center_badge,
            const Options &layout_options) {
  Canvas c(frame, true);
  auto &s = sim.state();
  const auto &rt = sim.route;
  const auto first = frame.ui.items.size();
  const auto glass = scene.visible_glass();
  const float x = 22, y = c.h - 120;
  c.box(x, y, 322, 98, theme::hud);
  const auto v =
      std::to_string(std::lround(std::abs(sim.display_speed(s.speed))));
  const auto &road = rt.road();
  const auto equipment = sim.bus->equipment();
  const auto map_item = std::ranges::find(
      layout_options.hud, std::string_view{"minimap"}, &HudItem::kind);
  const bool show_map =
      map_item != layout_options.hud.end() && map_item->visible;
  const bool limit =
      road.located && road.speed_limit > 0 && road.speed_limit < 80;
  const bool gate = road.signal_aspect >= 0 && road.signal_distance >= 0 &&
                    road.signal_distance <= 120;
  const auto speed_sign = [&](float left, float top) {
    c.box(left, top, 36, 36, rgb(0xed6159), 18);
    c.box(left + 3, top + 3, 30, 30, theme::text, 15);
    const auto sign =
        std::to_string(speed_limit_label(sim.display_speed(road.speed_limit)));
    c.text(left + 5, top + 8, 16, sign, theme::surface, 26,
           render::Overlay::Align::Center);
  };
  const bool fallback = limit && !show_map;
  if (fallback || gate) {
    const auto red = rgb(0xed6159);
    c.box(x, y - 53, gate ? (fallback ? 202.f : 158.f) : 53.f, 46, theme::hud);
    if (fallback)
      speed_sign(x + 8, y - 48);
    if (gate) {
      const float signal_x = x + (fallback ? 44.f : 0.f);
      const int lamp = road.signal_aspect;
      const auto color = lamp >= 6   ? rgb(0x76edbc)
                         : lamp >= 3 ? theme::warning
                                     : red;
      c.box(signal_x + 10, y - 37, 13, 13, color, 7);
      c.text(signal_x + 32, y - 41, 15,
             lamp >= 6   ? "Go"
             : lamp >= 3 ? "Wait"
                         : "Stop",
             color, 49);
      c.text(signal_x + 84, y - 41, 15, metres(road.signal_distance),
             theme::text, 64);
    }
  }
  c.text(x + 16, y + 4, 48, v, road.speeding ? theme::warning : theme::text,
         82);
  c.text(x + 19, y + 66, 13, sim.speed_unit(), theme::muted);
  c.box(x + 106, y + 18, 39, 40,
        s.parking_brake ? theme::warning : theme::accent);
  const auto gear = s.manual && s.manual_gear > 0
                        ? std::to_string(s.manual_gear)
                        : std::string(gear_name(s.gear));
  if (equipment.range > 0)
    c.text(x + 111, y + 24, 19, "D" + std::to_string(equipment.range),
           theme::surface, 30);
  else
    c.text(x + 117, y + 22, 23, gear, theme::surface);
  c.text(x + 107, y + 65, 12, s.parking_brake ? "PARK" : "GEAR",
         s.parking_brake ? theme::warning : theme::muted);
  c.text(x + 164, y + 15, 16, std::to_string(std::lround(s.rpm)) + " rpm",
         theme::text);
  c.text(x + 164, y + 60, 14,
         s.door_front > .05f || s.door_rear > .05f
             ? (s.door_front > .05f && s.door_rear > .05f ? "Doors open"
                : s.door_front > .05f                     ? "Front door open"
                                                          : "Rear door open")
             : (s.engine_on        ? std::string(view_name(scene.cameras.view))
                : s.traction_ready ? "Electric ready"
                                   : "Engine off"),
         s.door_front > .05f || s.door_rear > .05f || !s.traction_ready
             ? theme::warning
             : theme::muted,
         132);
  c.box(x + 165, y + 46, 135, 4, theme::control, 2);
  c.box(x + 165, y + 46, 135 * std::clamp(s.rpm / 2400, 0.f, 1.f), 4,
        theme::accent, 2);
  if (s.manual) {
    c.box(x + 151, y + 18, 5, 40, theme::control, 2);
    const float travel = std::clamp(s.clutch, 0.f, 1.f) * 40;
    if (travel > 0)
      c.box(x + 151, y + 58 - travel, 5, travel,
            s.clutch > .8f ? theme::accent : theme::warning, 2);
  }
  if (s.indicator_left)
    c.text(x + 258, y + 9, 25, "←", theme::accent);
  if (s.indicator_right)
    c.text(x + 284, y + 9, 25, "→", theme::accent);
  const float extra = fallback || gate ? 53.f : 0.f;
  place_hud(frame, layout_options, glass, "gauges", first,
            {x, y - extra, 322, 98 + extra});
  journey_header(frame, sim, scene, equipment, automatic, center_badge,
                 layout_options);
  if (show_map) {
    const auto start = frame.ui.items.size();
    const float width = float(map_item->width),
                height = float(map_item->height);
    map.draw(frame, sim, scene, width, height);
    if (limit)
      speed_sign(7, 7);
    place_hud(frame, layout_options, glass, "minimap", start,
              {0, 0, width, height});
    if (!map.hits.empty()) {
      const auto box = hud_bounds(layout_options, *map_item, frame.width,
                                  frame.height, glass, width, height);
      for (auto &hit : map.hits) {
        hit.x = box.x + hit.x * box.w;
        hit.y = box.y + hit.y * box.h;
      }
    }
  }
  draw_labels(frame, sim, layout_options, glass);
  std::string hint;
  const auto work = sim.bus->maintenance();
  const auto ignition = sim.bus->ignition();
  if (work.refuelling)
    hint = "Refuelling    " + std::to_string(std::lround(100 * work.fraction)) +
           k.format(" %    •    {workshop} to stop");
  else if (s.surface_missing)
    hint = k.format("Map edge   •   {reset} to return to entry point");
  else if (sim.status_seconds > 0)
    hint = sim.status;
  else if (work.engine_fault || work.electrical_fault ||
           work.transmission_fault || work.flat_battery)
    hint = k.format("Vehicle fault    •    {workshop} for maintenance");
  else if (work.fuel && work.fraction < .05f)
    hint = k.format("Low fuel    •    {workshop} for tank level");
  else if (ignition.stopping)
    hint = "Shutting down    •    " + tenths(ignition.elapsed) + " s";
  else if (ignition.starting && !s.traction_ready)
    hint = std::string(ignition.holding ? "Starter engaged"
                                        : "Starting sequence") +
           "    •    " + tenths(ignition.elapsed) + " s";
  else if (!s.traction_ready)
    hint = k.format("{engine}   Start engine");
  else if (rt.complete)
    hint = "Service complete    Esc   Next trip";
  else if (rt.at_stop && (rt.leaving || rt.boarding))
    hint = "Boarding   " + std::to_string(rt.boarding) +
           "     •     Alighting   " + std::to_string(rt.leaving);
  else if (rt.layover > 0)
    hint = "Departure in   " + service_time(std::ceil(rt.layover));
  else if (sim.bus->shift_requires_brake())
    hint = "Hold the brake until the gear engages";
  else if (rt.at_stop && !s.parking_brake && s.door_front < .05f &&
           std::abs(s.speed) < .15f && sim.bus->front_requires_parking())
    hint = "Set the parking brake for the front door";
  else if (s.stop_requested)
    hint = "Stop requested";
  else if (s.manual && s.parking_brake && s.elapsed < 20)
    hint = k.format("Hold {clutch}   {select-gear1} First gear   "
                    "{select-gear0} Neutral   {select-gearR} Reverse");
  else if (s.parking_brake && s.elapsed < 20) {
    hint = k.format("{drive}   Drive      {parking}   Release brake");
    hint += k.labels.at("help") == "Unbound"
                ? "      Ctrl+F1   Devices"
                : k.format("      {help}   Controls");
  }
  if (!hint.empty()) {
    const float width = std::min(
        c.w - 44, std::clamp(float(hint.size()) * 6.5f + 36, 422.f, 480.f));
    const auto start = frame.ui.items.size();
    c.box((c.w - width) / 2, c.h - 64, width, 42, theme::hud);
    c.text((c.w - width) / 2 + 18, c.h - 54, 15, hint, theme::text, width - 36,
           render::Overlay::Align::Center);
    place_hud(frame, layout_options, glass, "hints", start,
              {(c.w - width) / 2, c.h - 64, width, 42});
  }
}

std::string suspension(float value) {
  return std::to_string(std::lround(value * 1000)) + " mm";
}
void equipment_page(Canvas c, const ControlHints &k, const Session &s, float x,
                    float y) {
  const auto e = s.bus->equipment();
  const auto &t = s.bus->terminal();
  auto section = [&](float top, std::string name, std::string value,
                     bool present, std::string keys, std::string note) {
    c.box(x + 27, y + top, 790, 90, theme::control);
    c.text(x + 43, y + top + 10, 19, name, theme::text, 237);
    c.text(x + 289, y + top + 12, 16, present ? value : "Unavailable",
           present ? theme::accent : theme::muted, 502);
    c.text(x + 43, y + top + 49, 15, keys,
           present ? theme::accent : theme::muted, 237);
    c.text(x + 289, y + top + 49, 14, note, theme::muted, 507);
  };
  section(82, "Body height",
          e.kneeling_requested ? "Kneeling requested"
                               : "Standard height requested",
          e.kneeling, k.format("{kneel-down} Lower   {kneel-up} Raise"),
          "Front suspension     L   " + suspension(e.suspension_left) +
              "     R   " + suspension(e.suspension_right));
  section(
      183, "Retarder",
      "Level " + std::to_string(e.retarder_level) + " of " +
          std::to_string(e.retarder_levels) +
          (e.retarder_active ? "     •     Braking" : "     •     Idle"),
      e.retarder,
      k.format(
          "{retarder-less} Less   {retarder-more} More   {retarder} Toggle"),
      "Use the pedal brake to stop. Engagement depends on the bus.");
  section(284, "Automatic range",
          e.range ? "Limited to D" + std::to_string(e.range)
                  : "Full drive range",
          e.ranges > 0, k.format("{range-next} Cycle   {drive} Full drive"),
          s.state().manual
              ? k.format("Hold {clutch} while selecting a gear.")
              : "The selector limits the highest gear. Drive restores normal "
                "shifting.");
  const std::string display = t.atron      ? "ATRON"
                              : t.efad     ? "EFAD"
                              : t.afr4     ? "AFR4"
                              : t.ibis     ? "IBIS"
                              : t.ticketer ? "Ticketer"
                                           : "Console";
  section(385, "On-board computer",
          display + (t.wayfarer  ? "     •     Wayfarer"
                     : t.printer ? "     •     Ticket printer"
                                 : ""),
          t.atron || t.efad || t.afr4 || t.ibis || t.ticketer || t.printer,
          k.format("{terminal}   Console"),
          "Open the live panel to enter a route or issue a ticket.");
  c.text(x + 30, y + 505, 15,
         k.format("Esc Close     {climate} Cab and climate     {report} Driver "
                  "report     {timetable} Timetable"),
         theme::muted, 777);
}

void controls(Canvas c, const ControlHints &k, const Session &s,
              bool equipment) {
  const bool manual = s.state().manual;
  const float x = c.w / 2 - 422, y = c.h / 2 - 275;
  c.box(x, y, 844, 550, theme::surface);
  c.text(x + 30, y + 21, 27, equipment ? "Cab equipment" : "Driving controls");
  c.box(x + 435, y + 17, 222, 37, theme::control);
  c.text(x + 450, y + 26, 15,
         equipment ? "Tab    Driving controls" : "Tab    Cab equipment",
         theme::accent, 196);
  c.text(x + 704, y + 26, 15, "Esc   Close", theme::accent);
  if (equipment) {
    equipment_page(c, k, s, x, y);
    return;
  }
  constexpr std::array<std::pair<const char *, const char *>, 24> keys{
      {{"{throttle} / {brake}", "Accelerate / brake"},
       {"{steer-left} / {steer-right}", "Steer left / right"},
       {"{drive} / {neutral} / {reverse}", "Drive / neutral / reverse"},
       {"{parking}", "Parking brake"},
       {"{engine}", "Start or stop engine"},
       {"{front} / {rear}", "Front / rear doors"},
       {"{request}", "Request a stop"},
       {"{left} / {right} / {off}", "Indicate left / right / cancel"},
       {"{hazards} / {horn}", "Hazards / hold horn"},
       {"{headlights} / {high}", "Headlights / high beam"},
       {"{cab-light} / {lights} / {wiper}", "Cab / interior lights / wipers"},
       {"{previous} / {next}", "Previous / next stop"},
       {"{view}", "Switch cab and exterior"},
       {"{cab} / {exterior} / {passenger}", "Cab / exterior / passenger"},
       {"{map} / {free-camera}", "Map / free camera"},
       {"{camera-previous} / {camera-next}", "Cycle viewpoints"},
       {"Mouse wheel", "Zoom"},
       {"Right drag", "Look around"},
       {"Left click", "Operate dashboard"},
       {"{aids} / {stats}", "HUD / diagnostics"},
       {"{reset}", "Reset at entry point"},
       {"{pause} / Esc", "Pause / options"},
       {"{fullscreen}", "Toggle fullscreen"},
       {"Free camera", "WASD move, T / Y rise / fall"}}};
  for (std::size_t i = 0; i < keys.size(); ++i) {
    const float col = x + 30 + static_cast<float>(i / 12) * 394,
                row = y + 79 + static_cast<float>(i % 12) * 37;
    if (i == 2 && manual) {
      c.text(col, row, 14, k.format("{clutch} + gear"), theme::accent, 118);
      c.text(col + 129, row, 14,
             k.format("{select-gear1}/{select-gear2}/{select-gear3}/"
                      "{select-gear4}/{select-gear5}/{select-gear6}   "
                      "{select-gear0} Neutral   {select-gearR} Rev"),
             theme::text, 241);
      continue;
    }
    c.text(col, row, 15, k.format(keys[i].first), theme::accent, 118);
    c.text(col + 129, row, 15, keys[i].second, theme::text, 241);
  }
  c.line(x + 29, y + 67, x + 815, y + 67, theme::control);
  c.text(x + 30, y + 518, 14,
         k.format("Ctrl+F1 Devices   {automatic} Driver   {tickets} Tickets   "
                  "{terminal} Console   {destination} Sign   F7 Save   F10 "
                  "Service   F12 Load"),
         theme::muted, 769);
}
} // namespace

render::Frame loading_screen(int w, int h, std::string_view label,
                             float fraction) {
  render::Frame f;
  f.width = w;
  f.height = h;
  f.environment.shadows = f.environment.sky_enabled = false;
  f.environment.cloud = 0;
  Canvas c(f);
  const float width = std::min(432.f, c.w - 32.f);
  const float x = (c.w - width) / 2, y = c.h / 2 - 75;
  c.box(0, 0, c.w, c.h, theme::surface);
  c.text(x, y, 15, "OpenBus", theme::accent);
  c.text(x, y + 32, 29, "Loading map", theme::text, width);
  const float completed = std::clamp(fraction, 0.f, 1.f);
  c.box(x, y + 86, width, 12, theme::control, 3);
  c.box(x, y + 86, width * completed, 12, theme::accent, 3);
  c.text(x, y + 112, 16, std::string(label), theme::text, width);
  const auto ticks = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
  c.text(x, y + 138, 14,
         "Estimated progress " +
             std::to_string(static_cast<int>(completed * 100)) + "% " +
             std::string(static_cast<std::size_t>(ticks / 300 % 4), '.'),
         theme::muted, width);
  return f;
}

void FrameHistory::observe(std::uint64_t now) {
  if (previous && now > previous) {
    elapsed[next] = static_cast<float>(now - previous) / 1e6f;
    count = std::min(count + 1, elapsed.size());
    next = (next + 1) % elapsed.size();
  }
  previous = now;
}

FrameHistory::Summary FrameHistory::summary() const {
  if (!count)
    return {};
  auto values = elapsed;
  std::sort(values.begin(),
            values.begin() + static_cast<std::ptrdiff_t>(count));
  return {values[(count - 1) / 2], values[(95 * count - 1) / 100],
          values[count - 1]};
}

EngineReadings EngineReadings::from(const Session &sim) {
  const auto state = sim.bus->ignition();
  const auto *key = state.stopping   ? "Stopping"
                    : state.starting ? (state.holding ? "Starter" : "Starting")
                    : sim.state().engine_on      ? "Running"
                    : sim.state().traction_ready ? "Electric"
                    : state.powered              ? "Powered"
                                                 : "Off";
  return {key, state.starter_delay, state.pressure_1_bar, state.pressure_2_bar};
}

void FrameHistory::draw(render::Frame &frame, const Session &sim) const {
  Canvas c(frame);
  const float x = c.w - 389, y = 186;
  c.box(x, y, 367, 210, theme::hud);
  c.text(x + 16, y + 13, 14, "FRAME INTERVAL    /    ms", theme::accent);
  c.text(x + 264, y + 13, 13, "Shift + F9", theme::muted);
  const auto [median, p95, peak] = summary();
  constexpr float width = 2.77f;
  const float range = std::max(40.f, std::ceil(p95 / 10) * 10);
  c.box(x + 16, y + 43, 334, 62, theme::surface);
  for (const float guide : {1000.f / 60, 1000.f / 30}) {
    const float gy = y + 105 - guide * 62 / range;
    c.line(x + 16, gy, x + 350, gy, theme::control);
  }
  for (std::size_t i = 0; i < count; ++i) {
    const float value =
        elapsed[(next + elapsed.size() - count + i) % elapsed.size()];
    const float h = std::clamp(value * 62 / range, 1.f, 62.f);
    const auto at = static_cast<float>(elapsed.size() - count + i);
    c.box(x + 17 + width * at, y + 105 - h, 2, h,
          value > 1000.f / 30 ? theme::warning : theme::accent);
  }
  if (count)
    c.text(x + 16, y + 113, 13,
           "P50  " + tenths(median) + "     P95  " + tenths(p95) +
               "     Peak  " + tenths(peak) + "     × " + std::to_string(count),
           theme::text, 336);
  else
    c.text(x + 16, y + 113, 13, "Waiting for a second frame", theme::muted);
  const auto state = EngineReadings::from(sim);
  const std::string key(state.status);
  c.text(x + 16, y + 146, 14, "Engine   " + key, theme::text, 156);
  c.text(x + 185, y + 146, 14, "Delay   " + tenths(state.delay) + " s",
         theme::muted, 161);
  c.text(x + 16, y + 174, 14, "Air  1   " + tenths(state.first_bar) + " bar",
         theme::accent, 158);
  c.text(x + 185, y + 174, 14, "Air  2   " + tenths(state.second_bar) + " bar",
         theme::accent, 158);
}

Interface::Interface(const Session &s)
    : setup(s.options.menu), new_game(s.options.start_screen),
      aids(s.options.driving_aids), lesson(s) {
  if (s.options.sheet == Sheet::Actions || s.options.sheet == Sheet::Labels)
    commands.show(s, *this, s.options.sheet == Sheet::Labels);
  else if (s.options.sheet == Sheet::Pause)
    menu = true;
  else if (s.options.sheet == Sheet::Inspector)
    inspector.show();
  else if (s.options.sheet == Sheet::Wheels)
    inspector.show(TableId::Wheels);
  else if (s.options.sheet == Sheet::Duties)
    duties.show(s);
  else if (s.options.sheet == Sheet::NewDriver) {
    drivers.show(s);
    drivers.action(s, DriverPanel::Key::New);
  } else if (s.options.sheet == Sheet::Metar) {
    atmosphere.show(s, true);
  } else if (s.options.sheet == Sheet::Drivers)
    drivers.show(s);
  else if (s.options.sheet == Sheet::Save || s.options.sheet == Sheet::Load)
    saves.show(s.content, s.options.sheet == Sheet::Save);
  else if (s.options.sheet == Sheet::Settings) {
    settings.show(s, s.options.settings_tab);
    if (s.options.hud_editor)
      settings.open_editor(s.options.hud_preview);
  } else if (s.options.sheet == Sheet::Maintenance)
    maintenance.show();
  else if (s.options.sheet == Sheet::Weather)
    atmosphere.show(s);
  else if (s.options.sheet == Sheet::Equipment)
    help = equipment_help = true;
  else if (s.options.sheet == Sheet::Climate || s.options.sheet == Sheet::Doors)
    climate.show(s.options.sheet == Sheet::Doors);
  else
    sheet.show(s, s.options.sheet);
  if (s.options.terminal)
    terminal.show();
  configuring = s.options.input_setup;
  stats = s.options.diagnostics;
  timings.visible = s.options.frame_chart;
  coupling = s.options.coupling;
  autodrive = s.options.autodrive;
  mouse.enable(s.options.mouse_drive);
}

void Interface::move(int offset) {
  const auto count = static_cast<int>(PauseForm::rows.size());
  menu_pressed = -1;
  if (selected < 0)
    selected = offset > 0 ? 0 : count - 1;
  else
    selected = (selected + offset + count) % count;
}
void Interface::activate_menu(Session &s) {
  menu_pressed = -1;
  if (selected == PauseForm::minute || selected == PauseForm::timetable) {
    if (selected == PauseForm::timetable && s.route.complete) {
      continue_trip = true;
      menu = false;
      selected = -1;
      return;
    }
    const auto wait = selected == PauseForm::minute ? std::optional<float>(60.f)
                                                    : s.next_stop_wait();
    if (wait) {
      try {
        s.advance_clock(*wait);
      } catch (const std::exception &e) {
        s.message(e.what());
        menu = false;
      }
    }
    return;
  }
  menu = false;
  switch (selected) {
  case 1:
    new_game = setup = true;
    break;
  case 2:
    saves.show(s.content, true);
    break;
  case 3:
    settings.show(s);
    break;
  case PauseForm::photo:
    camera_mode = true;
    break;
  case PauseForm::quit:
    quit = true;
    break;
  default:
    break;
  }
  selected = -1;
}
void Interface::menu_release(Session &s, float x, float y, int width,
                             int height) {
  if (!menu)
    return;
  selected = PauseForm(width, height).hit(x, y);
  if (selected >= 0 && menu_pressed == selected)
    activate_menu(s);
  menu_pressed = -1;
}

bool Interface::manual_sale(const Session &s) const {
  return s.desk && !s.desk->automatic() && s.desk->sale();
}

void Interface::fare_control(Session &s, int control) {
  if (!manual_sale(s))
    return;
  const bool issued = s.desk->sale()->issued;
  auto &index = issued ? coin : ticket;
  const auto n =
      issued ? s.desk->currency().coins.size() : s.desk->tickets().size();
  if (control == 2) {
    s.fare(Session::FareAction::Complete);
    return;
  }
  if (!n)
    return;
  if (control == 0) {
    if (!s.fare(issued ? Session::FareAction::Coin : Session::FareAction::Issue,
                index))
      s.message(issued ? "Choose a smaller coin"
                       : "Check ticket or wait for printer");
  } else
    index = (index + (control > 0 ? 1 : n - 1)) % n;
}

bool Interface::pointer(Session &s, float x, float y, int width, int height,
                        bool down) {
  const auto scale = Canvas::factor(width, height);
  const float rx = (x - static_cast<float>(width) / 2) / scale;
  const float ry = (y - static_cast<float>(height) / 2) / scale;
  if (settings.open()) {
    settings.pointer(s, x, y, width, height, down);
    return true;
  }
  if (maintenance.open()) {
    maintenance.pointer(s, rx, ry, down);
    return true;
  }
  if (atmosphere.open()) {
    atmosphere.pointer(s, rx, ry, down);
    return true;
  }
  if (!live_panel() && !sheet.open() && !help && !menu &&
      (s.options.ui || lesson.open()) &&
      lesson.pointer(s, rx, ry, static_cast<float>(height) / scale, down))
    return true;
  if (climate.open()) {
    climate.pointer(s, rx, ry, down);
    return true;
  }
  if (terminal.open()) {
    terminal.pointer(s, rx, ry, down);
    return true;
  }
  if (sheet.open()) {
    sheet.pointer(s, rx, ry, down);
    return true;
  }
  if (help) {
    if (down && rx >= 13 && rx <= 235 && ry >= -258 && ry <= -221)
      equipment_help = !equipment_help;
    else if (down)
      help = false;
    return true;
  }
  if (menu) {
    selected = PauseForm(width, height).hit(x, y);
    if (down)
      menu_pressed = selected;
    return true;
  }
  return false;
}

namespace {
void draw_coupling(Canvas c, const Session &sim, std::size_t index) {
  const auto sections = sim.bus->trailers();
  if (!index || index > sections.size())
    return;
  const auto &t = sections[index - 1];
  const auto &load = t.coupling;
  const float x = 22, y = sim.route.services.empty() ? 127.f : 170.f;
  c.box(x, y, 382, 320, theme::hud);
  c.text(x + 16, y + 14, 15,
         "COUPLING    " + std::to_string(index) + " / " +
             std::to_string(sections.size()),
         theme::accent);
  c.text(x + 232, y + 15, 13, "Shift + F3    Next", theme::muted, 136);
  const float deg = 180.f / std::numbers::pi_v<float>;
  const auto turn = t.joint_yaw * deg;
  c.text(x + 16, y + 42, 14,
         "Yaw   " + tenths(std::abs(turn)) + "°" +
             (turn < -.05f  ? " L"
              : turn > .05f ? " R"
                            : ""),
         theme::text, 143);
  c.text(x + 156, y + 42, 14,
         "Pitch   " + std::string(t.joint_pitch * deg < -.05f ? "−" : "") +
             tenths(std::abs(t.joint_pitch * deg)) + "°",
         theme::text, 124);
  c.text(x + 274, y + 42, 14,
         std::to_string(std::lround(sim.display_speed(t.speed))) + " " +
             sim.speed_unit(),
         theme::text, 96);
  if (!load.valid) {
    c.text(x + 16, y + 112, 16, "Coupling load unavailable", theme::warning,
           348);
    c.text(x + 16, y + 141, 14, "Check road contact on every section.",
           theme::muted, 348);
    return;
  }
  const auto gauge = [&](int row, const char *name, float raw,
                         bool torque = false) {
    const float top = y + 76 + static_cast<float>(row) * 28;
    const float value = raw * .001f, limit = torque ? 15.f : 50.f;
    const float offset = 74 * std::clamp(value / limit, -1.f, 1.f);
    auto color = std::abs(value) > limit
                     ? theme::warning
                     : (torque ? rgb(0x95c8fd) : theme::accent);
    c.text(x + 16, top, 14, name, theme::muted, 108);
    c.box(x + 124, top + 6, 148, 7, theme::control, 3);
    if (std::abs(offset) > .2f)
      c.box(x + 198 + std::min(0.f, offset), top + 6, std::abs(offset), 7,
            color, 2);
    c.box(x + 197, top + 3, 2, 13, theme::text);
    c.text(x + 283, top, 14,
           std::string(value < -.05f ? "−" : "") + tenths(std::abs(value)) +
               (torque ? " kNm" : " kN"),
           color, 92);
  };
  gauge(0, "World X", load.world.x);
  gauge(1, "World Y", load.world.y);
  gauge(2, "World Z", load.world.z);
  gauge(3, "Drive torque", load.wheel_torque, true);
  gauge(4, "Body right", load.parent.x);
  gauge(5, "Body up", load.parent.y);
  gauge(6, "Body forward", load.parent.z);
  c.text(x + 16, y + 283, 13,
         "Estimated pin load   •   ±50 kN     Drive   ±15 kNm", theme::muted,
         350);
}

void draw_sale(Canvas c, const Session &s, const Interface &ui) {
  const auto &desk = *s.desk;
  const auto &sale = *desk.sale();
  const auto &fare = desk.tickets().at(sale.ticket);
  const float x = 22, y = ui.stats ? 177 : 135;
  c.box(x, y, 366, 164, theme::surface);
  c.text(x + 18, y + 14, 13, "TICKET SALE", theme::accent);

  c.text(x + 18, y + 40, 19, fare.english.empty() ? fare.name : fare.english,
         theme::text, 326);
  c.text(x + 18, y + 77, 13, "Fare", theme::muted);
  c.text(x + 126, y + 77, 13, "Received", theme::muted);
  c.text(x + 235, y + 77, 13, "Change due", theme::muted);
  c.text(x + 18, y + 96, 16, desk.format(sale.price), theme::text, 103);
  c.text(x + 126, y + 96, 16, desk.format(sale.paid), theme::text, 103);
  c.text(x + 235, y + 96, 16, desk.format(sale.due()),
         sale.due() ? theme::warning : theme::accent, 110);
  std::string selected;
  if (sale.issued && ui.coin < desk.currency().coins.size())
    selected = desk.format(desk.currency().coins[ui.coin].value);
  else if (ui.ticket < desk.tickets().size()) {
    const auto &item = desk.tickets()[ui.ticket];
    selected = item.english.empty() ? item.name : item.english;
  }
  c.text(x + 18, y + 133, 14, "Selected    " + selected, theme::muted, 326);
}
} // namespace

void Interface::draw(render::Frame &f, const Session &s,
                     const Presentation &scene, bool external_debug) const {
  minimap.hits.clear();
  if (camera_mode) {
    scene.photo.draw(f, s);
    return;
  }
  Canvas c(f);
  if (commands.open()) {
    commands.draw(f, s, *this);
    return;
  }
  if (inspector.open()) {
    inspector.draw(f, s, scene);
    return;
  }
  if (duties.open()) {
    duties.draw(f, s, scene);
    return;
  }
  if (drivers.open()) {
    drivers.draw(f, s);
    return;
  }
  if (saves.open()) {
    saves.draw(f, s);
    return;
  }
  if (settings.open()) {
    if (const auto *layout = settings.overlay_preview())
      gauges(f, minimap, hints, s, scene, autodrive ? driver_status : "",
             lesson.available() || scene.cameras.followed(s), *layout);
    settings.draw(f, s);
    return;
  }
  if (maintenance.open()) {
    maintenance.draw(f, s);
    return;
  }
  if (atmosphere.open()) {
    atmosphere.draw(f, s);
    return;
  }
  if (lesson.open()) {
    lesson.draw(f, s, hints);
    return;
  }
  if (climate.open()) {
    climate.draw(f, s);
    return;
  }
  if (terminal.open()) {
    terminal.draw(f, s);
    return;
  }
  if (sheet.open()) {
    sheet.draw(f, s);
    return;
  }
  if (menu && !help) {
    c.box(0, 0, c.w, c.h, theme::veil);
    const auto wait = s.next_stop_wait();
    const std::string action =
        s.route.complete ? "Continue to next trip"
        : wait ? "Next stop time   " + clock_string(s.state().time + *wait)
               : "No upcoming stop time";
    PauseForm(f.width, f.height)
        .draw(f, selected, menu_pressed, clock_string(s.state().time), action,
              s.route.complete || wait.has_value());
    return;
  }
  const auto *followed = scene.cameras.followed(s);
  const bool center_badge = followed || lesson.available();
  std::string_view automatic;
  if (autodrive && !center_badge && s.options.ui && !menu && !help) {
    automatic =
        driver_status.empty() ? "Ready" : std::string_view(driver_status);
    if (s.route.layover > 0)
      automatic = "Waiting for time";
  }
  if (s.options.ui && !help) {
    if (aids)
      gauges(f, minimap, hints, s, scene, automatic, center_badge, s.options);
    else if (s.status_seconds > 0 && !s.status.empty())
      c.text(4, 4, 15, s.status, theme::alert, c.w - 8);
  }
  if (const auto *actor = followed; actor && s.options.ui && !menu && !help) {
    c.box(c.w / 2 - 166, 22, 332, 69, theme::hud);
    c.text(c.w / 2 - 151, 30, 16,
           "Viewing   " + actor->line + "    " + actor->destination,
           theme::accent, 301);
    c.text(c.w / 2 - 151, 59, 13,
           std::to_string(std::lround(s.display_speed(actor->speed))) + " " +
               s.speed_unit() + "    •    " +
               hints.format("{exterior} returns to your bus"),
           theme::muted, 302);
  } else if (lesson.available() && s.options.ui && !menu && !help)
    lesson.draw(f, s, hints);
  else if (!aids && !automatic.empty()) {
    c.box(c.w / 2 - 137, 22, 274, 42, theme::hud);
    c.text(c.w / 2 - 122, 32, 15, "Auto    " + std::string(automatic),
           theme::accent, 244);
  }
  if (coupling && !menu && !help && !manual_sale(s))
    draw_coupling(c, s, coupling);
  else if (stats && !menu && !help && !external_debug) {
    auto row = "FPS  " + std::to_string(std::lround(fps)) + "     Draws  " +
               std::to_string(last.calls) + "     Triangles  " +
               std::to_string(last.triangles) + "     Textures  " +
               std::to_string(last.textures);
    const float top = s.options.ui && !s.route.services.empty() ? 170.f : 127.f;
    c.box(22, top, 490, 35, theme::hud);
    c.text(34, top + 7, 14, row, theme::accent, 465);
    int i = 0;
    for (const auto &mirror : f.mirrors) {
      const float x = 22 + static_cast<float>(i) * 162, y = top + 51;
      c.box(x, y, 158, 181, theme::hud);
      f.ui.picture((x + 4) * c.scale, (y + 4) * c.scale, 150 * c.scale,
                   150 * c.scale, mirror.texture);
      c.text(x + 9, y + 157, 12, "Mirror " + std::to_string(i), theme::muted);
      ++i;
    }
  }
  if (timings.visible && !menu && !help && !external_debug)
    timings.draw(f, s);
  if (!menu && !help && !paused && manual_sale(s))
    draw_sale(c, s, *this);
  else if (!menu && !help && !paused && s.options.ui && aids &&
           !mouse.enabled() && !hover.empty()) {
    c.box(c.w / 2 - 165, c.h - 108, 330, 35, theme::hud);
    c.text(c.w / 2 - 149, c.h - 100, 14, hover, theme::accent, 296);
  }
  if (paused && !menu && !help && scene.cameras.view == View::Free) {
    if (s.options.ui) {
      const auto label =
          hints.format("Paused    {free-camera} Return    {pause} Resume");
      c.box(16, c.h - 48, 332, 32, theme::hud);
      c.text(26, c.h - 41, 14, label, theme::text, 312);
    }
  } else if (paused && !menu && !help) {
    c.box(c.w / 2 - 119, c.h / 2 - 33, 238, 66, theme::hud);
    c.text(c.w / 2 - 92, c.h / 2 - 14, 20,
           hints.format("Paused    {pause} to drive"), theme::text, 186);
  }
  if (help)
    controls(c, hints, s, equipment_help);
  else if (s.options.ui && !paused && !mouse.enabled() && !manual_sale(s))
    commands.draw_arrow(f);
}
} // namespace openbus::app
