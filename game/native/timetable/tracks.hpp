#pragma once

#include "service.hpp"
#include "terrain.hpp"

namespace openbus::timetable {

// The object ID and slot identify a path inside a tile. Preserve the
// historical flattened ordinal and fstrn_allowed data on imported tracks.
struct TrackPath {
    LegacyTrack::Path lane;
    int ordinal{};
    std::vector<int> allowed;
};

struct Track {
    std::string name;
    std::vector<TrackPath> paths;
    static Track read(const std::filesystem::path&);
    std::string encode() const;
    float apply(LegacyTrack&) const;
};

struct Marker {
    std::uint32_t id{};
    std::size_t tile{};
    std::string name;
    Point3 position{}; // tile-relative
    float heading{};
};

struct Station {
    std::uint32_t id{};
    // The fields below belong exclusively to [station] records. Linked
    // [station_typ2] trips store only IDs and use the active link graph.
    std::string name;
    std::size_t entry{},tile{};
    float lateral{},distance{},along{};
};

struct TrackPreview {
    // Map coordinates use the same projected metre frame throughout.
    // A lane can be sampled more sparsely than the driving geometry.
    std::vector<std::vector<Point3>> lanes;
    std::vector<Station> stops;
    std::vector<Point3> positions;
    std::vector<TrackPath> next;
};

class TrackNetwork;

} // namespace openbus::timetable
