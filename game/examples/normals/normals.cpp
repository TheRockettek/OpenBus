// Example alternate backend and winding diagnostic. Rasterize opaque geometry
// to world-space face normals. Near and far clipping are in view coordinates.
// No shader compiler, GPU objects or platform code in the simulation.
#include "render/backend.hpp"
#include "render/plan.hpp"

#include <stdexcept>

namespace openbus::render {
namespace {
using Pixel=std::array<std::uint8_t,4>;

std::uint8_t channel(float value) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value*.5f+.5f,0.f,1.f)*255));
}

struct Polygon {
    std::array<Point3,6> points{};
    std::size_t size=0;
    // One triangle can grow to a quad, then at most a pentagon.
    void clip(float plane,bool near) {
        if(!size) return;
        auto previous=points[size-1];
        Polygon out;
        auto inside=[=](float z){return near?z>=plane:z<=plane;};
        for(std::size_t i=0;i<size;++i) {
            const auto current=points[i];
            if(inside(previous.z)!=inside(current.z)) {
                const float t=(plane-previous.z)/(current.z-previous.z);
                auto p=previous+(current-previous)*t;
                p.z=plane;
                out.points[out.size++]=p;
            }
            if(inside(current.z)) out.points[out.size++]=current;
            previous=current;
        }
        *this=out;
    }
};

class Normals final : public Device {
    SDL_Window* window;
    Planner planner;
    Image pixels;
    std::vector<float> depth;
    float half_w{},half_h{},x_scale{},y_scale{};

    Point3 screen(Point3 v) const {
        const float inv=1/v.z;
        return {half_w+x_scale*v.x*inv,half_h-y_scale*v.y*inv,inv};
    }

    void raster(Point3 a,Point3 b,Point3 c,const Pixel& color) {
        const auto u=b-a,v=c-a;
        const float area=u.x*v.y-u.y*v.x;
        if(!std::isfinite(area) || std::abs(area)<1e-6f) return;
        const auto range=[](float p,float q,float r,int limit) {
            const auto size=static_cast<float>(limit);
            return std::pair{static_cast<int>(std::clamp(std::floor(std::min({p,q,r})),0.f,size)),
                             static_cast<int>(std::clamp(std::ceil(std::max({p,q,r})),0.f,size))};
        };
        const auto [x0,x1]=range(a.x,b.x,c.x,pixels.width);
        const auto [y0,y1]=range(a.y,b.y,c.y,pixels.height);
        const float inv=1/area;
        for(int y=y0;y<y1;++y) {
            const float dy=static_cast<float>(y)+.5f-a.y;
            auto i=static_cast<std::size_t>(y)*static_cast<unsigned>(pixels.width)+static_cast<unsigned>(x0);
            for(int x=x0;x<x1;++x,++i) {
                const float dx=static_cast<float>(x)+.5f-a.x;
                const float s=(dx*v.y-dy*v.x)*inv,t=(dy*u.x-dx*u.y)*inv;
                if(s<0 || t<0 || s+t>1) continue;
                // Reciprocal depth is affine in screen space.
                const float d=a.z+u.z*s+v.z*t;
                if(!(d>depth[i])) continue;
                depth[i]=d;
                std::copy(color.begin(),color.end(),pixels.rgba.data()+4*i);
            }
        }
    }

    void packet(const Packet& p,const Camera& camera,const Mat4& view) {
        const auto& mesh=*p.draw->mesh;
        auto vertex=[&](std::size_t i) {
            return p.draw->world.point(mesh.vertices[mesh.indices[i]].position);
        };
        const auto first=static_cast<std::size_t>(p.part->first_index);
        for(std::size_t i=first;i<first+p.part->index_count;i+=3) {
            const auto a=vertex(i),b=vertex(i+1),c=vertex(i+2);
            const auto face=cross(b-a,c-a);
            if(!p.material().double_sided && dot(face,camera.position-a)<=0) continue;
            const auto n=normalized(face);
            const Pixel color{channel(n.x),channel(n.y),channel(n.z),255};
            Polygon polygon{{view.point(a),view.point(b),view.point(c)},3};
            polygon.clip(camera.near_plane,true);
            polygon.clip(camera.far_plane,false);
            if(polygon.size<3) continue;
            const auto start=screen(polygon.points[0]);
            for(std::size_t k=2;k<polygon.size;++k)
                raster(start,screen(polygon.points[k-1]),screen(polygon.points[k]),color);
        }
    }

public:
    explicit Normals(SDL_Window* target):window(target) {}
    Stats render(const Frame& f) override {
        const auto& plan=planner.prepare(f);
        if(f.width>16384 || f.height>16384) throw std::invalid_argument("diagnostic image too large");
        const auto count=static_cast<std::size_t>(f.width)*static_cast<unsigned>(f.height);
        pixels.width=f.width;
        pixels.height=f.height;
        pixels.rgba.resize(count*4);
        depth.assign(count,0.f);
        constexpr Pixel sky{21,31,46,255};
        for(std::size_t i=0;i<count;++i) std::copy(sky.begin(),sky.end(),pixels.rgba.data()+4*i);
        const auto projection=f.camera.projection();
        const auto view=f.camera.view();
        half_w=static_cast<float>(f.width)*.5f;
        half_h=static_cast<float>(f.height)*.5f;
        x_scale=half_w*projection.m[0];
        y_scale=half_h*projection.m[5];
        Stats stats;
        stats.visible=plan.main.visible;
        stats.culled=plan.main.culled;
        for(const auto& item:plan.main.opaque) {
            packet(item,f.camera,view);
            ++stats.calls;
            stats.triangles+=item.part->index_count/3;
        }
        return stats;
    }
    Image capture() const override {
        if(!pixels.width) throw std::logic_error("render a frame before capturing");
        return pixels;
    }
    void present() override {
        auto* target=SDL_GetWindowSurface(window);
        if(!target) throw std::runtime_error(SDL_GetError());
        if(pixels.width!=target->w || pixels.height!=target->h) return;
        if(!SDL_LockSurface(target)) throw std::runtime_error(SDL_GetError());
        const bool ok=SDL_ConvertPixels(pixels.width,pixels.height,SDL_PIXELFORMAT_RGBA32,
                                         pixels.rgba.data(),pixels.width*4,
                                         target->format,target->pixels,target->pitch);
        SDL_UnlockSurface(target);
        if(!ok || !SDL_UpdateWindowSurface(window)) throw std::runtime_error(SDL_GetError());
    }
    void reset_cache() override {planner.reset();}
    std::string adapter() const override {return "CPU world-space face normals, opaque geometry only";}
};
std::unique_ptr<Device> open_normals(SDL_Window* window,ImageLoader,bool) {
    return std::make_unique<Normals>(window);
}
}

Backend desktop_backend() {return {"Normals",0,&open_normals};}
} // namespace openbus::render
