#pragma once

#include "assets.hpp"

namespace openbus::assets {
struct SiteBox {
    Point3 size{},centre{};
    bool approximate{};
};

// Prefer an authored box. Otherwise measure all available assembled model
// parts and fall back to the readable collision surface or local service cues.
SiteBox service_box(Point3 size,Point3 centre,const Model* model,Library& library,
                    const std::filesystem::path& collision);
// Only for a tagged petrol station with no visible model. The central
// lane follows local +X. Never add these decorative triangles to surfaces.
std::shared_ptr<const Mesh> service_canopy(const Model&);
bool boxes_overlap(const Mat4&,Point3 size,Point3 centre,const Mat4&,Point3 size_b,Point3 centre_b);
} // namespace openbus::assets
