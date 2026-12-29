#include "render/plan.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::render;

void check(bool value,const char* what) {
    if(!value) throw std::runtime_error(what);
}
template<class F> void invalid(F change,const char* what) {
    try {change();}
    catch(const std::invalid_argument&) {return;}
    throw std::runtime_error(what);
}

std::shared_ptr<Mesh> triangle() {
    auto m=std::make_shared<Mesh>();
    m->vertices={{{-.5f,-.5f,0},{0,0,-1},0,1},
                 {{0,.5f,0},{0,0,-1},.5f,0},
                 {{.5f,-.5f,0},{0,0,-1},1,1}};
    m->indices={0,1,2};
    m->parts={{0,3,0}};
    m->materials.emplace_back().texture="external";
    return m;
}

void retained_bounds() {
    Frame f;
    f.width=400; f.height=300;
    f.environment.shadows=false;
    auto mesh=triangle();
    f.draws.resize(2);
    f.draws[0].mesh=mesh;
    f.draws[0].source.layer=Layer::Scenery;
    f.draws[0].world=Mat4::translation({0,0,5});
    f.draws[1].mesh=mesh;
    f.draws[1].world=Mat4::translation({0,0,-5});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    Planner planner;
    check(planner.prepare(f).main.triangles==1,"initial retained bounds");
    f.draws[1].world=Mat4::translation({0,0,6});
    check(planner.prepare(f).main.triangles==2,"dynamic suffix bounds follow movement");
    f.camera.forward={0,0,-1};
    check(planner.prepare(f).main.triangles==0,"retained world bounds use new camera");
    f.camera.forward={0,0,1};
    f.mirrors.push_back({":mirror/retained",f.camera,128,128});
    check(planner.prepare(f).mirrors[0].triangles==2,
          "new mirror request prepares primitive bounds for retained draws");
    const std::array<std::uint8_t,1> skip{0};
    check(planner.prepare(f,skip).main.triangles==2,"skip retained mirror");
    f.environment.shadows=true;
    check(planner.prepare(f).casters.size()==2,"new shadow request prepares retained casters");
    auto copied=f;
    copied.draws[0].world=Mat4::translation({0,0,-5});
    check(planner.prepare(copied).main.triangles==1,
          "independent frame cannot reuse original static bounds");
    check(planner.prepare(f).main.triangles==2,"original retained snapshot remains intact");
    // A new streamed prefix may reuse the same vector and mesh address.
    f.draws[0].world=Mat4::translation({0,0,-5});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    check(planner.prepare(f).main.triangles==1,"new prefix identity invalidates old transform");
    filter(f,parse_layers("scenery"));
    check(!f.static_prefix && planner.prepare(f).main.triangles==1,
          "layer filtering invalidates retained bounds");
    planner.reset();
    check(planner.prepare(f).main.triangles==1,"planner reset clears retained bounds");
}

void static_ranges() {
    Frame f;
    f.width=400; f.height=300;
    auto mesh=triangle();
    mesh->materials.resize(3,mesh->materials.front());
    mesh->indices={0,1,2,0,1,2,0,1,2,0,1,2,0,1,2};
    mesh->parts={{0,3,0},{3,3,1},{6,3,2},{12,3,0}};
    auto& d=f.draws.emplace_back();
    d.mesh=mesh;
    d.source.layer=Layer::Roads;
    d.world=Mat4::translation({0,0,5});
    d.model_origin=Point3{0,0,5};
    f.mirrors.push_back({":mirror/road",f.camera,128,128});
    Planner planner;
    const auto& p=planner.prepare(f);
    for(const auto* view:{&p.main,&p.mirrors.front()}) {
        check(view->triangles==4 && view->opaque.size()==2 &&
              view->opaque[0].part->index_count==9 && view->opaque[1].part->first_index==12,
              "combine contiguous ranges without filling an index gap");
    }
    check(mesh->parts.front().index_count==3 && p.casters.size()==4,
          "view batching leaves mesh and shadow ranges intact");
    d.bindings.resize(3);
    d.bindings[1].reverse_u=true;
    d.freeze_materials();
    check(planner.prepare(f).stats().calls==4,"different frozen bindings break a run");
    d.edit_materials();
    d.bindings.clear();
    d.overrides=mesh->materials;
    d.overrides[1].blend=true;
    const auto& split=planner.prepare(f);
    check(split.stats().calls==4 && split.main.passes.size()==3,
          "blended override retains authored pass boundaries");
    d.overrides[1].blend=false;
    d.overrides[1].power=2;
    check(planner.prepare(f).stats().calls==4,"material override splits opaque ranges");
}

