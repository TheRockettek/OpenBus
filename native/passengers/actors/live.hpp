#pragma once

#include "actor.hpp"

#include <memory>
#include <optional>

namespace openbus::actors {

// All vectors use actor-space metres. For a driver the origin is the
// cushion. The upright vector points towards twelve o'clock on the rim.
struct Wheel {
    Point3 centre{0,.385f,.49f};
    Point3 right{1,0,0};
    Point3 up{0,.7f,.7141428f};
    float radius=.202f;
    static std::optional<Wheel> locate(const assets::Model&,const Mat4& driver_seat);
    std::array<Point3,2> grips(float steer) const; // normalized +right, L/R
};

enum class Role { Standing, Walking, Seated, Driver, Buyer };
struct Movement {
    Role role=Role::Standing;
    float phase=0, room=2.5f, seat=.46f, steer=0;
    Wheel wheel{};
    Point3 counter{}; // buyer-local point measured from the floor
    Point3 gaze{}; // driver eye position in the same coordinates
};

// CPU geometry is immutable and shared. To reconstruct this frame on a
// GPU use rig->parts()[i].rest.mesh plus the palette, followed by
// instances[i].transform (already includes the vertical correction).
struct LivePose {
    std::shared_ptr<const Rig> rig;
    Pose pose;
    Palette palette;
    std::vector<assets::Instance> instances;
    float vertical_offset=0;
};

struct CacheInfo {
    std::size_t rigs=0, unavailable=0, poses=0, geometry_bytes=0;
    std::size_t hits=0, builds=0, evictions=0;
};

// One cache per content library and presentation thread. Pose references
// stay valid even if the corresponding cache entry is later discarded.
class Live {
public:
    explicit Live(std::size_t geometry_budget=128u*1024*1024);
    ~Live();
    Live(const Live&)=delete;
    Live& operator=(const Live&)=delete;
    std::shared_ptr<const LivePose> sample(const assets::Model&,float ratio,const Movement&);
    std::vector<assets::Instance> instances(const assets::Model&,float ratio,const Movement&);
    CacheInfo info() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace openbus::actors
