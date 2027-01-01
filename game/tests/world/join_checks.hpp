#pragma once

#include "world/world.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace openbus::world::test {

// Measure the geometry that reaches one spline end. SurfaceIndex permits a
// small extension for tyre contact and excludes vertical faces, so sampling
// it alone would miss both a visible crack and a barrier across the road.
struct JoinCheck {
    std::size_t walls{}, interior_walls{};
    float road_gap{}, walk_gap{};
    bool left_kerb{}, right_kerb{};
};

inline JoinCheck inspect_join(const Mesh& mesh,std::size_t first,const Approach& port) {
    JoinCheck result;
    const auto outward=normalized(Point3{port.outward.x,0,port.outward.z});
    const Point3 across{outward.z,0,-outward.x};
    constexpr float plane=.001f;
    using Range=std::pair<float,float>;
    std::vector<Range> road,walk;
    for(std::size_t i=first;i<mesh.indices.size();i+=3) {
        Point3 v[3];
        for(std::size_t j=0;j<3;++j)
            v[j]=mesh.vertices[mesh.indices[i+j]].position-port.position;
        const auto normal=cross(v[1]-v[0],v[2]-v[0]);
        const float area2=length(normal);
        if(area2<1e-7f) continue;
        if(std::abs(normal.y)<.001f*area2) {
            const auto centre=(v[0]+v[1]+v[2])/3;
            const float x=dot(centre,across);
            const float depth=-dot(centre,outward);
            if(std::abs(dot(normal,outward))>=.999f*area2 && std::abs(depth)<plane &&
               std::abs(centre.y)<.30f && x>=port.left && x<=port.right) {
                ++result.walls;
                // Also count walls well clear of either legitimate kerb.
                if(x>=port.left+.42f && x<=port.right-.42f) ++result.interior_walls;
            }
            if(std::abs(dot(normal,across))>.99f*area2 && depth>=0 && depth<=1 &&
               centre.y>0 && centre.y<.15f) {
                result.left_kerb |= std::abs(x-port.left)<.02f;
                result.right_kerb |= std::abs(x-port.right)<.02f;
            }
            continue;
        }
        if(normal.y<.8f*area2) continue;
        for(int j=0;j<3;++j) {
            const auto a=v[j], b=v[(j+1)%3];
            if(std::max(std::abs(dot(a,outward)),std::abs(dot(b,outward)))>plane) continue;
            const float x=dot(a,across), z=dot(b,across);
            const Range edge{std::min(x,z),std::max(x,z)};
            if(std::max(std::abs(a.y),std::abs(b.y))<.025f) road.push_back(edge);
            if(std::max(std::abs(a.y-.15f),std::abs(b.y-.15f))<.025f) walk.push_back(edge);
        }
    }
    const auto gap=[](const std::vector<Range>& ranges,float left,float right) {
        float at=left,largest=0;
        for(const auto& [a,b]:ranges) {
            if(a>=right) break;
            largest=std::max(largest,a-at);
            at=std::max(at,b);
        }
        return std::max(largest,right-at);
    };
    std::sort(road.begin(),road.end());
    std::sort(walk.begin(),walk.end());
    result.road_gap=gap(road,port.left,port.right);
    result.walk_gap=std::max(gap(walk,port.sidewalk_left,port.left),gap(walk,port.right,port.sidewalk_right));
    return result;
}

} // namespace openbus::world::test
