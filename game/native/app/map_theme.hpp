#pragma once

#include "landscape.hpp"

namespace openbus::app {
struct MapPalette {
  unsigned ground, sky, water, park, outline;
  std::array<unsigned, 4> roads;
  unsigned roof, shade, wall, route, stop, scale, halo;
};

inline constexpr MapPalette map_palettes[]{
    // Light
    {0xe2e8ec,
     0xb2d5ed,
     0x88cbe9,
     0xb9dcae,
     0xb3bec8,
     {0xffffff, 0xfaf1d5, 0xf8d78d, 0xffb969},
     0xc4c9ce,
     0x9daab4,
     0xb0bbc4,
     0x356cf3,
     0x3266d8,
     0x455768,
     0xf5f8f3},
    // Dark
    {0x161d30,
     0x273553,
     0x15456b,
     0x24473e,
     0x101627,
     {0x48546d, 0x65718a, 0x99857b, 0xe2ad74},
     0x404c65,
     0x21293e,
     0x303b52,
     0x67dfff,
     0x146ca5,
     0xd2def2,
     0x0c1221},
    // OLED
    {0,
     0,
     0x00283e,
     0x05291b,
     0,
     {0x333940, 0x565f69, 0x928577, 0xe3b873},
     0x292e34,
     0x101317,
     0x1c2026,
     0x00ffdb,
     0x006958,
     0xeeeeee,
     0},
    // OpenBus
    {0x1b2026,
     0x303a45,
     0x163c56,
     0x28463e,
     0x12181e,
     {0x46525e, 0x647482, 0x899bad, 0xb1c3d2},
     0x3b4856,
     0x232c35,
     0x303a45,
     0x8ecbff,
     0x235781,
     0xc0d0de,
     0x10161c},
};

inline std::size_t road_tier(const world::Path &p) {
  float speed = 0;
  for (const auto &rule : p.rules)
    if (rule.type == "speedlimit" && rule.value > 0)
      speed = rule.value;
  // Width and spline context classify roads without an explicit limit.
  return speed >= 80    ? 3
         : speed >= 50  ? 2
         : speed >= 30  ? 1
         : speed > 0    ? 0
         : p.width >= 5 ? 2
         : p.spline     ? 1
                        : 0;
}
} // namespace openbus::app
