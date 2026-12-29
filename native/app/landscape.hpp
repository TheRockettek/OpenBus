#pragma once

#include "options.hpp"
#include "assets/assets.hpp"
#include "render/frame.hpp"
#include "world/traffic.hpp"
#include "world/collision.hpp"

#include <set>

namespace openbus::app {
using Progress=std::function<void(std::string_view phase,float fraction)>;

struct Placement {
    std::shared_ptr<const assets::Model> model;
    Mat4 transform;
    std::uint32_t id{},parent{};
    int signal=-1;
    std::vector<std::string> labels;
    bool ground=false;
    int complexity=0;
    std::optional<render::Bounds> bounds;
    bool visible(Point3 camera, bool shadows, std::span<const render::Frustum> views, float range) const;
};

struct ParkedBody {
    std::uint32_t id;
    Mat4 world;
    Point3 size,centre;
    int complexity=0;
};
struct DepotSite {
    std::uint32_t id{};
    fs::path file;
    Mat4 world;
    Point3 size{},centre{}; // full dimensions and centre in model-local metres
    bool petrolstation{},depot{},approximate{};
};
struct Region {
    Point3 origin{};
    float width{};
    world::Tile tile;
    std::vector<render::Draw> geometry;
    std::map<fs::path,std::shared_ptr<const Image>> painted_masks;
    std::vector<Placement> animated;
    struct Building { Mat4 pose; Point3 minimum, maximum; };
    std::vector<Building> buildings;
    struct ParticleSource {
        std::shared_ptr<const assets::Model> model;
        Mat4 transform;
        std::uint64_t id;
        int complexity=0;
    };
    std::vector<ParticleSource> particle_sources;
    std::vector<ParkedBody> parked_bodies;
    std::vector<DepotSite> depots;
    std::shared_ptr<const render::GroundLight> ground_light() const {
        // Terrain is the first static draw of every scene-enabled region.
        return geometry.empty()?nullptr:geometry.front().ground_light;
    }
    std::size_t unresolved{},substitutes{},junctions{},parked{};
};

struct Spawn {
    Point3 position;
    float heading;
};

struct Landscape {
    const Options& options;
    assets::Library& assets;
    assets::ParkingLot parking;
    TerrainMap map;
    world::Loader loader;
    world::Traffic traffic;
    world::CollisionIndex collision;
    std::vector<Point3> origins;
    std::map<std::size_t,Region> loaded;
    std::set<std::size_t> unavailable;
    std::map<fs::path,std::shared_ptr<const assets::Model>> models;
    std::map<fs::path,std::shared_ptr<const Mesh>> substitutes;
    std::set<std::string> warnings;
    Point3 observer{};
    std::size_t start{}, revision{};
    float repair_time_min=10;
    Landscape(const Content&,const Selection&,const Options&,assets::Library&);
    ~Landscape();
    Spawn spawn(std::size_t index) const;
    void stream(Point3 focus,const Progress& progress={});
    std::optional<Surface> sample(float x,float z) const;
    std::optional<std::size_t> tile_at(Point3 point) const;
    std::vector<DepotSite> service_sites(std::size_t tile_index);
    bool on_depot(const Mat4& body,Point3 size,Point3 centre) const;
    // A reusable frame keeps the original static prefix, followed by dynamic
    // draws. The key includes camera-selected regions, not just streaming.
    struct StaticDraws {
        std::vector<std::size_t> regions;
        std::size_t revision{}, count{};
        int complexity=-1;
        std::shared_ptr<const render::Frame::StaticPrefix> prefix;
    };
    void render_static(render::Frame&, StaticDraws* reuse=nullptr) const;
    void warn(const std::string&);
private:
    std::vector<DepotSite> sites(const world::Tile&,Point3 origin);
    void refresh_ground_lights();
    Region load(std::size_t index);
    struct ModelSample {
        std::vector<assets::Instance> parts;
        std::vector<render::Draw> static_draws;
        std::optional<assets::Bounds> building_bounds;
    };
    using ModelSamples = std::map<fs::path,ModelSample>;
    void place(Region&,const world::Instance&,ModelSamples&);
    struct Prefetch;
    std::unique_ptr<Prefetch> prefetch;
    void prefetch_next(Point3 focus);
};

render::Draw draw_instance(const Mat4& pose,assets::Instance part);
render::Draw terrain(const TerrainGrid&,const std::vector<world::GroundLayer>&,Point3 origin,float width);
std::vector<Point3> tile_origins(const TerrainMap&,std::size_t reference);
} // namespace openbus::app
