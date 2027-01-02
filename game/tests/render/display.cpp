#include "render/backend.hpp"
#include "render/capture.hpp"
#include "render/diligent/resources.hpp"

#include <SDL3/SDL.h>
#include <atomic>
#include <chrono>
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

void wide_panini(Device &device) {
    Frame f;
    f.width=960; f.height=300; f.camera.aspect=3.2f;
    f.environment=Environment::outdoor(43200,.35f,0);
    f.environment.sky_enabled=false;
    f.environment.shadows=false;
    f.images["panini-marker"]=solid(30,230,40);
    auto marker=rectangle("panini-marker");
    constexpr float x=.65f,y=.35f,z=4.f;
    const float vertical=std::tan(f.camera.vertical_fov*std::numbers::pi_v<float>/360);
    for(auto &v:marker->vertices) {
        v.position.x=v.position.x*.12f+x*z*vertical*f.camera.aspect;
        v.position.y=v.position.y*.12f+y*z*vertical;
    }
    f.draws.emplace_back().mesh=marker;
    f.ui.box(10,10,30,25,rgb(0xff00ff));
    const auto screen=[&](std::array<float,2> ndc) {
        return std::pair{static_cast<int>((ndc[0]+1)*.5f*static_cast<float>(f.width)),
                         static_cast<int>((1-ndc[1])*.5f*static_cast<float>(f.height))};
    };
    const auto [vanilla_x,vanilla_y]=screen({x,y});
    device.render(f);
    const auto vanilla=device.capture();
    check(pixel(vanilla,vanilla_x,vanilla_y,1)>130,"wide rectilinear marker");
    f.effects.panini=1;
    const auto [warped_x,warped_y]=screen(PaniniProjection(f.camera,1).project(x,y));
    device.render(f);
    const auto warped=device.capture();
    check(warped_x>vanilla_x+20 && warped_y<vanilla_y &&
          pixel(warped,warped_x,warped_y,1)>130 &&
          pixel(warped,vanilla_x,vanilla_y,1)<100 &&
          pixel(warped,20,20,0)==255 && pixel(warped,20,20,2)==255,
          "wide Panini marker matches CPU projection and native UI stays fixed");
    f.effects.panini_squeeze=1;
    device.render(f);
    const auto squeezed=device.capture();
    check(pixel(squeezed,warped_x,vanilla_y,1)>130 &&
          pixel(squeezed,20,20,2)==255,
          "full Panini vertical squeeze preserves dashboard framing");
    f.effects.panini=0;
    device.render(f);
    check(device.capture().rgba==vanilla.rgba,"wide Panini restores original pixels");
}

void temporal_motion(Device &device) {
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.environment.sky_enabled=false; f.environment.shadows=false;
    f.motion_vectors=true;
    auto &draw=f.draws.emplace_back(); draw.mesh=rectangle("");
    draw.source={Layer::Cars,123};
    device.render(f);
    auto first=device.capture();
    check(pixel(first,240,150,0)<80,"first motion frame has no history");
    device.render(f);
    auto stationary=device.capture();
    check(std::abs(int(pixel(stationary,240,150,0))-128)<=1 &&
          std::abs(int(pixel(stationary,240,150,1))-128)<=1,"stationary geometry produces zero motion");
    draw.world=Mat4::translation({.3f,.1f,0});
    device.render(f);
    auto moving=device.capture();
    check(pixel(moving,240,150,0)<100 && pixel(moving,240,150,1)>133,"moving object produces signed pixel displacement");
    f.camera.position.x=.3f;
    device.render(f);
    auto camera=device.capture();
    check(pixel(camera,240,150,0)>155,"camera motion has the opposite displacement");
    draw.source.id=124;
    device.render(f);
    check(pixel(device.capture(),240,150,0)<80,"new actor does not borrow previous pose");
    draw.source={Layer::Pedestrians,125};
    draw.world=Mat4{}; f.camera.position={};
    draw.mesh=rectangle("");
    device.render(f);
    auto deformed=std::make_shared<Mesh>(*draw.mesh);
    for(auto &vertex:deformed->vertices) vertex.position.x+=.3f;
    draw.mesh=deformed;
    device.render(f);
    check(pixel(device.capture(),240,150,0)<100 && pixel(device.capture(),240,150,2)>100,"deformed actor supplies previous vertex positions");
    f.width=500; f.camera.aspect=500.f/300.f;
    device.render(f);
    check(pixel(device.capture(),250,150,0)<80,"resize invalidates temporal history");
    f.motion_vectors=false;
    f.width=640; f.height=480; f.camera.aspect=640.f/480.f;
    f.render_scale=67;
    f.ui.box(8,8,30,30,rgb(0xff00ff));
    for (int upscaler=0;upscaler<=3;++upscaler) {
        f.temporal_upscaler=upscaler;
        device.render(f);
        auto frame=device.capture();
        check(pixel(frame,12,12,0)==255 && pixel(frame,12,12,1)==0 && pixel(frame,12,12,2)==255,"temporal resolve and fallback preserve native UI pixels");
    }
    device.reset_cache();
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

void texture_tables(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={};
    f.environment.fog_density=0;
    // More distinct SRVs than one indexed image array can contain.
    for(int i=0;i<540;++i) {
        auto path=":palette/"+std::to_string(i);
        auto& d=f.draws.emplace_back();
        d.mesh=rectangle(path);
        const bool first=i==0, last=i==539;
        f.images[path]=first?solid(255,0,0):last?solid(0,255,0):solid(0,0,255);
        if(first || last)
            d.world=Mat4::translation({first?-1.3f:1.3f,0,0});
        else
            d.world=Mat4::scale({.01f,.01f,1});
    }
    check(device.render(f).calls==540,"image table boundary keeps every packet");
    const auto image=device.capture();
    check(pixel(image,160,150,0)==255 && pixel(image,320,150,1)==255 &&
          pixel(image,240,150,2)==255,"first, middle and final indexed image slots");
    device.present();
    f.images[":palette/539"]=solid(255,0,255);
    device.render(f);
    check(pixel(device.capture(),320,150,2)==255,"new owner after descriptor rollover");
    device.present();
}

void occlusion_parity(Device& device) {
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={}; f.environment.fog_density=0;
    const auto mesh=rectangle({});
    for(int i=0;i<2;++i) {
        auto& d=f.draws.emplace_back();
        d.mesh=mesh;
        d.source.layer=Layer::Scenery;
        d.stage=RenderStage::Scenery1;
        d.world=i==0?Mat4::scale({3,3,1}):Mat4::translation({0,0,14});
        d.tint=i==0?Point3{0,1,0}:Point3{1,0,0};
    }
    auto publish=[&] {
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),2);
    };
    auto compare=[&](std::size_t calls) {
        f.static_occlusion=false;
        device.render(f);
        auto ref=device.capture();
        device.present();
        f.static_occlusion=true;
        const auto stats=device.render(f);
        check(stats.calls==calls && device.capture().rgba==ref.rgba,
              "coarse visibility agrees with the depth buffer");
        device.present();
    };
    publish();
    compare(1);
    f.camera.position.x=.25f;
    compare(1);
    f.camera.position.x=4;
    compare(2);
    f.camera.position.x=0;
    f.draws[0].world=Mat4::scale({-3,3,1});
    publish();
    compare(2);
    f.draws[0].overrides=mesh->materials;
    f.draws[0].overrides[0].double_sided=true;
    publish();
    compare(1);
    f.draws[0].overrides[0].diffuse[3]=.3f;
    publish();
    compare(2);
    device.reset_cache();
}

