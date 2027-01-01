#pragma once

#include "world/world.hpp"
#include "projection.hpp"

#include <memory>

namespace openbus::editor {
namespace detail { struct Data; }
class Workspace;

// A read-only snapshot of one external edit journal. The simulator can keep
// this object with its selection and apply it again to each newly loaded tile.
class Project {
    std::shared_ptr<const detail::Data> data;
    explicit Project(std::shared_ptr<const detail::Data> source) : data(std::move(source)) {}
    friend class Workspace;
public:
    static Project load(const Content&, const std::filesystem::path& file);
    const std::filesystem::path& map_folder() const;
    // Optional marker for a legacy 300 m map. Native world maps already
    // identify their rows and columns and require no origin in the journal.
    std::optional<Geographic> origin() const;
    // Canonical journal bytes include the redo branch and history cursor.
    std::string serialize() const;
    // Once on a freshly read TerrainMap, before loading any affected tiles.
    void apply(TerrainMap&, const std::filesystem::path& selected_folder) const;
    // Once per freshly loaded tile, before render, collision or path indexing.
    void apply(world::Tile&, const TerrainMap&) const;
    // Moved, hidden or inserted map lamps invalidate the local night raster.
    bool changes_ground_lights(int tile_x,int tile_z) const;
    using Masks = std::map<std::filesystem::path,std::shared_ptr<const Image>>;
    // Append generated coverage layers before drawing the tile. Keep the
    // returned images with that tile and publish them in render::Frame.
    Masks paint(world::Tile&, const TerrainMap&) const;
};

} // namespace openbus::editor