void long_road() {
    Frame f;
    f.width=400; f.height=300;
    auto road=triangle();
    for(auto& vertex:road->vertices) vertex.position.x*=400;
    auto& draw=f.draws.emplace_back();
    draw.mesh=road;
    draw.source.layer=Layer::Roads;
    draw.world=Mat4::translation({0,190,150});
    auto mirror=f.camera;
    mirror.position.y=190;
    f.mirrors.push_back({":mirror/high",mirror,128,128});
    Planner planner;
    const auto& p=planner.prepare(f);
    check(p.main.visible==1 && p.main.triangles==0 && p.mirrors[0].triangles==1,
          "large road sphere overlaps main view but only mirror sees its thin geometry");
    draw.world=Mat4::translation({0,0,150});
    check(planner.prepare(f).main.triangles==1,"distant road crossing the view stays visible");
}

void mirror_schedule() {
    Frame f;
    f.width=400; f.height=300;
    for(int i=0;i<3;++i) {
        auto camera=f.camera;
        camera.forward={0,0,-1};
        camera.far_plane=40;
        f.mirrors.push_back({":mirror/"+std::to_string(i),camera,128,128});
    }
    MirrorScheduler scheduler;
    constexpr std::uint64_t ms=1000000;
    auto count=[&](std::uint64_t time) {
        auto selected=scheduler.select(f,time*ms);
        return std::count(selected.begin(),selected.end(),std::uint8_t{1});
    };
    for(int interval:{1,2,3,4}) {
        scheduler.reset();
        f.mirror_settings={interval,0,false};
        check(count(100)==3,"initial mirrors must render");
        for(int n=1;n<=interval*2;++n)
            check(count(100+10*static_cast<unsigned>(n))==(n%interval==0?3:0),"mirror frame cadence");
    }
    scheduler.reset();
    f.mirror_settings={1,30,false};
    check(count(100)==3,"initial capped mirror update");
    check(count(130)==0 && count(133)==0 && count(134)==3,"absolute cap never refreshes early");
    check(count(167)==0 && count(168)==3,"absolute cap per mirror");
    scheduler.reset();
    f.mirror_settings={2,0,true};
    check(count(100)==3 && count(110)==0,"stagger initial refresh");
    check(count(120)==1 && count(130)==2 && count(140)==1,"stagger mirrors into separate frame groups");
    scheduler.reset();
    f.mirror_settings={2,60,true};
    check(count(200)==3 && count(240)==0 && count(280)==1 && count(320)==2 && count(360)==1,
          "alternate mirror groups even at low frame rate with absolute cap");
    scheduler.reset();
    f.mirror_settings={1,20,true};
    check(count(100)==3 && count(110)==0 && count(150)==1 &&
          count(160)==1 && count(170)==1,"stagger capped mirrors when frame rate permits");
    f.mirrors.clear();
    check(count(180)==0,"empty scene clears cached mirror schedule");

    f.mirrors.push_back({":mirror/0",f.camera,128,128});
    f.mirrors[0].camera.forward={0,0,-1};
    f.mirrors[0].camera.far_plane=40;
    const auto mesh=triangle();
    for(float z:{5.f,-5.f,-80.f}) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=mesh;
        draw.world=Mat4::translation({0,0,z});
    }
    Planner planner;
    const auto& first=planner.prepare(f);
    check(first.main.triangles==1 && first.mirrors[0].triangles==1 &&
          first.mirrors[0].culled==2,"independent rear mirror frustum and far plane");
    const std::array<std::uint8_t,1> skip{0};
    const auto& skipped=planner.prepare(f,skip);
    check(skipped.stats().mirrors==0 && skipped.stats().mirror_triangles==0 &&
          skipped.mirrors[0].passes.empty() && skipped.main.triangles==1,"skip mirror planning and clear borrowed packets");
    check(planner.prepare(f).stats().mirrors==1,"mirror plan restores after skipped pass");
    f.draws.clear();
    f.mirrors[0].camera.far_plane=200;
    f.draws.emplace_back().mesh=mesh;
    f.draws.back().world=Mat4::translation({0,0,-70});
    f.mirror_min_pixels=2;
    f.mirrors[0].height=64;
    check(planner.prepare(f).mirrors[0].triangles==0,"low resolution mirror omits subpixel bound");
    f.mirrors[0].height=512;
    check(planner.prepare(f).mirrors[0].triangles==1,"high resolution retains visible bound");
    f.draws.back().world=Mat4::translation({0,0,70});
    f.min_object_size=.1f;
    check(planner.prepare(f).main.triangles==0,"main view minimum object size");
    f.min_object_size=f.mirror_min_pixels=0;
    auto split=triangle();
    for(auto v:mesh->vertices) {
        v.position.x+=100;
        split->vertices.push_back(v);
    }
    split->indices.insert(split->indices.end(),{3,4,5});
    split->parts.push_back({3,3,0});
    f.draws.clear();
    f.draws.emplace_back().mesh=split;
    f.draws.back().world=Mat4::translation({0,0,-5});
    check(planner.prepare(f).mirrors[0].triangles==1,"per-primitive mirror bounds reject offscreen sections");
    f.min_mirror_object_size=.04f;
    f.draws.back().world=Mat4::translation({0,0,-50});
    check(planner.prepare(f).mirrors[0].triangles==0,
          "small visible primitive is culled inside a large mesh bound");
    f.draws.back().world=Mat4::translation({0,0,-50})*Mat4::scale({2,2,2});
    check(planner.prepare(f).mirrors[0].triangles==1,
          "cached primitive radius follows changed world scale");
    f.min_mirror_object_size=0;
    f.draws.back().world=Mat4::translation({0,0,5});
    const auto& primary=planner.prepare(f,skip);
    check(primary.main.triangles==1 && primary.casters.size()==1,
          "large primary draws reject primitives outside the camera and light");
    f.draws.clear();
    f.draws.emplace_back().mesh=mesh;
    f.draws.back().world=Mat4::translation({0,0,-5});
    check(planner.prepare(f,skip).casters.size()==1,
          "offscreen geometry inside the shadow projection remains a caster");

}

