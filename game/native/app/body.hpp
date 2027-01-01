#pragma once

#include "assets/assets.hpp"
#include "passengers/passenger.hpp"

namespace openbus::app {

// Original vehicle and cabin fittings for configurations with missing geometry.
// Uses local dimensions, stations, axles, camera positions and optional
// measured openings in supported readable outer shells.
// The head and tail each use their own local coordinate system.
class VehicleBody {
public:
    // Augmentation is restricted to recognized full-size shells. The two
    // profiles use different floor levels, openings and windshield rake.
    enum class Fit { Original, Generated, LowFloor, HighFloor };
    static Fit select(const assets::ModelInfo&,Point3 size,std::span<const assets::Instance>,
                      std::size_t failed);
private:
    Fit fit;
    enum class Motion { Static,FrontWheel,Wheel,FrontDoor,RearDoor,Steering,Speed,Engine,Throttle,Brake,Wiper };
    struct Part {
        assets::Instance instance;
        Motion motion=Motion::Static;
        Point3 pivot{};
        float amount=0;
    };
    std::vector<Part> parts;
    assets::ModelInfo display;
    Mat4 wheel_mount;
    void add(std::shared_ptr<const Mesh>,Motion=Motion::Static,Point3 pivot={},float amount=0,
             std::string trigger={});
    void instruments(Point3 cab);
public:
    VehicleBody(const vehicle::Spec&,const passengers::Layout*,std::size_t section,std::size_t count,
                Fit selected=Fit::Generated);
    // Head-section rest pose. Local X/Y span the rim and +Z points into the dash.
    static constexpr float steering_radius=.206f;
    const Mat4& steering_pose() const {return wheel_mount;}
    std::array<float,2> side_mirror_half_size() const {
        if(fit==Fit::HighFloor) return {.080f,.174f};
        return {.106f,.213f};
    }
    Fit selection() const {return fit;}
    bool hybrid() const {return fit==Fit::LowFloor || fit==Fit::HighFloor;}
    std::vector<assets::Instance> instances(const vehicle::State&,const Numbers& channels={}) const;
    const assets::ModelInfo& info() const {return display;}
    static std::unordered_map<std::string,Text> text(const vehicle::State&,std::string_view number);
};

} // namespace openbus::app
