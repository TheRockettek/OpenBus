#include "render/backend.hpp"
#include "render/capture.hpp"
#include "render/diligent/resources.hpp"

#include <SDL3/SDL.h>
#include <atomic>
#include <mutex>
#include <set>
#include <thread>
#include <iostream>
#include <stdexcept>

using namespace openbus;
using namespace openbus::render;
namespace {
void check(bool pass,const char* msg){if(!pass) throw std::runtime_error(msg);}
std::shared_ptr<Mesh> rectangle(std::filesystem::path tex){
    auto shape=std::make_shared<Mesh>();
    shape->materials.emplace_back().texture=std::move(tex);
    shape->vertices={
        {{-1,-1,4},{0,0,-1},0,1},{{-1,1,4},{0,0,-1},0,0},
        {{1,1,4},{0,0,-1},1,0},{{1,-1,4},{0,0,-1},1,1}};
    shape->indices={0,1,2,0,2,3};
    shape->parts={{0,6,0}};
    return shape;
}
std::shared_ptr<Image> solid(std::uint8_t r,std::uint8_t g,std::uint8_t b) {
    return std::make_shared<Image>(Image{1,1,{r,g,b,255}});
}
std::uint8_t pixel(const Image& image,int x,int y,int channel) {
    return image.rgba.at((std::size_t(y)*image.width+x)*4+channel);
}

// Over 8 MiB of surface constants in a single view. Tiny repeated parts keep
// fragment work small while exercising growth, offset changes and reuse of
// the same descriptor with new transforms and colors.
void dense_packets(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=false;
    f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{}; // Unattenuated display-space white.
    f.environment.light={};
    f.environment.fog_density=0;
    f.images["dense"]=solid(255,255,255);
    auto tiny=rectangle("dense");
    for(auto& v:tiny->vertices) {
        v.position.x*=.001f;
        v.position.y*=.001f;
    }
    constexpr std::size_t count=42000;
    tiny->parts.assign(count,{0,3,0});
    f.draws.resize(2);
    f.draws.front().mesh=tiny;
    f.draws.front().tint={1,0,0};
    f.draws.back().mesh=rectangle("dense");
    f.draws.back().tint={0,1,0};
    check(device.render(f).calls==count+1,"dense view keeps every packet");
    const auto last=device.capture();
    check(pixel(last,240,155,1)==255 && pixel(last,240,155,0)==0,
          "last packet uses its own constants");
    device.present();
    f.draws.erase(f.draws.begin());
    f.draws.front().tint={0,0,1};
    check(device.render(f).calls==1,"small view after dense view");
    const auto first=device.capture();
    check(pixel(first,240,155,2)==255 && pixel(first,240,155,1)==0,
          "new view resets constant offsets");
}

void repeated_scenery(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=false;
    f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light={};
    f.environment.fog_density=0;
    f.images["trees"]=solid(255,255,255);
    const auto tree=rectangle("trees");
    for(int i=0;i<67;++i) {
        auto& d=f.draws.emplace_back();
        d.mesh=tree;
        d.world=Mat4::translation({float(i-33)*.075f,0,0})*Mat4::scale({.029f,.5f,1});
        if(i==33) d.tint={1,0,0};
    }
    device.render(f);
    const auto reference=device.capture();
    check(pixel(reference,240,150,0)>100 && pixel(reference,240,150,1)==0,
          "tinted middle copy visible");
    device.present();
    for(auto& d:f.draws) d.source.layer=Layer::Scenery;
    device.render(f);
    check(device.capture().rgba==reference.rgba,
          "scenery instances preserve transforms and tint across full and partial batches");
    const auto second=rectangle("trees");
    for(std::size_t i=1;i<f.draws.size();i+=2) f.draws[i].mesh=second;
    f.batch_opaque_scenery=true;
    device.render(f);
    check(device.capture().rgba==reference.rgba,
          "optional geometry grouping preserves isolated instances and per-draw tint");
}

// Dashboard layers can be separated by less than a millimetre. Translating
// the camera and both meshes together must preserve which layer is visible.
void close_depth_at_distance(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=false;
    f.environment.shadows=false;
    f.environment.fog_density=0;
    f.environment.ambient={1,1,1};
    f.environment.light={};
    f.images["near"]=solid(0,255,0);
    f.images["far"]=solid(255,0,0);
    auto near=rectangle("near"), far=rectangle("far");
    for(auto& vertex:near->vertices)
        vertex.position.z-=.0002f;
    // The rear layer is intentionally submitted second, exposing depth ties.
    f.draws.resize(2);
    f.draws[0].mesh=near;
    f.draws[1].mesh=far;
    auto glass=rectangle(":mirror/close-depth");
    for(auto& vertex:glass->vertices)
        vertex.position.z-=2;
    auto check_depth=[&](const char* message) {
        const auto image=device.capture();
        for(int y=120;y<=180;y+=10)
            for(int x=210;x<=270;x+=10)
                check(pixel(image,x,y,1)>200 && pixel(image,x,y,0)<10,message);
    };
    for(const auto position:{Point3{},Point3{8192,64,8192},Point3{8192.5f,64,8192.75f}}) {
        f.camera.position=position;
        f.camera.forward=position.x==0 ? Point3{0,0,1} : Point3{.03f,.01f,1};
        for(auto& draw:f.draws) {
            draw.world=Mat4::translation(position);
            draw.model_origin=position;
        }
        check(device.render(f).calls==2,"both close depth layers submitted");
        check_depth("close surfaces retain depth order as camera moves across world");

        // A third panel displays the same scene through the secondary view.
        auto& monitor=f.draws.emplace_back();
        monitor.mesh=glass;
        monitor.world=Mat4::translation(position);
        auto camera=f.camera;
        camera.aspect=1;
        f.mirrors.push_back({":mirror/close-depth",camera,256,256});
        check(device.render(f).mirrors==1,"close depth layers rendered in mirror");
        check_depth("secondary view retains close depth order");
        f.mirrors.clear();
        f.draws.pop_back();
    }
}

void material_lamps(Device& device) {
    Frame f;
    f.width=480;
    f.height=300;
    f.camera.aspect=1.6f;
    f.environment.ambient={.25f,.25f,.25f};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={};
    f.environment.shadows=false;
    f.environment.fog_density=0;
    f.images["dial"]=solid(255,255,255);
    f.images["panel"]=solid(128,0,0);
    f.images["deck"]=solid(0,255,0);
    f.images["cab"]=solid(0,0,128);
    auto& d=f.draws.emplace_back();
    d.mesh=rectangle("dial");
    auto& b=d.bindings.emplace_back();
    b.light_map="panel";
    b.light=.499f;
    auto sample=[&](int r,int g,int blue,const char* what) {
        device.render(f);
        const auto image=device.capture();
        check(std::abs(pixel(image,240,150,0)-r)<=2 && std::abs(pixel(image,240,150,1)-g)<=2 &&
              std::abs(pixel(image,240,150,2)-blue)<=2,what);
    };
    sample(64,64,64,"light switch below threshold");
    b.light=.5f;
    sample(160,64,64,"smooth addition of panel light before albedo");
    b.light=.9f;
    sample(160,64,64,"light switch independent of voltage above threshold");
    b.extra_light_maps={"deck","cab","panel"};
    sample(208,255,160,"four independent light maps");
    b.light=0;
    b.extra_light_maps={"deck"};
    sample(64,255,64,"second map active with first off");
    f.images["dial"]=solid(0,0,0);
    sample(0,0,0,"lamp tint respects unlit ink");
}

void precipitation_sprite(Device& device) {
    Frame frame;
    frame.width=480;
    frame.height=300;
    frame.camera.aspect=1.6f;
    auto& env=frame.environment;
    env.sky_enabled=false;
    env.shadows=false;
    env.ambient={1,1,1};
    frame.images["drop"]=solid(255,0,0);
    auto empty=solid(0,255,0);
    empty->rgba[3]=0;
    frame.images["empty"]=empty;
    device.render(frame);
    const auto dry=device.capture();
    env.rain=1;
    env.precipitation_texture="empty";
    device.render(frame);
    check(device.capture().rgba==dry.rgba,"transparent weather sprite");
    env.precipitation_texture="drop";
    auto coverage=[&] {
        device.render(frame);
        const auto image=device.capture();
        std::size_t red=0;
        for(std::size_t i=0;i<image.rgba.size();i+=4)
            if(image.rgba[i]>image.rgba[i+1]+100 && image.rgba[i]>image.rgba[i+2]+100) ++red;
        return red;
    };
    const auto drops=coverage();
    check(drops>20 && drops<dry.rgba.size()/80,"authored rain sprite color and projected size");
    env.snow=true;
    check(coverage()>drops*4,"larger projected snow sprites");
    env.vehicle_half_size={100,100,100};
    device.render(frame);
    check(device.capture().rgba==dry.rgba,"precipitation excluded from vehicle interior");
}

void night_lighting(Device& device) {
    Frame frame;
    frame.width=480;
    frame.height=300;
    frame.camera.aspect=1.6f;
    auto& e=frame.environment;
    e.sun={0,-1,0};
    e.light_curves=Environment::LightCurves{};
    e.light={};
    e.shadows=false;
    e.fog_density=0;
    e.cloud=0;
    e.sky_base=e.sky_overlay="dark";
    frame.images["dark"]=solid(0,0,24);
    auto sample=[&](int r,int g,int b,const char* why) {
        device.render(frame);
        auto view=device.capture();
        check(std::abs(pixel(view,240,150,0)-r)<=1 && std::abs(pixel(view,240,150,1)-g)<=1 &&
              std::abs(pixel(view,240,150,2)-b)<=1,why);
    };
    sample(0,0,24,"preserve authored night sky including black channels at horizon");
    auto mesh=rectangle("");
    for(auto& v:mesh->vertices) v.normal={0,1,0};
    auto& surface=frame.draws.emplace_back();
    surface.ground=true;
    surface.mesh=mesh;
    e.ambient={.05f,.05f,.08f};
    e.overhead={.01f,.01f,.02f};
    sample(15,15,26,"apply night coefficients in display space");
    surface.ground_light=std::make_shared<GroundLight>("street",Point3{},300.f);
    frame.images["street"]=solid(30,25,20);
    sample(45,40,46,"add baked lamp energy before light transfer");
    surface.receives_map_light=false;
    sample(15,15,26,"night surface can opt out of map light");
}

void terrain_layers(Device& device) {
    Frame f;
    f.width=480;
    f.height=300;
    f.camera.aspect=1.6f;
    f.environment.ambient={1,1,1};
    f.environment.light={};
    f.environment.shadows=false;
    f.environment.fog_density=0;
    auto paint=rectangle("soil");
    // Sample the left albedo texel (2.25), right detail texel (.75)
    // and the unwrapped left paint texel (.1875) on the same triangle.
    for(auto& v:paint->vertices) v.u=.1875f;
    paint->materials.front().blend=true;
    auto& layer=f.draws.emplace_back();
    layer.mesh=paint;
    layer.ground=true;
    auto& materials=layer.bindings.emplace_back();
    materials.detail_map="detail";
    materials.coverage_mask="coverage";
    materials.texture_scale=12;
    materials.detail_scale=4;
    f.images["soil"]=std::make_shared<Image>(Image{2,1,{255,255,255,0,255,0,0,0}});
    f.images["detail"]=std::make_shared<Image>(Image{2,1,{255,0,0,0,0,128,255,0}});
    f.images["coverage"]=std::make_shared<Image>(Image{2,1,{0,0,0,255,0,0,0,0}});
    auto& background=f.draws.emplace_back();
    background.mesh=rectangle("reference");
    background.world=Mat4::translation({0,0,1});
    f.images["reference"]=solid(255,0,0);
    device.render(f);
    const auto frame=device.capture();
    // Black detail suppresses a channel, white retains it. The half
    // value is decoded from sRGB and re-encoded after the ambient term.
    check(pixel(frame,240,150,0)<5 && pixel(frame,240,150,1)>100 &&
          pixel(frame,240,150,1)<125 && pixel(frame,240,150,2)>210,
          "terrain detail modulation and independent coverage");
    auto half=solid(0,0,0);
    half->rgba[3]=128;
    f.images["coverage"]=half;
    device.render(f);
    const auto blended=device.capture();
    check(pixel(blended,240,150,0)>95 && pixel(blended,240,150,0)<125 &&
          pixel(blended,240,150,2)>95 && pixel(blended,240,150,2)<125,
          "terrain coverage paints with straight source alpha");
    auto transparent=solid(255,255,255);
    transparent->rgba[3]=0;
    f.images["coverage"]=transparent;
    device.render(f);
    const auto underlying=device.capture();
    check(pixel(underlying,240,150,0)>210 && pixel(underlying,240,150,2)<5,
          "unpainted terrain reveals underlying base");
}

void map_priorities(Device& device) {
    Frame frame;
    frame.width=480;
    frame.height=300;
    frame.camera.aspect=1.6f;
    frame.environment.ambient={1,1,1};
    frame.environment.light={};
    frame.environment.shadows=false;
    frame.environment.fog_density=0;
    frame.images["coating"]=solid(255,0,0);
    frame.images["label"]=solid(255,255,0);
    frame.images["road"]=solid(0,255,0);
    frame.images["paint"]=solid(0,0,255);
    frame.images["mask"]=solid(0,0,0);
    const auto add=[&](RenderStage stage,const char* name,float z,float width,bool blend=false)->Draw& {
        auto mesh=rectangle(name);
        mesh->materials[0].blend=blend;
        auto& draw=frame.draws.emplace_back();
        draw.stage=stage;
        draw.mesh=mesh;
        draw.world=Mat4::translation({0,0,z-4})*Mat4::scale({width,1,1});
        draw.bindings.emplace_back();
        return draw;
    };
    // Narrow label sits slightly behind its no-Z-write backing. An early
    // paint pass leaves the backing intact and permits the label to show.
    add(RenderStage::Vehicles,"label",3.03f,.1f,true);
    add(RenderStage::Vehicles,"coating",3,.5f).bindings[0].depth_write=false;
    add(RenderStage::Splines,"road",4,1).bindings[0].depth_write=false;
    add(RenderStage::Terrain,"paint",5,2,true).bindings[0].coverage_mask="mask";
    device.render(frame);
    const auto view=device.capture();
    check(pixel(view,240,150,0)>210 && pixel(view,240,150,1)>210 && pixel(view,240,150,2)<5,
          "registration visible over a non-writing backing");
    check(pixel(view,270,150,0)>210 && pixel(view,270,150,1)<5 && pixel(view,270,150,2)<5,
          "masked terrain cannot overwrite an opaque no-Z-write panel");
    check(pixel(view,295,150,1)>210 && pixel(view,295,150,2)<5,
          "masked terrain cannot overwrite a non-writing road");
    check(pixel(view,325,150,0)<5 && pixel(view,325,150,2)>210,
          "paint remains visible outside the road and panel");

    // A bus with a distant tinted window, then a body panel and a label.
    // Reordering all translucent materials after the body would let the
    // window darken the paint wherever the cabin has no opaque geometry.
    frame.draws.clear();
    frame.images["glass"]=std::make_shared<Image>(Image{1,1,{0,0,0,128}});
    add(RenderStage::Vehicles,"glass",6,2,true);
    add(RenderStage::Vehicles,"coating",3,.5f).bindings[0].depth_write=false;
    add(RenderStage::Vehicles,"label",3.03f,.1f,true);
    // A later, more distant opaque surface tests the label's depth write.
    add(RenderStage::Vehicles,"road",5,.1f);
    for(auto& draw:frame.draws) draw.model_origin=Point3{0,0,4};
    device.render(frame);
    const auto panel=device.capture();
    check(pixel(panel,270,150,0)>210 && pixel(panel,270,150,1)<5,
          "inner glass must precede the outer panel");
    check(pixel(panel,240,150,0)>210 && pixel(panel,240,150,1)>210,
          "authored blended label writes depth unless suppressed");

    // A decal can sit on the exact same surface as its depth-writing paint.
    // Both draws use the same vertices and transform so the depth tie is exact.
    frame.draws.clear();
    add(RenderStage::Vehicles,"coating",4,1).model_origin=Point3{0,0,4};
    add(RenderStage::Vehicles,"label",4,1,true).model_origin=Point3{0,0,4};
    device.render(frame);
    const auto decal=device.capture();
    check(pixel(decal,240,150,0)>210 && pixel(decal,240,150,1)>210 &&
          pixel(decal,240,150,2)<5,"equal-depth authored decal covers paint");
}

// Exercise the same authored ordering at changing world positions, camera
// axes and projected sizes. These pixel oracles do not depend on an accepted
// screenshot or installed assets.
void order_at_distance(Device& device) {
    using enum RenderStage;
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.environment.ambient={1,1,1};
    f.environment.light={};
    f.environment.shadows=false;
    f.environment.sky_enabled=false;
    f.environment.fog_density=0;
    f.images["red"]=solid(255,0,0);
    f.images["green"]=solid(0,255,0);
    f.images["yellow"]=solid(255,255,0);
    f.images["red-glass"]=std::make_shared<Image>(Image{1,1,{255,0,0,128}});
    f.images["blue-glass"]=std::make_shared<Image>(Image{1,1,{0,0,255,128}});
    f.images["black-glass"]=std::make_shared<Image>(Image{1,1,{0,0,0,128}});
    f.images["cutout"]=std::make_shared<Image>(Image{1,1,{255,0,0,0}});
    const auto center=[&](){
        device.render(f);
        const auto image=device.capture();
        return std::array<int,3>{pixel(image,240,150,0),pixel(image,240,150,1),pixel(image,240,150,2)};
    };
    for(float distance:{4.f,12.f,40.f,100.f}) for(int heading=0;heading<360;heading+=45) {
        const auto rotate=Mat4::rotation({0,1,0},heading*std::numbers::pi_v<float>/180);
        const auto pose=Mat4::translation({300,10,-600})*rotate;
        f.camera.position=pose.point({});
        f.camera.forward=rotate.vector({0,0,1});
        const auto add=[&](RenderStage stage,const char* name,float depth,bool blend=false)->Draw& {
            auto mesh=rectangle(name);
            mesh->materials[0].blend=blend;
            auto& draw=f.draws.emplace_back();
            draw.mesh=mesh;
            draw.stage=stage;
            draw.world=pose*Mat4::translation({0,0,depth-4});
            draw.bindings.emplace_back();
            return draw;
        };
        const auto test=[&](bool condition,const char* message){
            if(!condition) throw std::runtime_error(std::string(message)+" distance="+
                std::to_string(distance)+" heading="+std::to_string(heading));
        };
        // Opaque depth must dominate input order and scenery priority.
        f.draws.clear();
        add(Scenery4,"green",distance+2);
        add(Scenery1,"red",distance);
        auto color=center();
        test(color[0]>210 && color[1]<5,"opaque depth");
        std::reverse(f.draws.begin(),f.draws.end());
        test(center()==color,"opaque input permutation");
        // Transparent world instances sort far to near, independently of input order.
        f.draws.clear();
        add(Terrain,"green",distance+3);
        add(Scenery2,"red-glass",distance,true);
        add(Scenery2,"blue-glass",distance+1,true);
        color=center();
        test(color[0]>color[2]+35 && color[2]>40,"back-to-front translucent overlap");
        std::reverse(f.draws.begin(),f.draws.end());
        test(center()==color,"transparent input permutation");
        // Authored vehicle materials preserve their sequence through blend
        // changes even when their individual mesh centres differ in depth.
        f.draws.clear();
        add(Vehicles,"black-glass",distance+2,true);
        add(Vehicles,"red",distance).bindings[0].depth_write=false;
        add(Vehicles,"yellow",distance+.03f,true);
        add(Vehicles,"green",distance+1);
        for(auto& draw:f.draws) draw.model_origin=pose.point({0,0,distance});
        color=center();
        test(color[0]>210 && color[1]>210 && color[2]<5,"authored vehicle label and depth write");
        // Cutout pixels should leave the more distant opaque surface visible.
        f.draws.clear();
        add(Scenery3,"green",distance+1);
        auto& cut=add(Scenery4,"cutout",distance);
        cut.mesh=rectangle("cutout");
        cut.overrides=cut.mesh->materials;
        cut.overrides[0].alpha_test=true;
        color=center();
        test(color[1]>210 && color[0]<5,"transparent cutout does not occlude");
    }
    // A distant object must disappear beyond the configured far plane and
    // return when it re-enters the view, using the same mesh and planner cache.
    f.draws.clear();
    f.camera.position={}; f.camera.forward={0,0,1}; f.camera.far_plane=110;
    f.draws.emplace_back().mesh=rectangle("red");
    f.draws[0].world=Mat4::translation({0,0,96});
    check(center()[0]>210,"far object inside frustum");
    f.draws[0].world=Mat4::translation({0,0,146});
    check(center()[0]<210,"far object outside frustum");
    f.draws[0].world=Mat4::translation({0,0,96});
    check(center()[0]>210,"far object returns after culling");
    // Partially intersecting the side plane must not disappear simply
    // because the mesh centre is just outside the view. Move back in using
    // the same resource, testing both sides of the camera.
    const auto red_pixels=[&](){
        device.render(f);
        const auto image=device.capture();
        std::size_t count=0;
        for(std::size_t i=0;i<image.rgba.size();i+=4)
            if(image.rgba[i]>210 && image.rgba[i+1]<5 && image.rgba[i+2]<5) ++count;
        return count;
    };
    for(float side:{-1.f,1.f}) {
        f.draws[0].world=Mat4::translation({side*4.f,0,0});
        check(red_pixels()>100,"partially visible mesh at side plane");
        f.draws[0].world=Mat4::translation({side*8.f,0,0});
        check(red_pixels()==0,"mesh outside side plane");
        f.draws[0].world=Mat4::translation({side*4.f,0,0});
        check(red_pixels()>100,"mesh returns through side plane");
    }
    f.draws[0].world=Mat4::translation({0,0,-3.98f});
    check(red_pixels()==0,"mesh before near plane");
    f.draws[0].world=Mat4::translation({0,0,-3.85f});
    check(center()[0]>210,"mesh beyond near plane");
}

// Check the offscreen orientation as well as the source glass UV basis.
void reflections(Device& device) {
    Frame frame;
    frame.width=480;
    frame.height=300;
    frame.camera.aspect=1.6f;
    frame.environment.ambient={1,1,1};
    frame.environment.light={};
    frame.environment.shadows=false;
    frame.environment.fog_density=0;
    auto mirror=frame.camera;
    mirror.position={0,0,4};
    mirror.forward={0,0,-1};
    frame.mirrors.push_back({":mirror/0",mirror,256,256});
    auto normal=rectangle(":mirror/0");
    frame.draws.emplace_back().mesh=normal;
    // Only the mirror sees the two panels behind the driver.
    for (int side:{-1,1}) {
        const auto name=side>0?"right-panel":"left-panel";
        frame.images[name]=side>0?solid(255,0,0):solid(0,255,0);
        auto& draw=frame.draws.emplace_back();
        auto panel=rectangle(name);
        panel->materials[0].double_sided=true;
        draw.mesh=panel;
        draw.world=Mat4::translation({static_cast<float>(side),1,-4.5f});
    }
    auto check_orientation=[&](const char* message) {
        device.render(frame);
        const auto image=device.capture();
        check(pixel(image,256,126,0)>180 && pixel(image,256,126,1)<80 &&
              pixel(image,224,126,1)>180 && pixel(image,224,126,0)<80,message);
    };
    check_orientation("mirror keeps right marker on the right");
    device.reset_cache();
    frame.mirror_settings.interval=2;
    check(device.render(frame).mirrors==1,"initial scheduled mirror");
    auto cached=device.capture();
    frame.images["right-panel"]=solid(0,0,255);
    check(device.render(frame).mirrors==0,"alternate frame mirror skip");
    check(device.capture().rgba==cached.rgba,"skipped mirror retains previous texture");
    check(device.render(frame).mirrors==1 && pixel(device.capture(),256,126,2)>180,
          "mirror refreshes updated image");
    frame.images["right-panel"]=solid(255,0,0);
    frame.mirror_settings.interval=1;
    auto reversed=rectangle(":mirror/0");
    for (auto& vertex:reversed->vertices) vertex.u=1-vertex.u;
    frame.draws[0].mesh=reversed;
    frame.draws[0].bindings.emplace_back().reverse_u=true;
    check_orientation("authored reflection stays upright and correctly handed");
}

// Verify actual GPU storage and the mipmap upload/toggle contract.
void texture_buffers(const diligent::Context& gpu) {
    using namespace diligent;
    Geometry geometry(gpu,rectangle("test"));
    const auto& vertices=geometry.vertices->GetDesc();
    const auto& indices=geometry.indices->GetDesc();
    check(vertices.Size==4*sizeof(Vertex) && vertices.Usage==dg::USAGE_IMMUTABLE &&
          vertices.BindFlags==dg::BIND_VERTEX_BUFFER,"immutable GPU vertex storage");
    check(indices.Size==6*sizeof(std::uint32_t) && indices.Usage==dg::USAGE_IMMUTABLE &&
          indices.BindFlags==dg::BIND_INDEX_BUFFER,"immutable GPU index storage");

    Samplers samplers(gpu);
    Texture tex;
    Image pixels{8,8,std::vector<std::uint8_t>(8*8*4,255)};
    tex.upload(gpu,pixels,false,false);
    check(tex.image->GetDesc().MipLevels==1,"mipmaps disabled during upload");
    for(bool enabled:{true,false,true}) {
        tex.set_mipmaps(gpu,enabled);
        check(tex.image->GetDesc().MipLevels==4,"retain generated mip levels on resident texture");
        auto* mask=tex.view(samplers,Sampling::Mask);
        auto* paint=tex.view(samplers,Sampling::Repeat);
        check((mask->GetSampler()->GetDesc().MaxLOD>0)==enabled &&
              (paint->GetSampler()->GetDesc().MaxLOD>0)==enabled,
              "color and coverage samplers follow live mipmap setting");
        check(mask->GetSampler()->GetDesc().AddressU==dg::TEXTURE_ADDRESS_CLAMP &&
              paint->GetSampler()->GetDesc().AddressU==dg::TEXTURE_ADDRESS_WRAP,
              "material and coverage views retain independent sampler state");
    }
}

// A minified repeating pattern must smooth out without reloading the image.
// Toggling back also catches a stale binding that retains a filtered view.
void live_mipmaps(Device& device) {
    Frame frame;
    frame.width=480; frame.height=300; frame.camera.aspect=1.6f;
    frame.environment.light={};
    frame.environment.ambient={1,1,1};
    frame.environment.fog_density=0;
    frame.environment.shadows=false;
    auto stripes=std::make_shared<Image>(Image{128,128,{}});
    for(int i=0;i<128*128;++i) {
        const auto value=static_cast<std::uint8_t>((i/4)%2 ? 255 : 0);
        stripes->rgba.insert(stripes->rgba.end(),{value,value,value,255});
    }
    frame.images["stripes"]=stripes;
    auto mesh=rectangle("stripes");
    for(auto& vertex:mesh->vertices) {
        vertex.u*=19;
        vertex.v*=19;
    }
    frame.draws.emplace_back().mesh=mesh;
    for(bool enabled:{false,true,false,true}) {
        frame.mipmaps=enabled;
        device.render(frame);
        const auto image=device.capture();
        int lo=255,hi=0;
        for(int x=200;x<280;++x) {
            const int v=pixel(image,x,150,0);
            lo=std::min(lo,v);
            hi=std::max(hi,v);
        }
        check(enabled ? hi-lo<10 && lo>80 && hi<230 : hi-lo>170,
              "live mipmaps update the bound sampler and image");
    }
}

// All draws use the same mesh and pixel data. Only per-draw addressing
// changes. The last draw exercises the handover to an unsampled UI pass.
void addressing(Device& device) {
    Frame frame;
    frame.width=480;frame.height=300;frame.camera.aspect=1.6f;
    frame.environment.light={};
    frame.environment.ambient={1,1,1};
    frame.environment.shadows=false;
    const auto tile=rectangle("paint");
    tile->materials[0].alpha_test=true;
    frame.images["paint"]=solid(0,255,0);
    frame.images["alpha"]=solid(255,255,255);
    using RGBA=std::array<std::uint8_t,4>;
    const auto panel=[&](float x,std::optional<RGBA> border) {
        auto& d=frame.draws.emplace_back();
        d.mesh=tile;
        d.world=Mat4::translation({x,0,0});
        auto& binding=d.bindings.emplace_back();
        binding.transparency="alpha";
        binding.u_offset=2;
        binding.border=border;
    };
    panel(-2.1f,RGBA{255,0,0,255});
    panel(0,RGBA{0,0,255,255});
    panel(2.1f,{});
    frame.ui.picture(15,16,30,32,"paint");
    device.render(frame);
    auto image=device.capture();
    check(pixel(image,104,150,0)>150 && pixel(image,104,150,1)<50,"red border sampler");
    check(pixel(image,240,150,2)>150 && pixel(image,240,150,0)<50,"distinct blue border sampler");
    check(pixel(image,376,150,1)>150 && pixel(image,376,150,2)<50,"repeat after border");
    auto& binding=frame.draws.back().bindings.front();
    frame.images["paint"]=std::make_shared<Image>(Image{2,1,{0,255,0,255,255,0,0,255}});
    binding.clamp=true;
    device.render(frame);
    check(pixel(device.capture(),376,150,0)>150,"edge clamp after shared border texture");
    binding.border=RGBA{0,0,255,255};
    device.render(frame);
    image=device.capture();
    check(pixel(image,376,150,2)>150 && pixel(image,376,150,0)<50,"explicit border beats clamp");
    check(pixel(image,20,32,1)>130 && pixel(image,20,32,2)<50,"UI uses image's own sampler");
    frame.environment.zenith={};
    frame.environment.horizon={};
    for (auto a : std::array<std::uint8_t,2>{128,129}) {
        binding.border=RGBA{0,0,255,a};
        device.render(frame);
        check((pixel(device.capture(),376,150,2)>150)==(a>128),"border alpha and explicit mask");
    }

    // Oblique camera sees the floor under an overhead card. The sun is
    // directly above it, so only the shadow pass can darken this pixel.
    frame.draws.clear();
    frame.ui.items.clear();
    frame.environment.shadows=true;
    frame.environment.ambient={.05f,.05f,.05f};
    frame.environment.light={.9f,.9f,.9f};
    frame.environment.sun={0,1,0};
    frame.camera.position={0,2,0};
    frame.camera.forward=normalized({0,-2,4});
    auto horizontal=[](float extent,float y) {
        auto mesh=rectangle("");
        mesh->materials[0].double_sided=true;
        for (auto& v : mesh->vertices) {
            v.position={v.position.x*extent,y,4-v.position.y*extent};
            v.normal={0,1,0};
        }
        return mesh;
    };
    frame.draws.emplace_back().mesh=horizontal(3,0);
    frame.draws.back().casts_shadow=false;
    auto caster=horizontal(.9f,1);
    caster->materials[0].alpha_test=true;
    caster->materials[0].texture="paint";
    frame.draws.emplace_back().mesh=caster;
    auto& shade=frame.draws.back().bindings.emplace_back();
    shade.transparency="alpha";
    shade.u_offset=-2;
    shade.border=RGBA{255,255,255,0};
    device.render(frame);
    const int clear=pixel(device.capture(),240,150,0);
    shade.border=RGBA{255,255,255,255};
    device.render(frame);
    check(clear>pixel(device.capture(),240,150,0)+75,"border alpha matches shadow pass");

    // The centre of the floor is at (0,0,4) with local X and Z both 1.
    // The recovered 3-by-3 projection therefore addresses column 12, row 20.
    frame.draws.resize(1);
    auto& ground=frame.draws.front();
    ground.ground=true;
    ground.ground_light=std::make_shared<GroundLight>("baked",Point3{-1,0,3},8.f);
    auto baked=std::make_shared<Image>();
    baked->width=baked->height=32;
    for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
        const bool lit=std::abs(x-12)<2 && std::abs(y-20)<2;
        baked->rgba.insert(baked->rgba.end(),{std::uint8_t(lit?0:255),std::uint8_t(lit?255:0),0,255});
    }
    frame.images["baked"]=baked;
    frame.environment.ambient={};
    frame.environment.overhead={};
    frame.environment.shadows=false;
    frame.environment.light={};
    frame.environment.sun={0,-1,0};
    frame.environment.fog_density=0;
    frame.lights={{{0,2,4},{1,0,0},12,true}};
    device.render(frame);
    image=device.capture();
    check(pixel(image,240,150,1)>215 && pixel(image,240,150,0)<20,"ground-map alignment and no duplicate lamp");
    frame.lights.push_back({{0,2,4},{0,0,1},12,false});
    device.render(frame);
    check(pixel(device.capture(),240,150,2)>170,"vehicle light still affects baked ground");
    frame.lights.clear();
    ground.receives_map_light=false;
    device.render(frame);
    check(pixel(device.capture(),240,150,1)<20,"maplight opt out");
    ground.receives_map_light=true;
    frame.environment.sun={0,1,0};
    device.render(frame);
    check(pixel(device.capture(),240,150,1)<20,"ground-map daylight suppression");
}

