#pragma once

#include "route.hpp"
#include "multiplayer.hpp"
#include "drivers.hpp"
#include "atmosphere.hpp"
#include "render/sky.hpp"
#include "scheduled_traffic.hpp"
#include "passengers/passenger.hpp"

#include <fstream>

namespace openbus::app {

inline constexpr float tick=.02f;
std::string_view gear_name(vehicle::Gear);
std::string_view view_name(View);

struct Command {
    int frame;
    std::string name;
    std::string parameter;
};
std::vector<Command> read_commands(const fs::path& path);

class Session {
public:
    Options options;
    Content content;
    Selection selection;
    render::Sky sky;
    std::vector<CloudLayer> clouds;
    assets::Library library;
    Landscape landscape;
    assets::Season season=assets::Season::Summer;
    std::shared_ptr<const assets::Model> vehicle_model;
    const assets::Livery* livery=nullptr;
    std::unique_ptr<vehicle::Bus> bus;
    Route route;
    DrivingReport report;
    ScheduledTraffic scheduled;
    std::vector<RemoteBus> peers;
    bool horn_down=false,horn_tap=false;
    std::size_t peak_services=0;
    std::unique_ptr<ticketing::Desk> desk;
    vehicle::EventSink audio;
    std::unique_ptr<passengers::Cabin> cabin;
    unsigned initial_load=0;
    int frame=0;
    float peak_speed=0;
    unsigned resets=0,missing_surface_ticks=0,contact_ticks=0,impacts=0;
    Session(Options,Progress progress={});
    Session(const Session&)=delete;
    const vehicle::State& state() const { return bus->state(); }
    bool imperial_speed() const {
        return options.speed_units == 1 || (options.speed_units == 0 && landscape.imperial_speed_limits());
    }
    float display_speed(float mps) const { return mps * (imperial_speed() ? 2.2369363f : 3.6f); }
    const char* speed_unit() const { return imperial_speed() ? "mph" : "km/h"; }
    Mat4 presentation_pose(float fraction=1,std::size_t section=0) const;
    std::size_t expected_stops() const {
        // Only assess calls for which this driver accepted responsibility.
        // A teleport resets the route to the first call.
        const auto offset=options.duty && !resets?options.stop.value_or(0):0;
        return offset<route.stands.size()?route.stands.size()-offset:0;
    }
    bool completed_itinerary() const {
        return route.complete && expected_stops()!=0 && route.served_count==expected_stops();
    }
    vehicle::Controls last{};
    bool action(vehicle::Action);
    bool gear(vehicle::Gear);
    bool shift(int position);
    bool sign(std::string line,int code,bool target_only=false);
    enum class FareAction { Automatic, Issue, Coin, Complete };
    bool fare(FareAction,std::size_t index=0);
    bool trigger(std::string name);
    bool drag(std::string_view name,float dx,float dy);
    static bool in_beam(const vehicle::State&,Point3);

    bool scripted_drive() const {return !commands.empty();}
    void reset(std::size_t spawn);
    bool snow() const;
    void weather(float cloud,float rain,float temperature);
    void conditions(const Atmosphere&);
    void calendar(std::chrono::year_month_day date,float seconds);
    void time(float seconds);
    std::optional<float> next_stop_wait() const;
    void advance_clock(float seconds);
    void continue_trip();
    void step(vehicle::Controls c={},bool automatic=false);
    void finish() const;
    std::string status;
    float status_seconds=0;
    void message(std::string value);
private:
    std::array<std::vector<Mat4>,2> previous_poses;
    bool collision_bypassed=false;
    int auto_signal=0,signal_hold=0;
    int beam_clear_since=-1;
    int assist_indicator=0;
    bool assist_turned=false;
    enum class DoorAssist { Idle, Loading, Closing };
    DoorAssist assist_doors=DoorAssist::Idle;
    std::size_t assist_stop=0;
    float assist_door_retry=0, assist_front=0, assist_rear=0;
    bool assist_parking=false;
    void apply_assists(vehicle::Controls&,bool automatic);
    friend class Journey;
    bool recording=false,overflow=false;
    std::vector<Command> commands,history;
    void remember(std::string name,std::string parameter={});
    void start_trace();
    void apply_conditions();
    void set_calendar(std::chrono::year_month_day,float);
    bool send_drag(std::string_view event,float dx,float dy);
    bool send_trigger(std::string_view name);
    std::size_t cursor=0;
    vehicle::Controls scripted{};
    std::ofstream trace;
    Point3 stream_center{};
    void execute(const Command&);
    void refresh_season();
    world::TrafficWorker traffic_worker;
};
} // namespace openbus::app
