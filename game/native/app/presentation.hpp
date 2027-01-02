#pragma once

#include "photo.hpp"
#include "body.hpp"
#include "fleet.hpp"
#include "displays.hpp"
#include "navigation/service_day.hpp"
#include "rail_models.hpp"
#include "assets/livery.hpp"
#include "passengers/actors/live.hpp"

#include <unordered_map>

namespace openbus::app {

class Presentation {
    Session& sim;
    Displays displays, scenery_displays;
    navigation::Calendar calendar;
    Fleet fleet;
    struct PeerVisual {
        std::string model_id;
        std::shared_ptr<const assets::Model> model;
    };
    std::map<std::string,PeerVisual> peer_models;
    assets::LiveryCache paint_cache, car_paint;
    assets::ParticleSystem particles;
    std::shared_ptr<const assets::Model> vehicle;
    struct Section {
        std::shared_ptr<const assets::Model> model;
        assets::Pose pose;
        std::unique_ptr<VehicleBody> substitute;
    };
    std::vector<Section> sections;
    assets::Pose pose;
    struct PlayerPart {
        render::Draw draw;
        std::string event;
        bool display=false,glass=false;
    };
    assets::InstanceLayout player_layout;
    assets::LightLayout player_lamps;
    std::vector<PlayerPart> player_parts;
    const assets::Livery* player_paint{};
    std::size_t player_failures{};
    std::unique_ptr<VehicleBody> body;
    bool using_body=false,using_tail=false,hybrid=false,partial=false;
    std::vector<std::shared_ptr<const Image>> scripts;
    std::vector<std::uint64_t> revisions;
    fs::path cloud_file;
    std::shared_ptr<const Image> cloud_sheet;
    struct Template {
        std::shared_ptr<const assets::Model> model;
        int weight;
    };
    std::vector<Template> cars,people,drivers;
    actors::Live actors_live;
    // A rig's material layout is shared by every cached gait pose.
    using ActorMaterials = std::vector<std::shared_ptr<const render::Draw::Materials>>;
    std::unordered_map<const actors::Rig*,
        std::unordered_map<const assets::Livery*,ActorMaterials>> actor_materials;
    bool posed_actor(render::Frame&,const assets::Model&,float,const Mat4&,
                     const actors::Movement&,std::uint64_t,RenderStage);
    std::optional<actors::Wheel> player_wheel;
    void actor(render::Frame&,std::uint64_t id,const Mat4&,const actors::Movement&,bool full_detail=false);
    const assets::Model* road_model(std::uint32_t id,bool person) const;
    std::vector<Clickable> clickable;
    struct RailPartView {
        assets::RailChannels controls;
        assets::InstanceLayout pose;
        assets::LightLayout lamps;
        std::vector<render::Draw> parts;
        std::map<fs::path,std::shared_ptr<const Image>> images;
        std::string destination;
        std::uint32_t number{};
    };
    struct Coach {
        RailPartView body;
        std::vector<RailPartView> pieces;
    };
    struct Train {
        float metres{};
        std::vector<Coach> cars;
    };
    std::map<std::uint32_t,Train> rail_travel;
    RailModels rolling_stock;
    std::map<fs::path,std::shared_ptr<const Mesh>> cash;
    mutable std::map<fs::path,render::Color> paint_colors;
    render::Color paint_color(const Material&) const;
    render::Color body_color(std::span<const assets::Instance>,const assets::Livery*) const;
    mutable std::optional<render::Color> player_map_color;
    std::size_t displayed_services=0,substitute_services=0;
    std::size_t displayed_cars=0,substitute_cars=0;
    void fare_pieces(render::Frame&,const Mat4&);
    render::Camera last_camera;
    render::PaniniProjection last_projection;
    std::vector<render::Frustum> view_frusta;
    std::size_t previous_draw_count{};
    std::size_t next_road_image{};
    std::vector<render::Draw> player_draws;
    render::Frame reusable_frame;
    Landscape::StaticDraws static_draws;
    // Inputs to exterior model selection, placement-specific paint and lamps.
    // Labels and transforms are immutable within a landscape publication.
    struct SceneryInputs {
        const Placement* placement;
        std::size_t lod;
        std::uint32_t seed;
        int phase;
        unsigned month;
        float streetlights,glow;
        bool in_use,flash,roadwork;
        bool operator==(const SceneryInputs&) const = default;
    };
    struct ScenerySample {
        std::optional<SceneryInputs> inputs;
        std::vector<render::Draw> draws;
        std::vector<assets::Light> lamps;
        std::map<fs::path,std::shared_ptr<const Image>> images;
        std::size_t generation{}, offset{};
    };
    std::vector<ScenerySample> scenery_samples;
    std::size_t scenery_generation{};
    std::optional<std::size_t> sampled_revision;
    std::map<fs::path,MirrorScale> mirror_scales;
    std::vector<MirrorPanel> mirror_panels;
    bool visible_in_views(Point3,float) const;
    std::optional<render::LayerCounts> original_layers;
    int last_frame=0;
    unsigned resets=0;
    void load_traffic();
    std::vector<world::Agent> interpolated_traffic;
    struct RoadVisual {
        assets::InstanceLayout pose;
        assets::LightLayout lamps;
        const assets::Livery* paint{};
        std::vector<render::Draw> draws;
        bool visible{};
    };
    std::unordered_map<std::uint32_t,RoadVisual> road_visuals;
    enum class RoadBatch { All, Cars, Pedestrians };
    struct RoadWorker;
    std::unique_ptr<RoadWorker> road_worker, car_worker;
    void services(render::Frame&,float dt,float fraction,bool reuse);
    void agents(render::Frame&,float dt,float fraction,std::span<const world::Agent>,bool reuse,
                RoadBatch batch=RoadBatch::All);
    void rail(render::Frame&,float dt,bool reuse);
    void scenery(render::Frame&, Landscape::StaticDraws*);
    void player(render::Frame&,float dt,float fraction,bool reuse);
    render::Frame build_frame(int w,int h,float fraction,bool reuse);
public:
    Cameras cameras;
    PhotoMode photo;
    explicit Presentation(Session&);
    ~Presentation();
    Image capture_photo(render::Device&,float fraction=1);
    render::Frame build(int w,int h,float fraction=1);
    // Borrowed until the next reused build. Consumers may append UI, but the
    // draw prefix must remain intact for reuse. build() returns an owned frame.
    render::Frame& build_reused(int w,int h,float fraction=1);
    render::LayerCounts source_counts(const render::Frame& f) const {
        return original_layers?*original_layers:render::count_layers(f);
    }
    std::string pick(float ndc_x,float ndc_y) const;
    std::size_t interaction_count() const {return clickable.size();}
    std::span<const MirrorPanel> visible_glass() const {return mirror_panels;}
    actors::CacheInfo actor_cache() const {return actors_live.info();}
    void report_actors(std::ostream&) const;
    bool substitute() const {return using_body || using_tail;}
    std::string_view body_source() const {
        return hybrid?"hybrid":substitute()?"generated":partial?"partial":"complete";
    }
    render::Color player_color() const;
    render::Color service_color(std::uint32_t id) const;
    std::size_t service_count() const {return displayed_services;}
    std::size_t service_substitutes() const {return substitute_services;}
    fs::path road_source(std::uint32_t id,bool bus) const;
    std::optional<FleetRecord> fleet_assignment(std::uint32_t id) const {return fleet.assignment(id);}
    std::size_t rail_models() const {return displayed_cars;}
    std::size_t rail_substitutes() const {return substitute_cars;}
    const assets::ModelInfo& vehicle_model() const {return vehicle->info();}
};
} // namespace openbus::app