void map_passes() {
    using enum RenderStage;
    const auto mesh=triangle();
    Planner planner;
    Frame f;
    f.width=400; f.height=300; f.camera.aspect=4.f/3;
    f.mirrors.push_back({":mirror/0",f.camera,200,150});
    auto add=[&](RenderStage stage,bool blend,float z) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=mesh;
        draw.world=Mat4::translation({0,0,z});
        draw.stage=stage;
        draw.overrides=mesh->materials;
        draw.overrides[0].blend=blend;
    };
    // Stream tiles out of order. Masked terrain retains paint order even
    // when adjacent tiles have different centroid distances.
    add(Scenery4,false,3);
    add(Vehicles,true,4);
    add(Vehicles,false,4);
    f.draws.back().bindings.emplace_back().depth_write=false;
    add(Scenery3,true,3);
    add(Scenery2,false,4);
    add(Scenery1,false,3);
    add(OnSurface,true,3);
    add(Surface,false,3);
    add(Splines,false,3);
    add(Vehicles,true,9);
    add(Water,true,4);
    add(Terrain,true,5);
    add(PreSurface,false,3);
    add(Terrain,false,5);
    add(Terrain,true,20);
    add(People,false,5);
    add(Cab,true,3);
    const auto& plan=planner.prepare(f);
    for(const auto* view:{&plan.main,&plan.mirrors.at(0)}) {
        std::vector<std::size_t> order;
        for(const auto& pass:view->passes) {
            check(pass.count>0,"skip empty passes");
            for(const auto& packet:view->packets(pass)) {
                check(pass.stage==packet.draw->stage && pass.blend==packet.material().blend,"uniform stage and blend");
                order.push_back(static_cast<std::size_t>(packet.draw-f.draws.data()));
            }
        }
        check(order==std::vector<std::size_t>{12,13,11,14,10,8,7,6,5,4,3,15,2,9,1,0,16},
              "complete each surface and scenery priority before the next");
    }
    f.draws.clear();
    // Animated parts can straddle the other vehicle's centre. Sort by
    // instance, then preserve mesh and material order even across blends.
    add(Vehicles,true,12);
    add(Vehicles,false,3);
    add(Vehicles,true,4);
    add(Vehicles,false,7);
    for(auto& draw:f.draws) draw.model_origin=Point3{0,0,5};
    f.draws.back().model_origin=Point3{0,0,8};
    f.draws[1].bindings.emplace_back().depth_write=false;
    f.draws[2].bindings.emplace_back().depth_write=false;
    f.mirrors[0].camera.position={0,0,14};
    f.mirrors[0].camera.forward={0,0,-1};
    const auto& authored=planner.prepare(f);
    for(const auto* view:{&authored.main,&authored.mirrors.at(0)}) {
        std::vector<std::size_t> order;
        for(const auto& pass:view->passes) for(const auto& packet:view->packets(pass)) {
            const auto index=static_cast<std::size_t>(packet.draw-f.draws.data());
            check(packet.depth_write(pass.blend)==(index==0 || index==3),"authored depth independent of blend");
            order.push_back(index);
        }
        check(order==(view==&authored.main?std::vector<std::size_t>{3,0,1,2}:std::vector<std::size_t>{0,1,2,3}),
              "sort model origins per view without reordering authored submeshes");
    }
    f.draws.clear();
    const auto& empty=planner.prepare(f);
    check(empty.main.passes.empty() && empty.mirrors.at(0).passes.empty(),"clear old packet ranges");
}

