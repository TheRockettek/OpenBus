#pragma once

#include "world.hpp"

#include <span>

namespace openbus::world {

// A reference into a tile's paths. RailLine::build copies the geometry.
struct RailEntry {
    const Path* path{};
    Point3 origin{};
    float declared{};
};

struct RailCall {
    float distance{},dwell{};
    std::string name;
    int side{};
};

struct RailGate {
    std::uint32_t object{};
    int signal{};
    float enter{},exit{};
};

struct RailSection {
    struct Sample {
        Point3 point;
        float distance{},cant{},limit{};
    };
    struct Range {
        float offset{},declared{},from{},to{};
    };
    std::vector<Sample> points;
    std::vector<Range> mapping;
    std::vector<RailGate> gates;
    float length() const;
    Sample sample(float distance) const;
    Mat4 pose(float station,float bogie) const;
    std::optional<float> station(float declared) const;
};

struct RailLine {
    // Each section is travelled in one direction. At a reversal the new
    // leading coupling is the previous trailing coupling, on the same rail.
    std::vector<RailSection> sections;
    float largest_gap{};
    static RailLine build(std::span<const RailEntry>);
};

struct RailMotion {
    struct Knot {
        float distance{},speed{},time{};
    };
    struct Visit {
        float arrival{},departure{};
        std::string name;
        int side{};
    };
    struct Stage {
        std::vector<Knot> knots;
        float time_at(float distance) const;
    };
    struct State {
        std::size_t section{},stop{};
        float distance{},speed{},doors{};
        bool braking{};
    };
    std::vector<Stage> stages;
    std::vector<Visit> visits;
    std::vector<RailGate> gates; // enter and exit in seconds from departure
    float duration{};
    static RailMotion plan(const RailLine&,float train_length,float duration,std::span<const RailCall>);
    State at(float elapsed) const;
};

} // namespace openbus::world