void retained_materials(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={};
    f.environment.fog_density=0;
    auto& draw=f.draws.emplace_back();
    draw.mesh=rectangle("road-panel");
    auto publish=[&] {
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    };
    publish();
    device.render(f);
    const auto original=device.capture();
    device.present();
    f.camera.position.x=1.2f;
    f.mipmaps=false;
    device.render(f);
    const auto moved=device.capture();
    device.present();
    auto copy=f;
    device.render(copy);
    check(moved.rgba!=original.rgba && device.capture().rgba==moved.rgba,
          "retained surfaces update camera-relative transforms and sampler views");
    device.present();
    f.camera.position.x=0;
    device.render(f);
    device.present();
    draw.tint={0,0,0};
    publish();
    device.render(f);
    check(pixel(device.capture(),240,150,0)==0,"new prefix at the same address updates tint");
    device.present();
    draw.tint={1,1,1};
    publish();
    device.render(f);
    device.present();
    f.images["road-panel"]=solid(0,255,0);
    device.render(f);
    check(pixel(device.capture(),240,150,1)==255,"generated replacement bypasses retained file");
    device.present();
    device.reset_cache();
}

void retained_layers(Device& device) {
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient=f.environment.light={};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.fog_density=0;
    f.draws.reserve(3);
    auto panel=rectangle("wall");
    for(int side:{-1,1}) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=panel;
        draw.world=Mat4::translation({1.3f*static_cast<float>(side),0,0});
        draw.stage=RenderStage::Scenery1;
        auto& b=draw.bindings.emplace_back();
        b.night_map=side<0?"window-light":":sign";
        b.night_active=side>0;
        draw.freeze_materials();
    }
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),2);
    f.images[":early"]=solid(255,0,255);
    auto marker=rectangle(":early");
    const auto sample=[&](bool lit,bool green,bool extra) {
        f.environment.light_curves->switch_brightness=lit?0.f:1.f;
        f.images[":sign"]=green?solid(0,255,0):solid(0,0,255);
        if(extra) {
            auto& d=f.draws.emplace_back();
            d.stage=RenderStage::Terrain;
            d.mesh=marker;
            d.world=Mat4::scale({.02f,.02f,1});
        }
        device.render(f);
        const auto view=device.capture();
        check(pixel(view,160,150,0)==(lit?255:0) &&
              pixel(view,160,150,1)==0 && pixel(view,160,150,2)==0,
              "retained night map follows light changes and current table slots");
        check(pixel(view,320,150,green?1:2)==255 && pixel(view,320,150,green?2:1)==0,
              "changing sign map owner is visible inside a retained prefix");
        device.present();
        if(extra) f.draws.pop_back();
    };
    sample(false,false,false);
    sample(true,true,false);
    sample(true,false,true);
    sample(false,true,true);
    sample(true,true,false);
    f.mipmaps=false;
    sample(true,false,true);
    device.reset_cache();
}

// Exercise repeated indirect arguments, then change texture indices, visible
// sections and instance runs while the scene prefix itself stays immutable.
void retained_commands(Device& device) {
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={}; f.environment.fog_density=0;
    f.environment.light_curves->switch_brightness=1;
    f.draws.reserve(194);
    const auto panel=rectangle("repeated-panel");
    const auto stripes=rectangle("file-stripes");
    auto joined=rectangle("repeated-edges");
    joined->parts={{0,3,0},{3,3,0}};
    for(int i=0;i<192;++i) {
        auto& d=f.draws.emplace_back();
        d.mesh=i%7==3 ? joined : (i%4==2 ? stripes : panel);
        d.source.layer=Layer::Scenery;
        d.stage=RenderStage::Scenery1;
        d.world=Mat4::translation({(float(i%16)-7.5f)*.36f,(float(i/16)-5.5f)*.28f,0})
                *Mat4::scale({.17f,.13f,1});
        d.tint={.25f+.25f*float(i%4),1,1};
        if(i==54 || i==0)
            d.bindings.emplace_back().night_map="repeated-window";
    }
    const auto count=f.draws.size();
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),count);
    auto render=[&](const Frame& frame) {
        device.render(frame);
        auto pixels=device.capture().rgba;
        device.present();
        return pixels;
    };
    auto reference=f;
    reference.static_prefix.reset();
    const auto original=render(reference);
    // The sphere intersects the frustum at both positions. The box moves
    // from fully clipped to visible without changing the command bytes.
    Frame edge=f;
    edge.draws.resize(1);
    edge.draws.front().bindings.clear();
    const float right=4.f*edge.camera.aspect*
        std::tan(edge.camera.vertical_fov*std::numbers::pi_v<float>/360.f);
    edge.draws.front().world=Mat4::translation({right+1.05f,0,0});
    edge.static_prefix=std::make_shared<const Frame::StaticPrefix>(&edge,edge.draws.data(),1);
    edge.persistent_commands=edge.gpu_commands=true;
    const auto hidden=render(edge);
    edge.camera.position.x=.3f;
    const auto visible=render(edge);
    check(visible!=hidden && render(edge)==visible,"compute visibility follows camera motion");
    edge.gpu_commands=false;
    check(render(edge)==visible,"CPU arguments restore the same visible edge");
    edge.camera.position.x=0;
    check(render(edge)==hidden,"CPU and compute agree on clipped edge");
    for(unsigned flags=0;flags<8;++flags) {
        f.persistent_commands=(flags&1)!=0;
        f.ordered_instances=(flags&2)!=0;
        f.gpu_commands=(flags&4)!=0;
        check(render(f)==original && render(f)==original,
              "ordered map submission preserves cold and repeated pixels");
    }
    for(int i=0;i<4;++i)
        check(render(f)==original,"repeated scenery retains each index range and tint");
    f.environment.light_curves->switch_brightness=0;
    const auto night=render(f);
    check(night!=original && night==render(f),"a single light changes inside a repeated run");
    f.environment.light_curves->switch_brightness=1;
    check(render(f)==original && render(f)==original,"daytime packet order returns after a light change");
    auto& marker=f.draws.emplace_back();
    marker.mesh=rectangle(":ahead");
    marker.stage=RenderStage::Terrain;
    marker.world=Mat4::translation({0,0,10});
    f.images[":ahead"]=solid(0,255,0);
    const auto shifted=render(f);
    check(shifted!=original && shifted==render(f),"dynamic predecessor of repeated draws");
    // Give a later panel's texture an earlier slot in the same table.
    // This permutation cannot be reproduced with one constant offset.
    auto& earlier=f.draws.emplace_back();
    earlier.mesh=stripes;
    earlier.stage=RenderStage::Terrain;
    earlier.world=Mat4::translation({1,0,9});
    auto permuted=f;
    permuted.static_prefix.reset();
    const auto reordered=render(f);
    check(reordered==render(f) && reordered==render(permuted),
          "reused scenery remaps each image after a dynamic texture permutation");
    f.draws.pop_back();
    check(render(f)==shifted,"reused scenery restores the previous image table");
    reference=f;
    reference.static_prefix.reset();
    f.camera.position.x=1.75f;
    f.batch_opaque_scenery=true;
    const auto clipped=render(f);
    check(clipped!=shifted && clipped==render(f),"altered visible sections remain repeatable");
    check(shifted==render(reference),"new descriptor indices precede retained scenery");
    reference.camera=f.camera;
    reference.batch_opaque_scenery=true;
    check(clipped==render(reference),"retained arguments agree with independent clipped draws");
    reference.draws.resize(count);
    reference.camera.position.x=0;
    reference.batch_opaque_scenery=false;
    reference.environment.light_curves->switch_brightness=0;
    check(night==render(reference),"night selection agrees with the independent draw list");
    device.reset_cache();
}