void batched_scenery() {
    Frame f;
    f.width=400; f.height=300; f.camera.aspect=4.f/3;
    auto a=triangle(), b=triangle();
    for(int i=0;i<7;++i) {
        auto& d=f.draws.emplace_back();
        d.mesh=i%2 ? b : a;
        d.world=Mat4::translation({0,0,4});
        d.stage=RenderStage::Scenery2;
        d.source.layer=Layer::Scenery;
    }
    f.draws[3].bindings.emplace_back().depth_write=false;
    Planner planner;
    auto order=[&] {
        std::vector<std::size_t> result;
        for(const auto& packet:planner.prepare(f).main.opaque)
            result.push_back(static_cast<std::size_t>(packet.draw-f.draws.data()));
        return result;
    };
    check(order()==std::vector<std::size_t>{0,1,2,3,4,5,6},"Vanilla authored order");
    f.batch_opaque_scenery=true;
    check(order()==std::vector<std::size_t>{0,2,1,3,4,6,5},
          "opaque grouping preserves first occurrence order and no-depth-write barriers");
}

void large_stage_order() {
    Frame f;
    f.width=400; f.height=300; f.camera.aspect=4.f/3;
    auto mesh=triangle();
    std::vector<std::size_t> expected;
    for(std::size_t i=0;i<1300;++i) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=mesh;
        const float depth=3.f+static_cast<float>((i*13)%97);
        draw.world=Mat4::translation({0,0,depth});
        draw.model_origin=Point3{0,0,depth};
        draw.stage=RenderStage::Scenery2;
        expected.push_back(i);
    }
    std::stable_sort(expected.begin(),expected.end(),[&](auto a,auto b){
        return f.draws[a].model_origin->z>f.draws[b].model_origin->z;
    });
    Planner planner;
    const auto& plan=planner.prepare(f).main;
    std::vector<std::size_t> actual;
    for(const auto& packet:plan.opaque)
        actual.push_back(static_cast<std::size_t>(packet.draw-f.draws.data()));
    check(actual==expected,"large stage distance sorting preserves ties and authored order");
}

