#include "world.hpp"

#include <algorithm>
#include <numbers>

namespace openbus::world {

WaitingLayout waiting_layout(const TerrainMap &map, std::size_t index,
                             const Stop &stop,
                             std::span<const WaitingRegion> regions) {
  // TStationMan.FindPassengerPositions (00620cbc) tests the passenger
  // object's origin in the stop frame. Its individual seats can extend
  // beyond this rectangle. Facing the opposite way is valid.
  const bool lht = map.left_hand_traffic;
  const float right_limit = ((stop.side == 1) != lht) ? 0.f : 10.f;
  const float left_limit = ((stop.side == 0) != lht) ? 0.f : -10.f;
  WaitingLayout layout;
  layout.side = ((stop.side == 1) != lht) ? -1 : 1;
  const auto center = std::ranges::find(regions, index, &WaitingRegion::index);
  if (center == regions.end())
    return layout;
  const auto &tile = map.tiles.at(index);
  const float heading = stop.heading * (std::numbers::pi_v<float> / 180);
  const Point3 forward{std::sin(heading), 0, std::cos(heading)};
  const Point3 right{forward.z, 0, -forward.x};
  const float rear = -std::max(10.f, stop.range);
  for (const auto &region : regions) {
    const auto &other = map.tiles.at(region.index);
    if (std::abs(double(other.x) - tile.x) > 1 ||
        std::abs(double(other.z) - tile.z) > 1)
      continue;
    const auto offset = region.origin - center->origin;
    for (const auto &area : region.areas) {
      const auto delta = offset + area.anchor - stop.position;
      const float x = dot(delta, right), z = dot(delta, forward);
      if (!(left_limit < x && x < right_limit && rear < z && z < 10.f))
        continue;
      for (auto place : area.places) {
        place.position += region.origin;
        layout.places.push_back(place);
      }
    }
  }
  return layout;
}

} // namespace openbus::world
