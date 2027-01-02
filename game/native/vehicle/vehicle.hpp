#pragma once

#include "cab_instruments.hpp"
#include "depot.hpp"
#include "scene.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbus::vehicle {

// World-space x, z in metres, in the same coordinates as Config::position.
// Return nullopt where there is no driveable terrain. Normal points upwards.
using SurfaceQuery = std::function<std::optional<Surface>(float x, float z)>;
using EventSink = std::function<void(std::string_view kind, std::string_view name)>;

// Earliest swept contact. Normal points out of the obstacle, and velocity
// is the obstacle's world-space velocity at the reported contact point.
struct Contact {
    float fraction = 1;
    Point3 normal{}, point{}, velocity{};
    std::uint32_t id = 0;
};
using SweepQuery = std::function<std::optional<Contact>(const Mat4& from, const Mat4& to,
                                                       Point3 size, Point3 centre, bool trailer, float dt)>;

// Optional CPU-only inputs for the installed script texture callbacks.
struct ScriptGlyph {
    std::shared_ptr<const Image> atlas;
    int x = 0, y = 0, width = 0, height = 0, advance = 0;
};
using GlyphQuery = std::function<std::optional<ScriptGlyph>(std::string_view font, char16_t character)>;
using ImageQuery = std::function<std::shared_ptr<const Image>(std::string_view name)>;

enum class Gear { Neutral, Drive, Reverse };
enum class Action {
    StartEngine, StopEngine, ToggleParkingBrake, ToggleDoorFront, ToggleDoorRear,
    DoorRequest, HornOn, HornOff, ToggleHeadlights, ToggleHighBeam, IndicatorLeft,
    IndicatorRight, IndicatorsOff, ToggleHazards, WiperNext, ToggleCabLight,
    ToggleInteriorLights, NextStop, PreviousStop
};

// Normalized steering rate per second, shared with the AUTO path preview.
float steering_rate(float speed, float actual, float requested);

struct Controls {
    float throttle = 0;        // [0,1]
    float brake = 0;           // [0,1]
    float steer = 0;           // [-1,1], positive to the right
    float clutch = 0;          // [0,1], fully depressed at 1
};

// Read-only normalized actuator requests. Coefficients, saturation and
// vibration lie in [0,1], centre in [-1,1]. Period is in microseconds.
struct Feedback {
    float spring=0, saturation=0, centre=0, friction=0, vibration=0;
    std::uint32_t period_us=0;
};

// Read-only 50 Hz cockpit feedback. Hold timing describes key operation,
// independently of the script's engine_on, shaft RPM and gear engagement.
struct Ignition {
    bool starting=false, stopping=false;
    bool holding=false;  // starter edge sent and not yet released
    bool powered=false;  // main or ignition bus energized
    float elapsed=0;     // seconds in current key sequence, zero when idle
    float starter_delay=0; // seconds to first starter edge, live while waiting
    float pressure_1_bar=-1, pressure_2_bar=-1; // reservoir bar, -1 when unavailable
};

// A read-only UTF-8 snapshot of the installed on-board controller.
// Panel line breaks are '\n'. Button commands use Bus::trigger("terminal_...").
struct Terminal {
    bool ibis=false, printer=false, printing=false, efad=false;
    bool afr4=false, ticketer=false, atron=false, wayfarer=false;
    int mode=0, input=0, digits=0, line=0, route=0, destination=0, fare=-1;
    std::string panel, interior, ticket_display;
    std::uint16_t fare_mask=0; // supported logical product slots, independent of page and fare pack
};

// Dashboard capability and observed script state. Front suspension travel
// is measured in metres from the uncompressed position (negative down).
struct Equipment {
    bool kneeling=false, kneeling_requested=false;
    float suspension_left=0, suspension_right=0;
    bool retarder=false, retarder_active=false;
    int retarder_level=0, retarder_levels=0;
    int range=0, ranges=0; // 0 = no automatic limit, 1..3 = selected top gear
};