void retained_growth(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={};
    f.environment.fog_density=0;
    f.draws.reserve(3);
    const auto panel=rectangle("cached-panel");
    // The same material beyond the first 64 slots on two separate draws
    // must still use different transforms, tints and retained entries.
    panel->materials.resize(321);
    panel->materials.back()=panel->materials.front();
    panel->parts.front().material=320;
    // Leave a large older allocation before the retained range. The
    // vertices beyond the first quad exercise storage without fill cost.
    auto retired=rectangle({});
    retired->vertices.resize((32u<<20)/sizeof(Vertex));
    f.draws.emplace_back().mesh=retired;
    device.render(f);
    device.present();
    f.draws.clear();
    constexpr Point3 origin{9765.5f,35.75f,-20000};
    f.camera.position=origin;
    for(int i:{-1,1}) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=panel;
        draw.source.layer=Layer::Scenery;
        draw.stage=RenderStage::Scenery1;
        draw.tint=i<0 ? Point3{1,1,1} : Point3{0,1,1};
        draw.world=Mat4::translation(origin+Point3{1.3f*static_cast<float>(i),0,0});
    }
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),2);
    device.render(f);
    const auto initial=device.capture();
    check(pixel(initial,160,150,0)>200 && pixel(initial,320,150,0)==0,
          "adjacent instances keep their own tint");
    device.present();

    // Insert a new image ahead of the retained draws in the texture
    // table and force the packet buffer to grow beyond its first page.
    f.images[":tiny"]=solid(0,255,0);
    auto tiny=rectangle(":tiny");
    for(auto& v:tiny->vertices) {
        v.position.x*=.02f;
        v.position.y*=.02f;
    }
    tiny->parts.assign(4096,{0,3,0});
    auto& extra=f.draws.emplace_back();
    extra.world=Mat4::translation(origin);
    extra.mesh=tiny;
    extra.stage=RenderStage::Terrain;
    f.camera.position.x+=.125f;
    check(device.render(f).calls==4098,"retained draws and dynamic range after growth");
    const auto grown=device.capture();
    check(pixel(grown,160,150,0)>200 && pixel(grown,320,150,0)==0,
          "retained record survives growth and changed albedo slot");
    device.present();
    f.draws.pop_back();
    f.camera.position=origin;
    device.render(f);
    check(device.capture().rgba==initial.rgba,"retained range after the dynamic suffix disappears");
    device.present();
    tiny.reset();
    check(device.render(f).resident_meshes==2 && device.capture().rgba==initial.rgba,
          "retiring only the small suffix retains both older mesh addresses");
    device.present();
    retired.reset();
    check(device.render(f).resident_meshes==1 && device.capture().rgba==initial.rgba,
          "live range is resolved again after retiring more than half the arena");
    device.present();
    auto independent=f;
    independent.static_prefix.reset();
    device.render(independent);
    check(device.capture().rgba==initial.rgba,"uncached and retained geometry at map distances");
    device.present();
    device.reset_cache();
}

void prepared_world(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light_curves=Environment::LightCurves{};
    f.environment.light={};
    f.environment.fog_density=0;
    const auto panel=rectangle(":frame");
    f.draws.resize(2400);
    for (auto& d:f.draws) {
        d.mesh=panel;
        d.world=Mat4::translation({0,0,-20});
    }
    f.draws.back().world=Mat4{};
    f.mirrors.push_back({":mirror/0",f.camera,64,64});
    f.mirror_settings={3,0,false};
    {
        const auto abandoned=device.prepare_world(f);
    }
    Image first;
    {
        const auto scheduled=device.prepare_world(f);
        f.images[":frame"]=solid(0,255,0);
        f.images[":minimap"]=solid(255,0,0);
        f.ui.picture(0,0,60,60,":minimap");
        const auto stats=device.render(f);
        check(stats.mirrors==1 && stats.visible==1,"cancelled planning must not consume a mirror refresh");
        first=device.capture();
        check(pixel(first,240,150,1)==255 && pixel(first,25,25,0)==255,
              "prepared world uses images and UI published after dispatch");
        device.present();
    }
    device.render(f);
    check(device.capture().rgba==first.rgba,"parallel preparation and serial render agree");
    device.present();
    bool rejected=false;
    try {
        const auto scheduled=device.prepare_world(f);
        f.images[":mirror/0"]=solid(0,0,255);
        device.render(f);
    } catch (const std::invalid_argument&) {
        rejected=true;
    }
    check(rejected,"late UI changes cannot replace mirror targets");
    f.images.erase(":mirror/0");
    // A shadow consumer may be waiting for the first publication when
    // validation fails. It must also tolerate an abandoned preparation.
    f.environment.shadows=true;
    {
        const auto abandoned=device.prepare_world(f);
    }
    rejected=false;
    f.draws.back().mesh.reset();
    try {
        const auto scheduled=device.prepare_world(f);
        device.render(f);
    } catch (const std::invalid_argument&) {
        rejected=true;
    }
    check(rejected,"worker must propagate invalid world data");
    f.draws.back().mesh=panel;
    device.render(f);
    const auto shaded=device.capture();
    device.present();
    for(int i=0;i<5;++i) {
        const auto scheduled=device.prepare_world(f);
        device.render(f);
        check(device.capture().rgba==shaded.rgba,"early shadow submission matches serial preparation");
        device.present();
    }
    f.environment.shadows=false;
    {
        const auto scheduled=device.prepare_world(f);
        device.render(f);
        check(device.capture().rgba==first.rgba,"renderer recovers from a failed worker");
        device.present();
    }
    device.reset_cache();
}

void dense_overlay(Device& device) {
    Frame f;
    f.width=480;f.height=300;
    f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.ui.box(0,0,480,300,rgb(0));
    for(int row=0;row<4096;++row)
        f.ui.line(0,10,120,10,rgb(0xff0000),4);
    f.ui.line(0,10,40,10,rgb(0x0000ff,.5f),4);
    f.images["overlay-paint"]=solid(0,255,0);
    f.ui.picture(80,0,40,20,"overlay-paint");
    f.ui.triangle({80,0,0},{120,0,0},{80,0,20},rgb(0xff00ff));
    f.ui.box(40,0,40,20,rgb(0x00ffff));
    f.images["map"]=std::make_shared<Image>(Image{2,2,
        {255,0,0,255,0,255,0,255,0,0,255,255,91,157,211,255}});
    f.ui.tile(150,30,100,"map",{.5f,.5f,0,1});
    f.ui.tile(270,30,100,50,"map",{.5f,.5f,0,1});
    device.render(f);
    auto frame=device.capture();
    check(pixel(frame,20,10,0)>=126 && pixel(frame,20,10,0)<=129 &&
          pixel(frame,20,10,2)>=126 && pixel(frame,20,10,2)<=129,
          "ordered translucent line over a dense overlay");
    check(pixel(frame,85,5,0)==255 && pixel(frame,85,5,2)==255 &&
          pixel(frame,114,16,1)==255 && pixel(frame,114,16,0)==0,
          "triangle starts after image and preserves its diagonal");
    check(pixel(frame,60,10,0)==0 && pixel(frame,60,10,1)==255 &&
          pixel(frame,60,10,2)==255,"last overlay run has its own instance offset");
    check(pixel(frame,175,55,1)>245 && pixel(frame,175,105,0)>245 &&
          pixel(frame,225,105,2)>245 && std::abs(int(pixel(frame,225,55,0))-91)<5,
          "rotated map samples all quadrants in display space inside fixed bounds");
    for(int y=0;y<50;++y) for(int x=0;x<100;++x) for(int channel=0;channel<3;++channel)
        check(std::abs(int(pixel(frame,270+x,30+y,channel))-pixel(frame,150+x,55+y,channel))<=1,
              "wide minimap crops a rotated square without stretching roads");
    device.present();
    f.ui.items.clear();
    f.ui.box(0,0,480,300,rgb(0xffffff));
    device.render(f);
    check(pixel(device.capture(),20,10,1)==255,"small overlay resets large batch");
    device.present();
}

