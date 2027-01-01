#pragma once

#include "terrain.hpp"

#include <vector>

namespace openbus {

// Metres at the foot or cushion, clockwise radians from +Z, and cushion
// height above the floor. Zero height means a standing place.
struct WaitingPlace {
    Point3 position{};
    float heading{},height{};
};

struct WaitingLayout {
    // In the scene frame, already transformed by the scenery instance.
    std::vector<WaitingPlace> places;
    // -1 left, +1 right. An empty mapped layout means no visible waiting
    // places. Zero denotes a caller without map data (vehicle default).
    int side{};
};

} // namespace openbus
