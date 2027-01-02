#pragma once

#include "landscape.hpp"
#include "passengers/passenger.hpp"
#include "ticketing/ticketing.hpp"

namespace openbus::app {

using RoadReport=world::RoadReport;

// A stand may belong to a different tile than the road beside it. Use
// the same newest-first lookup for entry matching, transfers and AI.
std::map<std::uint32_t,std::size_t> station_tiles(const TimetableData&);

struct LegPath {
    std::uint32_t object{};
    int slot{};
    std::size_t tile{};
    float length{};
};
struct StationLink {
    float length{}, lateral_start{}, lateral_end{}, along_start{}, along_end{};
    std::size_t first{}, last{};
};
struct LaneSpan {
    float begin{}, end{}, speed_limit{};
    std::uint32_t object{};
    int signal{-1};
};
struct Guide {
    std::vector<Point3> points;
    std::vector<float> distances;
    std::vector<LaneSpan> lanes;
    std::optional<float> start, end;
    std::size_t references{};
    float largest_gap{};
    std::string failure; // first missing or disconnected authored reference
    Point3 sample(float distance) const;
    // For a displaced stand, project only onto the most recently appended
    // lane. The caller supplies a nominal station on this guide.
    float station(Point3 marker,float nominal,float begin=0) const;
};
struct Stand {
    world::Stop stop;
    Point3 position{};
    bool located=false;
    WaitingLayout waiting;
};

struct TourLeg {
    std::size_t trip{},first{},last{}; // Inclusive indices in the joined schedule
    float departure{},arrival{};
    Text line,target,profile;
    bool starts_without_boarding{};
};

struct Route {
    std::vector<Stand> stands;
    std::vector<std::vector<LegPath>> legs;
    std::vector<StationLink> links;
    std::vector<Guide> guides;
    std::vector<std::vector<Point3>> lines;
    // A change of service can replace every line on the same landscape.
    std::size_t line_revision{};
    std::size_t paths_found{},revision{};
    float distance=0;
    bool at_stop=false,served=false,complete=false;
    unsigned onboard{},boarding{},leaving{},boarded{},alighted{},served_count{},passed_count{};
    std::size_t index{};
    unsigned seed=1,capacity=80;
    int passenger_factor=100;
    passengers::Density density{};
    float demand_time{};
    float dwell=0;
    std::vector<TourLeg> services;
    std::size_t service{};
    // Line i leads into stand i. At a shared terminus that incoming line
    // still belongs to the previous trip.
    bool active_stop(std::size_t i) const {
        return service>=services.size() ||
               (i>=services[service].first && i<=services[service].last);
    }
    bool active_line(std::size_t i) const {
        return active_stop(i) && (!service || service>=services.size() ||
                                  i>services[service].first ||
                                  services[service-1].last!=i);
    }
    float layover{};
    // Prepare a connected player tour before creating its vehicle. A
    // single trip uses the normal vehicle schedule loader.
    std::shared_ptr<const Schedule> join(const Content&,const fs::path& line,ScheduleSelection,
                                         unsigned count,TimetableData::Date date);
    // Pure path assembly is shared by the player and scheduled services.
    // Vector export can omit links with negative endpoint or tile indices. Live
    // routes keep strict validation when no skipped-link counter is supplied.
    void prepare(const Schedule&,const fs::path& timetable,unsigned* skipped_links=nullptr);
    void bind(const std::map<std::size_t,Region>& regions,const Schedule&,const TerrainMap* map=nullptr);
    void load_stands(Landscape&,const Schedule&,const fs::path& timetable);
    void start(Landscape&,vehicle::Bus&,const fs::path& timetable);
    void seek(vehicle::Bus&,std::size_t stop);
    void refresh(Landscape&,const vehicle::Bus&);
    struct Observation {
        Point3 nose,forward;
        float speed{};
        world::RoadReading guided;
    };
    Observation prepare_step(Landscape&,vehicle::Bus&);
    void observe_road(float dt,const world::Traffic&,const Observation&);
    void step_service(float dt,const Landscape&,vehicle::Bus&,ticketing::Desk*,passengers::Cabin*,bool manual=true);
    void step(float dt,Landscape&,vehicle::Bus&,ticketing::Desk* desk=nullptr,passengers::Cabin* cabin=nullptr);
    const Stand* current() const;
    unsigned waiting() const;
    float stand_heading() const; // radians, positive from +Z towards +X
    bool waypoint(std::size_t i) const { return i<pass.size() && pass[i]; }
    bool waypoint_halt(std::size_t i) const;
    const RoadReport& road() const {return monitor.report();}
private:
    // Route-only tile data survives scenery streaming; no render meshes or collisions.
    std::map<std::size_t,Region> route_regions;
    std::set<std::size_t> stop_regions;
    world::RoadMonitor monitor;
    std::vector<bool> pass;
    std::size_t last_call{};
    std::chrono::sys_days service_day{};
    bool final_call() const;
    void select_service(vehicle::Bus& bus,bool at_boundary);
    bool arrived=false,request=false,encountered=false,stopped_at_call=false;
    float service_clock=0;
    void refresh(Landscape&,const Schedule&);
    void change(std::size_t id);
};

} // namespace openbus::app
