#pragma once
#include "render/frame.hpp"
#include <map>
#include <tuple>
#include <cstdint>

namespace openbus::render::diligent {
// Match only the same mesh and authored source. Multiple identical parts with
// changing transforms cannot be assigned safely unless their poses are unique.
class MotionHistory {
    using Key = std::tuple<Layer, std::uint64_t, Layer, std::uint32_t, std::uintptr_t>;
    struct Entry { std::shared_ptr<const Mesh> mesh; Mat4 world; };
    using Samples = std::map<Key, std::vector<Entry>>;
    Samples previous, current;
    Camera prior_camera;
    int prior_width{}, prior_height{};
    bool valid{};
    static Key key(const Draw &draw) {
        return {draw.source.layer, draw.source.id, draw.source.parent, draw.placement,
                reinterpret_cast<std::uintptr_t>(draw.mesh.get())};
    }
public:
    void reset() { previous.clear(); current.clear(); valid=false; }
    void begin(const Frame &frame, int width, int height) {
        current.clear();
        for (const auto &draw : frame.draws)
            current[key(draw)].push_back({draw.mesh, draw.world});
        if (valid && (width!=prior_width || height!=prior_height ||
                      length(frame.camera.position-prior_camera.position)>30.f ||
                      dot(normalized(frame.camera.forward),normalized(prior_camera.forward))<.8f ||
                      frame.camera.vertical_fov!=prior_camera.vertical_fov ||
                      frame.camera.aspect!=prior_camera.aspect ||
                      frame.camera.near_plane!=prior_camera.near_plane ||
                      frame.camera.far_plane!=prior_camera.far_plane))
            valid=false;
    }
    const Camera &camera() const { return prior_camera; }
    bool has_history() const { return valid; }
    std::optional<Mat4> pose(const Draw &draw) const {
        if (!valid) return {};
        const auto identity=key(draw);
        const auto old=previous.find(identity), now=current.find(identity);
        if (old==previous.end() || now==current.end()) return {};
        if (old->second.size()==1 && now->second.size()==1) return old->second.front().world;
        // Static repeated geometry may be safely matched at its exact transform.
        auto matches=[&](const auto &entries) {
            return std::ranges::count_if(entries,[&](const Entry &e){return e.world.m==draw.world.m;});
        };
        if (matches(old->second)==1 && matches(now->second)==1 &&
            (draw.source.layer==Layer::Terrain || draw.source.layer==Layer::Roads ||
             draw.source.layer==Layer::Scenery || draw.source.layer==Layer::Parked))
            return draw.world;
        return {};
    }
    void commit(const Camera &camera, int width, int height) {
        previous.swap(current); current.clear(); prior_camera=camera;
        prior_width=width; prior_height=height; valid=true;
    }
};
} // namespace openbus::render::diligent