void busy_views() {
    Frame f;
    f.width=400; f.height=300;
    const auto mesh=triangle();
    for(int i=0;i<3;++i) {
        auto camera=f.camera;
        camera.position={static_cast<float>(i)-1,0,0};
        f.mirrors.push_back({":mirror/busy"+std::to_string(i),camera,128,128});
    }
    for(int i=0;i<30;++i) {
        auto& d=f.draws.emplace_back();
        d.mesh=mesh;
        d.world=Mat4::translation({0,0,3.f+float(i%5)});
        d.model_origin=Point3{0,0,3.f+float(i%5)};
        d.overrides=mesh->materials;
        d.overrides[0].blend=i%2==0;
    }
    auto sequence=[&](const ViewPlan& view) {
        std::vector<std::pair<std::size_t,bool>> order;
        for(const auto& pass:view.passes)
            for(const auto& packet:view.packets(pass))
                order.emplace_back(packet.draw-f.draws.data(),pass.blend);
        return order;
    };
    Planner planner;
    const auto& serial=planner.prepare(f);
    const auto main=sequence(serial.main);
    std::array<std::vector<std::pair<std::size_t,bool>>,3> mirrors;
    for(std::size_t i=0;i<mirrors.size();++i)
        mirrors[i]=sequence(serial.mirrors[i]);
    f.draws.resize(1600);
    for(std::size_t i=30;i<f.draws.size();++i) {
        f.draws[i].mesh=mesh;
        f.draws[i].world=Mat4::translation({10000,0,3});
        f.draws[i].casts_shadow=false;
    }
    const auto& busy=planner.prepare(f);
    check(sequence(busy.main)==main,"busy primary packet order");
    for(std::size_t i=0;i<mirrors.size();++i)
        check(sequence(busy.mirrors[i])==mirrors[i],"parallel mirror packet order");
    const std::array<std::uint8_t,3> mask{1,0,1};
    const auto& skipped=planner.prepare(f,mask);
    check(!skipped.mirrors[1].updated && skipped.mirrors[1].passes.empty(),"parallel skip");
    check(sequence(skipped.mirrors[0])==mirrors[0] && sequence(skipped.mirrors[2])==mirrors[2],"parallel reuse");
    planner.reset();
    check(sequence(planner.prepare(f).main)==main,"restart view workers");
}

