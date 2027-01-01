#pragma once

#include "frame.hpp"

namespace openbus::render {

// Coarse, conservative visibility of immutable scenery only. Each view
// owns its answer so the primary and mirrors can query in parallel.
class Occlusion {
public:
    struct Mask {
        std::shared_ptr<const Frame::StaticPrefix> prefix;
        Camera eye;
        float minimum{};
        std::vector<std::uint8_t> hidden;
    };
    // Keep local faces with the validated mesh. Instances can have different
    // transforms, transparency, winding and depth settings.
    struct Face {
        std::array<Point3,4> corners;
        unsigned count;
    };
    struct Walls {
        struct Part {
            std::size_t material, first, count;
        };
        Walls(const Mesh&, float local_radius);
        std::vector<Part> parts;
        std::vector<Face> faces;
    };
    std::shared_ptr<const Frame::StaticPrefix> prefix;
    void add(const Draw&, Bounds, float local_radius, std::unique_ptr<const Walls>&);
    std::span<const std::uint8_t> test(const Camera&, float minimum, Mask&) const;
private:
    struct Group {
        Bounds bounds;
        const Draw* draw;
        const Walls* walls;
    };
    std::vector<Group> groups;
    std::vector<Bounds> targets;
};
} // namespace openbus::render
