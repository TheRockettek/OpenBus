#pragma once

#include <string>
#include <vector>

namespace openbus::app {

// Anchor is a row-major 3x3 grid. Offsets are physical pixels, independent
// of interface scaling. Free positions use the top-left of the viewport.
struct HudItem {
  std::string kind;
  int anchor = 4, x = 0, y = 0, scale = 100, width = 200, color = 0,
      background = 85;
  bool visible = true, free = false;
  std::string pattern{};
  bool operator==(const HudItem &) const = default;
};
using HudLayout = std::vector<HudItem>;
inline HudLayout standard_hud() {
  return {
      {"route", 0}, {"status", 2}, {"gauges", 6}, {"minimap", 8}, {"hints", 7}};
}
inline constexpr int hud_limit = 48;
} // namespace openbus::app
