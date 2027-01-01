#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace openbus::app {

inline bool hud_group(std::string_view kind) {
  return kind == "route" || kind == "status" || kind == "gauges" ||
         kind == "minimap" || kind == "hints";
}

// Anchor is a row-major 3x3 grid. Offsets are physical pixels, independent
// of interface scaling. Free positions use the top-left of the viewport.
struct HudItem {
  std::string kind;
  int default_width() const {
    if (kind == "minimap")
      return 224;
    if (kind == "route")
      return 382;
    if (kind == "status")
      return 240;
    if (kind == "gauges")
      return 322;
    if (kind == "hints")
      return 422;
    return 200;
  }
  int default_height() const {
    if (kind == "minimap")
      return 160;
    if (kind == "route")
      return 100;
    if (kind == "status")
      return 72;
    if (kind == "gauges")
      return 98;
    if (kind == "hints")
      return 42;
    return kind == "label" ? 36 : 46;
  }
  int min_width() const { return kind == "minimap" ? 120 : 60; }
  int min_height() const { return kind == "minimap" ? 120 : 24; }
  int anchor = 4, x = 0, y = 0, scale = 100, width = default_width(), color = 0,
      background = 85;
  bool visible = true, free = false;
  std::string pattern{};
  int height = default_height();
  int text_size = 17, alignment = 0; // left, centre, right
  bool operator==(const HudItem &) const = default;
};
using HudLayout = std::vector<HudItem>;
inline HudLayout standard_hud() {
  return {
      {"route", 0}, {"status", 2}, {"gauges", 6}, {"minimap", 8}, {"hints", 7}};
}
inline constexpr int hud_limit = 48;
} // namespace openbus::app
