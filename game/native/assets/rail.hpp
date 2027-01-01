#pragma once

#include "content.hpp"

#include <optional>
#include <vector>

namespace openbus::assets {

// Distances in metres along local forward (+Z). Couplers use signed
// offsets from the vehicle datum. The bogie offset is a positive distance.
struct RailSpec {
    float front=0, back=0, bogie=0;
    std::filesystem::path couple_back;
    bool reversed=false;
    std::vector<float> axles;
    float wheel_diameter=0;
    std::filesystem::path numbers;
};

// No mesh or VM required. Returns null for a missing/malformed OVH or
// non-rail configuration. Does not recurse into the potentially cyclic
// [couple_back] chain. A broken attachment has an empty resolved path.
std::optional<RailSpec> rail_spec(const Content&,const std::filesystem::path& vehicle);

// Some articulated stock uses non-physical offsets to return from a
// coach to an earlier wheel set in the same [couple_back] chain. Its
// datum can lie beyond both couplers and its signed spacing may be
// negative. Only use these offsets while assembling the complete unit.
struct RailComponent {
    RailSpec spec;
    bool visual{};
};
std::optional<RailComponent> rail_component(const Content&,const std::filesystem::path& vehicle);

} // namespace openbus::assets
