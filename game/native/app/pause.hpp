#pragma once

#include "dialog.hpp"

#include <array>

namespace openbus::app {

// Keep the row hit targets independent of font metrics.
struct PauseForm : dialog::Layout {
  static constexpr std::array rows{"Resume driving", "New journey", "Save journey",
                                   "Settings", "Quit OpenBus"};
  static constexpr float client_width = 420, client_height = 388;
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

  void draw(render::Frame &frame, int current, int pressed) const {
    const dialog::Form form(frame, client_width, client_height, 0);
    form.fill({0, 0, width, height}, theme::surface);
    form.label(22, 18, "Paused", 226, theme::text, 24);
    form.label(260, 24, "Esc    Resume", 136, theme::muted, 15,
               dialog::Align::Right);
    form.fill({22, 56, width - 44, 1}, theme::line);
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto r = bounds(i);
      const bool hot = static_cast<int>(i) == current;
      form.fill(r, hot ? (pressed == current ? theme::pressed : theme::accent)
                       : theme::control);
      form.label(r.x + 15, r.y + 12, rows[i], r.w - 30,
                 hot ? theme::ink : theme::text, 19);
    }
  }
};
} // namespace openbus::app
