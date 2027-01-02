#pragma once

#include "content.hpp"
#include "scene.hpp"
#include "waiting.hpp"

#include <span>
#include <map>
#include <compare>

#include <chrono>
#include <unordered_map>

namespace openbus::world {

// All positions and transforms are in metres relative to the owning tile.
// Angles exposed here are degrees clockwise from +Z. Grade and cant are ratios.
struct Spline {
    std::uint32_t id{}, previous{}, next{};
    std::filesystem::path file;
    Point3 start{};
    float heading{}, length{}, radius{}, start_z{};
    float grade_start{}, grade_end{}, cant_start{}, cant_end{}, half_cant_width{};
    float skew_start{}, skew_end{};
    std::optional<float> delta_height;
    bool mirror{}, editor_only{};
    int align_terrain{};

    Point3 point(float x, float y, float distance) const;
    Mat4 frame(float x, float y, float distance, bool tangential) const;
    float grade(float distance) const;
    float cant(float distance) const;
};

struct Instance {
    std::uint32_t id{}, parent_id{}, variable_parent{};
    std::filesystem::path file, collision;
    Mat4 transform;
    std::vector<std::string> labels;
    int complexity{}, repetition{};
    int signal{-1}; // local signal number in variable_parent's signal group
    bool editor_only{}, surface{}, tree{}, align_terrain{}, help_arrow{}, carpark_p{};
    Point3 box_size{}, box_centre{};
    bool fixed{}, no_collision{}, visual_collision{}, breakaway{}, signal_head{};
    bool depot{}, petrolstation{}, sound{};
    // Placements can move when an editor overlay hides unrelated scenery.
    std::uint32_t grade_index{}; // one-based in Tile::grades, zero for Vanilla
};

struct Rule {
    std::string type;
    float value{};
    int group{};
};
struct Path {
    std::uint32_t object_id{};
    int index{}, kind{}, direction{};
    float width{};
    std::vector<Point3> points;
    std::vector<Rule> rules;
    int signal{-1}, blinker{};
    float cant_start{}, cant_end{};
    bool spline{};
};
struct Stop {
    std::uint32_t id{};
    Point3 position{};
    float heading{};
    std::string name;
    float boarding_max{10}, boarding_min{}, alighting{5}, range{30};
    int side{};
    std::string suffix;
};
// Authored waiting positions use the same transform as the placed object,
// including editor-only standing areas and repeated spline attachments.
struct WaitingArea {
    std::uint32_t id{};
    Point3 anchor{};
    std::vector<WaitingPlace> places;
};
struct WaitingRegion {
    std::size_t index{};
    Point3 origin{};
    std::span<const WaitingArea> areas;
};
WaitingLayout waiting_layout(const TerrainMap&,std::size_t index,const Stop&,
                             std::span<const WaitingRegion> regions);

struct GroundLayer {
    std::filesystem::path texture, detail, mask;
    float scale{}, detail_scale{};
    int resolution_log2{}; // TGroundType.resolution, 0 is customary on the unmasked base
};
struct TrafficLight {
    struct Phase { int aspect{}; float duration{}; };
    std::string name;
    std::vector<Phase> phases;
};
struct SignalGroup {
    std::uint32_t object_id{};
    float period{};
    std::vector<TrafficLight> lights;
    // Idle cycle position while waiting for a rail or vessel request.
    std::optional<float> idle{};
};
struct Approach {
    std::uint32_t object_id{};
    Point3 position{}, outward{};
    float left{}, right{}, sidewalk_left{}, sidewalk_right{};
};

class SurfaceIndex;

// A placement-local height field measured from adjoining drivable lanes.
// Coordinates and offsets are in the owning tile, including adjacent roads.
struct JunctionGrade {
    struct Arm {
        Point3 centre{}, outward{};
        float left{}, right{}, depth{}, rise{}, slope{}, gap{};
        Point3 lane_end{};
    };
    std::vector<Arm> arms;
    float offset(Point3 point) const;
    bool check_deck(const SurfaceIndex& original);
    void apply(Mesh& mesh, const Mat4& to_tile) const;
};

// Horizontal spatial index of drivable triangles. A query selects the sheet
// closest to near_y. Add transformed object meshes after loading their models.
class SurfaceIndex {
    struct Triangle { Point3 a,b,c; };
    std::vector<Triangle> triangles;
    std::unordered_map<std::uint64_t,std::vector<std::uint32_t>> cells;
public:
    static constexpr float seam_margin = .025f;
    void add(Point3 a, Point3 b, Point3 c);
    void add(const Mesh& mesh, const Mat4& transform = {});
    std::optional<Surface> sample(float x, float z, float near_y = 0) const;
    std::size_t size() const { return triangles.size(); }
};

// The tile ordinal and authored object/path identify a lane independently
// of the streaming order and the transient indices of the traffic graph.
struct LaneId {
    std::size_t tile{};
    std::uint32_t object{};
    int path{};
    bool reverse{};
    auto operator<=>(const LaneId&) const = default;
};
struct LaneSettings {
    int speed{}; // km/h, zero inherits the authored limit
    int priority{-1};
    bool closed{};
    std::vector<LaneId> exits; // empty inherits automatic connections
    bool operator==(const LaneSettings&) const = default;
};
struct Tile {
    std::size_t index{};
    std::vector<Instance> objects;
    std::vector<Spline> splines;
    Mesh roads;
    std::vector<Path> paths;
    std::vector<Stop> stops;
    std::vector<WaitingArea> waiting_areas;
    std::vector<GroundLayer> layers;
    std::vector<SignalGroup> signals;
    std::vector<Approach> approaches;
    std::vector<JunctionGrade> grades;
    std::vector<std::string> warnings;
    SurfaceIndex surfaces;
    std::filesystem::path lightmap, water;
    Mesh water_mesh;
    Material asphalt, pavement;
    std::vector<std::filesystem::path> chrono_files; // active overrides, in application order

    std::map<LaneId,LaneSettings> lane_settings;
    std::optional<float> road_height(float x, float z, float near_y = 0) const;
    // If a surface object has no usable geometry, build a junction from
    // its public lane centre lines. Call before uploading roads to the GPU.
    void add_junction(const Instance& object);
};

class Loader {
    struct Data;
    std::unique_ptr<Data> data;
public:
    // Keep map alive through the loader's lifetime. A loader caches parsed
    // definitions and accesses the lazy terrain cache from its calling thread.
    Loader(const Content& content, const std::filesystem::path& map_folder, const TerrainMap& map,
           std::optional<std::chrono::year_month_day> service_date = {},
           bool junction_grades = false);
    ~Loader();
    Loader(Loader&&) noexcept;
    Loader& operator=(Loader&&) noexcept;
    Tile load(std::size_t tile_index);
    // For road and stop export only. Omits decorative spline placements.
    Tile vector_tile(std::size_t tile_index);
    // Service-site scans apply Chrono first, then skip terrain, lane and
    // water work for unmarked tiles. A returned tile matches load() exactly.
    std::optional<Tile> service_tile(std::size_t tile_index);
};

} // namespace openbus::world
