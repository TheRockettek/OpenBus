#pragma once

#include "assets/assets.hpp"

#include <array>
#include <bitset>
#include <cstddef>
#include <span>
#include <string_view>

namespace openbus::actors {

// The editor's trackbar numbers differ from the runtime's 30-angle order.
// A handle is an original TrackBar number. Slot = index into Pose::degrees.
struct Channel {
    int handle;
    std::string_view name;
    float low, high;
    int partner=0, link=0; // original paired TrackBar and CheckBox numbers
};
inline constexpr std::size_t angle_count=30, joint_count=13;
std::span<const Channel,angle_count> channels();
std::size_t slot(int handle); // throws for height sliders 30 and 31, or unknown IDs
std::string_view joint_name(std::size_t index); // index = -setbone-2

struct Pose {
    std::array<float,angle_count> degrees{};
    float height_offset=0; // m, applied to the whole hierarchy
};
Pose blend(const Pose& from,const Pose& to,float amount);
Pose follow(const Pose& current,const Pose& to,float seconds);
std::string encode(const Pose&);      // versioned ASCII scalar controls
Pose decode(std::string_view text);

struct Links {
    Pose pose;
    std::bitset<11> synced{0x7ff};
    void set(int handle,float degrees); // follows left to right when linked
    void sync(int handle,bool enabled);
    bool locked(int handle) const;
    void reset(); // Button1Click resets 1..29, preserves 32
    void capture(const Pose& value); // retain asymmetric poses independently
};

enum class Activity { Stay, Walk, Sit };
struct Actions {
    Activity activity=Activity::Stay;
    float cycle=0;           // fraction of a full two-step stride, wraps
    float room=2.5f, seat=.46f; // available height and cushion height in m
    bool umbrella=false, right_handed=false, reach=false, look=false;
    Point3 target{0,0,.2f}; // local metres, +Y up and +Z forward
    float stride=.5f; // m per complete cycle, half-metre form preview by default
};

// Slot indices are 0..12. CSR offsets index all influences of each source
// vertex. Every vertex has at least one influence and normalized weights.
struct Influence {
    std::uint32_t joint;
    float weight;
};
struct Skin4 {
    std::array<std::uint32_t,4> joints{};
    std::array<float,4> weights{};
};
static_assert(sizeof(Skin4)==32 && offsetof(Skin4,weights)==16);
struct Part {
    assets::Instance rest;
    std::vector<std::uint32_t> offsets;
    std::vector<Influence> influences;
    // Optional second vertex buffer, no dropped influences. Reject a
    // binding with more than four joints rather than silently pruning it.
    std::vector<Skin4> stream4() const;
};
struct Counts {
    std::size_t vertices=0,weighted=0,fallback=0,unmapped=0,rejected=0,influences=0,max_per_vertex=0;
};
using Palette=std::array<Mat4,joint_count>;
static_assert(sizeof(Palette)==joint_count*64);

class Rig {
public:
    Rig(assets::HumanRig source,const assets::ModelInfo& info);
    const std::vector<Part>& parts() const {return streams;}
    const Counts& counts() const {return stats;}
    const assets::HumanJoints& joints() const {return h;}
    float height() const {return body_height;}
    float stride() const {return stride_length;}
    float seat_height() const {return cushion;}
    Pose activity(const Actions&) const;
    Palette palette(const Pose&) const;
    Point3 finger(const Palette&,bool right) const;
    void reach(Pose&,Point3 target,bool right) const;
    std::vector<assets::Instance> skin(const Palette&) const;
private:
    assets::HumanJoints h;
    float body_height=0,stride_length=0,cushion=0;
    std::vector<Part> streams;
    Counts stats;
};

} // namespace openbus::actors
