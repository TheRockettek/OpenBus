#pragma once

#include "cab_instruments.hpp"
#include "content.hpp"
#include "scene.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbus::situation {

// These are the saved line and tour names, not indices into a directory scan.
// Entry is a zero-based index into the selected tour. Next stop is the raw
// saved stop cursor. Validate both against the chosen service before use.
struct Timetable {
    std::string line, tour;
    int entry = 0, next_stop = 0, stop_state = 0, start_day = 0;
    std::filesystem::path file{}; // only populated for a resolvable saved entry
    std::size_t tour_index = 0, stops = 0;
};

struct Vehicle {
    std::filesystem::path bus;
    std::string number, plate, hof;
    int tile_x = 0, tile_z = 0;
    Point3 position{}, velocity{};
    std::array<float,4> rotation{0,0,0,1}; // XYZW in the native Y-up basis
    double odometer = 0;
    std::optional<Timetable> timetable;
    std::string bus_reference;
    std::filesystem::path hof_file;
    std::string matrix_nr, matrix_terminus, matrix_terminus_l1, matrix_terminus_l2;
    std::optional<int> terminus_code;
    bool player_marked=false;
    std::optional<int> coupled_with;
    CabInstruments instruments{};
};

struct Weather {
    std::filesystem::path source;
    std::string name, description, cloud_type = "-1";
    float temperature = 15, dewpoint = 5, pressure = 1013, visibility = 50000, lightness = 1;
    float wind_speed = 0, wind_direction = 0, cloud_height = 0;
    float cloud = 0, rain = 0; // suggested native presentation factors, 0..1
    float effective_visibility = 50000;
    int precipitation = 0, rate = 0;
    bool snow = false, snow_on_road = false;
    Point3 precipitation_vector{};
    float ground_moisture = 0, ground_coverage = 0, ground_wetness = 0;
};

struct Situation {
    std::filesystem::path source, map; // canonical OSN file and map directory
    std::string name, description;
    std::chrono::year_month_day date{};
    float time = 0; // local seconds since midnight
    int tile_x = 0, tile_z = 0, view = -1;
    bool timetable_active = false;
    std::optional<Vehicle> vehicle;
    std::vector<Vehicle> vehicles; // zero-based order on disk, including coupled sections
    std::optional<std::size_t> selected;
    std::optional<Weather> weather;
    std::vector<std::string> warnings;
    std::string map_reference;
    bool live_weather = false; // metadata only
    int vehicle_id = -1;
    std::optional<Point3> map_camera;
};

// All paths are relative to the installation or absolute within it. A bare
// OSN filename is also searched for under Situations.
std::vector<std::filesystem::path> list(const Content& content);
// The optional selection is a file ordinal, never the saved runtime ID.
// Listing can examine ambiguous multi-player situations without choosing.
struct Selection {
    std::optional<std::size_t> ordinal;
    bool inventory=false;
};
Situation load(const Content& content, const std::filesystem::path& file, std::string_view language = {},
               Selection selection = {});
float cloud_amount(std::string_view name);
Weather load_weather(const Content& content, const std::filesystem::path& file, std::string_view language = {});
// load() already resolves against the saved date. Call again for a date
// override. Raw timetable values are retained even on a failed lookup.
void resolve_timetable(const Content& content, Situation& situation, std::chrono::year_month_day service_date);

} // namespace openbus::situation
