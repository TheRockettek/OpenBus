#pragma once

#include "assets.hpp"
#include "rail.hpp"

namespace openbus::assets {

// State local to one placement of a shared RailVisual. Door and lamp
// directions refer to the formation's direction of travel before reversal.
struct RailState {
    float speed=0, metres=0, doors=0;
    int platform=0; // -1 left, +1 right, zero unknown
    bool reversed=false, headlights=false, taillights=false, braking=false, night=false;
    std::uint32_t number_index=0;
    std::string_view destination, line;
};

struct RailFrame {
    std::vector<Instance> parts;
    Numbers variables;
    std::unordered_map<std::string,Text> signs;
    bool substitute=false;
};

// One immutable type per source OVH. No script VM, timetable or GPU state.
class RailVisual {
public:
    RailVisual(const Content&,Library&,const std::filesystem::path& vehicle,bool standins);
    const Model& model() const { return *model_; }
    const RailSpec& spec() const { return spec_; }
    RailFrame sample(const RailState&,float screen_ratio) const;
private:
    RailSpec spec_;
    std::shared_ptr<const Model> model_;
    std::shared_ptr<const Mesh> substitute_;
    std::string family_;
    std::vector<Text> numbers_;
    struct Target {
        Text label,roller,flap;
    };
    std::unordered_map<std::string,Target> destinations_;
};

} // namespace openbus::assets