void indexed_overlay(Device& device) {
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.environment.sky_enabled=f.environment.shadows=false;
    f.ui.box(0,0,480,300,rgb(0));
    auto mesh=std::make_shared<OverlayMesh>();
    // Two overlapping ranges with different scissors and texture sources.
    for(float y:{0.f,200.f}) for(float x:{0.f,400.f})
        mesh->vertices.push_back({x,y,.5f,.5f,{255,255,255,255}});
    mesh->indices={0,1,2,1,2,3,0,1,2,1,2,3};
    mesh->batches={{0,6,50,20,150,66,{},solid(0,150,200)},
                   {6,6,100,40,200,110,"panel",{}}};
    f.images["panel"]=solid(255,0,0);
    f.ui.mesh=mesh;
    device.render(f);
    const auto frame=device.capture();
    check(pixel(frame,75,45,1)==150 && pixel(frame,75,45,2)==200 &&
          pixel(frame,125,50,0)==255 && pixel(frame,170,70,0)==255 &&
          pixel(frame,49,40,2)==0 && pixel(frame,75,66,2)==0 &&
          pixel(frame,200,80,0)==0 && pixel(frame,120,210,0)==0,
          "top-left UI scissors, raw atlas, image sampling and painter order");
    device.present();
    mesh->batches.resize(1);
    mesh->batches.front().atlas=solid(255,255,255);
    for(auto& v:mesh->vertices) v.rgba={255,0,0,128};
    f.ui.items.clear();
    device.render(f);
    const auto second=device.capture();
    check(std::abs(int(pixel(second,75,45,0))-128)<=1 && pixel(second,75,45,1)==0,
          "indexed UI without base overlay, atlas replacement and vertex alpha");
    device.present();
    f.ui.mesh.reset();
    f.ui.box(0,0,480,300,rgb(0xffffff));
    device.render(f);
    check(pixel(device.capture(),479,299,0)==255,"debug scissor cannot clip the next frame");
    device.present();
    device.reset_cache();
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

void object_size_fade_rendering(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.environment.sky_enabled=false;
    f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.light={};
    f.environment.fog_density=0;
    f.images["fade-panel"]=solid(255,0,0);
    auto& draw=f.draws.emplace_back();
    draw.mesh=rectangle("fade-panel");
    draw.source.layer=Layer::Scenery;
    draw.world=Mat4::translation({0,0,20});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    const auto count_red=[](const Image& image) {
        std::size_t count=0;
        for(std::size_t i=0;i<image.rgba.size();i+=4)
            if(image.rgba[i]>100 && image.rgba[i+1]<60) ++count;
        return count;
    };
    device.render(f);
    const auto full=device.capture();
    const auto count=count_red(full);
    check(count>200,"full scenery panel visible");
    Planner planner;
    planner.prepare(f);
    const auto b=planner.draw_bounds(0);
    const float ratio=2*b.radius/(b.center.z-b.radius);
    f.min_object_size=ratio/1.25f;
    f.persistent_commands=f.gpu_commands=true;
    check(device.render(f).triangles==2,"fading panel remains submitted");
    const auto half=device.capture();
    const auto covered=count_red(half);
    check(covered>count*4/10 && covered<count*6/10,"midpoint renders approximately half coverage");
    device.render(f);
    check(device.capture().rgba==half.rgba,"stable fade does not flicker between frames");
    f.min_object_size=ratio*1.1f;
    check(device.render(f).triangles==0 && count_red(device.capture())==0,"farther than cutoff panel disappears");
    f.min_object_size=0;
    device.render(f);
    check(device.capture().rgba==full.rgba,"restoring full coverage reuses original geometry exactly");
    f.static_prefix.reset();
    f.images["fade-behind"]=solid(0,0,255);
    auto& behind=f.draws.emplace_back();
    behind.mesh=rectangle("fade-behind");
    behind.source={Layer::Roads,999};
    behind.stage=RenderStage::Surface;
    behind.world=Mat4::translation({0,0,26})*Mat4::scale({2,2,1});
    f.min_object_size=ratio/1.25f;
    device.render(f);
    const auto colour=device.capture();
    f.motion_vectors=true;
    device.render(f);
    device.render(f);
    const auto motion=device.capture();
    for(int y=144;y<156;++y) for(int x=234;x<246;++x) {
        const bool foreground=pixel(colour,x,y,0)>100;
        check(foreground || pixel(colour,x,y,2)>100,"fade holes show the surface behind");
        check((pixel(motion,x,y,0)<80)==foreground,"colour and motion use identical coverage across row orientation");
    }
    device.reset_cache();
}

void scenery_lod_rendering(Device& device) {
    Frame f;
    f.width=480; f.height=300;
    f.environment.sky_enabled=false;
    f.environment.shadows=false;
    f.environment.ambient={1,1,1};
    f.environment.fog_density=0;
    f.images["lod-panel"]=solid(255,0,0);
    auto reduced=rectangle("lod-panel");
    auto full=rectangle("lod-panel");
    full->vertices.insert(full->vertices.end(),reduced->vertices.begin(),reduced->vertices.end());
    for(std::size_t i=0;i<4;++i) full->vertices[i].position.x+=2;
    full->indices={4,5,6,4,6,7,4,5,6,4,6,7};
    full->parts[0].index_count=12;
    auto& draw=f.draws.emplace_back();
    draw.mesh=full;
    draw.source.layer=Layer::Scenery;
    draw.world=Mat4::translation({0,0,100});
    draw.lods=std::make_shared<MeshLods>([reduced] {
        MeshLods::Levels levels{};
        levels[0]={reduced,0};
        return levels;
    });
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    check(device.render_frozen(f,false).triangles==4,"Vanilla submits original LOD indices");
    const auto vanilla=device.capture();
    check(pixel(vanilla,240,150,0)>100,"distant scenery panel visible");
    f.effects.scenery_lod=2;
    check(device.render_frozen(f,true).triangles==2 && device.capture().rgba==vanilla.rgba,
          "generated LOD uses its own geometry on frozen setting changes");
    f.effects.scenery_lod=0;
    check(device.render_frozen(f,true).triangles==4 && device.capture().rgba==vanilla.rgba,
          "disabling generated LOD restores the original retained geometry");
    f.persistent_commands=f.gpu_commands=true;
    f.effects.scenery_lod=2;
    check(device.render(f).triangles==2 && device.capture().rgba==vanilla.rgba,
          "resident and compute commands accept generated geometry");
    f.effects.scenery_lod=0;
    check(device.render(f).triangles==4 && device.capture().rgba==vanilla.rgba,
          "resident and compute commands restore original ranges");
    device.reset_cache();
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
    b={};
    f.environment.light_curves.reset();
    f.environment.ambient={};
    f.images["dial"]=solid(160,160,160);
    f.lights.push_back({{0,0,3},{4,4,4},10,false,{}});
    sample(255,255,255,"bright cab lamp illuminates ordinary trim");
    b.text_index=0;
    sample(160,160,160,"cab lamp cannot clip generated display ink");
    f.lights.clear();
    sample(126,126,126,"unlit display retains its backlight");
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
        // An opaque packet between two blended ones ignores the alpha in
        // its color texture, including when all three share a single call.
        f.draws.clear();
        add(Vehicles,"black-glass",distance+2,true);
        add(Vehicles,"red-glass",distance+1);
        add(Vehicles,"blue-glass",distance,true);
        for(auto& draw:f.draws) draw.model_origin=pose.point({0,0,distance});
        color=center();
        test(color[0]>95 && color[0]<145 && color[1]<5 && color[2]>95 && color[2]<145,
             "opaque material replaces the destination despite texture alpha");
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
void vehicle_gloss(Device& device) {
    Frame frame;
    frame.width=480;
    frame.height=300;
    frame.camera.aspect=1.6f;
    frame.environment.ambient={1,1,1};
    frame.environment.light={};
    frame.environment.shadows=false;
    frame.environment.fog_density=0;
    frame.images["paint"]=solid(255,0,0);
    frame.images["environment"]=solid(0,0,255);
    auto& draw=frame.draws.emplace_back();
    draw.mesh=rectangle("paint");
    auto& binding=draw.bindings.emplace_back();
    binding.environment="environment";
    binding.reflection=2;
    device.render(frame);
    const auto scenery=device.capture();
    draw.source.layer=Layer::Cars;
    device.render(frame);
    const auto car=device.capture();
    check(pixel(car,240,150,0)>pixel(scenery,240,150,0) &&
          pixel(car,240,150,2)<pixel(scenery,240,150,2),
          "vehicle gloss favours paint over environment");
}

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
    // Exercise a real reflected texture with the split caster and view
    // workers. Rotate the target colour even on skipped frames so a stale
    // or repeated submission cannot pass by matching an unchanging panel.
    frame.environment.shadows=true;
    frame.mirror_settings={2,0,false};
    frame.draws.resize(2400);
    for(std::size_t i=3;i<frame.draws.size();++i) {
        auto& d=frame.draws[i];
        d.mesh=normal;
        d.world=Mat4::translation({10000,0,0});
        d.casts_shadow=false;
    }
    const auto red=solid(255,0,0), blue=solid(0,0,255);
    std::array<Image,2> reference;
    for(std::size_t i=0;i<2;++i) {
        device.reset_cache();
        frame.images["right-panel"]=i ? blue : red;
        check(device.render(frame).mirrors==1,"serial reflected panel reference");
        reference[i]=device.capture();
        device.present();
    }
    check(reference[0].rgba!=reference[1].rgba,"reflected marker changes the primary image");
    device.reset_cache();
    for(unsigned i=0;i<8;++i) {
        const auto scheduled=device.prepare_world(frame);
        frame.images["right-panel"]=((i+1)/2)%2 ? blue : red;
        const auto stats=device.render(frame);
        check(stats.mirrors==(i%2 ? 0u : 1u) &&
              device.capture().rgba==reference[(i/2)%2].rgba,
              "warm mirror publication preserves cadence and reflected pixels");
        device.present();
    }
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
std::shared_ptr<Image> striped_texture() {
    auto stripes=std::make_shared<Image>(Image{128,128,{}});
    for(int i=0;i<128*128;++i) {
        const auto value=static_cast<std::uint8_t>((i/4)%2 ? 255 : 0);
        stripes->rgba.insert(stripes->rgba.end(),{value,value,value,255});
    }
    return stripes;
}

void live_mipmaps(Device& device,bool installed) {
    Frame frame;
    frame.width=480; frame.height=300; frame.camera.aspect=1.6f;
    frame.environment.light={};
    frame.environment.ambient={1,1,1};
    frame.environment.fog_density=0;
    frame.environment.shadows=false;
    if(!installed)
        frame.images[":stripes"]=striped_texture();
    auto mesh=rectangle(installed?"file-stripes":":stripes");
    for(auto& vertex:mesh->vertices) {
        vertex.u*=19;
        vertex.v*=19;
    }
    frame.draws.emplace_back().mesh=mesh;
    frame.static_prefix=std::make_shared<const Frame::StaticPrefix>(&frame,frame.draws.data(),1);
    for(bool enabled:{false,false,true,true,false,true}) {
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
                installed?"retained file uses the current mip filter":"generated texture uses the current mip filter");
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

    // Compare the same shadow with consecutive and disjoint index ranges.
    // The gap duplicates the first triangle, so submitting it in place of
    // the second would leave half the receiver unshaded.
    auto solid_card=horizontal(.9f,1);
    auto& overhead=frame.draws.back();
    overhead.bindings.clear();
    overhead.mesh=solid_card;
    device.render(frame);
    const auto full_shadow=device.capture();
    check(clear>pixel(full_shadow,240,150,0)+75,"solid card casts a shadow");
    frame.effects.cascades=true;
    frame.effects.cascade_extent=16;
    device.render(frame);
    const auto cascade=device.capture();
    check(clear>pixel(cascade,240,150,0)+75,"near shadow cascade retains solid caster");
    frame.effects={};
    device.render(frame);
    check(device.capture().rgba==full_shadow.rgba,"cascade disable restores Vanilla shadow");
    frame.draws.front().ground=true;
    frame.environment.ground_wetness=.8f;
    device.render(frame);
    const auto wet=device.capture();
    frame.effects.wetness=.8f;
    device.render(frame);
    check(device.capture().rgba!=wet.rgba,"enhanced wet material changes wet ground");
    frame.effects={};
    frame.environment.ground_wetness=0;
    frame.draws.front().ground=false;

    for(bool gap:{false,true}) {
        auto split=std::make_shared<Mesh>(*solid_card);
        split->materials.push_back(split->materials.front());
        if(gap) split->indices.insert(split->indices.begin()+3,{0,1,2});
        split->parts={{0,3,0},{gap?6u:3u,3,1}};
        overhead.mesh=split;
        device.render(frame);
        check(device.capture().rgba==full_shadow.rgba,"split solid shadow matches one range");
    }
    // A transparent cutout between opaque ranges must keep its own record.
    auto mixed=std::make_shared<Mesh>(*solid_card);
    mixed->materials.push_back(caster->materials.front());
    mixed->indices={0,1,2,0,2,3,0,1,2};
    mixed->parts={{0,3,0},{3,3,1},{6,3,0}};
    overhead.mesh=mixed;
    overhead.bindings.resize(2);
    auto& mask=overhead.bindings.back();
    mask.transparency="alpha";
    mask.u_offset=-2;
    mask.border=RGBA{255,255,255,0};
    device.render(frame);
    const auto half_shadow=device.capture();
    check(half_shadow.rgba!=full_shadow.rgba,"cutout breaks an opaque caster run");
    auto half=std::make_shared<Mesh>(*solid_card);
    half->parts.front().index_count=3;
    overhead.mesh=half;
    overhead.bindings.clear();
    device.render(frame);
    check(device.capture().rgba==half_shadow.rgba,"cutout preserves the nearest opaque shadow");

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
    {
        auto marked=frame;
        auto asphalt=horizontal(3,0);
        asphalt->materials.front().diffuse={.1f,.1f,.1f,1};
        marked.draws.front().mesh=asphalt;
        device.render(marked);
        const auto road=device.capture();
        auto paint=ground;
        paint.mesh=horizontal(.35f,.01f);
        paint.source={Layer::Scenery,22};
        marked.draws.push_back(paint);
        device.render(marked);
        const auto arrows=device.capture();
        check(pixel(arrows,240,150,1)>pixel(road,240,150,1)+80 &&
              pixel(arrows,240,150,0)<20 &&
              pixel(arrows,300,150,1)==pixel(road,300,150,1),
              "scenery paint stays brighter than asphalt under the same baked lamp");
    }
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

void staging_pressure(const diligent::Context& gpu) {
    for(const bool another_upload:{false,true}) {
        // Two one-pixel slots. Disable the CPU cache so a missing GPU
        // texture always reaches the loader.
        int loads=0;
        diligent::Images files(gpu,[&](const auto&) {++loads;return solid(80,40,20);},0,8);
        files.parallel_loading=true;
        files.residency=[](const auto&,bool){};
        Frame f;
        files.sweep(&f);
        f.upcoming={{"next",solid(40,80,120)}};
        files.stage_upcoming(f);
        for(const auto* file:{"old","recent"}) {
            files.get(f,file,true);
            files.frame+=359-files.frame%360;
            files.sweep(&f);
            check(files.size()==0,"recycled files leave demanded residency on schedule");
        }
        if(another_upload) {
            f.upcoming={{"later",solid(60,40,20)}};
            files.stage_upcoming(f);
            files.get(f,"later");
        }
        files.get(f,"next");
        check(loads==2,"upcoming uploads have priority over both retired files");
        files.get(f,"recent",true);
        check(loads==(another_upload?3:2),"newest retiree uses only spare staging space");
        files.get(f,"old",true);
        check(loads==(another_upload?4:3),"oldest retired file yields its slot first");
    }
}

void turn_reads(const diligent::Context& gpu) {
    Frame f;
    f.width=480; f.height=300;
    const auto add=[&](const char* name,Point3 offset) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=rectangle(name);
        draw.world=Mat4::translation(offset);
    };
    add("side",{500,0,0});
    add("behind",{600,0,-120});
    add("distant",{1200,0,0});
    add("ahead",{0,0,100});
    add("rear",{0,0,-500});
    Camera rear=f.camera;
    rear.forward={0,0,-1};
    f.mirrors.push_back({":mirror/rear",rear,128,128});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),f.draws.size());
    Planner planner;
    planner.prepare(f);
    for(const bool small:{false,true}) {
        std::vector<std::filesystem::path> reads;
        int loads=0;
        diligent::Images files(gpu,[&](const auto&) {++loads;return solid(80,40,20);},small?8:64);
        files.set_read_ahead([&](const auto& path) {
            reads.push_back(path);
            return solid(10,20,30);
        });
        const auto sweep=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(files.read_ahead(f,planner)) {
                check(std::chrono::steady_clock::now()<deadline,"read-ahead sweep completes");
                std::this_thread::yield();
            }
        };
        sweep();
        std::vector<std::filesystem::path> expected{"ahead","rear"};
        if(!small) expected.emplace_back("side");
        check(reads==expected && files.size()==0,
              "primary and mirror reads precede bounded side reads at a junction");
        if(small) {
            // Moving over 24 m triggers another sweep of the same prefix.
            // Its two primary reads are warm and the side allowance is spent.
            f.camera.position.x+=25;
            planner.prepare(f);
            sweep();
            check(reads==expected,"moving within a prefix cannot renew the turn allowance");
        }
        files.get(f,"ahead");
        files.get(f,"rear");
        files.get(f,"side");
        check(loads==(small?1:0),"side read yields to cache pressure and falls back on demand");
        if(small) {
            f.upcoming={{"approaching",{}}};
            sweep();
            expected.emplace_back("approaching");
            check(reads==expected,"exhausted turn allowance still admits explicit hints");
        }
    }
}

