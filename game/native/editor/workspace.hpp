#pragma once

#include "data.hpp"
#include "world/traffic.hpp"
#include "atlas.hpp"

#include "assets/assets.hpp"

#include <iosfwd>
#include <optional>
#include <span>

namespace openbus::editor {
enum class Brush { Raise, Level, Smooth };

class Workspace {
    Content content_;
    std::shared_ptr<const detail::Data> state_;
    std::shared_ptr<const WorldAtlas> atlas_;
    TerrainMap base_, live_;
    std::unique_ptr<world::Loader> loader_;
    std::optional<fs::path> source_;
    std::string original_, saved_;
    bool dirty_{};
    std::size_t revision_{}, geometry_revision_{};
    std::optional<TileId> network_tile_;
    std::map<world::LaneId,world::MotorLane> network_;
    std::uint32_t next_road_{};
    void level_deck(detail::Step&,const detail::Road&) const;
    void change(std::shared_ptr<detail::Data>);
    void commit(detail::Step);
    void update(Site,detail::Scenery,std::string title);
    void require_visible(const fs::path& absolute);
public:
    assets::Library assets;
    // Supply a map folder for a new session or a project file for an existing one.
    Workspace(const Content&, const fs::path& map_folder, const fs::path& file = {});
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    const Content& content() const { return content_; }
    const TerrainMap& map() const { return live_; }
    Project project() const { return Project(state_); }
    const detail::Data& history() const { return *state_; }
    std::size_t geometry_revision() const { return geometry_revision_; }
    std::size_t revision() const { return revision_; }
    bool dirty() const { return dirty_; }
    TileId tile_id(std::size_t index) const;
    std::size_t index(TileId id) const { return state_->index(live_,id); }
    world::Tile load(std::size_t index);
    std::vector<fs::path> catalogue(std::string_view filter, std::size_t limit = 250) const;

    // Road headings are degrees clockwise from north. Elevations are absolute.
    detail::Road segment(TileId,std::uint32_t);
    struct Join { std::uint32_t object; int target_lane, local_lane; };
    std::uint32_t road(detail::Road,float snap=0,std::optional<Join> join={});
    void crossing(TileId, Point3 centre,float heading,int arms,float approach,bool level=false);
    std::size_t optimise(std::optional<TileId>,bool apply,std::ostream&);
    using MotorGraph=std::map<world::LaneId,world::MotorLane>;
    const MotorGraph& motor_graph(TileId);
    world::LaneSettings settings(world::LaneId) const;
    void configure(world::LaneId,world::LaneSettings);
    static std::vector<world::Spline> lane_curve(const MotorGraph&,world::LaneId,world::LaneId);
    void connect_lanes(world::LaneId,world::LaneId);
    void reset_lanes(TileId);
    void lanes(TileId,std::ostream&);
    void bake(const fs::path& destination);
    void create_tile(TileId,float height);
    void origin(std::optional<Geographic>);
    std::optional<Projection> projection() const;
    // Conversion validates every available layout before committing the
    // geographic reference. The atlas is derived again after journal edits.
    void convert(Geographic);
    std::shared_ptr<const WorldAtlas> atlas();
    void properties(std::optional<std::string> title,
                    std::optional<std::vector<std::string>> description);
    std::size_t ground(std::optional<std::size_t> index,detail::Ground layer);
    detail::Ground ground(std::size_t index) const;
    std::vector<fs::path> textures(std::string_view filter,std::size_t limit=250) const;
    // Preview or commit one group of terrain seam fixes. The return value
    // counts changed vertices and excludes unchanged donor guards.
    std::size_t stitch(std::optional<TileId>,bool apply,std::ostream&);
    std::size_t links(std::optional<TileId>,bool apply,std::ostream&);
    // A stroke is one undoable change. Its samples form a union of falloff
    // discs. Repeated pointer events do not accumulate extra height.
    void sculpt(TileId, std::span<const Centre>, float radius, Brush, float amount);
    void paint(TileId, std::span<const Centre>, float radius, int layer, float strength);
    fs::path model_path(const fs::path& relative);
    Site add(TileId, const fs::path&, Point3 position, float yaw);
    detail::Scenery describe(Site);
    void pose(Site, Point3 position, float yaw);
    void label(Site, int slot, const std::string& value);
    void hidden(Site, bool);
    void undo();
    void redo();
    void save(const fs::path& destination);
};
} // namespace openbus::editor
