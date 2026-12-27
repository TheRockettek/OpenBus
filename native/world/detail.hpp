#pragma once

#include "world.hpp"

#include <numbers>

namespace openbus::world::detail {
namespace fs = std::filesystem;
using Id = std::uint32_t;

constexpr float rad = std::numbers::pi_v<float> / 180;
inline Mat4 pose(float yaw, float pitch, float bank) {
    return Mat4::rotation({0,1,0},yaw*rad) *
           Mat4::rotation({1,0,0},pitch*rad) *
           Mat4::rotation({0,0,1},bank*rad);
}

struct PathRule { int index; Rule rule; bool remove; };
using Rules = std::vector<PathRule>;
struct Placement {
    enum class Type { fixed, spline, child } type = Type::fixed;
    Instance object;
    Rules rules;
    Mat4 orientation;
    Point3 position{};
    float spacing{}, distance{};
    int slot{}, offset{};
    bool tangential{};
};
struct Layout {
    std::vector<Placement> placements;
    std::vector<Rules> spline_rules;
    bool water{};
};

struct PathDefinition {
    Spline shape;
    float width{}, x{}, y{}, cant{};
    int kind{}, direction{}, blinker{}, signal{-1};
};
struct SplineHelper {
    fs::path file;
    Point3 position;
    float heading{};
};
struct ObjectDefinition {
    struct Rewind { int signal; float at,destination; };
    std::vector<PathDefinition> paths;
    std::vector<Rewind> rewinds;
    std::vector<Mat4> attachments;
    std::vector<SplineHelper> approaches;
    SignalGroup signals;
    fs::path collision;
    std::vector<WaitingPlace> waiting;
    std::string waiting_warning;
    bool editor_only{}, tree{}, surface{}, stop{}, traffic_light{}, help_arrow{}, absolute_height{}, carpark_p{};
    Point3 box_size{}, box_centre{};
    bool fixed{}, no_collision{}, visual_collision{}, breakaway{}, deform_approaches{};
    bool depot{}, petrolstation{}, sound{};
};

struct ProfilePoint { float x, y, u, v_per_m; };
struct Profile {
    std::size_t texture;
    std::vector<ProfilePoint> points;
};
struct HeightProfile { float left, right, y_left, y_right; };
struct Texture {
    Material material;
    bool scale_by_length{};
    float patch_length{};
    std::string chain, weights, reversible;
};
struct SplineDefinition {
    std::vector<Texture> textures;
    std::vector<Profile> profiles;
    std::vector<HeightProfile> heights;
    std::vector<PathDefinition> paths;
    float half_cant_width{-1};
    bool editor_only{};
};

Layout read_layout(const fs::path& file, Tile& tile);
SplineDefinition read_spline(const Content& content, const fs::path& file);
ObjectDefinition read_object(const Content& content, const fs::path& file);
std::vector<GroundLayer> read_ground(const Content& content, const fs::path& global);
Mesh make_water(const fs::path& file, float width);
void append_spline(Tile& tile, const Spline& spline, const SplineDefinition& definition, const Rules& rules);
void supplement_decks(Tile& tile, const Spline& spline, const SplineDefinition& definition,
                      const std::vector<const Path*>& external = {});
void append_paths(Tile& tile, const Instance& object, const ObjectDefinition& definition, const Rules& rules);
void append_approach(Tile& tile, const Instance& object, const SplineHelper& helper, const SplineDefinition& definition);

} // namespace openbus::world::detail
