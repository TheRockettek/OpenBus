#pragma once

#include "assets.hpp"

namespace openbus::assets {

// Horizontal coordinates use the same world basis as the terrain draw.
// Y remains the authored emitter height above the local ground plane.
struct GroundLamp {
    Point3 position{}, color{};
    float radius{};
};

inline constexpr int ground_light_size=256;
void append_ground_lamps(std::vector<GroundLamp>& lamps,const Model& model,const Mat4& pose);

// Creates a three-tile-wide image centred on origin + (width/2,0,width/2).
// Null means no illuminated pixels or a scene too dense for a bounded bake.
std::shared_ptr<const Image> bake_ground_light(std::span<const GroundLamp> lamps,Point3 origin,float width);

} // namespace openbus::assets
