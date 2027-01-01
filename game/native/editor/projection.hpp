#pragma once

#include "terrain.hpp"

#include <compare>
#include <optional>

namespace openbus::editor {

struct TileId {
    int x{}, z{};
    auto operator<=>(const TileId&) const = default;
};

// Degrees north/east and metres. An origin refers to local tile 0,0 at
// (0,0), with elevation used as a vertical offset for absolute heights.
struct Geographic {
    double latitude{},longitude{},elevation{};
    bool operator==(const Geographic&) const=default;
};

// Tile address plus offsets in metres from its southwest corner.
struct GridPoint {
    int tile_x{},tile_z{};
    double x{},z{},height{};
};

class Projection {
    double gx_{},gz_{},width_{},offset_{};
public:
    double width(int row) const;
    // Default construction addresses a native [worldcoordinates] map.
    // With an origin, the source is an ordinary 300 m map.
    Projection()=default;
    explicit Projection(Geographic origin);
    double origin_width() const {return width_;}
    GridPoint project(GridPoint source) const;
    GridPoint unproject(GridPoint target) const;
    Geographic location(GridPoint target) const;
    GridPoint address(Geographic location) const;
};

} // namespace openbus::editor
