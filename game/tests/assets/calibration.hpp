#pragma once

// Standalone geometry and texture fixture. The frame has no disk dependencies.
// A renderer test can include just this header and link omsi_render.
#include "render/frame.hpp"

namespace openbus::test {
namespace calibration {
constexpr Point3 x{1,0,0}, y{0,1,0}, z{0,0,1};

class Shape {
    Mesh mesh;

    std::uint32_t start(std::uint32_t count) {
        mesh.parts.back().index_count += count;
        return static_cast<std::uint32_t>(mesh.vertices.size());
    }

    void triangle(Point3 a, Point3 b, Point3 c) {
        const auto n = normalized(cross(b-a, c-a));
        const auto i = start(3);
        mesh.vertices.insert(mesh.vertices.end(), {{a,n,0,1}, {b,n,1,1}, {c,n,.5f,0}});
        mesh.indices.insert(mesh.indices.end(), {i,i+1,i+2});
    }

public:
    Material& part(std::string name, std::uint32_t color, float alpha=1) {
        mesh.parts.push_back({static_cast<std::uint32_t>(mesh.indices.size()), 0,
                              static_cast<std::uint32_t>(mesh.materials.size())});
        auto& m = mesh.materials.emplace_back();
        m.name = std::move(name);
        m.diffuse = render::rgb(color, alpha);
        return m;
    }

    // Corners in the native clockwise order. The upper left texel is (0,0).
    void panel(Point3 center, Point3 right, Point3 up) {
        const auto n = normalized(cross(up,right));
        const auto i = start(6);
        mesh.vertices.insert(mesh.vertices.end(), {
            {center-right-up,n,0,1}, {center-right+up,n,0,0},
            {center+right+up,n,1,0}, {center+right-up,n,1,1}});
        mesh.indices.insert(mesh.indices.end(), {i,i+1,i+2,i,i+2,i+3});
    }

    void box(Point3 center, Point3 extent) {
        const auto r = x*(extent.x*.5f), u = y*(extent.y*.5f), f = z*(extent.z*.5f);
        panel(center+r, f, u);
        panel(center-r, -f, u);
        panel(center+u, r, f);
        panel(center-u, r, -f);
        panel(center+f, -r, u);
        panel(center-f, r, u);
    }

    void pyramid(Point3 center, Point3 r, Point3 u, Point3 tip) {
        panel(center, r, u);
        triangle(center-r-u, center+r-u, tip);
        triangle(center+r-u, center+r+u, tip);
        triangle(center+r+u, center-r+u, tip);
        triangle(center-r+u, center-r-u, tip);
    }

    void arrow(Point3 axis, Point3 r, Point3 u) {
        box(axis*.4f, axis*.8f + (r+u)*.052f);
        pyramid(axis*.8f, r*.09f, u*.09f, axis);
    }

    std::shared_ptr<const Mesh> finish() && {
        render::validate(mesh);
        return std::make_shared<const Mesh>(std::move(mesh));
    }
};

inline Image checker() {
    Image result{64,64,{}};
    for (int v=0; v<64; ++v) {
        for (int u=0; u<64; ++u) {
            const bool left=u<12, right=u>=52, top=v<12, bottom=v>=52;
            std::uint32_t color=((u/8+v/8)%2) ? 0x27344d : 0xf7f7ec;
            if (left && top) color=0xff3840;
            if (right && top) color=0x32ed65;
            if (left && bottom) color=0x247fff;
            if (right && bottom) color=0xffd71a;
            const int dx=2*u-63, dy=2*v-63;
            const bool hole=dx*dx + dy*dy < 18*18;
            for (int shift : {16,8,0})
                result.rgba.push_back(static_cast<std::uint8_t>(color >> shift));
            result.rgba.push_back(hole ? 0 : 255);
        }
    }
    return result;
}

} // namespace calibration

inline render::Frame calibration_scene() {
    using namespace calibration;
    render::Frame f;
    f.width=1024;
    f.height=640;
    f.camera.position={3.4f,2.85f,-5.1f};
    f.camera.forward=normalized(Point3{0,.76f,.55f} - f.camera.position);
    f.camera.aspect=1.6f;
    f.camera.vertical_fov=47;
    f.camera.far_plane=50;
    f.environment=render::Environment::outdoor(43200,0,0);
    f.environment.fog_density=0;
    f.environment.shadows=false;
    f.images["checker"]=std::make_shared<const Image>(checker());
    auto draw=[&](std::shared_ptr<const Mesh> mesh, Mat4 world=Mat4{}) -> render::Draw& {
        auto& d=f.draws.emplace_back();
        d.mesh=std::move(mesh);
        d.world=world;
        return d;
    };

    // Ground grid with seams at integer metres.
    Shape grid;
    grid.part("Grout", 0x151d26);
    grid.box({0,-.055f,.5f},{6,.1f,5});
    grid.part("Slate",0x556379);
    for (int i=-3; i<3; ++i)
        for (int j=-2; j<3; ++j)
            grid.panel({float(i)+.5f,0,float(j)+.5f}, x*.49f, z*.49f);
    draw(std::move(grid).finish());

    Shape axes;
    axes.part("+X",0xff2727);
    axes.arrow(x,y,z);
    axes.part("+Y",0x24ef59);
    axes.arrow(y,z,x);
    axes.part("+Z",0x2765ff);
    axes.arrow(z,x,y);
    draw(std::move(axes).finish(), Mat4::translation({-1.65f,.05f,-.93f}));

    // The first two draws share geometry and materials. The third substitutes
    // the base color. The sloping faces expose incorrect normal transforms.
    Shape marker;
    auto& enamel=marker.part("Enamel",0xff832d);
    enamel.power=30;
    enamel.specular={.4f,.4f,.4f};
    marker.box({0,.36f,0},{.68f,.72f,.68f});
    marker.part("Ivory",0xffefd1).emissive={.06f,.05f,.03f};
    marker.pyramid({0,.72f,0}, x*.38f, -z*.38f, {0,1.08f,0});
    const auto marker_mesh=std::move(marker).finish();
    draw(marker_mesh, Mat4::translation({-.62f,0,1.22f}));
    draw(marker_mesh, Mat4::translation({.48f,0,1.12f})*Mat4::rotation(y,.52f)*
                      Mat4::scale({.74f,1.65f,.93f}));
    auto& alternate=draw(marker_mesh, Mat4::translation({1.72f,0,.94f})*
                         Mat4::rotation(y,-.27f)*Mat4::scale({.95f,.70f,1.3f}));
    alternate.overrides=marker_mesh->materials;
    alternate.overrides[0].name="Teal";
    alternate.overrides[0].diffuse=render::rgb(0x10d5be);

    Shape sign;
    sign.part("Stand",0x172232);
    sign.box({0,.26f,0},{.075f,.52f,.075f});
    auto& paint=sign.part("UV",0xffffff);
    paint.texture="checker";
    paint.double_sided=true;
    paint.alpha_test=true;
    sign.panel({0,1.32f,0},x*.8f,y*.8f);
    draw(std::move(sign).finish(), Mat4::translation({-2.05f,0,1.36f})*Mat4::rotation(y,-.55f));

    // The pane crosses the ground grid and the lower parts of two markers.
    Shape pane;
    auto& glass=pane.part("Filter",0x4db9ff,.43f);
    glass.blend=true;
    glass.double_sided=true;
    pane.panel({0,.43f,0},x*.85f,y*.43f);
    draw(std::move(pane).finish(), Mat4::translation({1.15f,0,-.32f})*Mat4::rotation(y,-.3f));
    return f;
}

} // namespace openbus::test
