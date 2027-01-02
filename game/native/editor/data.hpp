#pragma once

#include "project.hpp"

#include <compare>
#include <map>
#include <set>
#include <string_view>

namespace openbus::editor {
namespace fs = std::filesystem;

struct Centre { float x{},z{}; };
struct Site {
    TileId tile;
    std::uint32_t id{};
    int repetition{};
    auto operator<=>(const Site&) const = default;
};

namespace detail {
constexpr std::string_view magic = "OMSI-NATIVE-MAP 1";
constexpr std::size_t max_bytes = 8u << 20;
constexpr std::size_t max_steps = 4096, max_edits = 131072, max_definitions = 2048;
constexpr std::uint32_t first_added = 0xff000001u;

struct VertexKey {
    TileId tile;
    int x{}, z{};
    auto operator<=>(const VertexKey&) const = default;
};
struct LinkKey {
    TileId tile;
    std::uint32_t id{};
    bool previous{};
    auto operator<=>(const LinkKey&) const = default;
};
struct SplineAudit {
    struct Missing { std::uint32_t expected{}; Point3 start{}; };
    std::map<LinkKey,Missing> missing;
    std::size_t tiles{},unavailable{},splines{},protected_links{},duplicates{};
    SplineAudit(const Content&,const fs::path& folder,const TerrainMap&);
};
struct Height {
    float source{}, value{};
};
struct Scenery {
    fs::path file;
    bool added{}, hidden{}, prop{};
    float source_x{}, source_z{};
    float x{}, z{}, lift{}, yaw{};
    std::map<int, std::string> labels;
};
struct Stroke {
    TileId tile;
    int layer{};
    fs::path texture;
    float radius{}, strength{};
    std::vector<Centre> points;
};
struct AddedTile { TileId id; float height{}; };
struct Ground {
    fs::path texture, detail;
    float scale=1, detail_scale=60;
    int resolution=512;
};
struct LayerChange {
    std::size_t index{};
    bool added{};
    fs::path previous;
    Ground value;
};
struct Changes {
    std::map<VertexKey, Height> terrain;
    std::map<LinkKey,std::uint32_t> detach;
    std::map<Site, Scenery> scenery;
    std::vector<Stroke> paint;
    std::vector<AddedTile> tiles;
    std::vector<LayerChange> ground;
    std::optional<std::string> display;
    std::optional<Geographic> origin;
    bool clear_origin{};
    std::optional<std::vector<std::string>> description;
    std::size_t size() const {
        return terrain.size() + detach.size() + scenery.size() + paint.size() + tiles.size() + ground.size() +
               display.has_value() + description.has_value() + origin.has_value() + clear_origin;
    }
};
struct Step : Changes { std::string title; };

struct Definition {
    world::Instance prototype;
    bool absolute_height{}, map_lamp{}, prop{};
};

struct Data {
    Content content;
    fs::path folder;
    std::vector<Step> steps;
    std::size_t cursor{};
    Changes active;
    std::map<fs::path, Definition> definitions;
    std::shared_ptr<const SplineAudit> spline_audit;
    std::vector<world::GroundLayer> installed, layers;
    std::vector<int> resolution;
    std::map<TileId,TerrainGrid> generated;
    std::map<TileId,std::vector<std::size_t>> regions;
    void compile_paint(const TerrainMap& base,const std::vector<int>& maximum);
    fs::path texture_path(const fs::path&) const;
    void apply_layers(world::Tile&) const;
    Data(Content source, const fs::path& map_folder);
    void compile(const TerrainMap& base);
    std::size_t index(const TerrainMap& map, TileId id) const;
    fs::path asset_path(const fs::path& relative) const;
};
TerrainGrid start_grid(const TerrainMap&,const Changes&,const AddedTile&);
void check_metadata(const Changes&);
bool texture_type(const fs::path&);
bool independent(const world::Tile&, const world::Instance&);
Definition definition(const Content&, const fs::path&);
std::string read_project(const Content&, const fs::path&);
std::shared_ptr<Data> parse(const Content&, const std::string&);
std::string serialize(const Data&);
void check_text(std::string_view text, std::size_t limit);
} // namespace detail
} // namespace openbus::editor
