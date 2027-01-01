#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace openbus::navigation {

// Seconds on one continuous clock, including overnight runs. A positive
// delay uses up the slack at the next passenger call. A timing point
// has no minimum dwell and must never hold an early vehicle in the lane.
struct CallWindow {
    double arrival{},departure{};
    static CallWindow at(double arrival,double planned_departure,double dwell) {
        return {arrival,dwell>0?std::max(arrival+dwell,planned_departure):arrival};
    }
    CallWindow next(double running,double planned_departure,double dwell) const {
        return at(departure+running,planned_departure,dwell);
    }
    // Reuse a common passenger stop across two departures of one tour.
    // A prior deadhead can only start boarding after the old duty ends.
    CallWindow transfer(double open,double planned_departure,double dwell,bool shared) const {
        auto next=at(std::max(open,shared?arrival:departure),planned_departure,dwell);
        next.departure=std::max(next.departure,departure);
        return next;
    }
};

// A visible bus can stay at a shared stand only when another service
// does not need that stand. The two clocks here are elapsed seconds
// relative to the selected map day. Incoming calls are in service time
// and can occur on the previous or next day, including 24:xx times.
struct StandWait {
    double closed{},departure{};
    bool continuous(float gap,float facing) const {
        return gap<=.05f && facing>=.999995f && departure-closed<=15*60;
    }
    std::optional<int> use_day(double event) const {
        constexpr double margin=12;
        const double day=std::ceil((closed-margin-event)/86400.);
        if(!(day>=std::numeric_limits<int>::min() && day<=std::numeric_limits<int>::max()) ||
           event+day*86400.>departure+margin) return {};
        return static_cast<int>(day);
    }
};

} // namespace openbus::navigation
