#pragma once

#include "landscape.hpp"
#include "rail.hpp"

#include <array>

namespace openbus::app {

// Transfer every body of the player vehicle into the civilian obstacle
// model before spawning, moving or publishing other scheduled services.
struct TrafficPlayer {
    world::Agent head;
    std::array<world::Agent,32> trailers;
    std::size_t trailer_count{};
    Point3 position{};
    std::chrono::year_month_day date{};
    float time{};
    std::span<const world::Agent> parts() const {
        return std::span(trailers).first(trailer_count);
    }
};
TrafficPlayer traffic_player(const vehicle::Bus&);
void step_traffic(world::Traffic&,float dt,const vehicle::Bus&);

struct ScheduledBus {
    std::uint32_t id{};
    Mat4 transform;
    std::string line, destination, group, service, trip_name, next_stop;
    std::size_t tour{}, trip{}, stop{};
    float speed{}, delay{}, doors{};
    bool stopped{}, boarding{}, braking{};
    int blinker{};
};

struct Duty : ScheduledBus {
    struct Platform {
        std::uint32_t id{};
        std::string name;
        float arrival{},departure{}; // operating day seconds, including 24:xx
        bool waypoint{};
    };
    std::chrono::year_month_day date{},service_day{};
    float time{};
    std::uint32_t stop_id{};
    std::size_t stops{},profile{};
    std::string file,tour_name;
    SavedPose pose;
    std::vector<Platform> platforms;
    DutyState state;
};

// Map-wide timetable search, independent of the player and streaming range.
std::vector<Duty> find_duties(const Content&,const Options&,
                              std::vector<std::string>* warnings=nullptr);
// Same civil date. Wrap to the first eligible departure if none are later.
std::optional<float> next_duty_time(const Content&,const Options&);
// Resolve an active bus, or arrange relief at a passenger stop it still
// has to serve. A failed resolution leaves the old options unchanged.
void take_duty(const Content&,Options&,const Duty&,std::optional<std::size_t> future_stop={});
void validate_duty(const Content&,const Options&,Selection&,Landscape&);

// Scheduled passengers' services, independently of the player's physics.
// start() indexes local departures. step(0,...) explicitly resynchronizes
// after a reset or a change of the simulation clock.
class ScheduledTraffic {
    struct Data;
    std::unique_ptr<Data> data;
public:
    ScheduledTraffic();
    ~ScheduledTraffic();
    ScheduledTraffic(ScheduledTraffic&&) noexcept;
    ScheduledTraffic& operator=(ScheduledTraffic&&) noexcept;
    void start(const Content&,const Selection&,const Options&,Landscape&,const vehicle::Bus&,std::size_t limit=8);
    void step(float dt,Landscape&,const vehicle::Bus&);
    void step(float dt,Landscape&,const TrafficPlayer&);
    void reserve_trip(const fs::path&,const ScheduleSelection&,const Schedule&,Landscape&);
    // Return the player's previous service to dispatch on the next
    // positive tick, preserving active actors, delay memory and trains.
    void release_duty() noexcept;
    const std::vector<ScheduledBus>& buses() const;
    // Sample service motion for display without changing its collision pose.
    Mat4 pose(const ScheduledBus&,float fraction) const;
    std::vector<Duty> duties(const Landscape&,const vehicle::Bus&) const;
    const std::vector<ScheduledTrain>& trains() const;
    std::vector<RailModelFile> approaching_rail(Point3 observer) const;
    const std::vector<std::string>& warnings() const;
};

} // namespace openbus::app
