#pragma once

#include "terrain.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace openbus::world {

// Shared by the streamed scene, catalog and independent timetable editor.
// Keep the projection stable regardless of which location opened the map.
inline std::vector<Point3> tile_origins(const TerrainMap& map,std::size_t reference) {
    const auto& first=map.tiles.at(reference);
    // Project every row around the same local meridian. Choosing the
    // spawn column here would shear distant junctions differently at each
    // start. The midpoint of the available map minimises the worst seam.
    double meridian=first.x;
    if(map.world_coordinates) {
        auto west=std::numeric_limits<int>::max(),east=std::numeric_limits<int>::min();
        for(const auto& tile:map.tiles) if(!tile.terrain.empty()) {
            west=std::min(west,tile.x);
            east=std::max(east,tile.x);
        }
        if(west<=east) meridian=(double(west)+east+1)/2;
    }
    const double reference_x=(first.x-meridian)*first.width;
    std::vector<Point3> origins;
    origins.reserve(map.tiles.size());
    for(auto& tile:map.tiles) {
        const double x=(tile.x-meridian)*tile.width-reference_x;
        double z=(double(tile.z)-first.z)*first.width;
        if(map.world_coordinates && std::abs(double(tile.z)-first.z)<4096) {
            z=0;
            const auto begin=std::min(tile.z,first.z),end=std::max(tile.z,first.z);
            for(int row=begin;row<end;++row) z+=TerrainMap::world_tile_width(row);
            if(tile.z<first.z) z=-z;
        }
        origins.push_back({static_cast<float>(x),0,static_cast<float>(z)});
    }
    return origins;
}

} // namespace openbus::world
