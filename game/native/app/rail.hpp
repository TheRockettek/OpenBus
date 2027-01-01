#pragma once

#include "scene.hpp"

namespace openbus {
class Content;
namespace navigation {
struct Catalog;
class Calendar;
}
}

namespace openbus::app {
struct Landscape;
struct Options;

// A consist is published in travel order. The model transform already
// includes reversal, pitch and the car's longitudinal reference point.
struct RailPart {
    std::filesystem::path vehicle;
    Mat4 transform;
    bool reversed{};
};

struct RailCar {
    std::filesystem::path vehicle;
    Mat4 transform;
    Point3 direction{};
    float length{};
    bool reversed{},headlights{},taillights{};
    // Optional visual pieces such as articulated joints and separately
    // modelled wheelsets. The coach provides their collision footprint.
    std::vector<RailPart> parts;
};

struct ScheduledTrain {
    std::uint32_t id{};
    std::string line,destination,group,service,trip_name,next_stop;
    std::size_t tour{},trip{},stop{};
    float speed{},doors{};
    bool stopped{},braking{};
    int platform{}; // -1 left of travel, +1 right, 0 unknown
    std::vector<RailCar> cars;
};

// A display hint alone. It never creates a train, gate request or collider.
struct RailModelFile {
    std::filesystem::path file;
    bool attachment{};
    bool operator==(const RailModelFile&) const = default;
};

class RailTimetable {
    struct Data;
    std::unique_ptr<Data> data;
public:
    RailTimetable();
    ~RailTimetable();
    void load(const Content&,const std::filesystem::path& map,const Options&,
              const navigation::Catalog&,Landscape&,std::vector<std::string>& warnings);
    void step(const navigation::Calendar&,double clock,Point3 observer,Landscape&);
    const std::vector<ScheduledTrain>& trains() const;
    std::vector<RailModelFile> approaching(Point3 observer) const;
};

} // namespace openbus::app
