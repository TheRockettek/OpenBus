#pragma once

#include "content.hpp"
#include "omsi.hpp"
#include "particles.hpp"
#include "scene.hpp"

#include <optional>
#include <span>

namespace openbus::assets {

// Masks from the [viewpoint] command. All bypasses viewpoint filtering only.
enum class View : unsigned { Exterior = 1, Cab = 2, AI = 4, All = 7 };

// The first six ordinals follow TSeason. WinterSnowfall selects an
// additional weather-dependent road texture when one exists.
enum class Season { Summer, Spring, Autumn, Winter, WinterSnow, SummerDry, WinterSnowfall };

struct Bounds {
    Point3 minimum{}, maximum{};
};

struct TextTexture {
    std::string variable, font;
    int width = 0, height = 0;
    bool full_color = false;
    std::array<int, 3> rgb{};
    int orientation = 0, grid = 1;
    // Optional natural width for procedural boards. Authored UVs always
    // address a fixed rectangle, so the model importer leaves this zero.
    int minimum_width = 0;
};

struct Glyph {
    std::shared_ptr<const Image> atlas;
    int x = 0, y = 0, width = 0, height = 0, advance = 0;
};

struct Livery {
    std::string group, name;
    // Keys are lower-cased authored texture names. Values are resolved
    // replacement images under this installation's content root.
    std::unordered_map<std::string, std::filesystem::path> textures;
    Numbers variables;
};

enum class LightKind { Flare, Interior, Spot, Map };

struct Light {
    LightKind kind = LightKind::Flare;
    Point3 position{}, direction{0, 0, 1}, up{0, 1, 0}, color{1, 1, 1};
    std::string variable;
    float intensity = 1, size = 0, radius = 0, inner_deg = 0, outer_deg = 0;
    float time_constant = 0, depth_offset = 0;
    bool omni = false, cone = false;
    int rotating = 0, flags = 0, index = 0;
    std::filesystem::path texture;
};

struct ModelInfo {
    std::filesystem::path source;
    std::string name;
    std::vector<std::string> groups;
    std::optional<Bounds> bounds;
    std::vector<float> lod_thresholds;
    std::size_t lod_index(float screen_ratio) const;
    std::vector<TextTexture> text_textures;
    std::vector<std::pair<int, int>> script_textures;
    std::vector<Point3> light_positions;
    std::size_t mesh_count = 0;
    float seat_height = 0, height = 0, stride = 0;
    bool fixed = false, tree = false, editor_only = false, helper_arrow = false, surface = false;
    RenderStage render_stage = RenderStage::Scenery2;
    bool receives_map_light = true;
    bool has_lights = false;
    struct TreeRange {
        float min_height, max_height, min_aspect, max_aspect;
    };
    std::optional<TreeRange> tree_range;
    // First purely horizontal repeat distance for modular scenery pieces.
    Point3 module_spacing{};
    // 0 streetlight, 1 all night, 2 residential, 3 commercial, 4 school.
    int night_mode = 0;
    // Additional time inputs used by known scenery controllers.
    bool scenery_updates = false, summer_only = false, clock_hands = false;
    bool roadwork_flash = false;
    float escalator_rate = 0;
    std::vector<Emitter> emitters;
    // Local, level rail switch centre lines for the optional visual mesh.
    // Distances in metres, heading in radians. Zero radius is straight.
    struct RailSegment {
        Point3 start;
        float heading=0, radius=0, length=0, conductor=0;
    };
    std::vector<RailSegment> turnout;
    // Explicit emitting faces for signal heads. Positions and directions are
    // in local space before the placement or pole attachment is applied.
    struct SignalLens {
        Point3 position, direction;
        std::string variable;
        Point3 color{}; // RGB channels from [light_enh_2] in units of 1/255
    };
    std::vector<SignalLens> signal_lenses;
};

// Postmultiply the object placement once. Identity for non-tree geometry.
Mat4 tree_transform(const ModelInfo& info, std::uint32_t seed);

// Call after setting nightlighta. False suppresses the entire placement,
// including optional substitutes, in months outside its active period.
bool scenery_time(Numbers& vars, const ModelInfo& info, float seconds, unsigned month);

// Road-hog123 vehicular signal channels, including supplementary arrows.
bool road_signal_flash(float seconds);
Numbers road_signal_variables(int phase, float seconds);

using ::openbus::MaterialBinding;

struct Instance {
    std::shared_ptr<const Mesh> mesh;
    Mat4 transform;
    std::string mouse_event;
    // When populated, use materials[i] in place of mesh->materials[i].
    // The shared geometry remains immutable across views and script changes.
    std::vector<Material> materials;
    // Empty or parallel to materials. These extra channels are optional.
    std::vector<MaterialBinding> bindings;
    bool authored = false; // part of an ordered model configuration
    std::shared_ptr<const MeshLods> lods{};
    const Material& material(std::size_t i) const {
        return materials.empty() ? mesh->materials.at(i) : materials.at(i);
    }
};

// Joint positions and skin indices use the same native coordinates and
// vertex order as the immutable rest mesh, including any O3D filtering.
struct SkinWeight {
    std::uint32_t index;
    float amount;
};
struct SkinBone {
    std::string name;
    std::vector<SkinWeight> weights;
};
struct Skin {
    std::vector<SkinBone> bones;
    std::size_t unused_weights = 0;
};

struct HumanJoints {
    bool linked = false;
    Point3 hip{}, knee{}, waist{}, shoulder{}, elbow{}, neck{}, wrist{}, finger{};
    float feet_distance = 0, arm_angle = 66, arm_swing = 1, hip_swing = 1, waist_swing = 0;
};

struct RigPart {
    Instance rest;
    std::unordered_map<std::string,int> bones;
    std::shared_ptr<const Skin> skin;
};
struct HumanRig {
    HumanJoints joints;
    std::vector<RigPart> parts;
};

struct Dependency {
    enum class Kind { Mesh, Texture };
    enum class State { Available, Missing, Unreadable };
    Kind kind{};
    State state{};
    // Canonical paths for installed resources, authored names for missing ones.
    std::filesystem::path path;
};

void apply_livery(Instance& instance, const Livery& livery);

// Relative extent of the visible selection in a vehicle's local space.
// A full span can still describe a shell with no interior or running gear.
enum class BodyExtent { Empty, Fragments, Partial, Full };
BodyExtent body_extent(std::span<const Instance> parts, Point3 size);

namespace detail { struct ModelData; struct LibraryData; }

// One per simulated object. A shared Model never stores animation history.
class Pose {
    friend class Model;
    std::weak_ptr<detail::ModelData> owner_;
    std::vector<float> previous_;
};

// One caller-owned actor. The model can update transforms without
// recreating its material arrays until the visible layout or a channel changes.
class InstanceLayout {
    friend class Model;
    std::weak_ptr<detail::ModelData> owner;
    std::vector<std::pair<std::string,std::optional<float>>> channels;
    std::vector<Mat4> poses;
    std::optional<std::size_t> lod;
    View view=View::AI;
    std::optional<View> fallback_view;
    bool animated=false, fallback=false;
public:
    std::span<const Mat4> transforms() const {return poses;}
};

// A vehicle's light positions are local to the model. Reuse those samples
// while the LOD, view, switches and attachment animations are unchanged.
class LightLayout {
    friend class Model;
    std::weak_ptr<detail::ModelData> owner;
    std::vector<std::pair<std::string,std::optional<float>>> channels;
    std::vector<Light> lamps;
    std::optional<std::size_t> lod;
    View view = View::AI;
};

class Model {
public:
    const ModelInfo& info() const;
    // All LODs and visibility states for fixed-transform scenery. Unknown
    // bounds defer rejection to the renderer (animations or missing meshes).
    std::optional<Bounds> scenery_bounds() const;
    const std::vector<Livery>& liveries() const;
    // Resolve supported placement-specific [CTC] textures without changing
    // the source meshes or consuming shared simulation random numbers.
    bool has_scenery_textures() const;
    void apply_scenery_textures(std::span<Instance>, std::uint32_t placement, std::uint32_t seed) const;
    std::vector<Light> lights(const Numbers& vars = {}, float screen_ratio = 1,
                              View view = View::Exterior) const;
    std::span<const Light> sample_lights(LightLayout&, const Numbers&, float screen_ratio,
                                         View) const;
    // Inspect every eligible part, including lower LODs. Resolves texture
    // names without decoding images. This is intended for tools, outside the frame loop.
    std::vector<Dependency> dependencies() const;
    std::optional<HumanRig> human_rig(float screen_ratio = 1) const;
    // Number of submeshes that failed a load attempt across all views and LODs.
    std::size_t failed_mesh_count() const;
    std::vector<Instance> instances(const Numbers& vars = {}, float screen_ratio = 1,
                                    View view = View::Exterior) const;
    // Prefer complete parked bodies when the distant LOD drops separate parts.
    std::vector<Instance> parking_instances() const;
    // Only authored help arrows may bypass the editor-only mesh filter.
    std::vector<Instance> route_marker_instances() const;
    // A missing result retains the caller's mesh/material set. An empty
    // vector replaces it with an empty set. Read transforms() after each call.
    std::optional<std::vector<Instance>> road_instances(InstanceLayout&,const Numbers&,
                              float screen_ratio,View fallback=View::AI) const;
    // The cached layout is independent of animation history. Hidden parts
    // still advance and zero-time updates still read instantaneous channels.
    std::optional<std::vector<Instance>> animated_instances(InstanceLayout&,Pose&,
                              float dt_seconds,const Numbers&,float screen_ratio,View) const;
    std::vector<Instance> animate(Pose& pose, float dt_seconds, const Numbers& vars,
                                  float screen_ratio = 1, View view = View::Exterior) const;
    // Human rigs. One cycle covers both steps. Standing/walking origins are
    // at the ground, the seated origin is on the seat cushion.
    std::vector<Instance> walk(float cycle, float screen_ratio = 1) const;
    std::vector<Instance> standing(float screen_ratio = 1) const;
    std::vector<Instance> seated(float screen_ratio = 1) const;
private:
    friend class Library;
    explicit Model(std::shared_ptr<detail::ModelData> data);
    std::optional<std::vector<Instance>> sample_instances(InstanceLayout&,const Numbers&,
                              float,View,std::optional<View>,std::vector<float>*,float) const;
    void prepare_pose(Pose&,float) const;
    std::shared_ptr<detail::ModelData> data_;
};

// Optional preparation selected once per installation-scoped cache.
enum class MeshOptimization { Vanilla, VertexLocality, OpaqueCache };
bool meshoptimizer_available() noexcept;

struct MeshOptimizationStats {
    std::size_t meshes{}, source_vertices{}, vertices{}, cache_meshes{}, cache_triangles{}, cache_vertices{};
};

// Reference-counted, installation-scoped cache. Config parsing is eager,
// mesh loads are deferred until their first visible instance.
class Library {
    using Path = std::filesystem::path;
public:
    explicit Library(const Content& content);
    Library(const Content& content, MeshOptimization optimization);
    Library(const Content& content, bool prepare_lods);
    MeshOptimizationStats mesh_optimization_stats() const;
    std::shared_ptr<const Mesh> mesh(const Path& file);
    // Decode an installed image on demand. Unused decoded pixels can be reclaimed.
    std::shared_ptr<const Image> image(const Path& file);
    std::shared_ptr<const Image> image(const Path& file, Season season);
    Path seasonal_texture(const Path& file, Season season) const;
    Season season_for_day(const Path& map_directory, int day_of_year) const;
    std::shared_ptr<const Model> model(const Path& file);
    std::optional<Glyph> glyph(std::string_view font, char16_t character);
    // Look up an OMSI texture by model or config source and authored name.
    // An empty result denotes an absent texture.
    Path texture(const Path& source, const Path& name) const;
    // Register a caller-supplied replacement before loading the model.
    void override_mesh(const Path& file, std::shared_ptr<const Mesh> mesh, Mat4 origin = {});
    // Copy under the cache lock because an upcoming tile may be preparing.
    std::vector<std::string> warnings() const;
private:
    friend class ParkingLot;
    std::shared_ptr<detail::LibraryData> data_;
};

// Map-local parked vehicles. Sample each marker once when loading a tile.
// A repeated spline object keeps its original id and uses the repetition as
// an additional seed. The optional first label selects a numbered list.
class ParkingLot {
public:
    ParkingLot(Library& assets, const std::filesystem::path& map_directory, bool standins = false);
    std::vector<Instance> instances(std::uint32_t id, int repetition, std::uint32_t seed,
                                    std::string_view list = {}, float occupancy = .65f) const;
private:
    struct Data;
    std::shared_ptr<Data> data_;
};

} // namespace openbus::assets
