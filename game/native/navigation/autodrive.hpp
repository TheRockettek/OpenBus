#pragma once

#include "app/session.hpp"

namespace openbus::navigation {

// Return a bounded steering bias only if the predicted corner has a clear
// alternative. The authoritative movement and collision queries stay unchanged.
float corner_clearance(const world::CollisionIndex &, const world::Traffic *,
                       const vehicle::Spec &, const vehicle::State &, float target,
                       float trend);

struct BerthAim {
    Point3 point;
    float alignment{};
};

// Align the rear-axle steering target with the bus-stop lane before the
// front door reaches its authored station.
BerthAim berth_aim(const app::Guide&, float preview, float station, float door_to_pivot);
bool berth_aligned(const app::Guide&,float station,Point3 door_centre,Point3 forward);

// A feedback controller for interactive testing. Call update before each
// fixed simulation step, then pass the returned controls to Session::step.
class Driver {
public:
    vehicle::Controls update(app::Session& session, float dt);
    void reset();
    const std::string& status() const { return message; }

private:
    enum class Phase { approach, opening, loading, closing, parked };
    Phase phase = Phase::approach;
    vehicle::Controls follow(app::Session&,float dt);
    void drive_manual(vehicle::Bus&,vehicle::Controls&,float dt);
    std::string message;
    std::optional<Point3> amber_stop;
    float timer{}, retry{}, progress{}, filtered_brake{};
    float steering_bias{}, preview_elapsed{};
    std::optional<float> previous_target;
    float previous_front{}, previous_rear{};
    float shift_hold{},shift_lock{}, climate_timer{};
    int shift_target{};
    std::size_t stop_index = static_cast<std::size_t>(-1), revision{};
    unsigned resets{};
    bool service_initialized{};
};

} // namespace openbus::navigation
