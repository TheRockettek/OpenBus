#pragma once

#include "content.hpp"
#include "hud/layout.hpp"
#include "duty.hpp"
#include "passengers/demand.hpp"
#include "render/layers.hpp"
#include "render/effects.hpp"
#include "vehicle/vehicle.hpp"

#include <span>
#include <set>
#include <chrono>

namespace openbus::tutorial {struct Course;}
namespace openbus::editor {class Project;}
namespace openbus::app {
namespace fs=std::filesystem;
enum class View { Cab, Exterior, Passenger, Map, Free };
enum class Sheet { None, Timetable, Destination, Equipment, Report, Climate, Doors, Weather, Metar, NewDriver, Maintenance, Settings, Save, Load, Drivers, Duties, Inspector, Actions, Labels, Pause, Wheels };
enum class SettingsTab { General, Controls, Interface, Graphics, Mirrors, Sound, Traffic, Effects, PostEffects, Network };
enum class SetupPage { Service,Conditions,Situations,Tutorials,Daytime };

struct SavedPose {
    int tile_x{},tile_z{};
    Point3 position{};
    std::array<float,4> rotation{0,0,0,1};
};
struct Climate {
    float visibility=0, lightness=1, wind_x=.84f, wind_z=.18f, wetness=0;
    bool snow=false, snowy_road=false;
    int precipitation=0;
    std::optional<float> dewpoint;
    float pressure=1013,cloud_height=300,ground_moisture=0,ground_coverage=0;
    std::string cloud_type;
};
struct Sign {
    std::string line;
    std::optional<int> code;
    // Some saved buses only provide the padded three-row text.
    std::string matrix_number, matrix, first, second;
};
// Reproducible inspection views for image comparisons. No driving state.
struct ReferenceView {
    enum class Space {World,Bus,Tile} space=Space::World;
    int tile_x{},tile_z{};
    Point3 eye{},target{};
    float fov=56;
};
struct BenchmarkOptions {
    int samples=0,warmup=8,steps=1,sweep_seconds=0,display_hz=0;
    fs::path csv,report;
};
struct Checkpoint;
struct DriverCard;
struct Options {
    std::string multiplayer="https://minimap.openbus.gg",player_name="Driver",map_revision;
    bool online=true;
    bool share_drive() const {
        return online && !headless && !hidden && !frames && !benchmark.samples &&
               !benchmark.sweep_seconds && !demo && drive.empty() &&
               resume.empty() && !checkpoint && load_slot.empty();
    }
    static void validate_player_name(std::string_view);
    fs::path export_map;
    bool remote_buses=true;
    fs::path root;
    fs::path controls,check_controls;
    fs::path preset,settings_file,export_settings;
    bool list_presets=false,inspect_settings=false;
    int max_fps=0,mirror_size=512,mirror_interval=2,mirror_fps=60,particle_limit=2048;
    float min_object_size=0, min_mirror_object_size=0;
    int max_complexity=5, mirror_min_pixels=2;
    int mirror_range=500;
    bool dynamic_mirrors=true,stagger_mirrors=true,mipmaps=true;
    HudLayout hud = standard_hud();
    int hud_padding_x=32, hud_padding_y=32;
    bool hud_avoid_mirrors=true, hud_editor=false, hud_preview=false;
    int anisotropy=8, render_scale=100, ui_scale=0; // 0 selects automatic interface sizing
    int camera_transition_ms=300, free_camera_speed=9;
    bool player_driver=true;
    bool supersampling=false, edge_aa=false, fsr1=false, motion_vectors=false;
    int temporal_upscaler=0, frame_generation=0;
    bool hdr=false;
    float exposure=0, bloom=0, bloom_threshold=.8f, bloom_radius=4;
    float wetness=0, scattering=0, height_fog=0, fog_height=30;
    float snow_effect=0, snow_size=1;
    bool cascades=false;
    float cascade_extent=24;
    float taa=0, ao=0, ao_radius=1.5f, screen_wetness=0, reflection_range=18;
    float gi=0, gi_radius=3, auto_exposure=1, exposure_speed=1.5f;
    bool smaa=false;
    float smaa_threshold=.1f;
    int smaa_steps=16;
    float panini=0, panini_squeeze=.5f;
    int scenery_lod=2;
    render::GraphicsEffects graphics_effects() const {
        return {hdr, exposure, bloom, bloom_threshold, bloom_radius,
                wetness, scattering, height_fog, fog_height, snow_effect, snow_size, cascades, cascade_extent,
                taa, ao, ao_radius, screen_wetness, reflection_range,
                gi, gi_radius, auto_exposure, exposure_speed, smaa, smaa_threshold, smaa_steps, panini, panini_squeeze, scenery_lod};
    }
    bool batch_opaque_scenery=true;
    bool static_occlusion=false;
    bool persistent_commands=true;
    bool spatial_culling=true;
    bool ordered_instances=true;
    bool mirror_hierarchy=true;
    bool gpu_commands=true;
    bool tile_lookahead=true;
    bool terrain_cache=true;
    bool traffic_bounds=true;