void resources(SDL_Window* window) {
    diligent::Context gpu(window,false);
    texture_buffers(gpu);
    {
        diligent::Images textures(gpu,[](const auto&){return solid(90,120,160);});
        Frame empty;
        auto& color_texture=textures.get(empty,"same",false);
        auto& linear_texture=textures.get(empty,"same",true);
        check(color_texture.image.RawPtr()!=linear_texture.image.RawPtr() && textures.size()==2 &&
              color_texture.image->GetDesc().Format==Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB &&
              linear_texture.image->GetDesc().Format==Diligent::TEX_FORMAT_RGBA8_UNORM,
              "color and linear textures remain independent");
        check(textures.get(empty,"same",false).image.RawPtr()==color_texture.image.RawPtr() &&
              textures.get(empty,"same",true).image.RawPtr()==linear_texture.image.RawPtr(),
              "both formats reuse their own upload");
        textures.set_mipmaps(false);
        check(!textures.mipmaps,"mipmap switch applies to both texture maps");
        textures.clear();
        check(textures.size()==0,"clear both texture formats");
    }
    {
        int loads=0;
        diligent::Images textures(gpu,[&](const auto&) {++loads;return solid(90,120,160);},8);
        Frame f;
        textures.get(f,"a");
        textures.get(f,"a",true);
        check(loads==1,"color spaces share decoded file pixels");
        textures.get(f,"b");
        textures.frame=359;
        textures.sweep();
        check(textures.size()==0,"GPU eviction keeps its original lifetime");
        textures.get(f,"a");
        check(loads==2,"GPU eviction reuses cached CPU pixels");
        textures.get(f,"c");
        textures.get(f,"b");
        check(loads==4,"decoded pixel budget evicts the least recently used file");
        textures.clear();
        textures.get(f,"b");
        check(loads==5,"scene reset clears decoded file pixels");
    }
    {
        std::atomic_int loads=0;
        std::mutex decoder_mutex;
        std::set<std::thread::id> decoder_threads;
        diligent::Images textures(gpu,[&](const auto& path) -> std::shared_ptr<const Image> {
            ++loads;
            {
                std::lock_guard guard(decoder_mutex);
                decoder_threads.insert(std::this_thread::get_id());
            }
            if (path=="missing")
                return {};
            return solid(90,120,160);
        });
        textures.parallel_loading=true;
        Frame f;
        f.width=480; f.height=300;
        f.environment.shadows=false;
        for (int i=0;i<12;++i)
            f.draws.emplace_back().mesh=rectangle("texture"+std::to_string(i));
        f.draws.emplace_back().mesh=rectangle("missing");
        f.draws.emplace_back().mesh=rectangle("generated");
        f.images["generated"]=solid(0,0,0);
        f.draws.emplace_back().mesh=f.draws.front().mesh;
        auto& binding=f.draws.back().bindings.emplace_back();
        binding.coverage_mask="texture0";
        Planner planner;
        textures.prefetch(f,planner.prepare(f));
        check(loads==13 && textures.size()==14 && textures.errors==1,
              "parallel decode deduplicates paths by color space and retains missing status");
        check(!decoder_threads.empty() && decoder_threads.size()<=4,
              "cold texture batches reuse a bounded number of workers");
        check(textures.get(f,"texture0").image.RawPtr()!=textures.get(f,"texture0",true).image.RawPtr() &&
              textures.get(f,"missing").image.RawPtr()==textures.white.image.RawPtr() && loads==13,
              "prefetched textures are reused without further loader calls");
        textures.get(f,"generated");
        check(loads==13,"generated image bypasses parallel decoder");
        for (int i=0;i<12;++i)
            textures.cache.erase("texture"+std::to_string(i));
        textures.linear_cache.erase("texture0");
        ++f.scenery_revision;
        textures.prefetch(f,planner.prepare(f));
        check(loads==13 && textures.size()==15,
              "prefetch restores evicted GPU textures using cached CPU pixels");
        for (int i=0;i<8;++i)
            f.draws.emplace_back().mesh=rectangle("streamed"+std::to_string(i));
        ++f.scenery_revision;
        textures.prefetch(f,planner.prepare(f));
        check(loads==21 && textures.size()==23,
              "new streamed region triggers cold decoding before submission");
    }
}
}
int main(int argc,char** argv) try {
    struct SDLStart {
        SDLStart() { if(!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError()); }
        ~SDLStart(){SDL_Quit();}
    } sdl;
    const auto backend=desktop_backend();
    const bool visible=argc>1 && std::string_view(argv[1])=="--window";
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("Test",480,300,backend.window_flags|(visible?0:SDL_WINDOW_HIDDEN)),SDL_DestroyWindow);
    check(!!window,SDL_GetError());
    resources(window.get());
    int loads=0;
    auto dev=backend.open(window.get(),[&](const auto&){++loads;return solid(235,40,37);},false);
    std::cout<<backend.name<<' '<<dev->adapter()<<'\n';
    bool rejected=false;
    try { dev->capture(); }
    catch(const std::logic_error&) { rejected=true; }
    check(rejected,"capture before rendering is rejected");
    Frame f;
    f.width=480;f.height=300;
    f.camera.aspect=1.6f;
    f.environment=Environment::outdoor(43200,.35f,0);
    f.images["generated"]=solid(30,230,120);
    f.draws.emplace_back().mesh=rectangle("generated");
    f.draws.emplace_back().mesh=rectangle("authored");
    f.draws.back().world=Mat4::translation({1,0,1});
    f.draws.push_back(f.draws.at(0));
    f.draws.back().world=Mat4::translation({0,0,-30});
    f.ui.box(10,10,260,44,rgb(0x102334),10);
    f.ui.text(25,15,21,"Native test • Straße");
    f.ui.line(14,75,110,75,rgb(0xe6bf6a),5);
    f.ui.picture(385,25,44,44,"generated");
    f.ui.triangle({290,0,10},{350,0,10},{290,0,70},rgb(0xff00ff));
    f.ui.box(440,10,38,70,rgb(0));
    f.ui.text(439,35,18,"123",rgb(0xffffff),40,Overlay::Align::Center,1.5707963f);
    auto stats=dev->render(f);
    check(stats.visible==2 && stats.calls==2 && stats.triangles==4 && stats.culled==1,"frustum counts");
    check(stats.resident_meshes==2 && stats.textures==2 && stats.missing_textures==0,"resource counts");
    const auto first=dev->capture();
    check(first.width==480 && first.height==300,"readback resolution");
    check(pixel(first,240,150,1)>130 && pixel(first,240,150,0)<65,"near opaque occludes far");
    check(pixel(first,330,150,0)>130 && pixel(first,330,150,1)<90,"far visible at right");
    check(pixel(first,400,40,1)>190 && pixel(first,400,40,0)<50,"overlay image origin");
    check(pixel(first,20,75,0)>190 && pixel(first,20,75,2)<140,"overlay line");
    check(pixel(first,300,20,0)>220 && pixel(first,300,20,2)>220 &&
          pixel(first,300,20,1)<30,"filled overlay triangle");
    int min_x=480,max_x=0,min_y=300,max_y=0;
    for(int y=10;y<80;++y) for(int x=440;x<478;++x)
        if(pixel(first,x,y,0)>180) {
            min_x=std::min(min_x,x);max_x=std::max(max_x,x);
            min_y=std::min(min_y,y);max_y=std::max(max_y,y);
        }
    check(max_y-min_y>max_x-min_x && max_y>min_y,"rotated overlay text");
    dev->render_frozen(f,false);
    check(dev->capture().rgba==first.rgba,"frozen background matches ordinary frame");
    dev->present();
    const auto original_ui=f.ui;
    f.ui.items.clear();
    f.ui.box(8,8,90,40,rgb(0xf78a24));
    dev->render_frozen(f,true);
    const auto cached=dev->capture();
    dev->render(f);
    check(dev->capture().rgba==cached.rgba,"cached background redraw matches fresh rendering");
    check(cached.rgba!=first.rgba,"cached background redraw updates UI");
    f.ui=original_ui;
    if(argc>1 && !visible) write_png(argv[1],first);
    dev->present();
    f.images["generated"]=solid(36,45,250);
    f.environment.shadows=false;
    dev->render(f);
    check(pixel(dev->capture(),240,150,2)>160,"texture invalidation");
    check(loads==1,"image reuse");
    dev->reset_cache();
    dev->render(f);
    check(loads==2,"reset re-uploads assets");
    auto glass=rectangle("generated");
    glass->materials.front().blend=true;
    f.draws.front().mesh=glass;
    f.draws.front().bindings.emplace_back().transparency="mask";
    auto color=solid(30,224,24);
    color->rgba[3]=0;
    f.images["generated"]=color;
    f.images["mask"]=solid(0,0,0);
    dev->render(f);
    check(pixel(dev->capture(),240,150,1)>140,"transparency map replaces paint alpha");
    // An explicit mask overrides the transparent albedo. Compare to
    // the original byte reference with GREATER (equality must fail).
    auto cut=rectangle("generated");
    cut->materials.front().alpha_test=true;
    f.draws.front().mesh=cut;
    f.environment.shadows=true;
    for(auto value:{127,128,129,255}) {
        auto mask=solid(0,0,0);
        mask->rgba[3]=static_cast<std::uint8_t>(value);
        f.images["mask"]=mask;
        dev->render(f);
        check((pixel(dev->capture(),240,150,1)>130)==(value>128),"alpha-test boundary");
    }
    // A single-tile mask with one completely painted edge. Extension
    // past a boundary must never pull coverage from the opposite edge.
    f.draws.front().bindings.front().coverage_mask="coverage";
    f.images["coverage"]=std::make_shared<Image>(Image{2,1,{0,0,0,255,0,0,0,0}});
    for(float u:{-.25f,1.25f}) {
        auto border=rectangle("generated");
        border->materials.front().alpha_test=true;
        for(auto& v:border->vertices) v.u=u;
        f.draws.front().mesh=border;
        dev->render(f);
        check((pixel(dev->capture(),240,150,1)>130)==(u<0),"tile coverage wrap");
    }
    f.draws.front().bindings.front().coverage_mask.clear();
    f.environment.shadows=false;
    f.draws.front().mesh=glass;
    cut.reset();
    f.particles={{{0,0,2},{1,0,0},.55f,.88f},{{0,0,3},{0,0,1},.55f,1}};
    dev->render(f);
    auto mist=dev->capture();
    check(pixel(mist,240,150,0)>200 && pixel(mist,240,150,2)<58,"alpha particle sorting");
    check(pixel(mist,300,150,1)>80,"particle edge falloff");
    f.particles.clear();
    glass.reset();
    f.draws.clear();f.ui.items.clear();
    check(dev->render(f).resident_meshes==0,"expired geometry released");
    // No installation needed. Use a solid plate for each panorama and
    // move one star in and out of the camera's optical axis.
    Frame sky;
    sky.width=480;sky.height=300;sky.camera.aspect=1.6f;
    sky.camera.forward=normalized({0,.6f,1});
    auto& env=sky.environment;
    env.sun={0,-1,0};env.light={};env.cloud=0;
    env.zenith={};env.horizon={};
    env.sky_base="base";env.sky_overlay="over";
    sky.images["base"]=solid(255,0,0);
    sky.images["over"]=solid(0,0,255);
    env.sky_blend=.5f;
    dev->render(sky);
    const auto blended=dev->capture();
    check(pixel(blended,240,150,0)>120 && pixel(blended,240,150,2)>120 &&
          pixel(blended,240,150,1)==0,"sky texture blend");
    env.sky_base.clear();env.sky_overlay.clear();
    env.starlight=1;
    env.stars=std::make_shared<StarCatalog>(1,Star{sky.camera.forward,{0,1,0},2});
    dev->render(sky);
    auto star=dev->capture();
    check(pixel(star,240,150,1)>105 && pixel(star,240,150,3)==255,"catalogue projection");
    env.cloud=1;
    env.cloud_texture="cloud";
    sky.images["cloud"]=solid(255,255,255);
    dev->render(sky);
    check(pixel(dev->capture(),240,150,1)<15,"opaque cloud transmits stars");
    auto opening=solid(255,255,255);
    opening->rgba[3]=0;
    sky.images["cloud"]=opening;
    dev->render(sky);
    check(pixel(dev->capture(),240,150,1)>105,"scattered cloud opening");
    env.overcast_texture=true;
    dev->render(sky);
    check(pixel(dev->capture(),240,150,1)<15,"overcast cloud respects alpha hole");
    env.cloud_texture.clear();
    env.cloud=0;
    env.equator_to_world=Mat4::rotation({0,1,0},1.f);
    dev->render(sky);
    check(pixel(dev->capture(),240,150,1)==0,"sidereal rotation");
    env.moon_to_world=Mat4::rotation({1,0,0},std::numbers::pi_v<float>-std::atan(.6f));
    env.moon=env.moon_to_world.vector({0,0,-1});
    env.sun=-env.moon;
    dev->render(sky);
    check(pixel(dev->capture(),240,150,1)>220,"full moon");
    env.sun=env.moon;
    dev->render(sky);
    check(pixel(dev->capture(),240,150,1)<40,"new moon");
    auto floor=rectangle("");
    floor->materials[0].double_sided=true;
    for(auto& v:floor->vertices) {
        v.position={v.position.x*3,0,4-v.position.y*3};
        v.normal={0,1,0};
    }
    sky.camera.position={0,2,0};
    sky.camera.forward=normalized({0,-2,4});
    env.ambient={.75f,.75f,.75f};
    sky.draws.emplace_back().mesh=floor;
    sky.contacts.push_back({{0,0,4},{0,0,1},1,2,.85f});
    dev->render(sky);
    check(pixel(dev->capture(),240,150,0)>210,"non-receiving ground");
    sky.draws.back().ground=true;
    dev->render(sky);
    const auto shadowed=dev->capture();
    check(pixel(shadowed,240,150,0)<120 && pixel(shadowed,368,150,0)>210,"contact shadow footprint");
    sky.contacts[0].position.y=3;
    dev->render(sky);
    check(pixel(dev->capture(),240,150,0)>210,"contact excludes bridge deck");
    night_lighting(*dev);
    terrain_layers(*dev);
    precipitation_sprite(*dev);
    close_depth_at_distance(*dev);
    material_lamps(*dev);
    map_priorities(*dev);
    order_at_distance(*dev);
    reflections(*dev);
    live_mipmaps(*dev);
    addressing(*dev);
    repeated_scenery(*dev);
    dense_packets(*dev);
    dev->present();

    // Exercise a non-aligned row pitch, frozen background invalidation on
    // resize, and query reuse across submissions.
    auto timer=dev->timer();
    for(int width:{391,513,480}) {
        if(visible) {
            check(SDL_SetWindowSize(window.get(),width,300),SDL_GetError());
            check(SDL_SyncWindow(window.get()),SDL_GetError());
        }
        Frame resized;
        resized.width=width; resized.height=300;
        resized.environment.sky_enabled=false;
        resized.environment.shadows=false;
        resized.ui.box(0,0,width,150,rgb(0xe81226));
        resized.ui.box(0,150,width,150,rgb(0x1234ef));
        if(timer) timer->begin();
        dev->render_frozen(resized,true);
        if(timer) timer->end();
        const auto pixels=dev->capture();
        check(pixels.width==width && pixels.height==300,"capture follows viewport size");
        check(pixel(pixels,width-1,0,0)==0xe8 && pixel(pixels,width-1,299,2)==0xef,
              "capture respects row pitch, orientation and channel order");
        dev->present();
        check(dev->wait_idle(),"device completion available");
        if(timer) {
            check(timer->ready(),"frame duration ready after completed submission");
            const auto elapsed=timer->elapsed_ns();
            check(timer->ready() && timer->elapsed_ns()==elapsed,
                  "reading a duration preserves it until the next interval");
        }
    }
    std::cout<<"Diligent rendering test passed\n";
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