// Script controls and weather measurements. Temperatures in Celsius,
// relative humidities and knob settings in fractions, water content in g/m³.
struct Climate {
    float cabin_temperature=0, outside_temperature=0;
    float relative_humidity=0, absolute_humidity=0;
    float outside_relative_humidity=0, outside_absolute_humidity=0;
    float precipitation_rate=0;
    bool heater=false, heater_on=false, fan=false, temperature_control=false;
    float fan_setting=0, temperature_setting=0;
    bool defrost=false, defrost_on=false, aircon=false, aircon_on=false;
    int wiper_mode=0, wiper_modes=0; // 0 off, 1 intermittent, 2 regular, 3 fast
    float wiper_position=0;
    bool washer=false, washing=false;
    bool stop_brake=false, stop_brake_on=false, stop_brake_active=false;
};

enum class MaintenanceAction { Refuel, StopRefuel, Repair };

// Capabilities describe the loaded controller. The cabin can show a
// disabled service even when there are no faults at present.
struct Maintenance {
    bool fuel=false, refuel=false, repair=false, on_depot=false, refuelling=false;
    bool engine_fault=false, transmission_fault=false, electrical_fault=false;
    bool door_fault=false, flat_battery=false;
    unsigned failed_lamps=0;
    float litres=0, capacity=0, fraction=0, litres_per_hour=0, litres_used=0;
    float repair_minutes=0; // total including callout when applicable
    float callout_minutes=0;
    bool battery=false;
    float battery_fraction=0;
    bool washing=false;
    float dirt=0, dirt_wiped=0, dirt_rate=0; // [0,1] body and glass, current increase per second
};

struct Camera {
    Point3 position{};
    float near_offset = 0;
    float fov = 50;            // degrees
    float yaw = 0, pitch = 0;  // radians, positive right and up
    float distance = 0;        // optional mirror camera parameter
};

struct Axle {
    float longitudinal = 0;    // z in metres
    float track = 0;           // centres of left and right contact patches
    float diameter = 0;
    float stiffness = 0;       // per side in N/m
    float damping = 0;         // per side in Ns/m
    float max_force = 0;       // per side in N
    bool driven = false;
};

struct Spec {
    std::string make, model, livery;
    float mass_kg = 0;
    float centre_of_mass_height = 0;
    Point3 inertia{};          // x, y, z in kg m^2
    Point3 size{}, centre{};   // width, height, length and local box centre
    float rolling_force = 0;
    float pivot = 0;           // longitudinal turning pivot
    float max_curvature = 0;   // reciprocal minimum turn radius in 1/m
    std::vector<Axle> axles;
    std::vector<Camera> driver_cameras, passenger_cameras, mirrors;
    std::size_t default_camera = 0;
    Point3 outside_centre{};
    std::optional<Point3> coupling_front, coupling_back;
    std::string couple_back;       // sibling .bus path in the source configuration
    bool reverse_back = false, script_shared = false;
    float max_joint_yaw = 0, min_joint_pitch = 0, max_joint_pitch = 0; // radians
    int joint_type = 0;
    int odometer_year = 1980, odometer_per_year = 60000;
    static Spec load(const std::filesystem::path& file);
};

// Estimated force that this section and its descendants exert on the
// preceding section. right/up/forward, newtons. Observations only.
struct CouplingLoad {
    Point3 world{},parent{};
    float wheel_torque=0; // N m, whole-vehicle drive command before tyre limits
    float tyre_effort=0;  // N, this axle including rolling resistance
    float yaw_rate=0;     // rad/s, this section's angular speed
    bool valid=false;
};

// A linked rear section and its pose in the head's world frame. Wheel,
// animation and joint variables belong to the head's shared script machine.
struct Trailer {
    std::filesystem::path bus;
    Spec spec;
    Point3 position{};
    float heading = 0, pitch = 0, roll = 0;
    float joint_yaw = 0, joint_pitch = 0;   // immediate parent minus trailer, radians
    float speed = 0;                        // signed m/s at the trailer axle
    CouplingLoad coupling{};
    Mat4 transform() const;
};

