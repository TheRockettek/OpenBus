#pragma once

#include "hud.hpp"

namespace openbus::app::hud_controls {
using dialog::Rect;
constexpr float width = 1140, height = 624;
constexpr std::size_t layer_count = 10;
constexpr Rect preview{16, 12, 202, 34}, prev{16, 446, 44, 30},
    next{174, 446, 44, 30}, undo{16, 485, 97, 34}, redo{119, 485, 99, 34},
    snapping{16, 525, 97, 34}, reset{119, 525, 99, 34},
    styling{624, 411, 101, 31}, font_size{406, 461, 166, 33};
constexpr Rect add{16, 58, 202, 35}, done{952, 581, 172, 34},
    field{238, 451, 591, 38}, clear{733, 411, 96, 31}, remove{119, 573, 99, 36},
    duplicate{16, 573, 97, 36}, visibility{851, 58, 273, 34},
    free_position{851, 243, 273, 32}, mirrors{674, 12, 155, 34},
    enabled{851, 12, 273, 34};
constexpr std::array palette{"White", "Blue", "Green", "Amber", "Red", "Lilac"};
constexpr std::array properties{"X position", "Y position", "Scale",
                                "Width",      "Height",     "Colour",
                                "Background"};
constexpr std::array tokens{
    "stop",    "request",  "distance", "passengers", "capacity", "doors",
    "outside", "inside",   "time",     "delay",      "route",    "destination",
    "line",    "vehicle",  "map",      "fuel",       "gear",     "rpm",
    "brake",   "throttle", "clutch",   "mph",        "kmh",      "speed"};
constexpr Rect align_button(int i) {
  return {406 + float(i) * 142, 508, 136, 34};
}
constexpr Rect swatch(int i) { return {406 + float(i) * 71, 556, 64, 34}; }
constexpr Rect grip(Rect r, const HudItem &item) {
  return {!item.free && item.anchor % 3 == 2 ? r.x - 4 : r.x + r.w - 10,
          !item.free && item.anchor / 3 == 2 ? r.y - 4 : r.y + r.h - 10, 14,
          14};
}
constexpr Rect top(int i) { return {238 + float(i) * 107, 12, 101, 34}; }
constexpr Rect row(std::size_t i) { return {16, 101 + float(i) * 34, 202, 32}; }
constexpr Rect cell(int i) {
  return {851 + float(i % 3) * 93, 127 + float(i / 3) * 38, 87, 34};
}
constexpr Rect prop(int i) { return {958, 282 + float(i) * 32, 166, 30}; }
constexpr Rect padding(int i) { return {958, 511 + float(i) * 33, 166, 31}; }
constexpr Rect value_box(Rect r) { return {r.x + 32, r.y, r.w - 64, r.h}; }
constexpr Rect token(std::size_t i) {
  return {238 + float(i % 6) * 99, 497 + float(i / 6) * 29, 95, 25};
}
constexpr Rect tile(std::size_t i) {
  return {40 + float(i % 3) * 355, 81 + float(i / 3) * 49, 346, 42};
}

struct Preview {
  float scale;
  Rect area;
  Preview(int w, int h)
      : scale(std::min(591.f / float(w), 340.f / float(h))),
        area{238 + (591 - float(w) * scale) / 2,
             60 + (340 - float(h) * scale) / 2, float(w) * scale,
             float(h) * scale} {}
  Rect project(Rect r) const {
    return {area.x + r.x * scale, area.y + r.y * scale, r.w * scale,
            r.h * scale};
  }
};
} // namespace openbus::app::hud_controls
