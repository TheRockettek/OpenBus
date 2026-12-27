#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace openbus::app {

// A resolved transfer into a scheduled road duty. Options already stores
// the map, line, tour, trip, next row, civil clock and tile-relative pose.
// Keep the operating day separately for trips still running after midnight.
struct DutyState {
    std::chrono::year_month_day service_day{};
    std::uint32_t stop_id{},reference{};
    float station{},speed{}; // metres along the trajectory and metres/second
    std::uint64_t identity{};

    std::string serialize() const;
    static DutyState parse(std::string_view);
};

} // namespace openbus::app
