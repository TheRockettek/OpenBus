#pragma once

#include "scene.hpp"

#include <cmath>
#include <vector>

namespace openbus::vehicle::test {
// Relative translations and headings must survive a lane-to-map tile change.
inline std::vector<Mat4> approach(float heading,float curvature=0) {
    std::vector<Mat4> path;
    const auto base=Mat4::translation({123,52,-655})*Mat4::rotation({0,1,0},heading);
    for (int i=-160;i<=0;++i) {
        const auto s=static_cast<float>(i)*.5f;
        const auto angle=curvature*s;
        const auto p=curvature!=0 ? Point3{(1-std::cos(angle))/curvature,0,std::sin(angle)/curvature}
                                  : Point3{0,0,s};
        path.push_back(base*Mat4::translation(p)*Mat4::rotation({0,1,0},angle));
    }
    return path;
}

} // namespace openbus::vehicle::test
