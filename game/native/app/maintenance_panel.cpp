#include "maintenance_panel.hpp"
#include "canvas.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>

namespace openbus::app {
namespace {
constexpr float width = 883, height = 572, left = 470, top = 139, step = 46;
constexpr std::array labels{"Engine", "Transmission", "Electrical system",
                            "Door",   "Lamp",         "Battery"};
constexpr std::array components{"engine", "transmission", "electrical",
                                "door",   "lamp",         "battery"};
std::string fixed(float v, int decimals = 1) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(decimals) << v;
  return out.str();
}
std::string duration(float minutes) {
  const auto total = std::lround(minutes);
  if (total < 60)
    return std::to_string(total) + " min";
  return std::to_string(total / 60) + " h " + std::to_string(total % 60) +
         " min";
}
} // namespace

void MaintenancePanel::show() {
  tests = false;
  visible = true;
  selected = -1;
  choose(0);
}
void MaintenancePanel::choose(int row) {
  if (row != selected) {
    selected = row;
    confirm = false;
    status.clear();
  }
}

void MaintenancePanel::activate(Session &s) {
  const auto m = s.bus->maintenance();
  if (std::abs(s.state().speed) >= .1f) {
    status = "Bring the vehicle to a complete stop.";
    return;
  }
  if (!tests && selected == 0) {
    if (!m.refuel) {
      status = "No refuelling controller for this bus.";
      return;
    }
    if (!m.on_depot && !m.refuelling) {
      status = "Park inside a depot or a petrol station.";
      return;
    }
    if (m.washing) {
      status = "Wait for the wash to finish or stop it first.";
      return;
    }
    const auto action = m.refuelling ? "vehicle_refuel_stop" : "vehicle_refuel";
    if (!s.trigger(action)) {
      status = m.fraction >= 1 ? "The fuel tank is full."
                               : "Refuelling declined by the vehicle.";
      return;
    }
    close();
    s.message(m.refuelling ? "Refuelling stopped"
                           : "Refuelling   •   Shift + I to stop");
    return;
  }
  if (!tests && selected == 2) {
    if (!m.washing && !m.on_depot) {
      status = "Park inside a depot or a petrol station.";
      return;
    }
    if (m.refuelling) {
      status = "Stop refuelling before starting a wash.";
      return;
    }
    if (!s.trigger(m.washing ? "vehicle_wash_stop" : "vehicle_wash")) {
      status = "No dirt to wash off.";
      return;
    }
    close();
    s.message(m.washing ? "Washing stopped"
                        : "Washing   •   Shift + I to stop");
    return;
  }
  if (!m.repair) {
    status = "This vehicle has no malfunction reset controller.";
    return;
  }
  if (!confirm) {
    confirm = true;
    status = tests ? "Press Enter again to simulate this failure."
                   : "Press Enter again to repair. Time advances by " +
                         duration(m.repair_minutes) + ".";
    return;
  }
  confirm = false;
  if (tests) {
    const auto name = components[static_cast<std::size_t>(selected)];
    if (!s.trigger("vehicle_fault_" + std::string(name)))
      status = selected == 5
                   ? "Stop the engine and check support for this battery test."
                   : "Fault unavailable or already active.";
    else
      status = "Test applied. Select Service to review the repair estimate.";
  } else {
    if (s.trigger("vehicle_repair"))
      status = "Repair completed. Local time   " + clock_string(s.state().time);
    else
      status = "The vehicle declined the repair.";
  }
}
void MaintenancePanel::action(Session &s, Key k) {
  if (!visible)
    return;
  const int count = tests ? 6 : 3;
  switch (k) {
  case Key::Up:
    choose((selected + count - 1) % count);
    break;
  case Key::Down:
    choose((selected + 1) % count);
    break;
  case Key::Tab:
    tests = !tests;
    selected = -1;
    choose(0);
    break;
  case Key::Accept:
    activate(s);
    break;
  case Key::Cancel:
    if (confirm) {
      confirm = false;
      status.clear();
    } else
      close();
    break;
  }
}
void MaintenancePanel::pointer(Session &s, float x, float y, bool down) {
  if (!visible || !down)
    return;
  x += width / 2;
  y += height / 2;
  if (y > 44 && y < 98 && x > 25 && x < 363) {
    if (tests != (x > 174))
      action(s, Key::Tab);
  } else if (x >= left && x <= width - 26 && y >= top &&
             y < top + step * (tests ? 6.f : 3.f)) {
    choose(static_cast<int>((y - top) / step));
    activate(s);
  } else if (y > 492 && y < 545) {
    if (x >= 25 && x < 235)
      action(s, Key::Cancel);
    if (x >= 617 && x <= width - 26)
      action(s, Key::Accept);
  }
}
void MaintenancePanel::draw(render::Frame &f, const Session &s) const {
  if (!visible)
    return;
  Canvas c(f);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  const auto m = s.bus->maintenance();
  const auto &bus = s.state();
  c.window(x, y, width, height);
  c.text(x + 29, y + 20, 14,
         "VEHICLE MAINTENANCE    /    " + s.bus->spec().model, theme::accent,
         551);
  c.text(x + 592, y + 19, 16,
         display_date(bus.date) + "     " + clock_string(bus.time), theme::text,
         253);
  c.text(x + 29, y + 55, 23, "Service", tests ? theme::muted : theme::accent);
  c.text(x + 190, y + 55, 23, "Fault tests",
         tests ? theme::accent : theme::muted);
  c.text(x + 574, y + 61, 14, "Tab   Change page", theme::muted, 264);
  c.line(x + 26, y + 99, x + 855, y + 99, theme::hover);
  c.line(x + (tests ? 190 : 29), y + 98, x + (tests ? 314 : 116), y + 98,
         theme::accent, 3);

  c.box(x + 26, y + 119, 419, 298, theme::control);
  c.text(x + 45, y + 136, 14,
         m.on_depot ? "ON SITE    /    DEPOT OR PETROL STATION"
                    : "AWAY FROM DEPOT",
         m.on_depot ? theme::accent : theme::warning, 383);
  c.text(x + 45, y + 169, 25,
         m.fuel ? fixed(m.litres) + " / " + fixed(m.capacity, 0) + " litres"
                : "Tank unavailable",
         theme::text, 263);
  if (m.fuel)
    c.text(x + 335, y + 172, 20, fixed(m.fraction * 100, 0) + " %",
           theme::accent, 86);
  c.box(x + 45, y + 210, 378, 8, theme::hover);
  if (m.fuel && m.fraction > 0)
    c.box(x + 45, y + 210, 378 * m.fraction, 8,
          m.fraction < .1f ? theme::warning : theme::accent);
  c.text(x + 45, y + 229, 15, fixed(m.litres_per_hour, 2) + " L/h", theme::text,
         171);
  c.text(x + 227, y + 229, 15, fixed(m.litres_used, 2) + " L used",
         theme::muted, 195);
  auto metric = [&](float r, const std::string &name, const std::string &value,
                    render::Color tint = theme::text) {
    c.text(x + 45, y + r, 15, name, theme::muted, 182);
    c.text(x + 237, y + r, 16, value, tint, 186);
  };
  metric(263, "Battery",
         m.battery ? fixed(m.battery_fraction * 100, 0) + " %" : "Unavailable",
         m.flat_battery ? theme::warning : theme::text);
  metric(297, "Engine", bus.engine_on ? "Running" : "Off");
  metric(331, "Callout", duration(m.callout_minutes));
  metric(365, "Total repair time",
         m.repair ? duration(m.repair_minutes) : "Unavailable",
         m.repair_minutes > 0 ? theme::warning : theme::accent);
  c.text(x + left, y + 112, 13,
         tests ? "SIMULATE A FAULT    /    PARKED TEST" : "SERVICE ACTIONS",
         theme::muted, 377);
  const std::array failures{m.engine_fault,     m.transmission_fault,
                            m.electrical_fault, m.door_fault,
                            m.failed_lamps > 0, m.flat_battery};
  for (int i = 0; i < (tests ? 6 : 3); ++i) {
    const auto id = static_cast<std::size_t>(i);
    const float y1 = y + top + step * static_cast<float>(i);
    const bool active = i == selected;
    const auto choice = tests          ? labels[id]
                        : i == 2       ? (m.washing ? "Stop wash" : "Wash bus")
                        : i == 1       ? "Repair vehicle"
                        : m.refuelling ? "Stop refuelling"
                                       : "Refuel";
    c.box(x + left, y1, 384, 40,
          active ? (confirm ? theme::warning : theme::accent) : theme::control);
    c.text(x + left + 14, y1 + 9, 17, choice,
           active ? theme::surface : theme::text, 243);
    if (!tests && i == 2)
      c.text(x + left + 210, y1 + 10, 14,
             "Dirt   " + fixed(m.dirt * 100, 2) + " %",
             active ? theme::surface : theme::muted, 155);
    if (tests && failures[id])
      c.text(x + left + 277, y1 + 10, 14, "Active",
             active ? theme::surface : theme::warning, 94);
  }
  if (!tests) {
    c.text(x + left, y + 287, 13, "REPORTED FAULTS", theme::muted);
    bool any = false;
    int i = 0;
    for (std::size_t j = 0; j < failures.size(); ++j)
      if (failures[j]) {
        const std::string name =
            j == 4 ? std::to_string(m.failed_lamps) + " lamps" : labels[j];
        c.text(x + left + 191.f * static_cast<float>(i % 2),
               y + 310 + 27.f * static_cast<float>(i / 2), 17, name,
               theme::warning, 183);
        any = true;
        ++i;
      }
    if (!any)
      c.text(x + left, y + 310, 17, "No active fault flags", theme::accent,
             369);
    c.text(x + left, y + 392, 14, "Clock advances when you confirm a repair.",
           theme::muted, 380);
  }
  const auto hint = tests ? "Tests change the bus. Save with F7 before "
                            "testing. Repair clears supported faults."
                          : "Refuelling and washing resume the drive. Keep the "
                            "bus stopped on site.";
  c.text(x + 32, y + 444, 16, status.empty() ? hint : status,
         confirm ? theme::warning : theme::text, 819);
  c.box(x + 26, y + 494, 194, 48, theme::control);
  c.text(x + 44, y + 506, 17, confirm ? "Esc   Cancel" : "Esc   Close",
         theme::text, 155);
  c.text(x + 289, y + 508, 15, "↑ ↓   Choose an action", theme::muted, 301);
  c.box(x + 619, y + 494, 235, 48, confirm ? theme::warning : theme::accent);
  c.text(x + 641, y + 506, 17, confirm ? "Enter   Confirm" : "Enter   Select",
         theme::surface, 185);
}
} // namespace openbus::app
