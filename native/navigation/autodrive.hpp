#pragma once

#include "app/session.hpp"

namespace openbus::navigation {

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
    float shift_hold{},shift_lock{};
    int shift_target{};
    std::size_t stop_index = static_cast<std::size_t>(-1), revision{};
    unsigned resets{};
};

} // namespace openbus::navigation