// Last complete survey, in script axle order (left then right). Travel is
// the raw spring displacement before the animation channel clamps it.
struct WheelContact {
    std::size_t section{}, axle{};
    bool right{};
    Point3 patch{}, normal{};
    SurfaceSource source{};
    float travel{}, load{}, slip{}; // metres, newtons, metres per second
};

// One entry per body, from the head to the last attached section. Only
// admitted riders count. Positions use the local axes of their current body.
struct PassengerLoad {
    unsigned count{};
    float sum_x{}, sum_z{};
    void add(Point3 position) {
        ++count;
        sum_x += position.x;
        sum_z += position.z;
    }
};

struct Config {
    std::filesystem::path bus, parent, depot, schedule, tickets, fonts;
    std::string number = "3899";
    ScheduleSelection selection{};
    Point3 position{};
    float heading = 0;         // radians, 0 toward +Z, positive toward +X
    float time = 12 * 3600;    // seconds after midnight
    float temperature = 18;    // degrees Celsius
    SurfaceQuery surface;
    bool auto_start = true;    // start through installed scripts before first tick
    std::uint32_t seed = 1;
    std::vector<std::pair<int,int>> script_textures;
    GlyphQuery glyph;
    ImageQuery texture_source;
    std::chrono::year_month_day date{std::chrono::year{1992},std::chrono::June,std::chrono::day{1}};
    ScriptPolicy script_policy = ScriptPolicy::Installed;
    unsigned script_interval = 1; // native ticks per authored frame, 2 is experimental
    unsigned script_hz = 0; // 0 uses the legacy interval; otherwise 25, 50 or 60 Hz
    SweepQuery collision_query;
    bool manual_transmission = false;  // request an installed manual gearbox
    std::shared_ptr<const Schedule> prepared_schedule{}; // optional merged service
    std::vector<std::size_t> service_boundaries{}; // inclusive final stop of each leg, in order
    std::optional<std::chrono::year_month_day> service_day{}; // date at timetable 00:00 on an active duty
    // Civil date and local seconds after midnight to solar elevation in degrees.
    std::function<float(std::chrono::year_month_day,float)> sun_altitude{};
    std::function<bool(const Mat4&,Point3 size,Point3 centre)> on_depot{};
    float repair_time_min=10; // off-depot service team's travel time
    int wear_lifespan=3; // [wear_lifespan] setting 0..4, 3 is normal (1x)
    // Consecutive lane poses from oldest to current, at 0.5 m stations.
    // Required only for articulated rolling starts. Translation is relative.
    std::vector<Mat4> approach{};
    // Saved dashboard inputs. Journey distance and elapsed time start at zero.
    CabInstruments instruments{};
    // Independent experimental responses, in percent. Zero is Vanilla.
    unsigned tyre_response = 0, suspension_response = 0, passenger_balance = 0;
};

struct State {
    Point3 position{};         // metres at vehicle origin
    float heading = 0, pitch = 0, roll = 0;  // radians, positive right, nose up, right side up
    float speed = 0;           // signed m/s
    float speed_kmh = 0;       // signed km/h
    float acceleration = 0;    // longitudinal m/s^2
    float steer = 0;           // actual normalized steering
    float curvature = 0;       // reciprocal turn radius in 1/m
    float rpm = 0;             // engine revolutions/minute
    float throttle = 0, brake = 0;
    float drive_force = 0, brake_force = 0;  // N
    float door_front = 0, door_rear = 0;     // [0,1]
    bool engine_on = false, parking_brake = true;
    bool headlights = false, indicator_left = false, indicator_right = false;
    bool stop_requested = false, surface_missing = false;
    Gear gear = Gear::Neutral;
    int transmission_gear = 0;
    bool manual = false;
    int manual_gear = 0;                // selected lever position, -1..6
    float clutch = 0;                   // pedal travel after physical slew
    double distance = 0;       // accumulated absolute metres
    double elapsed = 0;
    float time = 0;
    std::chrono::year_month_day date{};
    std::size_t next_stop = 0;
    std::string line, destination, stop;
    std::optional<Contact> contact;
    bool trailer_contact = false;
    std::size_t contact_section = 0; // head 0, attached bodies 1..N
    float impact_speed = 0, impact_energy = 0; // closing m/s and estimated kJ
    // A running engine or a script-armed hybrid drivetrain. Independent
    // of the selected gear, door interlocks and actual braking demand.
    bool traction_ready = false;
    Mat4 transform() const;
};

