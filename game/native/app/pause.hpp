#pragma once

#include "dialog.hpp"

#include <array>

namespace openbus::app {

// Keep the row hit targets independent of font metrics.
struct PauseForm : dialog::Layout {
  static constexpr std::array rows{
      "Resume driving", "New journey",        "Save journey",
      "Settings",       "Advance one minute", "Advance to next stop time",
      "Camera mode", "Quit OpenBus"};
  static constexpr int minute = 4, timetable = 5, photo = 6, quit = 7;
  static constexpr float client_width = 420, client_height = 568;
  static constexpr dialog::Rect bounds(std::size_t i) {
    return {22, 70 + 60 * static_cast<float>(i), client_width - 44, 48};
  }
  PauseForm(int w, int h) : Layout(w, h, client_width, client_height, 0) {}
  int hit(float px, float py) const {
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (inside(bounds(i), px, py))
        return static_cast<int>(i);
    return -1;
  }

  void draw(render::Frame &frame, int current, int pressed,
            std::string_view clock = {}, std::string_view action = {},
            bool enabled = true) const {
    const dialog::Form form(frame, client_width, client_height, 0);
    form.fill({0, 0, width, height}, theme::surface);
    form.label(22, 18,
               clock.empty() ? "Paused" : "Paused   " + std::string(clock), 226,
               theme::text, 24);
    form.label(260, 24, "Esc    Resume", 136, theme::muted, 15,
               dialog::Align::Right);
    form.fill({22, 56, width - 44, 1}, theme::line);
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto r = bounds(i);
      const bool disabled = i == timetable && !enabled;
      const bool hot = !disabled && static_cast<int>(i) == current;
      form.fill(r, hot ? (pressed == current ? theme::pressed : theme::accent)
                       : theme::control);
      const auto label = i == timetable && !action.empty() ? action : rows[i];
      form.label(r.x + 15, r.y + 12, std::string(label), r.w - 30,
                 disabled ? theme::muted
                 : hot    ? theme::ink
                          : theme::text,
                 19);
    }
  }
};
} // namespace openbus::app
