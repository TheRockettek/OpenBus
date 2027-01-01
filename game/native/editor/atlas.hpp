#pragma once

#include "projection.hpp"
#include "world/world.hpp"

#include <bitset>
#include <functional>
#include <map>

namespace openbus::editor {

// Virtual world tiles retain the exact source identity used by timetables,
// placement labels, Chrono and spline attachments. A new tile address never
// becomes a source index. The loader must supply the same project snapshot.
enum class MapRecord { Object, Spline, Path, Stop, Spawn };
struct SourceRef {
    std::size_t tile{};
    MapRecord kind{};
    std::size_t index{}; // global entry index for Spawn, tile ordinal otherwise
    auto operator<=>(const SourceRef&) const = default;
};
struct WorldEntry {
    SourceRef source;
    std::uint32_t id{};
    int slot{}; // placement repetition, authored path slot or spawn instance
    Point3 original{};
    GridPoint address;
    std::uint32_t previous{},next{},parent{},variable_parent{};
    Point3 offset() const;
    Point3 local(Point3 point) const {return point+offset();}
    Mat4 local(const Mat4& transform) const {return Mat4::translation(offset())*transform;}
};
struct WorldTile {
    std::vector<std::size_t> sources; // intersecting source footprints
    std::vector<std::size_t> entries; // indices in WorldAtlas::entries()
    std::size_t objects{},splines{},paths{},stops{},spawns{};
};
struct WorldPatch {
    TileId target;
    double width{};
    TerrainGrid grid;
    std::bitset<TerrainGrid::stride*TerrainGrid::stride> covered;
    std::vector<std::size_t> sources;
    // Grid cells are made from the same two triangles as TerrainMap. Omit
    // each uncovered triangle separately, preserving valid edge fragments.
    std::shared_ptr<const Mesh> surface() const;
};

// Resample just one signed world tile from a project-adjusted terrain map.
// Uncovered sites have no synthetic height, only a cleared coverage bit.
WorldPatch world_patch(const TerrainMap&,const Projection&,TileId target);

class WorldAtlas {
    Projection projection_;
    std::vector<WorldEntry> entries_;
    std::map<TileId,WorldTile> tiles_;
    std::size_t sources_{},unavailable_{},duplicates_{},warnings_{};
public:
    using Load=std::function<world::Tile(std::size_t)>;
    WorldAtlas(const TerrainMap&,Projection,const Load&);
    const Projection& projection() const {return projection_;}
    const auto& entries() const {return entries_;}
    const auto& tiles() const {return tiles_;}
    std::size_t sources() const {return sources_;}
    std::size_t unavailable() const {return unavailable_;}
    std::size_t duplicates() const {return duplicates_;}
    std::size_t warnings() const {return warnings_;}
    const WorldEntry* resolve(SourceRef) const;
};

} // namespace openbus::editor
