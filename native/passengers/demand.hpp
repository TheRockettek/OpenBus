#pragma once

#include <cstdint>
#include <span>

namespace openbus::passengers {
class Density;

// Vehicle-independent encounter at a passenger platform. The caller filters
// pass-through rows. Time is the service-clock arrival, in seconds, and can
// exceed 24 hours on an overnight departure.
struct Call {
    std::uint32_t id{};
    float boarding_min{}, boarding_max{}, alighting{}, arrival{};
    bool final{}; // alight all, no boarding
};

struct Exchange {
    unsigned board{}, leave{};
};

// Both admissions and departures use the count before any crossing.
Exchange exchange(Call stop,unsigned seed,unsigned onboard,unsigned capacity,
                  int passenger_factor,const Density& density);

// Simulate all supplied, already completed calls of this trip, in order.
// There is no ticket desk, VM, service counter or random-state mutation.
unsigned estimate_load(std::span<const Call> completed,unsigned seed,unsigned capacity,
                       int passenger_factor,const Density& density);

} // namespace openbus::passengers
