#pragma once

#include "camera.hpp"
#include "body.hpp"
#include "fleet.hpp"
#include "displays.hpp"
#include "navigation/service_day.hpp"
#include "assets/rolling_stock.hpp"
#include "passengers/actors/live.hpp"

#include <unordered_map>

namespace openbus::app {

class Presentation {
    Session& sim;
    Displays displays;
    navigation::Calendar calendar;
    Fleet fleet;
    assets::ParticleSystem particles;
    std::shared_ptr<const assets::Model> vehicle;
    struct Section {
        std::shared_ptr<const assets::Model> model;
        assets::Pose pose;
        std::unique_ptr<VehicleBody> substitute;
    };
    std::vector<Section> sections;
    assets::Pose pose;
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
    void actor(render::Frame&,std::uint64_t id,const Mat4&,const actors::Movement&);
    const assets::Model* road_model(std::uint32_t id,bool person) const;
    std::vector<Clickable> clickable;
    std::map<std::uint32_t,float> rail_travel;
    std::map<fs::path,std::optional<assets::RailVisual>> rolling_stock;
    std::map<fs::path,std::shared_ptr<const Mesh>> cash;
    mutable std::map<fs::path,render::Color> paint_colors;
    render::Color paint_color(const Material&) const;
    render::Color body_color(std::span<const assets::Instance>,const assets::Livery*) const;
    mutable std::optional<render::Color> player_map_color;
    std::size_t displayed_services=0,substitute_services=0;
    std::size_t displayed_cars=0,substitute_cars=0;
    void fare_pieces(render::Frame&,const Mat4&);
    render::Camera last_camera;
    std::vector<render::Frustum> view_frusta;
    std::size_t previous_draw_count{};
    std::vector<render::Draw> player_draws;
    render::Frame reusable_frame;
    Landscape::StaticDraws static_draws;
    std::map<fs::path,MirrorScale> mirror_scales;
    bool visible_in_views(Point3,float) const;
    std::optional<render::LayerCounts> original_layers;
    int last_frame=0;
    unsigned resets=0;
    void load_traffic();
    std::vector<world::Agent> interpolated_traffic;
    void agents(render::Frame&,float dt,float fraction);
    void rail(render::Frame&,float dt);
    void scenery(render::Frame&, Landscape::StaticDraws*);
    void player(render::Frame&,float dt,float fraction);
    render::Frame build_frame(int w,int h,float fraction,bool reuse);
public:
    Cameras cameras;
    explicit Presentation(Session&);
    render::Frame build(int w,int h,float fraction=1);
    // Borrowed until the next reused build. Consumers may append UI, but the
    // draw prefix must remain intact for reuse. build() returns an owned frame.
    render::Frame& build_reused(int w,int h,float fraction=1);
    render::LayerCounts source_counts(const render::Frame& f) const {
        return original_layers?*original_layers:render::count_layers(f);
    }
    std::string pick(float ndc_x,float ndc_y) const;
    std::size_t interaction_count() const {return clickable.size();}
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