class Bus {
public:
    explicit Bus(const Config&);
    ~Bus();
    Bus(Bus&&) noexcept;
    Bus& operator=(Bus&&) noexcept;
    Bus(const Bus&) = delete;
    Bus& operator=(const Bus&) = delete;

    const Spec& spec() const;
    const State& state() const;
    const Trailer* trailer() const; // nullptr for a rigid bus
    std::span<const Trailer> trailers() const; // ordered from the head toward the rear
    // No stale contacts are returned while a survey is incomplete.
    std::vector<WheelContact> wheel_contacts() const;
    const Program& program() const;
    Machine& machine();
    const Machine& machine() const;
    VehicleHost& host();
    const VehicleHost& host() const;
    const Image* script_texture(std::size_t index) const;
    std::uint64_t texture_revision(std::size_t index) const;

    // Scheduled takeover, immediately after construction and before mutable
    // access, setup changes, sinks or stepping. On success reacquire any
    // borrowed references. On rejection the original parked bus is intact.
    bool rolling_start(float metres_per_second,std::string* diagnostic=nullptr);
    void step(float seconds, const Controls&);
    bool set_gear(Gear);
    bool shift_requires_brake() const; // delayed selector still sampling the pedal
    bool front_requires_parking() const; // front-door controller's handbrake interlock
    bool rear_requires_parking() const; // rear-door controller's handbrake interlock
    Feedback feedback(float spring_scale=1,float effects_scale=1) const;
    bool shift(int gear);               // -1 reverse, 0 neutral, 1..6 manual forward
    bool has_rear_door() const; // false on detected single-door controllers
    std::size_t door_count() const;
    float door_opening(std::size_t one_based) const; // [0,1], zero when absent
    // One-tick PAX requests. Lane is zero-based in the entry or exit list.
    bool request_entry(std::size_t lane);
    bool request_exit(std::size_t lane);
    bool command(Action);
    bool trigger(std::string_view name);
    Ignition ignition() const;
    Maintenance maintenance() const;
    bool maintain(MaintenanceAction);
    bool set_fuel_fraction(float fraction);
    Terminal terminal() const;
    Equipment equipment() const;
    Climate climate() const;
    int indicator_direction() const; // -1 left, 1 right, 0 off or hazards
    void passenger_lights(bool on);
    void passenger_windows(bool open);
    void set_event_sink(EventSink);
    void set_surface(SurfaceQuery);
    void set_collision_query(SweepQuery);
    void teleport(Point3 position, float heading);
    void set_time(float seconds);
    void advance_clock(float seconds);
    void begin_trip(Schedule schedule, std::chrono::sys_days day);
    void set_date(std::chrono::year_month_day);
    void set_weather(float temperature_c, float rainfall, int street_condition = 0);
    void set_humidity(float relative_fraction);
    void set_dewpoint(float temperature_c);
    void set_wind(float x, float z);
    void set_stop(std::size_t index);
    void clear_schedule(); // detach the timetable and retain the active destination sign
    void set_service(const Text& line,const Text& target,const Text& profile,
                     std::optional<std::size_t> leg={}, std::optional<std::size_t> first={});
    bool uses_passenger_balance() const;
    void set_passengers(unsigned count, std::span<const PassengerLoad> sections = {});
    bool set_sign(std::string_view line, int terminus_code, bool target_only=false);

private:
    struct Impl;
    Impl& edit();
    std::unique_ptr<Impl> impl_;
};

} // namespace openbus::vehicle
