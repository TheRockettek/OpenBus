#pragma once

#include "scene.hpp"
#include "layers.hpp"
#include "render/effects.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <functional>
#include <numbers>
#include <span>
#include <stdexcept>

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
    float shift_x=0, shift_y=0; // projection centre offset in NDC
    bool operator==(const Camera&) const = default;
    Mat4 view() const;
    Mat4 projection(bool zero_to_one=false) const;
    Point3 ray(float ndc_x, float ndc_y) const;
    bool visible(Point3 center, float radius) const;
};

// Panini remaps a rectilinear world resolve in normalized device coordinates.
// Fit both axes by the horizontal edge scale to preserve horizontal FOV,
// straight vertical lines and a filled viewport without changing the frusta.
// Vertical squeeze blends toward the original vertical framing.
struct PaniniProjection {
    float distance=0, horizontal=1, fit=1, squeeze=.5f;
    PaniniProjection() = default;
    PaniniProjection(const Camera&, float strength, float vertical_squeeze=.5f);
    float scale_at(float perspective_x) const;
    float vertical_scale_at(float perspective_x) const;
    std::array<float,2> project(float x,float y) const;
    std::array<float,2> inverse(float x,float y) const;
};

// Precompute camera-space transforms and normalized side-plane distances once
// per view, rather than rebuilding them for every scene bound.
class Frustum {
    Mat4 view_;
    float near_,far_,ty_,tx_,nx_,ny_;
public:
    explicit Frustum(const Camera&);
    OPENBUS_TRACE_LEAF bool visible(Point3 center, float radius) const {
      const auto p = view_.point(center);
      return p.z + radius >= near_ && p.z - radius <= far_ &&
             std::abs(p.x) <= tx_ * p.z + radius * nx_ &&
             std::abs(p.y) <= ty_ * p.z + radius * ny_;
    }
    Mat4 local_view(const Mat4& world) const {return view_*world;}
    OPENBUS_TRACE_LEAF bool visible_box(Point3 center, Point3 half, const Mat4 &m) const {
      const auto p = m.point(center);
      // The camera-space AABB contains the entire transformed local box,
      // including nonuniform scale and shear.
      const Point3 h{std::abs(m.m[0]) * half.x + std::abs(m.m[4]) * half.y +
                         std::abs(m.m[8]) * half.z,
                     std::abs(m.m[1]) * half.x + std::abs(m.m[5]) * half.y +
                         std::abs(m.m[9]) * half.z,
                     std::abs(m.m[2]) * half.x + std::abs(m.m[6]) * half.y +
                         std::abs(m.m[10]) * half.z};
      return p.z + h.z >= near_ && p.z - h.z <= far_ &&
             std::abs(p.x) <= tx_ * (p.z + h.z) + h.x &&
             std::abs(p.y) <= ty_ * (p.z + h.z) + h.y;
    }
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
    float cloud_opacity=1, cloud_scale=1;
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
    std::shared_ptr<const MeshLods> lods{};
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

// Optional indexed UI, painted after ordinary items. All coordinates and
// half-open scissors use drawable pixels from the top left. Texture names
// resolve through the frame, so a capture never borrows UI library pointers.
struct OverlayMesh {
    struct Vertex {
        float x, y, u, v;
        std::array<std::uint8_t, 4> rgba;
    };
    struct Batch {
        std::uint32_t first, count;
        int left, top, right, bottom;
        std::filesystem::path image;
        // A UI atlas uses raw RGBA without world gamma or mipmap policy.
        // Other images (including mirror previews) use their frame name.
        std::shared_ptr<const Image> atlas;
    };
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Batch> batches;
    void validate(int width, int height) const;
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
        // Normalized image centre and the full horizontal UV step. Rotate
        // the step a quarter turn and multiply by height/width for vertical UVs.
        std::array<float,4> tile_uv{};
    };
    std::vector<Item> items;
    std::shared_ptr<const OverlayMesh> mesh;
    void box(float x, float y, float w, float h, Color color, float radius=0) {
        items.push_back({Kind::Box,x,y,w,h,radius,color,{},{}});
    }
    void line(float x, float y, float x2, float y2, Color color, float width=1) {
        // A live map can emit thousands of strokes. Construct the unused
        // text and texture fields once in the destination.
        items.emplace_back(Kind::Line,x,y,x2,y2,width,color);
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
    void tile(float x, float y, float size, std::filesystem::path name, std::array<float,4> uv) {
        tile(x,y,size,size,std::move(name),uv);
    }
    void tile(float x, float y, float width, float height, std::filesystem::path name, std::array<float,4> uv) {
        picture(x,y,width,height,std::move(name));
        items.back().tile_uv=uv;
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
    int anisotropy=8, render_scale=100;
    bool supersampling=false, edge_aa=false, fsr1=false, motion_vectors=false;
    GraphicsEffects effects;
    int temporal_upscaler=0, frame_generation=0;
    bool batch_opaque_scenery=false;
    bool static_occlusion=false;
    bool persistent_commands=false;
    bool spatial_culling=false;
    bool ordered_instances=false;
    bool mirror_hierarchy=false;
    bool gpu_commands=false;

    float min_object_size=0, min_mirror_object_size=0;
    float mirror_min_pixels=0;
    // Incremented by the host when the streamed static scene changes.
    std::uint64_t scenery_revision{};
    // Installed files for the active season. Ready pixels for future tiles
    // come first. Path-only hints can be decoded on a speculative reader.
    // Neither kind creates scene draws or requires a provider to act on it.
    struct UpcomingImage {
        std::filesystem::path file;
        std::shared_ptr<const Image> pixels;
        bool linear=false;
    };
    std::vector<UpcomingImage> upcoming;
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
// Installation-scoped hints for the streaming readers. Only published
// color files count as resident. Providers may omit these notifications.
using ImageResidency = std::function<void(const std::filesystem::path&,bool resident)>;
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
    // A provider can plan immutable world data while the host prepares
    // audio and appends UI or generated images. Consume with render(frame)
    // on the same thread. Unwinding the scope joins any abandoned work.
    class Preparation {
        friend Device;
        Device* owner;
        explicit Preparation(Device* device):owner(device) {}
    public:
        Preparation(const Preparation&)=delete;
        Preparation& operator=(const Preparation&)=delete;
        ~Preparation() { if(owner) owner->cancel_preparation(); }
    };
    [[nodiscard]] Preparation prepare_world(const Frame& frame,bool enable=true) {
        return Preparation(enable && start_preparation(frame) ? this : nullptr);
    }
    Preparation prepare_world(Frame&&,bool=true)=delete;
    virtual ~Device() = default;
    virtual Stats render(const Frame&) = 0;
    // The caller retains the complete scene and invalidates reuse on changes.
    // Providers without a background cache can render it normally.
    virtual Stats render_frozen(const Frame& frame, bool) {return render(frame);}
    virtual Image capture() const = 0;
    // Render one independent frame without resizing or presenting the window.
    // Follow with a normal render before the next present.
    virtual Image capture_offscreen(const Frame&) {
        throw std::runtime_error("This renderer cannot capture fixed-size photos");
    }
    virtual void present() = 0;
    // Apply the current display preference before presentation. Providers
    // without live swap control can retain their creation-time setting.
    virtual void set_vsync(bool) {}
    virtual std::string adapter() const = 0;
    // Allocated world vertex/index buffer capacity, queried outside the
    // measured frame loop. Alternate providers may omit the diagnostic.
    virtual std::size_t geometry_storage_bytes() const {return 0;}
    virtual void reset_cache() = 0;
    // Opt in only when the supplied image loader supports concurrent calls.
    virtual void enable_parallel_image_loading() {}
    // This loader may outlive the current frame. Capture the installation
    // and season by value. Reset discards speculative work and the loader.
    virtual void set_image_read_ahead(ImageLoader) {}
    virtual void set_image_residency(ImageResidency) {}
    // Used at the boundaries of a measured run only. Report false when
    // the host cannot tell if queued work has completed.
    virtual bool wait_idle() {return false;}
    virtual std::unique_ptr<RenderTimer> timer() {return {};}
protected:
    virtual bool start_preparation(const Frame&) {return false;}
    virtual void cancel_preparation() noexcept {}
};

struct Bounds { Point3 center; float radius; };
Bounds bounds(const Mesh& mesh);
Bounds transform(Bounds b, const Mat4& world);
void validate(const Mesh& mesh);
void validate(const Image& image);

} // namespace openbus::render
