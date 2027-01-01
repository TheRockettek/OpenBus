#pragma once

#include "content.hpp"
#include "service.hpp"
#include "app/options.hpp"

namespace openbus::navigation {

// A timetable index. Tour and trip ordinals are the file's zero-based order,
// including any entries with missing local dependencies. Times are seconds
// since service-day midnight and can extend past 24:00.
struct Trip {
    std::string name, line, origin, destination, description;
    float departure{}, arrival{};
    std::size_t stops{};
    std::optional<std::size_t> spawn;
    float spawn_distance{};
    bool available{}, drivable{};
    std::size_t profile{};
    std::uint32_t first_stop{}, last_stop{};
    // Offered only if no authored entry matches the first platform.
    std::optional<app::SavedPose> platform_start;
};
struct Tour {
    std::string name, group;
    int days{};
    std::vector<Trip> trips;
};
struct Line {
    std::filesystem::path file;
    std::string name;
    bool user_allowed{};
    std::vector<Tour> tours;
};

struct Catalog {
    Catalog(const Content& content, const std::filesystem::path& map_folder,
            std::optional<TimetableData::Date> service_date = {},
            const std::filesystem::path& project = {});
    std::shared_ptr<const TimetableData> timetable;
    std::vector<Line> lines;
    std::vector<std::string> warnings;
    const Trip& at(std::size_t line, std::size_t tour, std::size_t trip) const;
    std::optional<std::size_t> find(std::string_view line_name) const;
};

} // namespace openbus::navigation
