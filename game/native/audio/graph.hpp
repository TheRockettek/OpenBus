#pragma once

#include "audio.hpp"

#include <optional>

namespace openbus::audio::detail {

struct Condition {
    std::string variable;
    float reference = 0;
    int comparison = 0;

    bool accepts(float value) const;
};

struct Range {
    float selector, low, high;
};

struct Node {
    std::string file;
    float gain = 1;
    float sample_rate = 0, reference = 1;
    std::string pitch;
    bool loop = true;
    bool exclusive = false;
    unsigned viewpoint = 0;
    Point3 position{}, direction{};
    float radius = -1;
    std::vector<std::pair<std::string, Curve>> gains;
    std::vector<Condition> conditions;
    std::vector<std::string> triggers;
    std::optional<Range> choice;
};

struct Graph {
    std::filesystem::path folder;
    std::vector<Node> nodes;
    static std::filesystem::path source(const Content&,const std::filesystem::path& vehicle,bool ai,
                                        bool coach_alias=false);
    static Graph load(const Content&, const std::filesystem::path& bus, bool ai=false);
    static Graph read(const Content&, const std::filesystem::path& config);
};

} // namespace openbus::audio::detail
