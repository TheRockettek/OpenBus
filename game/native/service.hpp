#pragma once

#include "omsi.hpp"
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <span>

namespace openbus {
namespace timetable { class Project; struct AiList; }

// Chronological overlays in application order. Relative ticket/currency
// references are metadata only, to be checked by the consuming host.
struct ChronoLayer {
    std::filesystem::path folder;
    std::vector<std::string> disabled_lines;
    std::string ticket_pack, money_system;
};
std::vector<ChronoLayer> active_chrono(const std::filesystem::path& map_directory,
                                       std::chrono::year_month_day date);

// One map's read-only timetable view. Folders and configuration lists are
// ordered by precedence (latest active Chrono first, base TTData last).
// The file list contains only effective lines, sorted by basename.
struct TimetableData {
    using Date = std::chrono::year_month_day;
    using StopNames = std::map<std::uint32_t,Text>;
    using LinkLengths = std::map<std::pair<std::uint32_t,std::uint32_t>,float>;
    std::vector<std::filesystem::path> folders, lines, stop_lists, link_lists;
    std::filesystem::path map_folder;
    std::string project_id;
    std::shared_ptr<const timetable::AiList> ai;
    static TimetableData load(const std::filesystem::path& map_directory, std::optional<Date> service_date = {});
    std::filesystem::path file(std::string_view basename) const;
    std::vector<std::filesystem::path> definitions(std::string_view extension) const;
    const StopNames& station_names() const;
    const LinkLengths& link_lengths() const;

private:
    struct Index;
    std::shared_ptr<const Index> index;
    static TimetableData build(const std::filesystem::path& map, std::optional<Date> date,
                               const std::filesystem::path& selected_layer);
    TimetableData overlay(std::span<const std::filesystem::path> files, std::string identity) const;
    friend struct Schedule;
    friend class timetable::Project;
};

// One read-only timetable selection. Times exposed to scripts are in seconds,
// while the time fields on disk in .ttl and .ttp files are in minutes.
struct ScheduleSelection {
    std::size_t tour = 0, trip = 0, profile = 0;
    std::optional<float> start_seconds;
    std::optional<TimetableData::Date> service_date{};
    std::shared_ptr<const TimetableData> timetable{};
};

struct ScheduledStop {
    Text name;
    float distance;
    float arrival, departure;
    unsigned stopping = 0;
    std::uint32_t object_id = 0; // formal bus-stop object, 0 if unknown
};

// Older trips specify their own directed sequence of object paths. Two
// trips may use different routes between the same pair of formal stop IDs.
// Keep the station offsets of each trip, including both sides of a transfer.
struct LegacyTrack {
    struct Path {
        std::uint32_t object{};
        int slot{};
        std::size_t tile{};
        float length{};
    };
    struct Station {
        std::size_t entry{}, tile{};
        float lateral{}, along{};
    };
    std::size_t first_stop{};
    std::vector<Path> paths;
    std::vector<Station> stations;
    float read_paths(const std::filesystem::path& file);
};

struct Schedule {
    struct Timing {
        std::optional<float> arrival, departure;
        unsigned stopping = 0;
        bool fixed() const { return arrival || departure; }
        float time(bool later) const;
    };
    Text line, target, profile;
    std::vector<ScheduledStop> stops;
    std::shared_ptr<const TimetableData> timetable{};
    std::vector<LegacyTrack> tracks{};
    static Schedule load(const std::filesystem::path& file, ScheduleSelection selection = {});
    void apply_profile(std::span<const Timing> times, float distance, float duration, float start = 0);
};

struct Ticket {
    Text display_name;
    float value;
};

std::vector<Ticket> load_tickets(const std::filesystem::path& file);
} // namespace openbus
