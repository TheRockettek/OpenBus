#pragma once

#include "session.hpp"
#include <chrono>

namespace openbus::app {

// Body coordinates are centred on the local bounding box. Candidate zero is
// the requested initial view. Later candidates have increasing preference cost.
struct FramingBox {
    Mat4 transform;
    Point3 size;
};
using FramingAlpha=std::function<std::optional<float>(const Material&,float u,float v)>;
std::size_t exterior_choice(std::span<const render::Camera> candidates,
                            std::span<const FramingBox> vehicles,
                            std::span<const render::Draw* const> scenery,
                            const FramingAlpha& alpha={});

// A reflection camera's heading and pitch define the glass normal.
render::Camera mirror_camera(const vehicle::Camera&,const Mat4& vehicle,Point3 eye);
std::optional<std::size_t> mirror_index(const Material&);
// Generated side panels need a neutral rearward sight line through the cropped UVs.
vehicle::Camera fit_side_mirror(const vehicle::Camera&,const vehicle::Camera& driver,float crop);
bool mirror_reversed(const Mesh&,const Primitive&,const Mat4& placement,Point3 viewer_right);
// Visible glass in normalized screen coordinates with a top-left origin.
struct MirrorPanel {
    float left{},top{},right{},bottom{};
};
// Zero means no glass intersects the primary view. Use the same projection
// for the optional HUD exclusion rectangle and the texture size estimate.
int mirror_resolution(const render::Frame&,const render::Draw&,const Primitive&,int maximum,
                      MirrorPanel* panel=nullptr);
// Grow immediately for visible detail, but wait for a stable smaller request
// before reallocating a live mirror target.
struct MirrorScale {
    int size=0,pending=0,frames=0;
    int update(int desired,int maximum);
};

// Camera poses remain in bus-local coordinates during a transition.
struct InteriorCameraTransition {
    using Clock = std::chrono::steady_clock;
    vehicle::Camera from;
    Clock::time_point start;
    std::chrono::milliseconds duration;
    vehicle::Camera sample(const vehicle::Camera& target, Clock::time_point now) const;
};

struct Cameras {
    View view;
    std::size_t driver=0,passenger=0;
    float yaw=0,pitch=0,fov_offset=0,distance=14.5f;
    Point3 free_position{},map_offset{};
    explicit Cameras(const Session& s);
    void select(View value,const Session& s,
                InteriorCameraTransition::Clock::time_point now=InteriorCameraTransition::Clock::now());
    bool follow(const Session&,std::uint32_t scheduled_id);
    const ScheduledBus* followed(const Session&) const;
    void cycle(int direction,const Session& s,
               InteriorCameraTransition::Clock::time_point now=InteriorCameraTransition::Clock::now());
    void rotate(float dx,float dy);
    void zoom(float steps);
    void toggle_free(const Session&);
    void fly(Point3 input,float seconds,int speed,bool boost);
    void prepare_exterior(const Session& s,float aspect);
    render::Camera camera(const Session& s,float aspect,float fraction=1,
                          InteriorCameraTransition::Clock::time_point now=InteriorCameraTransition::Clock::now()) const;
    bool inside() const {return view==View::Cab || view==View::Passenger;}
private:
    struct ReturnView {
        View view;
        float yaw,pitch,fov_offset,distance;
        Point3 map_offset;
        std::optional<std::uint32_t> observed;
        std::optional<unsigned> framed_reset;
        bool manual_orbit;
    };
    std::optional<ReturnView> return_view;
    std::optional<InteriorCameraTransition> interior_transition;
    vehicle::Camera interior_pose(const Session&, InteriorCameraTransition::Clock::time_point) const;
    std::optional<ReferenceView> reference;
    std::optional<unsigned> framed_reset;
    std::optional<std::uint32_t> observed;
    bool manual_orbit=false;
};
struct Clickable {
    std::shared_ptr<const Mesh> mesh;
    Mat4 world;
    std::string event;
};
std::string intersect(const render::Camera&,std::span<const Clickable>,float x,float y);
Point3 local_listener(const Mat4& world,Point3 position);

} // namespace openbus::app
