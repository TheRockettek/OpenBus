#pragma once

#include "ai.hpp"
#include "tracks.hpp"

namespace openbus::timetable {

namespace fs = std::filesystem;
using Date = TimetableData::Date;
using View = std::shared_ptr<const TimetableData>;
using Id = std::uint32_t;

struct Descriptor {
    std::string map;
    std::optional<Date> date;
    std::string revision;
};
Descriptor descriptor(const Content&,const fs::path& project);

// An empty project selects the unchanged active timetable. A project can
// provide line, trip, track and AI roster definitions. Physical geometry,
// station markers, holiday data and vehicles stay in the installation.
View load(const Content&,const fs::path& map_folder,std::optional<Date> service_date = {},
          const fs::path& project = {});

struct Profile {
    std::string name;
    float duration{}; // seconds
    std::map<std::size_t,Schedule::Timing> overrides;
};

struct Trip {
    std::string name,destination,line,track;
    std::vector<Station> stops;
    std::vector<Profile> profiles;
};

struct Departure {
    std::string trip;
    std::size_t profile{};
    float start{}; // seconds after service-day midnight, possibly above 24h
};

struct Tour {
    std::string name,group;
    unsigned days{};
    std::vector<Departure> trips;
};

struct Line {
    std::string name;
    bool player=true;
    unsigned priority=1;
    std::vector<Tour> tours;
};

struct Issue {
    bool error{};
    std::string source,message;
};

struct Suggestion {
    Id id{};
    std::string name;
    float distance{};
};

struct Diagram {
    // One row per ordered reference stop. Explicit call positions allow a
    // renderer to distinguish dwell, motion, passing points and omissions.
    struct Row { Id id{}; std::string name; float metres{}; };
    struct Call {
        std::size_t row{},sequence{};
        float arrival{},departure{};
        unsigned stopping{};
        Id station{};
    };
    struct Run { std::size_t tour{},trip{}; std::string name; std::vector<Call> calls; };
    std::string title;
    std::vector<Row> rows;
    std::vector<Run> runs;
    std::size_t omitted{},unmatched{};
    std::string svg() const;
};

class Project {
    Content content;
    View installed;
    std::optional<Date> date;
    mutable std::shared_ptr<TrackNetwork> network;
    TrackNetwork& roads() const;
    void check_track(const Track&) const;
    void check_stations(const Track&,const Trip&) const;
    Project(Content,View,std::optional<Date>);
    void read_overlay(std::span<const fs::path>);
    static View view(const Content&,const fs::path&,std::optional<Date>,const fs::path&);
    friend View load(const Content&,const fs::path&,std::optional<Date>,const fs::path&);
public:
    // Editable definitions only. References to untouched trip files are
    // resolved through the immutable, date-specific installed view.
    std::vector<Line> lines;
    std::vector<Trip> trips;
    std::vector<Track> tracks;
    AiList ai;
    AiList installed_groups() const;
    AiGroup& import_group(std::string_view source,std::string_view name={});
    static Project create(const Content&,const fs::path& map_folder,std::optional<Date> = {});
    static Project open(const Content&,const fs::path& project);
    const TimetableData& base() const { return *installed; }
    std::optional<Date> service_date() const { return date; }
    Trip& import_trip(std::string_view source,std::string_view name = {});
    Line& import_line(std::string_view source,std::string_view name = {});
    Trip& trip(std::string_view name);
    Line& line(std::string_view name);
    const Track* find_track(std::string_view) const;
    Track& track(std::string_view);
    Track& import_track(std::string_view source,std::string_view name={});
    Track& derive_track(std::string_view linked_trip,std::string_view name);
    using Waypoint=std::pair<std::size_t,Id>; // tile and physical stop ID
    Track& route_track(std::string_view name,std::span<const Waypoint> markers,
                       std::vector<Station>* calls=nullptr);
    std::vector<Marker> markers(std::size_t tile) const;
    std::vector<TrackPath> paths(std::size_t tile) const;
    std::vector<TrackPath> next_paths(const Track&) const;
    TrackPreview preview(const Track&) const;
    TrackPath path(std::size_t tile,Id object,int slot) const;
    std::vector<Station> suggestions(const Track&) const;
    Station locate(const Track&,std::size_t tile,Id marker,std::optional<std::size_t> entry={},
                   float after=-1) const;
    void assign_track(Trip&,const Track&) const;
    std::vector<Suggestion> next(Id from) const;
    std::vector<Id> connect(Id from,Id to) const;
    Schedule schedule(const Departure&) const;
    std::vector<Issue> validate() const;
    Diagram diagram(std::string_view line,std::string_view reference_trip = {},
                    std::optional<Date> day = {}) const;
    void save(const fs::path& manifest) const;
    void export_data(const fs::path& new_folder) const;
    void save_diagram(const Diagram&,const fs::path& new_file) const;
};

} // namespace openbus::timetable
