#pragma once

#include "service.hpp"

#include <optional>

namespace openbus {
struct Terminus {
    int code;
    Text name;
    bool all_exit;
    std::vector<Text> fields;
};
struct Stop {
    Text id;
    std::vector<Text> fields;
};
struct Route {
    int code;
    Text name;
    int terminus_code;
    Text line;
    std::vector<Text> stops;
};

struct Depot {
    Text name, service_trip;
    std::vector<Text> globals;
    std::vector<Stop> stops;
    std::vector<Terminus> termini;
    std::vector<Route> routes;
    static Depot load(const std::filesystem::path& file);
    bool handle(std::string_view call, Machine& vm) const;
};

struct VehicleHost {
    Text number;
    std::optional<Depot> depot;
    std::optional<Schedule> schedule;
    std::optional<std::vector<Ticket>> tickets;
    std::size_t next_stop = 0;
    float delay_seconds = 0;
    // Optional host-provided height query in vehicle-local x, y, z coordinates.
    std::function<float(float, float, float)> height_above_point;
    std::unordered_map<int, int> path_occupants, seat_occupants;
    std::unordered_map<Text, int> fonts;
    void load_fonts(const std::filesystem::path& folder);
    bool handle(std::string_view name, Machine& vm) const;
};
} // namespace openbus
