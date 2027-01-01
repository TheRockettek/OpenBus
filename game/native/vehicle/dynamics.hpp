#pragma once

#include "vehicle.hpp"
#include <span>

namespace openbus::vehicle::detail {

// All lengths and forces here use SI units. Machine::locals is the one
// boundary where wheel RPM and km/h replace angular and linear SI speeds.
class Dynamics {
public:
    Dynamics(const Spec&, State&, Machine&, const Config&);

    void place(Point3 position, float heading);
    void set_surface(SurfaceQuery);
    void set_collision_query(SweepQuery);
    bool uses_passenger_balance() const { return passenger_balance > 0; }
    void set_passengers(unsigned count, std::span<const PassengerLoad> sections = {});
    const Trailer* trailer() const { return tails.empty() ? nullptr : &tails.front(); }
    std::span<const Trailer> trailers() const { return tails; }
    std::vector<WheelContact> wheel_contacts() const;
    float clearance(Point3 local) const;
    Feedback feedback(float spring_scale,float effects_scale) const;
    void update(float dt, float steering);
    // Startup candidates only. Reconstruct trailing axles from lane history,
    // then supply wheel velocities without integrating service time or distance.
    std::string startup_approach(std::span<const Mat4>, float speed);
    void startup_speed(float speed);

private:
    struct Wheel {
        std::size_t axle;
        float x;
        std::string rotation, rpm, steer, travel, spring, brake;
        Surface ground{0,{0,1,0}};
        float patch_x = 0, patch_z = 0, previous_height = 0;
        float load = 0, slip = 0, displacement = 0;
    };

    const Spec& spec;
    State& state;
    LocalVariables& vars;
    SurfaceQuery surface;
    SweepQuery collision;
    float tyre_response, suspension_response, passenger_balance;
    std::vector<Wheel> wheels;
    struct Joint {
        Point3 pin{}; // parent-local rear hitch
        float drawbar = 0, load_mass = 0, yaw_step = 0, ratio = 1, turn_ratio = 0;
        float lateral_moment = 0; // kg m about the section origin
        std::string alpha, beta;
        // Observer state is independent of the constraint and tyre solver.
        float section_mass=0,drive=0,drag=0,last_speed=0,last_rate=0;
    };
    struct Projection { Mat4 pose; float heading = 0; };
    std::vector<Trailer> tails;
    std::vector<Joint> joints;
    unsigned driven = 0;
    bool new_impact = false;
    float mass, level, height_speed = 0, pitch_speed = 0, roll_speed = 0;
    float total_mass = 0, pin_mass = 0;
    float payload_x = 0, payload_z = 0; // kg m about the head origin
    Point3 pin{};
    double x = 0, z = 0, yaw = 0;
    double odometer_km = 0;

    std::span<Wheel> head() { return {wheels.data(), spec.axles.size()*2}; }
    bool rear(const Wheel& w) const { return w.axle >= spec.axles.size(); }
    const Axle& axle(const Wheel& w) const;
    void attach(const std::filesystem::path& file);
    void balance(float passengers_kg, std::span<const PassengerLoad> sections = {});
    Projection project_trailer(std::size_t section,const Mat4& parent,const Projection& next) const;
    void align_trailer(float dt, float curvature);
    void propagate_rates(float curvature);
    float friction() const;
    void observe_couplings(float dt,float wheel_torque,float drag_share);
    float sweep(float next_x, float next_z, float heading, float dt, float distance);
    std::optional<Surface> sample(float x, float z) const;
    bool survey(float next_x, float next_z, float heading);
    float stiffness(const Wheel&) const;
    void settle();
    void suspension(float dt, float lateral);
    void publish(float dt, float curvature, float lateral, float vertical);
};

} // namespace openbus::vehicle::detail