    bool scenery_audio=true,traffic_audio=true,sound_doppler=true;
    unsigned ai_script_interval=5,scenery_script_interval=5;
    float ai_script_near=0,scenery_script_near=0;
    unsigned player_script_hz=60; // fixed for the lifetime of a journey
    unsigned tyre_response=100, suspension_response=100, passenger_balance=100;
    bool junction_grades=true, auto_clearance=false;
    bool auto_start_bus=false, minimap_3d=true, minimap_buildings=false, baked_minimap=false;
    int map_theme=0;
    int speed_units=0; // 0 auto, 1 mph, 2 km/h
    bool auto_metar=false, auto_lights=false, auto_indicators=true, auto_heating=false, auto_interior_lights=false, auto_doors=false;
    fs::path project_file;
    std::shared_ptr<const editor::Project> project;
    fs::path timetable_project;
    std::string timetable_revision; // pins the sidecar selected by a resumed journey
    bool list_tutorials=false,list_lessons=false,reading_lesson=false;
    unsigned tutorial{};
    std::optional<unsigned> lesson;
    std::string language="ENG";
    std::shared_ptr<const tutorial::Course> course;
    bool list_situation_vehicles=false;
    std::optional<std::size_t> situation_vehicle;
    bool list_inputs=false,monitor_inputs=false,input_setup=false;
    std::optional<unsigned> wheel_feedback; // --list-inputs port, always opt-in per launch
    float wheel_gain=.25f,wheel_vibration=.15f;
    std::string map="Grundorf",bus="Vehicles/MAN_SD202/MAN_D92.bus",parent,number="3899";
    std::string schedule,hof,tickets,livery,plate,season="auto";
    std::set<std::string> specified;
    std::optional<SavedPose> pose;
    CabInstruments instruments{};
    std::optional<DutyState> duty;
    bool list_duties=false,estimate_load=false;
    std::optional<unsigned> expected_load;
    std::optional<unsigned> duty_stops,take_duty_id,relief_stop;
    std::optional<float> fuel;
    int wear_lifespan=3,ticket_mode=1,passenger_factor=100;
    bool map_demand=true;
    std::optional<unsigned> workshop;
    bool list_workshops=false;
    std::optional<std::size_t> stop;
    Climate climate;
    Sign sign;
    bool list_destinations=false,list_routes=false,terminal=false;
    bool inspect_sky=false;
    bool list_drivers=false,inspect_driver=false,stop_report=false,hold_for_time=false;
    std::string driver;
    struct CardRequest {
        std::string use,create,edit,name,birthday,gender;
        std::optional<bool> archived;
        fs::path portrait;
        bool list=false;
    } cards;
    std::shared_ptr<const DriverCard> card;
    fs::path logbook, diagnostic_log;
    std::string log_level="INFO";
    bool list_situations=false,list_weather=false,strict_scripts=false,collisions=false;
    fs::path situation,weather_file,user_weather,export_weather;
    bool inspect_weather=false,list_clouds=false;
    std::optional<float> wind_speed,wind_from;
    std::chrono::year_month_day date{std::chrono::year{1992},std::chrono::June,std::chrono::day{1}};
    ScheduleSelection selection;
    std::optional<std::size_t> spawn;
    int width=1366,height=768;
    View view=View::Exterior;
    std::optional<ReferenceView> reference_view;
    Sheet sheet=Sheet::None;
    SettingsTab settings_tab=SettingsTab::Graphics;
    SetupPage setup_page=SetupPage::Service;
    float time=43200,temperature=18,cloud=.39f,rain=0,range=1000,volume=.7f,parking=.65f;
    unsigned seed=1,cars=100,walkers=24,buses=20,trains=4,traffic_interval=1;
    bool authored_train_lengths=false; // Replay journeys through version 16.
    bool adaptive_traffic=true, seamless_traffic=true;
    int frames=0;
    std::size_t coupling=0;
    BenchmarkOptions benchmark;
    bool headless=false,hidden=false,vsync=true,audio=true,shadows=true,mirrors=true,ui=true,fullscreen=false;
    bool mouse_drive=false,start_screen=false,driving_aids=true,route_markers=true;
    bool demo=false,autodrive=false,list=false,list_liveries=false,help=false,cold=false,menu=false,diagnostics=false,frame_chart=false,verbose=false,standins=true;
    bool list_maps=false,list_buses=false,list_lines=false,match_trip=false;
    bool explicit_time=false,explicit_trip=false,explicit_frames=false,verify_trip=false;
    bool manual_sales=false,manual=false,inspect_frame=false,capture_initial=false;
    bool render_every_frame=false;
    unsigned trip_count=1;
    bool needs_scene() const {return !headless || inspect_frame || benchmark.samples>0;}
    bool needs_collision_index() const {return collisions || auto_clearance;}
    bool list_layers=false;
    render::LayerMask hidden_layers;
    fs::path capture,trace,drive,save,resume,scene_report,route_audit;
    std::string save_slot,load_slot;
    bool list_saves=false;
    std::shared_ptr<const Checkpoint> checkpoint;
    static Options parse(std::span<const std::string_view> args);
};

struct Selection {
    fs::path map,money;
    vehicle::Config vehicle;
    std::vector<passengers::Call> prior_calls{};
};
fs::path map_folder(const Content&,const std::string&);
fs::path bus_file(const Content&,const std::string&);
fs::path local_hof(const Content&,const fs::path& directory,const fs::path& map_folder);
void load_project(const Content&,Options&,bool infer_map);
void prepare_timetable(const Content&,Options&);
Selection select(const Content& content,const Options& settings);
void prepare_course(const Content&,Options&);
bool import_or_list(const Content&,Options&);
std::vector<fs::path> weather_files(const Content&);
std::string_view help();
std::string display_date(std::chrono::year_month_day);
std::string date_string(std::chrono::year_month_day);
std::string service_time(float seconds);
std::string clock_string(float seconds,bool precise=true);
std::chrono::year_month_day parse_date(std::string_view);
fs::path discover_game();
void verify_output(const Content&, const fs::path&);
} // namespace openbus::app