void layout() {
    auto mesh=triangle();
    Planner planner;
    Frame f;
    f.width=400; f.height=300; f.camera.aspect=4.f/3;
    f.environment=Environment::outdoor(43200,.3f,0);
    auto add=[&](float z)->Draw& {
        auto& d=f.draws.emplace_back();
        d.world=Mat4::translation({0,0,z});
        d.mesh=mesh;
        d.overrides=mesh->materials;
        d.bindings.emplace_back();
        return d;
    };
    add(3);
    add(6).overrides.front().blend=true;
    add(8).overrides.front().diffuse[3]=.35f;
    add(8).overrides.front().blend=true;
    add(-8);
    add(-240);
    add(4).overrides.front().texture=":mirror/0";
    add(5).overrides.front().alpha_test=true;
    f.draws.back().overrides[0].diffuse[3]=.12f;
    f.draws.back().bindings.front().night_emission={1,1,1};
    f.draws.back().bindings.front().night_mode=2;
    f.draws.back().bindings.front().coverage_mask="mask";
    f.draws.back().bindings.front().border=std::array<std::uint8_t,4>{20,40,60,128};
    f.draws[2].bindings.front().border=std::array<std::uint8_t,4>{1,2,3,128};
    f.draws[3].bindings.front().border=std::array<std::uint8_t,4>{1,2,3,129};
    f.images["mask"]=std::make_shared<Image>(Image{1,1,{1,2,3,4}});
    f.images["sample"]=f.images.at("mask");
    f.mirrors.push_back({":mirror/0",f.camera,160,120});
    f.particles={{{0,0,1},{1,0,0},1,.5f},{{0,0,-4},{1,1,1},1,.5f},
                 {{0,0,7},{0,0,1},1,.5f},{{0,0,3},{0,0,0},0,.5f}};
    const auto& p=planner.prepare(f);
    check(p.main.particles.size()==2 && p.main.particles.front()==&f.particles[2],"particle visibility and order");
    check(p.main.visible==6 && p.main.culled==2,"sphere cull");
    check(p.main.opaque.size()==3 && p.main.transparent.size()==3,"blend and cutout classes");
    check(p.casters.size()==4 && p.casters[1].draw==&f.draws[4],"offscreen shadow caster");
    check(p.main.transparent[0].draw==&f.draws[2] && p.main.transparent[1].draw==&f.draws[3] &&
          p.main.transparent.back().draw==&f.draws[1],"stable back to front transparent order");
    check(p.mirrors.size()==1 && p.mirrors[0].triangles==5,"no mirror feedback");
    const auto key=p.main.opaque.back().sampler();
    check(key.mode==SamplerKey::Mode::Border && key.rgba[2]==60 && key==p.casters.back().sampler() &&
          key==p.mirrors[0].opaque.back().sampler(),"consistent border identity across passes");
    check(p.main.transparent[0].sampler()!=p.main.transparent[1].sampler() &&
          p.main.opaque.front().sampler()!=key,"shared geometry with distinct material samplers");
    auto binding=f.draws.back().bindings.front();
    binding.u_offset=.25f;
    binding.v_offset=-.5f;
    binding.texture_scale=2;
    check(nearest_uv(&binding,.25f,.5f).border_alpha==cutout_reference,
          "border alpha at first texel beyond shifted extent");
    check(nearest_uv(&binding,0,.5f).u==.5f && !nearest_uv(&binding,0,.5f).border_alpha,
          "inside border including zero");
    binding.clamp=true;
    check(sampler_key(binding)==key && nearest_uv(&binding,0,.45f).border_alpha==cutout_reference,
          "explicit border overrides edge clamp");
    binding.border.reset();
    check(sampler_key(binding).mode==SamplerKey::Mode::Edge && nearest_uv(&binding,0,.45f).v==0 &&
          nearest_uv(&binding,1,.45f).u>.99f,"edge sampler bounds");
    binding.clamp=false;
    check(sampler_key(binding).mode==SamplerKey::Mode::Repeat && nearest_uv(&binding,0,.25f).v==.5f,
          "negative UV wrap");
    binding.reverse_u=true;
    binding.u_offset=.125f;
    check(nearest_uv(&binding,.375f,.25f).u==.5f,"mirror reversal before slide and repeat");
    const auto s=p.stats();
    check(s.triangles==6 && s.calls==6 && s.mirror_triangles==5 && s.mirrors==1,"stats");
    auto audit=inspect(f,p);
    check(audit.meshes==1 && audit.vertices==3 && audit.indices==3 && audit.mesh_bytes==3*(sizeof(Vertex)+4),
          "deduplicate meshes");
    check(audit.images==1 && audit.image_bytes==4 && audit.external_textures==1,"image counts");
    f.environment.precipitation_texture="drop.tga";
    f.environment.rain=.5f;
    check(inspect(f,planner.prepare(f)).external_textures==2,"rain sprite dependency");
    f.environment.rain=0;
    check(inspect(f,planner.prepare(f)).external_textures==1,"dry weather skips sprite");
    check(audit.mirror_calls==5 && audit.shadow_triangles==4 && !audit.night_surfaces,"pass counts");
    f.draws.front().ground=true;
    f.draws.front().ground_light=std::make_shared<GroundLight>("tile.LM.bmp",Point3{300,0,-300},300.f);
    check(inspect(f,planner.prepare(f)).external_textures==2,"irradiance texture dependency");
    const Point3 sample{4,8,1};
    const auto gl=sun_matrix(f).point(sample),gpu=sun_matrix(f,true).point(sample);
    check(std::abs(gpu.z-.5f*gl.z-.5f)<1.e-6f && gpu.x==gl.x && gpu.y==gl.y,"light clip depth");
    f.environment=Environment::outdoor(21*3600,0,0);
    check(inspect(f,planner.prepare(f)).night_surfaces==1,"occupied home");
    f.environment=Environment::outdoor(3*3600,0,0);
    check(!inspect(f,planner.prepare(f)).night_surfaces,"closed home");
    f.draws.back().bindings.front().night_active=true;
    check(inspect(f,planner.prepare(f)).night_surfaces==1,"explicit switch");
    f.mirrors.clear();
    f.draws.clear();
    std::weak_ptr<const Mesh> weak=mesh;
    mesh.reset();
    check(weak.expired(),"planner retained prior geometry");
    check(planner.prepare(f).main.visible==0 && planner.prepare(f).mirrors.empty(),"empty overlay frame");
    planner.reset();
}

