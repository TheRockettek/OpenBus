#pragma once

#include "omsi.hpp"

#include <map>
#include <optional>
#include <utility>

namespace openbus {

struct Point3 {
    float x, y, z;
    bool operator==(const Point3&) const = default;
};
// Edge is an accepted contact just outside a mesh triangle at a seam.
enum class SurfaceSource { Other, Terrain, Road, Edge };
struct Surface {
    float elevation;
    Point3 normal;
    SurfaceSource source = SurfaceSource::Other;
};

// The file is a northward sequence of rows. The executable transposes
// these values into its own memory layout. We retain file order.
struct TerrainGrid {
    static constexpr int cells = 60;
    static constexpr int stride = cells + 1;
    std::array<float, stride * stride> elevations{};
    static TerrainGrid load(const std::filesystem::path& file);
    float vertex(int x, int z) const;
    Surface sample(float x, float z, float width) const;
};

struct MapTile {
    int x, z;
    std::string filename;
    std::filesystem::path terrain;
    float width;
    bool generated=false;
    bool available() const {return generated || !terrain.empty();}
};

// Delphi's TEntrypoint, kept as native values with a UTF-8 name.
struct EntryPoint {
    int object_index;
    std::uint32_t object_id;
    int instance;
    Point3 position;
    std::array<float, 4> rotation;
    std::uint32_t tile;
    std::string name;
    Point3 transform(Point3 local) const;
};

class TerrainMap {
public:
    std::string name, friendly_name;
    std::vector<std::string> description;
    bool world_coordinates = false;
    bool left_hand_traffic = false;
    std::vector<MapTile> tiles;
    // Immutable UTF-8 project layouts, keyed by the original tile ordinal.
    std::map<std::size_t,std::shared_ptr<const std::string>> layouts;
    const std::string* layout(std::size_t index) const {
        const auto it=layouts.find(index);
        return it==layouts.end()?nullptr:it->second.get();
    }
    std::vector<EntryPoint> spawns;

    // The declaration order is visible to spawn and timetable indices, even
    // when more than one [map] record occupies the same grid coordinate.
    std::vector<std::size_t> duplicates;
    enum class Coordinates { First,Unique };
    static TerrainMap load(const std::filesystem::path& global,Coordinates policy=Coordinates::First);
    static float world_tile_width(int z);
    std::size_t find(int x, int z) const;
    const TerrainGrid& grid(std::size_t tile) const;
    // Apply an editor grid to this map instance only. Invalid indices may
    // never enter the cache. Loading a new map restores its original grids.
    std::size_t append_grid(int x,int z,TerrainGrid value);
    void set_grid(std::size_t tile,TerrainGrid value) {
        (void)tiles.at(tile);
        cache.insert_or_assign(tile,std::move(value));
    }
    Surface sample(std::size_t tile, float x, float z) const;
    float clearance(std::size_t spawn, Point3 local) const;
private:
    std::map<std::pair<int,int>, std::size_t> indices;
    mutable std::map<std::size_t, TerrainGrid> cache;
};

} // namespace openbus
