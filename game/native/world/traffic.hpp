#pragma once

#include "world.hpp"

#include <span>

namespace openbus::world {

enum class TrafficModel { Vanilla, Adaptive };

struct Agent {
    std::uint32_t id{};
    int kind{}; // 0 car, 1 pedestrian, 2 externally driven bus, 3 rail vehicle
    Mat4 transform;
    float speed{}, length{}, width{};
    std::uint32_t object_id{};
    int path{}, blinker{};
    bool stopped{};
    // Longitudinal distance to a player vehicle intruding into the
    // civilian car's path. Negative suppresses the vehicle horn.
    float horn_distance=-1;
    bool priority_warning=false;
    // Completed ground travel used by presentation, interpolated with pose.
    double travelled{};
    // A moving adaptive car can show brake lamps before coming to rest.
    bool braking{};
};

// Presentation-only interpolation of completed authoritative poses.
Mat4 interpolate_pose(const Mat4& previous,const Mat4& current,float alpha);
bool footprints_overlap(const Agent& a,const Agent& b,float clearance=0);

struct MotorLane {
    LaneId id;
    std::vector<Point3> points;
    std::vector<LaneId> exits;
    float speed{}, priority{}, density{};
};
struct TrafficStats {
    std::size_t lanes{}, connections{}, sources{}, exits{}, signals{};
};

struct RailRequest {
    std::uint32_t object{};
    int signal{};
    // Signed seconds until the front enters and rear clears the crossing.
    float enter{},exit{};
};

// A positive limit indicates a matched motor lane. Distances refer to the
// front bumper. A signal is optional even for a valid lane.
struct RoadReading {
    float speed_limit{},offset{},signal_distance{-1};
    std::uint32_t signal_object{};
    int signal_index{-1};
    Point3 stop_line{},direction{};
};

struct RoadReport {
    bool located{},guided{},speeding{};
    float speed_limit{},offset{},signal_distance{-1},peak_excess{};
    int signal_aspect{-1},signal_index{-1};
    std::uint32_t signal_object{};
    unsigned signals_passed{},red_entries{},overspeed_events{};
    double overspeed_seconds{};
};

class Traffic {
    struct Data;
    std::unique_ptr<Data> data;
public:
    explicit Traffic(std::uint32_t seed = 1);
    ~Traffic();
    Traffic(Traffic&&) noexcept;
    Traffic& operator=(Traffic&&) noexcept;

    // Copies lanes in the coordinate frame of the caller. Re-adding a tile
    // replaces its paths. Call connect() once after a batch of changes.
    void add(const Tile& tile, Point3 tile_origin);
    void remove(std::size_t tile_index);
    void connect();
    TrafficStats stats() const;
    std::vector<MotorLane> motor_lanes() const;

    // Replenishes the local population up to the requested limits.
    void spawn(std::size_t cars, std::size_t people, Point3 near, float radius);
    void step(float seconds, const Mat4& bus, float bus_length = 12, float bus_width = 2.55f);
    // Additional player bodies occupy the road but are never published
    // as AI, so collision queries cannot hit the player's own trailer.
    void step(float seconds,const Mat4& bus,float bus_length,float bus_width,
              std::span<const Agent> trailers);
    const std::vector<Agent>& trailers() const;
    const std::vector<Agent>& agents() const;
    // Test only the published civilian population, including pedestrians.
    bool overlaps_population(const Agent&, float clearance = 0, bool tight = false) const;
    // The host uses 20 ms ticks. Two ticks select the optional 25 Hz solver.
    void set_update_interval(unsigned ticks);
    void set_model(TrafficModel model);
    void set_seamless_spawning(bool enabled);
    // Permit serial preparation for deterministic comparisons.
    void set_parallel_preparation(bool enabled);
    // Sample completed snapshots using the render fraction of the host tick.
    // A fraction of one returns the exact current authoritative state.
    void interpolate(float fraction,std::vector<Agent>& out) const;
    // Sample the current pose and planned lane poses at regular distances.
    // Stop at a red entry, an exit or the end of the actor's planned route.
    std::size_t preview(std::uint32_t id, std::span<Mat4> poses, float spacing=1) const;
    // The service scheduler owns these actors. Followers use their positions
    // as obstacles, while presentation can still select a separate bus model.
    void set_buses(const std::vector<Agent>&);
    const std::vector<Agent>& buses() const;
    void set_rail(std::span<const Agent> cars,std::span<const RailRequest> requests);
    const std::vector<Agent>& trains() const;

    void set_time(double seconds);
    int aspect(std::uint32_t object_id, int signal) const;
    // Remaining green seconds only when a fixed program changes directly
    // from green to red. Ordinary signals provide their own amber warning.
    std::optional<float> direct_red(std::uint32_t object_id,int signal) const;
    RoadReading road(Point3 nose,Point3 forward) const;
};

// One persistent civilian solver worker. The caller owns Traffic and must
// finish the tick before reading or mutating it, including streaming.
class TrafficWorker {
    struct Data;
    std::unique_ptr<Data> data;
public:
    struct Spawn {
        std::size_t cars{}, people{};
        Point3 near{};
        float radius{};
    };
    explicit TrafficWorker(bool enabled=true);
    ~TrafficWorker();
    void begin(Traffic&,float seconds,const Agent& player,
               std::span<const Agent> trailers={},std::optional<Spawn> spawn={});
    void finish();
};

class RoadMonitor {
    RoadReport result;
    RoadReading pending;
    Point3 previous{};
public:
    // A valid guided reading takes precedence. Otherwise use the local
    // road graph up to the first ambiguous motor-lane branch.
    void step(const Traffic&,Point3 nose,Point3 forward,float speed,float dt,
              RoadReading guided={});
    const RoadReport& report() const {return result;}
};

} // namespace openbus::world