void resources(SDL_Window* window) {
    diligent::Context gpu(window,false);
    texture_buffers(gpu);
    staging_pressure(gpu);
    turn_reads(gpu);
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
        auto old_view=diligent::Handle<Diligent::ITextureView>(color_texture.view(textures.samplers));
        textures.set_anisotropy(1);
        check(color_texture.view(textures.samplers)!=old_view.RawPtr() &&
              color_texture.view(textures.samplers)->GetSampler()->GetDesc().MinFilter != Diligent::FILTER_TYPE_ANISOTROPIC,
              "live anisotropy changes immutable texture views");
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
        int loads=0;
        diligent::Images textures(gpu,[&](const auto&) {++loads;return solid(80,60,30);});
        Frame f;
        f.images[":script/0"]=solid(30,40,50);
        textures.sweep(&f);
        const std::filesystem::path a="first/longidenticaltail.bmp";
        const std::filesystem::path b="other/longidenticaltail.bmp";
        auto& left=textures.get(f,a);
        auto& right=textures.get(f,b);
        check(&left!=&right && &textures.get(f,a)==&left &&
              &textures.get(f,b)==&right && &textures.get(f,a,true)!=&left &&
              loads==2,"shared path tails and linear data do not alias color uploads");
        const auto image=left.image;
        f.images[a]=solid(30,120,30);
        textures.sweep(&f);
        check(textures.get(f,a).image!=image && loads==2,
              "arbitrary generated names retain precedence over an installed texture");
        f.images.erase(a);
        textures.frame=359;
        textures.sweep(&f);
        check(textures.size()==0 && textures.get(f,b).last==360 && textures.size()==1,
              "expired entries invalidate borrowed file nodes before reuse");
        textures.clear();
        textures.sweep(&f);
        textures.get(f,b);
        check(loads==3,"fresh season reads new pixels after index reset");
    }
    {
        std::atomic_int loads=0;
        diligent::Images files(gpu,[&](const auto&){++loads;return solid(80,40,20);});
        files.parallel_loading=true;
        std::set<std::filesystem::path> resident;
        files.residency=[&](const auto& name,bool visible) {
            if(visible) resident.insert(name);
            else resident.erase(name);
        };
        Frame f;
        f.width=480; f.height=300; f.environment.shadows=false;
        f.upcoming={{"early",solid(20,40,80)},{"mask",solid(30,60,90),true},
                    {"over-budget",solid(40,60,80)}};
        files.sweep(&f);
        files.stage_upcoming(f);
        check(files.size()==0 && files.errors==0 && loads==0 && resident.empty(),
              "staged uploads are invisible to demanded residency and diagnostics");
        auto& color=files.get(f,"early");
        auto& mask=files.get(f,"mask",true);
        check(loads==0 && files.size()==2 && resident.size()==1 && resident.contains("early") &&
              color.image->GetDesc().Format==Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB &&
              mask.image->GetDesc().Format==Diligent::TEX_FORMAT_RGBA8_UNORM,
              "future file uploads publish only on matching color-space demand");
        files.get(f,"over-budget");
        files.get(f,"mask");
        check(loads==2,"per-frame upload limit and independent color-space demand");
        f.upcoming={{"future",solid(20,40,80)},{"retry",std::make_shared<Image>()}};
        files.stage_upcoming(f);
        f.draws.emplace_back().mesh=rectangle("future");
        Planner planner;
        files.prefetch(f,planner.prepare(f));
        check(files.size()==5 && loads==2 && files.errors==0,
              "small streamed batch adopts staged texture before normal submission");
        files.get(f,"retry");
        check(loads==3,"invalid speculative pixels leave the demand loader available");
        f.images[":label"]=solid(20,30,40);
        files.get(f,":label");
        check(resident.size()==5 && resident.contains("future") && !resident.contains(":label"),
              "generated images are absent from file residency hints");
        files.frame=359;
        files.sweep(&f);
        check(resident.empty(),"evicting a demanded file lets readers reconsider it");
        files.get(f,"early");
        check(files.size()==1 && loads==3 && resident.contains("early"),
              "returning to a retired installed file reuses spare staging storage");
        f.upcoming={{"season",solid(10,20,30)},{"filter",solid(30,40,50)}};
        files.stage_upcoming(f);
        files.set_mipmaps(false);
        files.get(f,"filter");
        files.stage_upcoming(f);
        files.clear();
        files.sweep(&f);
        files.get(f,"season");
        check(loads==5 && !files.residency,"mipmap and season changes retire unpublished uploads");
    }
    {
        int loads=0;
        std::vector<std::filesystem::path> reads;
        diligent::Images textures(gpu,[&](const auto&) {++loads;return solid(10,20,30);});
        textures.set_read_ahead([&](const auto& path) {
            reads.push_back(path);
            if(path=="retry") throw std::runtime_error("transient read failure");
            return solid(10,20,30);
        });
        Frame f;
        f.width=480; f.height=300;
        for(auto file:{"upcoming","generated",":mirror/0","upcoming","retry","far","dynamic"}) {
            auto& draw=f.draws.emplace_back();
            draw.mesh=rectangle(file);
            draw.world=Mat4::translation({draw.material(0).texture=="far"?1200.f:15.f,0,0});
        }
        f.images["generated"]=solid(70,80,90);
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),6);
        Planner planner;
        check(planner.prepare(f).main.opaque.empty(),"future scenery outside the view");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(textures.read_ahead(f,planner) && std::chrono::steady_clock::now()<deadline)
            std::this_thread::yield();
        check(!textures.read_ahead(f,planner) &&
              reads==std::vector<std::filesystem::path>{"upcoming","retry"} &&
              textures.errors==0 && textures.size()==0,
              "look ahead only decodes nearby static files without speculative GPU work");
        f.upcoming={{"prepared",solid(1,2,3)},{"generated",{}},{":mirror/0",{}},
                    {"paint",{}},{"lamp",{},true},{"paint",{}}};
        while(textures.read_ahead(f,planner) && std::chrono::steady_clock::now()<deadline)
            std::this_thread::yield();
        check(!textures.read_ahead(f,planner) &&
              reads==std::vector<std::filesystem::path>{"upcoming","retry","paint","lamp"} &&
              textures.errors==0 && textures.size()==0,
              "late hints skip generated, resident and already prepared files");
        textures.get(f,"paint");
        textures.get(f,"lamp",true);
        textures.get(f,"upcoming",true);
        textures.get(f,"upcoming");
        textures.get(f,"retry");
        check(loads==1,"future reads supply both color spaces and retry failures on demand");
        textures.clear();
        textures.get(f,"upcoming");
        check(loads==2 && !textures.read_ahead(f,planner),"season reset drops speculative pixels and reader");
    }
    {
        std::vector<std::filesystem::path> reads;
        diligent::Images textures(gpu,[](const auto&){return solid(30,40,50);});
        textures.set_read_ahead([&](const auto& path) {
            reads.push_back(path);
            return solid(10,20,30);
        });
        Frame f;
        f.width=480; f.height=300;
        const auto unseen=rectangle("unseen");
        for(int i=0;i<520;++i) {
            auto& draw=f.draws.emplace_back();
            draw.mesh=unseen;
            draw.world=Mat4::translation({2000,0,0});
        }
        Camera rear=f.camera;
        rear.position.x=500;
        f.mirrors.push_back({":mirror/rear",rear,128,128});
        for(int i=0;i<5;++i) {
            auto& draw=f.draws.emplace_back();
            draw.mesh=rectangle("road"+std::to_string(i));
            draw.world=Mat4::translation({500,0,5});
            if(i==3)
                draw.bindings.emplace_back().coverage_mask="mask";
        }
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),f.draws.size());
        Planner planner;
        planner.prepare(f);
        textures.sweep(&f);
        // Successive turns would starve the final draws if each pass
        // restarted at the beginning. Only the mirror sees these five.
        for(int i=0;i<3;++i) {
            f.camera.position.x=41.f*float(i);
            check(textures.read_ahead(f,planner),"dense scan progresses while driving");
        }
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(textures.read_ahead(f,planner) && std::chrono::steady_clock::now()<deadline)
            std::this_thread::yield();
        check(!textures.read_ahead(f,planner) &&
              reads==std::vector<std::filesystem::path>{"road0","road1","road2","road3","mask","road4"},
              "mirror files and a mask across the batch boundary decode exactly once");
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
            if (path=="streamed0")
                throw std::runtime_error("synthetic decode failure");
            if (path=="streamed4")
                return std::make_shared<Image>(Image{2,1,{0,1,2,255,3,4,5,255}});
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
        check(textures.errors==2 && textures.cache.at("streamed0").missing &&
              textures.cache.at("streamed4").image &&
              textures.cache.at("streamed4").image->GetDesc().Width==2 &&
              textures.cache.at("streamed5").image->GetDesc().Width==1,
              "reused decode slots clear earlier failures and publish the requested image");
        f.mirrors.push_back({":mirror/side",f.camera,128,128});
        f.mirror_settings.interval=2;
        for (int i=0;i<4;++i)
            textures.get(f,"turn"+std::to_string(i));
        const auto &plan=planner.prepare(f);
        for (int i=0;i<2;++i) {
            textures.sweep(&f);
            check(!textures.skip_prefetch(f),"cold files cover the staggered mirror interval");
            textures.prefetch(f,plan);
        }
        textures.sweep(&f);
        check(textures.skip_prefetch(f),"warm mirrors return to early shadow submission");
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
    auto dev=backend.open(window.get(),[&](const auto& file){
        ++loads;
        // Use exact sRGB endpoints so the night switch is independent of gamma rounding.
        if(file=="window-light") return solid(255,0,0);
        return file=="file-stripes"?striped_texture():solid(235,40,37);
    },false);
    std::cout<<backend.name<<' '<<dev->adapter()<<'\n';
    bool rejected=false;
    try { dev->capture(); }
    catch(const std::logic_error&) { rejected=true; }
    check(rejected,"capture before rendering is rejected");
    {
        Frame labels;
        labels.width=480;
        labels.height=300;
        labels.environment.sky_enabled=labels.environment.shadows=false;
        labels.ui.box(0,0,480,300,rgb(0x303a45));
        const std::array sizes{13,16,19,22,23,24,26,30};
        for (std::size_t i=0;i<sizes.size();++i) {
            const float y=3.f+36.f*static_cast<float>(i);
            const float size=static_cast<float>(sizes[i]);
            labels.ui.text(0,y,size,"Top right",rgb(0xffffff),148,Overlay::Align::Center);
            labels.ui.text(156,y,size,"To AV  Bottom  ffi  101.5");
        }
        dev->render(labels);
        const auto sample=dev->capture();
        if(argc>2 && !visible) write_png(argv[2],sample);
        for(int row=0;row<static_cast<int>(sizes.size());++row) {
            int left=148,right=-1;
            for(int y=row*36+3;y<row*36+39;++y) for(int x=0;x<148;++x)
                if(pixel(sample,x,y,0)>150) {
                    left=std::min(left,x);
                    right=std::max(right,x);
                }
            check(right>left && std::abs(left+right-147)<10,"centred Top right label at each UI size");
        }

        // Compare the same suffix with and without a leading T. Basic SDL_ttf
        // must not pull the o away from the p. Use the installed font as its
        // own reference so the test also works with custom UI typefaces.
        int harfbuzz=0;
        TTF_GetHarfBuzzVersion(&harfbuzz,nullptr,nullptr);
        if(!harfbuzz) {
            labels.ui={};
            labels.ui.box(0,0,480,300,rgb(0));
            for(std::size_t i=0;i<sizes.size();++i) {
                const float y=3.f+36.f*static_cast<float>(i);
                const float size=static_cast<float>(sizes[i]);
                labels.ui.text(0,y,size,"Top right",rgb(0xffffff),230,Overlay::Align::Right);
                labels.ui.text(240,y,size,"op right",rgb(0xffffff),230,Overlay::Align::Right);
            }
            dev->render(labels);
            const auto pairs=dev->capture();
            int ink=0;
            for(int y=0;y<pairs.height;++y) for(int x=0;x<230;++x) {
                if(pixel(pairs,x+240,y,0)<160) continue;
                ++ink;
                check(pixel(pairs,x,y,0)>100,"leading T must preserve the spacing of op right");
            }
            check(ink>200,"spacing comparison needs visible text");
        }
    }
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
    for (int scale : {50, 200}) {
        f.render_scale=scale;
        f.anisotropy=1;
        dev->render(f);
        const auto scaled=dev->capture();
        check(scaled.width==first.width && scaled.height==first.height, "scaled world keeps output resolution");
        check(pixel(scaled,240,150,1)>130 && pixel(scaled,240,150,0)<65 &&
              pixel(scaled,330,150,0)>130 && pixel(scaled,400,40,1)>190, "scaled world and native overlay orientation");
    }
    f.render_scale=100;
    f.anisotropy=8;
    f.edge_aa=true;
    dev->render(f);
    const auto smoothed=dev->capture();
    check(smoothed.rgba!=first.rgba && pixel(smoothed,240,150,1)>130 &&
          pixel(smoothed,400,40,1)==pixel(first,400,40,1), "edge filter smooths world and preserves native UI");
    f.edge_aa=false;
    f.effects.panini=1;
    dev->render_frozen(f,false);
    const auto panini=dev->capture();
    check(panini.rgba!=first.rgba && pixel(panini,400,40,1)==pixel(first,400,40,1),
          "Panini changes world projection and leaves native UI aligned");
    dev->render_frozen(f,true);
    check(dev->capture().rgba==panini.rgba,"Panini frozen resolve is deterministic");
    f.effects.panini=0;
    dev->render_frozen(f,true);
    check(dev->capture().rgba==first.rgba,"disabled Panini restores Vanilla pixels");
    f.effects.hdr=true;
    f.effects.exposure=-1;
    dev->render_frozen(f,false);
    const auto hdr=dev->capture();
    check(hdr.rgba!=first.rgba && pixel(hdr,400,40,1)==pixel(first,400,40,1),
          "HDR changes world colour before native UI");
    f.effects.exposure=1;
    dev->render_frozen(f,true);
    check(dev->capture().rgba!=hdr.rgba,"HDR exposure changes invalidate frozen world");
    f.effects={};
    f.effects.bloom=.8f;
    f.effects.bloom_threshold=.15f;
    dev->render_frozen(f,true);
    const auto bloom=dev->capture();
    check(bloom.rgba!=first.rgba && pixel(bloom,400,40,1)==pixel(first,400,40,1),
          "bloom diffuses highlights before native UI");
    f.effects={};
    dev->render_frozen(f,true);
    check(dev->capture().rgba==first.rgba,"disabled HDR and bloom restore exact Vanilla pixels");
    f.effects.photo.enabled=true;
    f.effects.photo.gain=0;
    dev->render(f);
    const auto closed=dev->capture();
    check(pixel(closed,240,150,1)==0 && pixel(closed,400,40,1)==pixel(first,400,40,1),
          "camera shutter blackens world only");
    f.effects.photo.gain=1;
    f.effects.photo.focus=2;
    f.effects.photo.far_start=.1f;
    f.effects.photo.far_end=.2f;
    dev->render(f);
    const auto blurred=dev->capture();
    f.effects.photo.focus=0;
    dev->render(f);
    const auto sharp=dev->capture();
    check(blurred.rgba!=sharp.rgba && pixel(sharp,240,150,1)>130,
          "depth blur samples rendered world");
    // A solid face has no detail to blur, and the motion filter correctly
    // rejects samples across its depth boundary. Use stripes on one plane.
    auto plain=f.draws[0].mesh;
    f.images["photo-stripes"]=striped_texture();
    f.draws[0].mesh=rectangle("photo-stripes");
    f.effects.photo.motion=1;
    dev->render(f);
    f.camera.position.x+=.1f;
    dev->render(f);
    const auto moving=dev->capture();
    dev->render(f);
    check(moving.rgba!=dev->capture().rgba,"camera blur follows pixel velocity");
    f.camera.position.x-=.1f;
    f.draws[0].mesh=std::move(plain);
    f.images.erase("photo-stripes");
    f.effects={};
    dev->render(f);
    check(dev->capture().rgba==first.rgba,"leaving camera restores Vanilla");
    f.effects.scattering=.7f;
    dev->render_frozen(f,true);
    check(dev->capture().rgba!=first.rgba,"atmospheric scattering changes world");
    f.effects={};
    f.effects.height_fog=.8f;
    dev->render_frozen(f,true);
    check(dev->capture().rgba!=first.rgba,"height fog changes world");
    f.effects={};
    dev->render_frozen(f,true);
    check(dev->capture().rgba==first.rgba,"disabled atmosphere restores exact Vanilla pixels");
    f.effects.smaa=true;
    dev->render_frozen(f,true);
    const auto smaa=dev->capture();
    check(smaa.rgba!=first.rgba && pixel(smaa,400,40,1)==pixel(first,400,40,1),
          "SMAA smooths world edges before UI");
    f.effects={};
    f.effects.auto_exposure=1;
    dev->render_frozen(f,true);
    check(dev->capture().rgba!=first.rgba,"metered exposure changes world");
    f.effects={};
    const auto original_transform=f.draws.front().world;
    f.draws.front().world=Mat4::rotation({0,0,1},.17f)*original_transform;
    dev->render(f);
    const auto diagonal=dev->capture();
    f.effects.taa=.85f;
    bool temporal_changed=false;
    for(int sample=0;sample<8;++sample) {
        dev->render(f);
        const auto taa=dev->capture();
        temporal_changed|=taa.rgba!=diagonal.rgba;
        check(pixel(taa,400,40,1)==pixel(first,400,40,1),"TAA preserves native UI");
    }
    check(temporal_changed,"TAA changes diagonal edge samples");
    f.draws.front().world=original_transform;
    f.effects={};
    f.effects.ao=.6f;
    f.effects.gi=.4f;
    dev->render(f);
    check(pixel(dev->capture(),400,40,1)==pixel(first,400,40,1),
          "screen-space depth effects preserve native UI");
    f.effects={};
    dev->render_frozen(f,false);
    check(dev->capture().rgba==first.rgba,"post effects restore Vanilla");
    f.render_scale=75;
    dev->render(f);
    const auto linear_scale=dev->capture();
    f.fsr1=true;
    dev->render_frozen(f,false);
    const auto fsr=dev->capture();
    check(fsr.rgba!=linear_scale.rgba && fsr.width==first.width && fsr.height==first.height &&
          pixel(fsr,240,150,1)>130 && pixel(fsr,330,150,0)>130 &&
          pixel(fsr,400,40,1)==pixel(first,400,40,1), "FSR 1 upscales and sharpens world before native UI");
    dev->render_frozen(f,true);
    check(dev->capture().rgba==fsr.rgba, "FSR frozen background is deterministic");
    f.effects.panini=.8f;
    dev->render_frozen(f,true);
    const auto projected_fsr=dev->capture();
    check(projected_fsr.rgba!=fsr.rgba && pixel(projected_fsr,400,40,1)==pixel(first,400,40,1),
          "Panini follows the FSR resolve and preserves native UI");
    f.effects.panini=0;
    f.fsr1=false;
    f.render_scale=100;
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
    vehicle_gloss(*dev);
    reflections(*dev);
    live_mipmaps(*dev,false);
    live_mipmaps(*dev,true);
    addressing(*dev);
    repeated_scenery(*dev);
    object_size_fade_rendering(*dev);
    scenery_lod_rendering(*dev);
    texture_tables(*dev);
    retained_materials(*dev);
    occlusion_parity(*dev);
    retained_layers(*dev);
    retained_commands(*dev);
    retained_growth(*dev);
    prepared_world(*dev);
    dense_overlay(*dev);
    indexed_overlay(*dev);
    dense_packets(*dev);
    dev->present();

    // A photo must not resize even a visible swap chain. Read back the
    // bottom-right pixel beyond the dimensions of the preview.
    Frame photo;
    photo.width=1920; photo.height=1080; photo.camera.aspect=16.f/9;
    photo.effects.photo.enabled=true;
    photo.ui.box(1910,1070,10,10,rgb(0x1babed));
    auto shot=dev->capture_offscreen(photo);
    check(shot.width==1920 && shot.height==1080 && pixel(shot,1919,1079,2)==0xed,
          "offscreen photo extent and resolve");
    int window_w=0,window_h=0;
    check(SDL_GetWindowSize(window.get(),&window_w,&window_h) && window_w==480 && window_h==300,
          "photo preserves the window");

    // Exercise a non-aligned row pitch, frozen background invalidation on
    // resize, and query reuse across submissions.
    auto timer=dev->timer();
    for(int width:{391,513,480}) {
        // Exercise both swap intervals, including returning to the old mode.
        dev->set_vsync(width==513);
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
    temporal_motion(*dev);
    wide_panini(*dev);
    std::cout<<"Diligent rendering test passed\n";
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
