#pragma once

#include "platform/trace_detail.hpp"

namespace openbus::world {
// All distances are metres. 'room' excludes the standstill buffer already
// reserved by the path and footprint tests. A red light is a stopped leader.
struct Following {
  float speed_limit;
  float room;
  float leader_speed;
  float stop_room;
};
struct Motion {
  float speed, distance;
};

// State belongs to a single civilian car, never the presentation clock.
class Driver {
  float acceleration{}, release_delay{};
  bool braking{};

public:
  OPENBUS_TRACE_LEAF Motion advance(float speed, Following ahead, float preference,
                                    float dt);
  bool brake_lights() const { return braking; }
};
} // namespace openbus::world
