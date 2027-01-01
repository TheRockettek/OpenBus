#pragma once

#include "audio.hpp"

#include <array>
#include <unordered_set>

namespace openbus::audio::detail {

inline constexpr std::size_t mobile_limit = 12;
using Nearest = std::array<const Mobile*,mobile_limit>;

Nearest nearest(std::span<const Mobile>,Point3 listener,bool cars,bool buses,std::size_t profiles=0);
Text variation_number(std::uint32_t actor_id);

// World-space pedestrians. Select the nearest identities and retain only
// their last physical sample. A camera jump cannot simulate gait.
struct Gait {
    struct Track {
        Walker actor;
        float phase=0;
    };
    std::array<Track,12> tracks{};
    std::size_t count=0;
    double time=0;
    std::size_t contacts(std::span<const Walker>,Point3 listener,double now,
                         std::span<Point3> hits);
};

// The traffic scheduler owns the pose. A short installed .ovh program may
// still compute actual engine, brake, fan and door sounds for this actor.
struct MobileProgram {
    Program program;
    std::string frame;
    std::unordered_set<std::string> outputs;
    explicit MobileProgram(Program input);
};

// Rolling and engine variables for distant agents without a full bus VM.
// The supplied AI graphs own their pitch references and volume curves.
struct MobileState {
    Numbers variables;
    std::uint32_t id = 0;
    bool assigned = false, bus = false, rail=false;
    std::uint16_t profile=0;
    float doors = 0, speed = 0;
    float doppler = 1;
    Point3 source_position{}, listener_position{};
    double sample_time = 0;
    double script_time=0, last_script_sample=0;
    double last_horn=0;
    std::unique_ptr<Machine> vm;
    bool failed=false;
    enum class Edge { None, Open, Close, Shut };

    bool matches(const Mobile&) const;
    bool warn(const Mobile&,float standard_brake);
    Edge update(const Mobile&, double time, float street, Point3 listener);
    bool run(const MobileProgram&,const Numbers& system,unsigned interval,std::uint64_t& calls,
             std::function<void(std::string_view,std::string_view)> receiver);
};

} // namespace openbus::audio::detail