void errors() {
    const auto bad=std::numeric_limits<float>::quiet_NaN();
    Planner planner;
    auto reject=[&](auto mutate,const char* what) {
        Frame f;
        f.width=640;f.height=360;
        auto m=triangle();
        f.draws.emplace_back().mesh=m;
        mutate(f,*m);
        invalid([&] {const auto& p=planner.prepare(f);inspect(f,p);},what);
    };
    reject([](auto& f,auto&){f.width=0;},"zero width");
    reject([](auto& f,auto&){f.draws[0].bindings.emplace_back().extra_light_maps.resize(4);},
           "more than four light maps");
    reject([](auto& f,auto&){f.camera.forward=f.camera.up;},"parallel camera axes");
    reject([](auto& f,auto&){f.mirrors.push_back({});},"unnamed mirror");
    reject([](auto& f,auto&){f.mirrors.push_back({":mirror/1",{},16,16});f.mirrors.push_back(f.mirrors.front());},
           "duplicate mirror");
    reject([](auto& f,auto&){f.draws[0].mesh.reset();},"null mesh");
    reject([](auto& f,auto&){f.draws[0].ground_light=std::make_shared<GroundLight>("light",Point3{},0.f);},
           "empty lighting region");
    reject([&](auto& f,auto&){f.draws[0].ground_light=std::make_shared<GroundLight>("light",Point3{bad,0,0},2.f);},
           "nonfinite lighting origin");
    reject([](auto& f,auto&){f.draws[0].bindings.resize(2);},"incompatible bindings");
    reject([](auto& f,auto&){f.draws[0].overrides.resize(2);},"incompatible overrides");
    reject([](auto& f,auto&){f.images["invalid"]=std::make_shared<Image>(Image{3,4,{0,1}});},"image size");
    reject([&](auto& f,auto&){f.draws[0].world.m[13]=bad;},"transform");
    reject([&](auto& f,auto&){f.environment.light.z=bad;},"radiance");
    reject([&](auto& f,auto&){f.draws[0].model_origin=Point3{0,bad,0};},"model origin");
    reject([&](auto& f,auto&){f.environment.light_curves.emplace(Environment::LightCurves{}).secondary.y=bad;},"sky light curves");
    reject([](auto& f,auto&){f.contacts.emplace_back().strength=2;},"shadow strength");
    reject([](auto& f,auto&){f.contacts.emplace_back().forward={0,1,0};},"shadow slope");
    reject([](auto& f,auto&){f.contacts.resize(max_contact_shadows+1);},"shadow count");
    reject([&](auto& f,auto&){f.draws[0].bindings.emplace_back().bump=bad;},"offset");
    reject([&](auto& f,auto&){f.ui.text(10,bad,12,"test");},"UI coordinate");
    reject([&](auto& f,auto&){f.ui.text(10,10,12,"test",rgb(0xffffff),20,Overlay::Align::Center,bad);},"UI rotation");
    reject([&](auto& f,auto&){f.ui.triangle({0,0,0},{10,0,10},{bad,0,20},rgb(0xffffff));},"UI triangle coordinate");
    reject([](auto& f,auto&){f.particles.emplace_back().opacity=2;},"particle opacity");
    reject([](auto& f,auto&){f.lights.push_back({{},{1,1,1},-1});},"light radius");
    reject([&](auto&,auto& m){m.vertices[0].v=bad;},"UV");
    reject([](auto&,auto& m){m.indices[0]=4;},"vertex index");
    reject([](auto&,auto& m){m.parts[0].index_count=4;},"partial primitive");
    reject([](auto&,auto& m){m.parts[0].first_index=0xffffffff;},"index overflow");
    reject([](auto&,auto& m){m.parts[0].material=1;},"unknown material");
}
}

int main() try {
    retained_bounds();
    static_ranges();
    long_road();
    mirror_schedule();
    map_passes();
    batched_scenery();
    large_stage_order();
    busy_views();
    layout();
    errors();
    std::cout<<"Renderer-independent draw contract passed\n";
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
