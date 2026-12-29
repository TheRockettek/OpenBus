#pragma once

#include "scene.hpp"
#include "layers.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <functional>
#include <numbers>
#include <span>

namespace openbus::render {

// Material mode 1 accepts fragments strictly above the byte reference.
inline constexpr float cutout_reference = 128.f / 255.f;
using Color = std::array<float,4>;
constexpr Color rgb(std::uint32_t hex, float a=1) {
    return {static_cast<float>((hex>>16)&255)/255,static_cast<float>((hex>>8)&255)/255,
            static_cast<float>(hex&255)/255,a};
}

struct Camera {
    Point3 position{};
    Point3 forward{0,0,1};
    Point3 up{0,1,0};
    float vertical_fov=60; // degrees
    float near_plane=0.07f, far_plane=900;
    float aspect=16.0f/9;
    Mat4 view() const;
    Mat4 projection(bool zero_to_one=false) const;
    Point3 ray(float ndc_x, float ndc_y) const;
    bool visible(Point3 center, float radius) const;
};

// Precompute camera-space transforms and normalized side-plane distances once
// per view, rather than rebuilding them for every scene bound.
class Frustum {
    Mat4 view_;
    float near_,far_,ty_,tx_,nx_,ny_;
public:
    explicit Frustum(const Camera&);
    bool visible(Point3 center,float radius) const;
    Mat4 local_view(const Mat4& world) const {return view_*world;}
    bool visible_box(Point3 center,Point3 half,const Mat4& local_to_view) const;
};

struct Star {
    Point3 direction; // unit equatorial vector, transformed by equator_to_world
    Point3 color;     // display RGB including the catalogue intensity
    float diameter;   // reference point size in pixels
};
using StarCatalog=std::vector<Star>;

struct Environment {
    // Direction from observer toward the sun. Bare frames supply linear
    // irradiance. Sampled skies use the game's display-space multipliers.
    Point3 sun{0.4f,0.83f,0.38f};
    Point3 light{0.77f,0.74f,0.69f};
    Point3 ambient{0.45f,0.48f,0.54f};
    Point3 overhead{};
    struct LightCurves {
        Point3 primary,secondary,diffuse;
        float switch_brightness=0;
    };
    std::optional<LightCurves> light_curves;
    // Local observer. The Moon mesh centre is -Z in the unrotated frame.
    Mat4 equator_to_world,moon_to_world;
    Point3 moon{0,-1,0};
    std::shared_ptr<const StarCatalog> stars;
    float starlight=0, moonlight=0;
    std::filesystem::path sky_base,sky_overlay,moon_texture,sun_texture;
    float sky_blend=0,sky_exposure=1;
    // Optional tiled layer. Period and base altitude above local ground
    // in metres. Scattered textures carry coverage in their alpha channel.
    std::filesystem::path cloud_texture,precipitation_texture;
    float cloud_period=2000,cloud_height=300;
    bool overcast_texture=false;
    float sun_altitude=0,daylight_hours=0; // degrees, additional hours beyond the base time zone
    Point3 zenith{0.1f,0.37f,0.69f};
    Point3 horizon{0.67f,0.77f,0.85f};
    float fog_density=0.0019f;
    float cloud=0.4f, rain=0, seconds=0;
    Point3 lamp_position{},lamp_direction{0,0,1};
    float headlights=0;
    Point3 lamp_color{1,.92f,.76f};
    float lamp_range=76, lamp_inner=.963f, lamp_outer=.77f;
    bool snow=false;
    Point3 wind{.84f,0,.18f};
    float ground_wetness=0;
    Point3 vehicle_center{};
    Point3 vehicle_forward{0,0,1};
    Point3 vehicle_half_size{};
    bool shadows=true;
    bool workday=true, school_day=true;
    bool sky_enabled=true;
    // TWeather.Helligkeit follows the moving sun and the actual cloud at
    // that position. NightMapMode uses a separate, stable twilight sample.
    float brightness() const;
    // NightMapMode gates for the same placement across passes and tile reloads.
    bool in_use(int mode,std::uint32_t placement) const;
    float night_factor(int mode,std::uint32_t placement) const;
    // Normalized horizontal origin, relative layer altitude, second origin.
    // CPU sun visibility and every backend use the same moving cloud plane.
    Point3 cloud_origin(Point3 eye) const;
    void haze(float visibility_metres,float lightness,const Image* sheet=nullptr,Point3 eye={});
    static Environment outdoor(float time_of_day, float cloud, float rain);
};

// Precomputed irradiance over three by three tiles, anchored to the central tile.
struct GroundLight {
    std::filesystem::path image;
    Point3 origin{};
    float width{};
};

// Draws own references so frame production and GPU consumption can be separated.
// All GPU resources belong to the backend. No pointer is an API handle.
struct Draw {
    std::shared_ptr<const Mesh> mesh;
    Mat4 world;
    std::vector<Material> overrides;
    std::vector<MaterialBinding> bindings;
    bool casts_shadow=true, receives_headlights=true, receives_map_light=true;
    bool ground=false; // terrain, roads and walkable junctions can receive contact shadows
    Point3 tint{1,1,1};
    std::uint32_t placement{};
    int complexity=0; // optional authored scenery level
    std::shared_ptr<const GroundLight> ground_light{};
    Source source{};
    RenderStage stage=RenderStage::Vehicles;
    // All parts of an authored instance share this point before local
    // animations. Keep their material sequence intact across blend changes.
    std::optional<Point3> model_origin;
    // Streamed scenery retains immutable material arrays across frames.
    struct Materials {
        std::vector<Material> overrides;
        std::vector<MaterialBinding> bindings;
    };
    std::shared_ptr<const Materials> shared_materials;
    OPENBUS_TRACE_LEAF const std::vector<Material>& material_overrides() const {
        return shared_materials ? shared_materials->overrides : overrides;
    }
    OPENBUS_TRACE_LEAF const std::vector<MaterialBinding>& material_bindings() const {
        return shared_materials ? shared_materials->bindings : bindings;
    }
    void freeze_materials() {
        if (!shared_materials && (!overrides.empty() || !bindings.empty()))
            shared_materials = std::make_shared<Materials>(
                Materials{std::move(overrides), std::move(bindings)});
    }
    // Debug layer filters may change a frame without changing streamed tiles.
    void edit_materials() {
        if (shared_materials) {
            overrides = shared_materials->overrides;
            bindings = shared_materials->bindings;
            shared_materials.reset();
        }
    }
    OPENBUS_TRACE_LEAF const Material& material(std::size_t i) const {
        const auto& values = material_overrides();
        return values.empty()?mesh->materials.at(i):values.at(i);
    }
};

// Overlay coordinates are drawable pixels, with the origin at top left.
struct Overlay {
    enum class Kind { Box, Line, Text, Picture, Triangle };
    enum class Align { Left, Center, Right };
    struct Item {
        Kind kind;
        float x,y,w,h,weight;
        Color color;
        std::string text;
        std::filesystem::path texture;
        Align align=Align::Left;
        float rotation=0; // clockwise radians around the text centre
        Point3 third{}; // third vertex for a filled triangle
    };
    std::vector<Item> items;
    void box(float x, float y, float w, float h, Color color, float radius=0) {
        items.push_back({Kind::Box,x,y,w,h,radius,color,{},{}});
    }
    void line(float x, float y, float x2, float y2, Color color, float width=1) {
        items.push_back({Kind::Line,x,y,x2,y2,width,color,{},{}});
    }
    void text(float x, float y, float size, std::string value, Color color=rgb(0xffffff),
              float max_width=0, Align align=Align::Left, float rotation=0) {
        items.push_back({Kind::Text,x,y,max_width,size,0,color,std::move(value),{},align,rotation});
    }
    void triangle(Point3 a, Point3 b, Point3 c, Color color) {
        Item item{Kind::Triangle,a.x,a.z,b.x,b.z,0,color,{},{}};
        item.third=c;
        items.push_back(std::move(item));
    }
    void picture(float x, float y, float w, float h, std::filesystem::path name, Color tint=rgb(0xffffff)) {
        items.push_back({Kind::Picture,x,y,w,h,0,tint,{},std::move(name)});
    }
};

// A mirror is an additional, non-recursive view into the same scene. Material
// textures name these targets. Sampling uses conventional top-left UVs.
struct Mirror {
    std::filesystem::path texture;
    Camera camera;
    int width=256, height=256;
};

struct MirrorSettings {
    int interval=1, max_fps=0;
    bool stagger=false;
};

struct ContactShadow {
    Point3 position{},forward{0,0,1}; // chassis centre projected to road, unit axis
    float half_width=1,half_length=1,strength=.77f;
    Source source{};
};
inline constexpr std::size_t max_contact_shadows=32;

struct LocalLight {
    Point3 position{},color{};
    float radius{};
    bool map_light=false;
    Source source{};
};
struct Flare {
    Point3 position{},direction{},color{};
    float size{},inner_cos=1,outer_cos=-1,depth_offset=0;
    bool omni=false,star=false,ignore_fog=false;
    Source source{};
};

struct Particle {
    Point3 position{},color{1,1,1}; // world space and linear radiance
    float radius=0,opacity=0,rotation=0,aspect=1; // vertical radius m, alpha, radians, width/height
};

struct Frame {
    int width{},height{};
    Camera camera;
    Environment environment;
    std::vector<Draw> draws;
    // Only the producer of a reused frame may publish this immutable prefix.
    // A copied frame or reallocated draw vector cannot borrow its bounds.
    struct StaticPrefix {
        const Frame* owner;
        const Draw* data;
        std::size_t count;
    };
    std::shared_ptr<const StaticPrefix> static_prefix;
    std::vector<Mirror> mirrors;
    MirrorSettings mirror_settings;
    bool mipmaps=true;
    bool batch_opaque_scenery=false;
    float min_object_size=0, min_mirror_object_size=0;
    float mirror_min_pixels=0;
    // Incremented by the host when the streamed static scene changes.
    std::uint64_t scenery_revision{};
    std::vector<LocalLight> lights;
    std::vector<ContactShadow> contacts;
    std::vector<Flare> flares;
    std::vector<Particle> particles;
    Overlay ui;
    // Locally generated materials, e.g. destination signs or a baked terrain tile.
    // Replace a shared image to mark it dirty. Preserve identities between frames.
    std::map<std::filesystem::path, std::shared_ptr<const Image>> images;
};

using ImageLoader = std::function<std::shared_ptr<const Image>(const std::filesystem::path&)>;
struct Stats {
    std::size_t visible{}, culled{}, calls{}, triangles{}, resident_meshes{}, textures{}, missing_textures{}, mirrors{}, mirror_triangles{};
};

// Optional elapsed timer on a provider's graphics timeline. Each timer is
// reused only after its previous result has been read. Reading can block
// unless ready() is true. The timer belongs to the device's calling thread.
class RenderTimer {
public:
    virtual ~RenderTimer() = default;
    virtual void begin() = 0;
    virtual void end() = 0;
    virtual bool ready() const = 0;
    virtual std::uint64_t elapsed_ns() const = 0;
};

class Device {
public:
    virtual ~Device() = default;
    virtual Stats render(const Frame&) = 0;
    // The caller retains the complete scene and invalidates reuse on changes.
    // Providers without a background cache can render it normally.
    virtual Stats render_frozen(const Frame& frame, bool) {return render(frame);}
    virtual Image capture() const = 0;
    virtual void present() = 0;
    virtual std::string adapter() const = 0;
    virtual void reset_cache() = 0;
    // Opt in only when the supplied image loader supports concurrent calls.
    virtual void enable_parallel_image_loading() {}
    // Used at the boundaries of a measured run only. Report false when
    // the host cannot tell if queued work has completed.
    virtual bool wait_idle() {return false;}
    virtual std::unique_ptr<RenderTimer> timer() {return {};}
};

struct Bounds { Point3 center; float radius; };
Bounds bounds(const Mesh& mesh);
Bounds transform(Bounds b, const Mat4& world);
void validate(const Mesh& mesh);
void validate(const Image& image);

} // namespace openbus::render
