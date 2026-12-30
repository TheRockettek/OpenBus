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
    f.mirrors[0].texture="external";
    check(planner.prepare(f).mirrors[0].triangles==0,"target change prevents recursive mirror samples");
    f.mirrors[0].texture=":mirror/retained";
    f.min_object_size=1;
    check(planner.prepare(f).main.triangles==0,"new primary size threshold invalidates saved view");
    f.min_object_size=0;
    f.mirror_min_pixels=90;
    check(planner.prepare(f).mirrors[0].triangles==0,"mirror pixel size changes retained visibility");
    f.mirrors[0].height=1024;
    check(planner.prepare(f).mirrors[0].triangles==2,"new mirror dimensions refresh per-part culling");
    f.environment.shadows=true;
    check(planner.prepare(f).casters.size()==2,"new shadow request prepares retained casters");
    unsigned published=0;
    std::span<const Packet> early;
    const auto& ordered=planner.prepare_world(f,{},[&](std::span<const Packet> packets) {
        ++published;
        early=packets;
        check(early.size()==2 && early[0].draw==&f.draws[0] && early[1].draw==&f.draws[1],
              "shadow publication includes the current suffix");
    });
    check(published==1 && early.data()==ordered.casters.data() &&
          early.size()==ordered.casters.size(),"one stable caster list across colour ordering");
    invalid([&]{
        planner.prepare_world(f,{},[](auto) {throw std::invalid_argument("caster callback");});
    },"propagate failed shadow publication");
    f.draws[1].casts_shadow=false;
    check(planner.prepare(f).casters.size()==1,"dynamic shadow casters never survive a suffix change");
    f.draws[1].casts_shadow=true;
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

void object_size_fade() {
    Frame f;
    f.width=400; f.height=300;
    f.environment.shadows=false;
    f.mirror_min_pixels=0;
    auto& draw=f.draws.emplace_back();
    draw.mesh=triangle();
    draw.source.layer=Layer::Scenery;
    draw.world=Mat4::translation({0,0,20});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    f.mirrors.push_back({":mirror/fade",f.camera,128,128});
    Planner planner;
    check(planner.prepare(f).main.opaque.front().size_fade==1.f,"zero minimum preserves full coverage");
    const auto b=planner.draw_bounds(0);
    const float ratio=2*b.radius/(b.center.z-b.radius);
    f.min_object_size=ratio/1.25f;
    f.min_mirror_object_size=ratio/1.6f;
    const auto& midway=planner.prepare(f);
    check(std::abs(midway.main.opaque.front().size_fade-.5f)<.001f &&
          midway.main.opaque.front().static_part!=UINT32_MAX,"smooth midpoint retains original material identity");
    check(midway.mirrors[0].opaque.front().size_fade==1.f,"mirror has independent fade threshold");
    check(std::abs(planner.prepare(f).main.opaque.front().size_fade-.5f)<.001f,"retained fade remains stable");
    f.camera.position.z=3;
    const auto closer=planner.prepare(f).main.opaque.front().size_fade;
    check(closer>.5f && closer<=1.f,"approaching increases coverage");
    f.camera.position.z=-2;
    const auto farther=planner.prepare(f).main.opaque.front().size_fade;
    check(farther>=0.f && farther<.5f,"receding decreases coverage");
    f.camera.position.z=-10;
    check(planner.prepare(f).main.opaque.empty(),"original cutoff still culls distant objects");
    f.min_object_size=0;
    check(planner.prepare(f).main.opaque.front().size_fade==1.f,"disabling minimum restores coverage");
}

void generated_lods() {
    Frame f;
    f.width=800; f.height=600;
    f.environment.shadows=false;
    auto full=triangle();
    full->indices.insert(full->indices.end(),{0,1,2});
    full->parts[0].index_count=6;
    auto reduced=triangle();
    unsigned builds=0;
    auto lods=std::make_shared<MeshLods>([&] {
        ++builds;
        MeshLods::Levels levels{};
        levels[0]={reduced,.01f};
        return levels;
    });
    auto& draw=f.draws.emplace_back();
    draw.mesh=full;
    draw.lods=lods;
    draw.source.layer=Layer::Scenery;
    draw.world=Mat4::translation({0,0,100});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    f.mirrors.push_back({":mirror/lod",f.camera,128,128});
    f.mirrors[0].camera.position.z=90;
    Planner planner;
    check(planner.prepare(f).main.triangles==2 && builds==0,"Vanilla never generates LODs");
    f.effects.scenery_lod=1;
    const auto& far=planner.prepare(f);
    check(far.main.triangles==1 && far.main.opaque[0].geometry()==reduced &&
          far.main.opaque[0].static_part==UINT32_MAX && far.main.planning.reused_visibility,
          "distant scenery uses non-retained reduced geometry with cached visibility");
    check(far.mirrors[0].triangles==2 && builds==1,"mirror independently retains near detail");
    f.camera.position.z=60; // inside the retention band for the first level
    check(planner.prepare(f).main.triangles==1,"LOD retained within hysteresis band");
    f.camera.position.z=70;
    check(planner.prepare(f).main.triangles==2,"approaching scenery restores full detail");
    f.camera.position.z=0;
    check(planner.prepare(f).main.triangles==1,"moving away selects simplified geometry again");
    f.camera.position.z=45;
    f.environment.shadows=true;
    const auto& shadowed=planner.prepare(f);
    check(shadowed.main.triangles==1 && shadowed.casters.size()==1 &&
          shadowed.casters[0].geometry()==full && shadowed.casters[0].part->index_count==6,
          "colour reduction preserves full detail shadow casters");
    f.effects.scenery_lod=0;
    check(planner.prepare(f).main.triangles==2 && builds==1,"disabling LOD restores retained Vanilla");

    auto joined=triangle();
    joined->indices={0,1,2,0,1,2,0,1,2,0,1,2};
    joined->parts={{0,6,0},{6,6,0}};
    auto compact=triangle();
    compact->indices={0,1,2,0,1,2};
    compact->parts={{0,3,0},{3,3,0}};
    draw.mesh=joined;
    draw.lods=std::make_shared<MeshLods>([compact] {
        MeshLods::Levels levels{};
        levels[0]={compact,0};
        return levels;
    });
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    f.camera.position.z=0;
    f.environment.shadows=false;
    f.effects.scenery_lod=1;
    const auto& combined=planner.prepare(f);
    check(combined.main.triangles==2 && combined.main.opaque.size()==1 &&
          combined.main.opaque[0].geometry()==compact && combined.main.opaque[0].part->index_count==6,
          "merged source sections map to a contiguous LOD range");
    f.effects.scenery_lod=0;
    const auto& restored=planner.prepare(f);
    check(restored.main.triangles==4 && restored.main.opaque[0].part->index_count==12,
          "cached original merged range survives variant selection");
}

void turning_in_place() {
    Frame f;
    f.width=400; f.height=300; f.camera.aspect=1;
    f.environment.shadows=false;
    auto small=triangle();
    auto wide=triangle();
    for(int i=0;i<3;++i) {
        auto vertex=small->vertices[std::size_t(i)];
        vertex.position.x+=48;
        wide->vertices.push_back(vertex);
    }
    wide->indices.insert(wide->indices.end(),{3,4,5});
    wide->parts.push_back({3,3,0});
    // Both sections share a visible enclosing sphere. Only the second
    // section crosses the right edge as the main and mirror cameras turn.
    auto& road=f.draws.emplace_back();
    road.mesh=wide;
    road.source.layer=Layer::Roads;
    road.world=Mat4::translation({0,0,60});
    for(float side:{-1.f,1.f}) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=small;
        draw.world=Mat4::translation({side,0,8});
        draw.model_origin=draw.world.point({});
    }
    for(int i=0;i<640;++i) {
        auto& draw=f.draws.emplace_back();
        draw.mesh=small;
        draw.world=Mat4::translation({0,0,10+float(i%7)});
        draw.model_origin=draw.world.point({});
    }
    // At a distant side plane even a few microradians of suspension
    // movement can reveal a previously hidden object. Locate that edge
    // with the actual projection instead of assuming a particular libm.
    auto& boundary=f.draws.emplace_back();
    boundary.mesh=small;
    float low=0,high=400;
    const auto radius=bounds(*small).radius;
    for(int i=0;i<26;++i) {
        const float x=(low+high)*.5f;
        if(f.camera.visible({x,0,300},radius)) low=x;
        else high=x;
    }
    boundary.world=Mat4::translation({high,0,300});
    auto tiny_turn=f.camera;
    tiny_turn.forward.x=.000008f;
    check(!f.camera.visible({high,0,300},radius) && tiny_turn.visible({high,0,300},radius),
          "tiny turn crosses the side plane");
    auto& edge=f.draws.emplace_back();
    edge.mesh=small;
    edge.world=Mat4::translation({-8,0,14});
    f.mirrors.push_back({":mirror/turn",f.camera,160,160});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),f.draws.size()-1);
    Planner retained;
    auto verify=[&] {
        const auto& result=retained.prepare(f);
        Planner fresh;
        const auto& expected=fresh.prepare(f);
        auto compare=[](const ViewPlan& a,const ViewPlan& b) {
            check(a.triangles==b.triangles && a.visible==b.visible && a.culled==b.culled &&
                  a.opaque.size()==b.opaque.size(),"unchanged origin updates visibility");
            for(std::size_t i=0;i<a.opaque.size();++i) {
                const auto &p=a.opaque[i], &q=b.opaque[i];
                check(p.draw==q.draw && p.distance==q.distance && p.static_part==q.static_part &&
                      p.part->first_index==q.part->first_index && p.part->index_count==q.part->index_count,
                      "turning camera preserves exact range, distance and order");
            }
        };
        compare(result.main,expected.main);
        compare(result.mirrors[0],expected.mirrors[0]);
        return result.main.planning;
    };
    for(float turn:{0.f,-.000004f,.000008f,-.000001f,0.f,.001f,.22f,.221f,-.31f,0.f}) {
        f.camera.forward={turn,0,1};
        f.mirrors[0].camera.forward={-turn,0,1};
        verify();
    }
    // A small displacement breaks an authored tie in opposite directions.
    // Repeated poses also exercise materialization after rebuilding keys.
    for(float shift:{-.002f,-.002f,-.002f,.002f,.002f,.002f,0.f,0.f,0.f}) {
        f.camera.position.x=shift;
        verify();
    }
    f.camera.position.y=.02f;
    check(verify().copied_packets,"a vertical shift preserves a sorted tie and refreshes distances");
    f.camera.position.x=.002f;
    check(!verify().copied_packets,"a split tie invalidates the prior packet ordering");
    f.min_object_size=f.min_mirror_object_size=.1f;
    verify();
    f.camera.forward={.4f,0,1};
    f.mirrors[0].camera=f.camera;
    verify();
    f.min_object_size=f.min_mirror_object_size=0;
    f.camera.position.x=2.f;
    verify();
}

void recycled_mesh_address() {
    Frame f;
    f.width=400; f.height=300; f.environment.shadows=false;
    Planner planner;
    auto storage=triangle();
    auto& draw=f.draws.emplace_back();
    draw.world=Mat4::translation({0,0,5});
    // Give each publication a distinct lifetime at the same memory address.
    // Retire the owner before changing the storage, as a pool would do.
    const auto publish=[&] {
        draw.mesh=std::shared_ptr<const Mesh>(storage.get(),[](const Mesh*){});
    };
    publish();
    check(planner.prepare(f).main.triangles==1,"first pooled mesh is visible");
    draw.mesh.reset();
    for(auto& v:storage->vertices) v.position.x+=50;
    publish();
    check(planner.prepare(f).main.triangles==0,"recycled address uses new bounds before a cache sweep");
    draw.mesh.reset();
    storage->indices[0]=100;
    publish();
    invalid([&]{planner.prepare(f);},"recycled geometry must still be validated");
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
              view->opaque[0].part->index_count==9 && view->opaque[1].part->first_index==12 &&
              view->opaque[0].static_part==UINT32_MAX,
              "combine contiguous ranges without filling an index gap");
    }
    check(mesh->parts.front().index_count==3 && p.casters.size()==4,
          "view batching leaves mesh and shadow ranges intact");
    const auto publish=[&]{
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),1);
    };
    publish();
    for(int i=0;i<3;++i) {
        const auto& frame=planner.prepare(f);
        check(frame.main.opaque.size()==2 && frame.mirrors[0].opaque.size()==2 &&
              frame.main.opaque[0].part->index_count==9 && frame.main.opaque[0].static_part==0 &&
              frame.main.opaque[1].static_part==3 && frame.mirrors[0].opaque[1].static_part==3 &&
              frame.casters.size()==4,
              "retained matching sections combine independently in both views");
    }
    d.bindings.resize(3);
    d.bindings[1].reverse_u=true;
    d.freeze_materials();
    publish();
    check(planner.prepare(f).stats().calls==4,"different frozen bindings break a run");
    check(planner.prepare(f).mirrors[0].opaque.size()==4,
          "replacement prefix invalidates adjacent material matches");
    const auto different=d.shared_materials;
    d.edit_materials();
    d.bindings[1].reverse_u=false;
    d.freeze_materials();
    publish();
    check(planner.prepare(f).stats().calls==2,
          "same mesh with a new immutable material set combines again");
    d.shared_materials=different;
    publish();
    check(planner.prepare(f).stats().calls==4,
          "restored paint reselects its own comparison results");
    d.shared_materials.reset();
    publish();
    check(planner.prepare(f).stats().calls==2,
          "original mesh materials replace frozen bindings");
    d.bindings.resize(3);
    d.bindings[1].depth_test=false;
    publish();
    check(planner.prepare(f).stats().calls==4,
          "mutable override bypasses original material results");
    d.bindings[1].depth_test=true;
    publish();
    check(planner.prepare(f).stats().calls==2,
          "mutable override at the same address is reevaluated");
    f.static_prefix.reset();
    d.edit_materials();
    d.bindings.clear();
    d.overrides=mesh->materials;
    d.overrides[1].blend=true;
    const auto& split=planner.prepare(f);
    check(split.stats().calls==4 && split.main.passes.size()==3,
          "blended override retains authored pass boundaries");
    d.overrides[1].texture=f.mirrors[0].texture;
    d.freeze_materials();
    publish();
    for(int i=0;i<2;++i) {
        const auto& mirror=planner.prepare(f);
        check(mirror.main.transparent.size()==1 && mirror.mirrors[0].transparent.empty(),
              "retained blend decisions still exclude reflected mirror glass");
        f.camera.position.x+=.1f;
        f.mirrors[0].camera.position.x+=.1f;
    }
    d.edit_materials();
    d.overrides[1].texture=mesh->materials[1].texture;
    d.overrides[1].blend=false;
    d.overrides[1].power=2;
    publish();
    const auto& opaque=planner.prepare(f);
    check(opaque.stats().calls==4 && opaque.main.transparent.empty() &&
          opaque.mirrors[0].opaque.size()==4,"material override splits opaque ranges after republication");
}

void static_occlusion() {
    Frame f;
    f.width=480; f.height=300; f.camera.aspect=1.6f;
    f.mirrors.push_back({":mirror/wall",f.camera,256,256});
    auto panel=triangle();
    panel->vertices={{{-5,-4,8}},{{-5,4,8}},{{5,4,8}},{{5,-4,8}}};
    panel->indices={0,1,2,0,2,3};
    panel->parts={{0,6,0}};
    const auto mesh=triangle();
    auto add=[&](std::shared_ptr<const Mesh> shape, Point3 origin) {
        auto& d=f.draws.emplace_back();
        d.mesh=std::move(shape);
        d.source.layer=Layer::Scenery;
        d.stage=RenderStage::Scenery2;
        d.world=Mat4::translation(origin);
    };
    add(panel,{});
    add(mesh,{0,0,25});
    add(mesh,{0,0,5});
    add(mesh,{15.5f,0,25});
    add(mesh,{0,0,25}); // dynamic suffix
    auto publish=[&]{
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),4);
    };
    publish();
    Planner planner;
    const auto& baseline=planner.prepare(f);
    const auto shadows=baseline.casters.size();
    check(baseline.main.opaque.size()==5 && shadows>=2,"occlusion fixture");
    f.static_occlusion=true;
    const auto hidden=[&](std::size_t count) {
        const auto& p=planner.prepare(f);
        check(p.main.occluded==count &&
              p.main.opaque.size()+p.main.transparent.size()==5-count,"opaque coverage count");
        if(count)
            check(std::ranges::none_of(p.main.opaque,[&](const auto& packet) {
                return packet.draw==&f.draws[1];
            }),"only the fully covered immutable draw may be removed");
    };
    hidden(1);
    check(planner.prepare(f).casters.size()==shadows && planner.prepare(f).mirrors[0].occluded==1,
          "color occlusion leaves shadow selection intact");
    f.camera.position.x=.25f;
    hidden(1);
    f.camera.position.x=8;
    const auto& moved=planner.prepare(f);
    check(moved.main.occluded==0 && moved.mirrors[0].occluded==1,
          "motion invalidates the primary independently of the mirror");
    f.camera.position.x=0;
    f.camera.near_plane=.001f;
    hidden(0);
    f.camera.near_plane=Camera{}.near_plane;
    hidden(1);
    f.draws[0].overrides=panel->materials;
    f.draws[0].overrides[0].blend=true;
    publish(); hidden(0);
    f.draws[0].overrides[0].blend=false;
    f.draws[0].overrides[0].texture=":mirror/wall";
    publish(); hidden(0);
    f.draws[0].overrides.clear();
    f.draws[0].bindings.resize(1);
    f.draws[0].bindings[0].depth_write=false;
    publish(); hidden(0);
    f.draws[0].bindings[0].depth_write=true;
    f.draws[1].bindings.resize(1);
    f.draws[1].bindings[0].depth_test=false;
    publish(); hidden(0);
    f.draws[1].bindings[0].depth_test=true;
    f.draws[0].overrides=panel->materials;
    f.draws[0].overrides[0].alpha_test=true;
    publish(); hidden(0);
    f.draws[0].overrides[0].alpha_test=false;
    f.draws[0].world=Mat4::scale({-1,1,1});
    publish(); hidden(0);
    f.draws[0].overrides[0].double_sided=true;
    publish(); hidden(1);
    // Reuse the mesh and its face candidates with a different transform.
    f.draws[0].world=Mat4::translation({14,0,0});
    publish();
    check(planner.prepare(f).main.occluded==0,"wall location follows the instance");
    f.draws[0].world=Mat4{};
    publish(); hidden(1);
    f.static_occlusion=false;
    hidden(0);
    f.static_occlusion=true;
    f.static_prefix.reset();
    hidden(0);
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
    f.effects.scenery_lod=2;
    check(count(169)==3 && count(170)==0,"LOD preference refreshes capped mirrors once");
    f.effects.scenery_lod=0;
    check(count(171)==3,"Vanilla restoration refreshes every mirror");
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

    // The complete draw is deep inside both views, but each of its parts
    // is too small at low detail. Empty sections never produce packets.
    f.mirrors[0].camera=f.camera;
    auto sections=std::make_shared<Mesh>(*split);
    sections->parts.push_back({6,0,0});
    f.draws[0].mesh=sections;
    f.draws[0].world=Mat4::translation({-50,0,250});
    f.min_object_size=f.min_mirror_object_size=.02f;
    const auto& tiny=planner.prepare(f);
    check(tiny.main.visible==1 && !tiny.main.triangles && tiny.mirrors[0].visible==1 &&
          !tiny.mirrors[0].triangles,"contained spheres preserve part size filters");
    f.min_object_size=f.min_mirror_object_size=0;
    const auto& detailed=planner.prepare(f);
    check(detailed.main.triangles==2 && detailed.mirrors[0].triangles==2 &&
          detailed.main.opaque.size()==2 && detailed.mirrors[0].opaque.size()==2,
          "contained parts with disabled size filters");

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
    f.environment.shadows=false;
    f.mirrors.push_back({":mirror/order",f.camera,256,192});
    auto mesh=triangle();
    std::vector<std::size_t> expected;
    for(std::size_t i=0;i<6145;++i) {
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
    for (std::size_t count : {191u,192u,193u,700u,6101u,6145u}) {
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),count);
        for (float x:{0.f,.125f,.125f,.125f,.125f,.25f}) {
            f.camera.position.x=x;
            f.mirrors[0].camera.position.x=-x;
            const auto& current=planner.prepare(f);
            for(const auto* view:{&current.main,&current.mirrors[0]}) {
                actual.clear();
                for (const auto& packet : view->opaque) {
                    auto i=static_cast<std::size_t>(packet.draw-f.draws.data());
                    actual.push_back(i);
                    check(packet.static_part==(i<count?i:UINT32_MAX),"prefix section follows the draw");
                }
                check(actual==expected && view->triangles==expected.size() && view->visible==expected.size(),
                      "partitioned views merge equal distances and dynamic suffixes in authored order");
            }
        }
    }
    // A bad stage can fail on either side of a partition. The planner
    // must join both and accept a repaired, freshly published prefix.
    for(auto i:{1u,6124u}) {
        f.draws[i].stage=static_cast<RenderStage>(99);
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),f.draws.size());
        bool failed=false;
        try { planner.prepare(f); }
        catch(const std::out_of_range&) { failed=true; }
        check(failed,"bad stage propagates through busy views");
        f.draws[i].stage=RenderStage::Scenery2;
        f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),f.draws.size());
        check(planner.prepare(f).main.opaque.size()==expected.size(),"restart after failed partition");
    }
    // A long invisible leading tile should move the split between workers.
    // Keep the last partial chunk and every tie in original source order.
    constexpr std::size_t hidden=1703;
    for(std::size_t i=0;i<hidden;++i) {
        f.draws[i].world.m[12]=10000;
        f.draws[i].model_origin->x=10000;
    }
    std::erase_if(expected,[](std::size_t i) { return i<hidden; });
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),f.draws.size());
    for(float z:{0.f,.25f,.5f,.75f,0.f}) {
        f.camera.position.z=f.mirrors[0].camera.position.z=z;
        const auto& current=planner.prepare(f);
        for(const auto* view:{&current.main,&current.mirrors[0]}) {
            actual.clear();
            for(const auto& packet:view->opaque)
                actual.push_back(static_cast<std::size_t>(packet.draw-f.draws.data()));
            check(actual==expected && view->culled==hidden && view->visible==expected.size(),
                  "uneven visible workload preserves every packet across changing worker splits");
        }
    }
}

void interleaved_passes() {
    Frame f;
    f.width=512; f.height=384; f.camera.aspect=4.f/3;
    f.environment.shadows=false;
    const auto plain=triangle(), panels=triangle();
    panels->materials.emplace_back().blend=true;
    panels->indices={0,1,2,0,1,2,0,1,2,0,1,2};
    panels->parts={{0,3,0},{3,3,0},{6,3,1},{9,3,0}};
    constexpr std::size_t fixed=900;
    f.draws.resize(fixed+36);
    for(std::size_t i=0;i<f.draws.size();++i) {
        auto& d=f.draws[i];
        d.source.layer=Layer::Scenery;
        d.stage=i%3 ? RenderStage::Scenery2 : RenderStage::Splines;
        d.mesh=i%5 ? plain : panels;
        const float z=5+static_cast<float>((i*59)%91);
        d.model_origin=Point3{0,0,z};
        d.world=Mat4::translation(*d.model_origin);
    }
    f.mirrors.push_back({":mirror/held",f.camera,128,96});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),fixed);
    Planner planner;
    // Compare passes as well as packet lists. A moving item can split a
    // retained pass, join its neighbours or land on the same authored key.
    auto compare=[](const ViewPlan& a,const ViewPlan& b) {
        check(a.visible==b.visible && a.triangles==b.triangles && a.passes.size()==b.passes.size(),
              "retained order preserves stage and pass counts");
        for(std::size_t i=0;i<a.passes.size();++i) {
            const auto &u=a.passes[i], &v=b.passes[i];
            check(u.first==v.first && u.count==v.count && u.stage==v.stage && u.blend==v.blend,
                  "split and joined pass boundaries");
            const auto left=a.packets(u),right=b.packets(v);
            for(std::size_t j=0;j<left.size();++j) {
                const auto &p=left[j], &q=right[j];
                check(p.draw==q.draw && p.static_part==q.static_part && p.distance==q.distance &&
                      p.part->material==q.part->material && p.part->first_index==q.part->first_index &&
                      p.part->index_count==q.part->index_count,"unchanged merged ranges among moving actors");
            }
        }
    };
    for(std::size_t step=0;step<24;++step) {
        for(std::size_t i=fixed;i<f.draws.size();++i) {
            auto& d=f.draws[i];
            const float z=1+static_cast<float>((i*3+step*11)%109);
            d.model_origin=Point3{0,0,z};
            d.world=Mat4::translation(*d.model_origin);
            d.overrides=d.mesh->materials;
            d.overrides[0].blend=(step+i)%3==1;
        }
        if(step==9) f.camera.position.z=12;
        if(step==16) {
            f.draws[0].world=Mat4::translation({0,0,-100});
            f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),fixed);
        }
        f.batch_opaque_scenery=step%2==1;
        const std::array<std::uint8_t,1> mask{static_cast<std::uint8_t>(step%4!=0)};
        const auto& actual=planner.prepare(f,mask);
        const auto& counts=actual.main.planning;
        check(counts.groups>0 && (step!=0 || (counts.candidates==fixed && counts.partitions>0)),
              "record the initial prefix work independently of packet counts");
        if(step>=2 && step<9)
            check(counts.reused_visibility && counts.reused_order && counts.copied_packets &&
                  counts.candidates==0,"report reused order and materialized packets");
        if(!mask[0])
            check(!actual.mirrors[0].planning.groups && !actual.mirrors[0].planning.copied_packets,
                  "clear planner counters for a skipped mirror");
        Planner fresh;
        const auto& reference=fresh.prepare(f,mask);
        compare(actual.main,reference.main);
        compare(actual.mirrors[0],reference.mirrors[0]);
    }
}

void narrow_mirrors() {
    Frame f;
    f.width=400; f.height=300;
    f.environment.shadows=false;
    f.camera.aspect=1;
    f.camera.far_plane=550;
    f.draws.resize(2150);
    auto mesh=triangle();
    for(auto& d:f.draws) {
        d.mesh=mesh;
        d.world=Mat4::translation({-800,0,-200});
    }
    // These objects enter the frustum through a different plane each.
    // A narrow mirror with no visible objects must still refresh its list.
    f.draws[0].world=Mat4::translation({0,0,554});
    f.draws[1].world=Mat4::translation({30,0,300});
    f.draws[2].world=Mat4::translation({6,0,12});
    f.draws.back().world=Mat4::translation({0,0,50});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),2149);
    auto& mirror=f.mirrors.emplace_back();
    mirror.texture=":mirror/edge";
    mirror.width=mirror.height=256;
    Planner indexed,reference;
    const auto compare=[&](Point3 position,Point3 forward,float fov) {
        f.camera.position=position;
        f.camera.forward=forward;
        mirror.camera=f.camera;
        mirror.camera.vertical_fov=fov;
        Frame plain=f;
        plain.static_prefix.reset();
        const auto& full=reference.prepare(plain);
        const auto& actual=indexed.prepare(f);
        const auto same=[&](const ViewPlan& a,const ViewPlan& b) {
            check(a.visible==b.visible && a.culled==b.culled && a.triangles==b.triangles &&
                  a.opaque.size()==b.opaque.size(),"moving narrow view matches exact workload");
            for(std::size_t i=0;i<a.opaque.size();++i)
                check(a.opaque[i].draw-f.draws.data()==b.opaque[i].draw-plain.draws.data() &&
                      a.opaque[i].distance==b.opaque[i].distance,"moving view preserves packet order");
        };
        same(actual.main,full.main);
        same(actual.mirrors.front(),full.mirrors.front());
    };
    compare({},{0,0,1},8);
    compare({0,0,5},{0,0,1},8);
    compare({},{.035f,0,1},8);
    compare({5,0,0},{0,0,1},8);
    compare({5,0,0},{0,0,1},35);
    compare({},{0,1,1},8);
    compare({},{0,-1,1},8);
    compare({-800,0,-220},{0,0,1},8);
    compare({17000,0,-220},{0,0,1},8);
    for(unsigned flags=1;flags<4;++flags) {
        f.spatial_culling=(flags&1)!=0;
        f.mirror_hierarchy=(flags&2)!=0;
        compare({},{0,0,1},8);
        compare({5,0,0},{.035f,0,1},35);
        compare({-800,0,-220},{0,0,1},8);
        compare({17000,0,-220},{0,0,1},8);
    }
    compare({},{0,0,1},8);
}

void moving_casters() {
    Frame f;
    f.width=400; f.height=300;
    const auto mesh=triangle();
    f.draws.resize(2201);
    for(std::size_t i=0;i<f.draws.size();++i) {
        auto& draw=f.draws[i];
        draw.mesh=mesh;
        draw.world=Mat4::translation({0,0,float(i)-1000});
        draw.casts_shadow=i%5!=0;
    }
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),2200);
    Planner indexed,reference;
    const auto compare=[&](float position,Point3 sun) {
        f.camera.position={0,0,position};
        f.environment.sun=sun;
        f.environment.shadows=true;
        f.draws.back().casts_shadow=true;
        f.draws.back().world=Mat4::translation({0,0,position+2});
        Frame plain=f;
        plain.static_prefix.reset();
        const auto& full=reference.prepare(plain);
        const auto& actual=indexed.prepare(f);
        check(actual.main.triangles==full.main.triangles && !full.casters.empty() &&
              actual.casters.size()==full.casters.size(),"indexed shadow volume matches full scan");
        for(std::size_t i=0;i<full.casters.size();++i) {
            const auto& a=actual.casters[i];
            const auto& b=full.casters[i];
            check(a.draw-f.draws.data()==b.draw-plain.draws.data() && a.distance==b.distance &&
                  a.part==b.part,"moving shadow caster order and exact distance");
        }
    };
    compare(0,{0,0,1});
    compare(24,{0,0,1});
    compare(24,{0,1,0});
    compare(-24,{0,0,1});
    compare(-25,{0,0,1});
    f.environment.shadows=false;
    check(indexed.prepare(f).casters.empty(),"shadow range is idle with shadows disabled");
    compare(600,{0,0,1});
    f.draws[1].world=Mat4::translation({0,0,610});
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),2200);
    compare(600,{0,0,1});
    indexed.reset();
    compare(600,{0,1,0});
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
    f.draws.resize(2400);
    for(std::size_t i=30;i<f.draws.size();++i) {
        f.draws[i].mesh=mesh;
        f.draws[i].world=Mat4::translation({10000,0,3});
        f.draws[i].casts_shadow=false;
    }
    f.static_prefix=std::make_shared<const Frame::StaticPrefix>(&f,f.draws.data(),22);
    const auto& busy=planner.prepare(f);
    check(sequence(busy.main)==main,"busy primary packet order");
    for(std::size_t i=0;i<mirrors.size();++i)
        check(sequence(busy.mirrors[i])==mirrors[i],"parallel mirror packet order");
    const std::array<std::uint8_t,3> mask{1,0,1};
    const auto& skipped=planner.prepare(f,mask);
    check(!skipped.mirrors[1].updated && skipped.mirrors[1].passes.empty(),"parallel skip");
    check(sequence(skipped.mirrors[0])==mirrors[0] && sequence(skipped.mirrors[2])==mirrors[2],"parallel reuse");
    f.environment.shadows=true;
    for(bool enabled:{true,false,true}) {
        f.draws[25].casts_shadow=enabled;
        const auto casters=[&](std::span<const Packet> packets) {
            std::vector<std::pair<std::size_t,float>> ids;
            for(const auto& packet:packets)
                ids.emplace_back(packet.draw-f.draws.data(),packet.distance);
            return ids;
        };
        const auto expected=casters(planner.prepare(f,mask).casters);
        check(expected.size()==(enabled?15:14),"serial busy shadow count");
        for(int i=0;i<3;++i) {
            unsigned published=0,reflected=0;
            std::span<const ViewPlan> ready;
            const auto& split=planner.prepare_world(f,mask,[&](auto packets) {
                ++published;
                check(casters(packets)==expected,"early caster order and distances");
            },[&](std::span<const ViewPlan> views) {
                ++reflected;
                ready=views;
                check(views.size()==3 && views[0].updated && !views[1].updated && views[2].updated &&
                      views[1].passes.empty() && sequence(views[0])==mirrors[0] &&
                      sequence(views[2])==mirrors[2],"publish only complete reflected views");
            });
            check(published==1 && casters(split.casters)==expected &&
                  sequence(split.main)==main,"concurrent shadow and colour plans");
            check(reflected==1 && ready.data()==split.mirrors.data() &&
                  ready.size()==split.mirrors.size(),"one stable mirror publication");
        }
        f.environment.shadows=false;
        check(planner.prepare(f,mask).casters.empty(),"disable shadows after an early pass");
        f.environment.shadows=true;
    }
    invalid([&]{
        planner.prepare_world(f,mask,[](auto) { throw std::invalid_argument("cancel shadows"); });
    },"propagate failed concurrent publication");
    invalid([&]{
        planner.prepare_world(f,mask,{},[](auto) { throw std::invalid_argument("cancel mirrors"); });
    },"propagate failed mirror publication");
    const std::array<std::uint8_t,3> skip{};
    unsigned skipped_publications=0;
    planner.prepare_world(f,skip,{},[&](auto views) {
        ++skipped_publications;
        check(views.size()==3 && std::ranges::none_of(views,&ViewPlan::updated),
              "skipped mirrors are ready without waiting for a view worker");
    });
    check(skipped_publications==1,"publish fully skipped mirrors once");
    f.draws[25].model_origin=Point3{0,0,15};
    const auto& changed=planner.prepare(f);
    check(sequence(changed.main).front().first==25 &&
          sequence(changed.mirrors[1]).front().first==25,
          "changed suffix sorts ahead of the cached prefix even after a skipped mirror");
    f.draws[25].model_origin=Point3{0,0,3};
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
    const auto indexed_ui=[&](auto mutate,const char* where) {
        reject([&](auto& f,auto&){
            auto overlay=std::make_shared<OverlayMesh>();
            overlay->vertices.resize(3);
            overlay->indices={0,1,2};
            overlay->batches.push_back({0,3,0,0,640,360,{},{}});
            mutate(*overlay);
            f.ui.mesh=std::move(overlay);
        },where);
    };
    indexed_ui([&](auto& ui){ui.vertices[1].u=bad;},"UI mesh coordinate");
    indexed_ui([](auto& ui){ui.indices.back()=3;},"UI mesh index");
    indexed_ui([](auto& ui){ui.batches[0].count=2;},"UI mesh incomplete triangle");
    indexed_ui([](auto& ui){ui.batches[0].first=0xffffffff;},"UI mesh triangle overflow");
    indexed_ui([](auto& ui){ui.batches[0].left=-1;},"UI mesh negative scissor");
    indexed_ui([](auto& ui){ui.batches[0].bottom=361;},"UI mesh scissor bounds");
    indexed_ui([](auto& ui){ui.batches[0].atlas=std::make_shared<Image>();},"UI mesh invalid atlas");
    indexed_ui([](auto& ui){
        ui.batches[0].image="other";
        ui.batches[0].atlas=std::make_shared<Image>(Image{1,1,{0,0,0,255}});
    },"UI mesh ambiguous texture");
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
    object_size_fade();
    generated_lods();
    turning_in_place();
    recycled_mesh_address();
    static_ranges();
    static_occlusion();
    long_road();
    mirror_schedule();
    map_passes();
    batched_scenery();
    large_stage_order();
    interleaved_passes();
    narrow_mirrors();
    moving_casters();
    busy_views();
    layout();
    errors();
    std::cout<<"Renderer-independent draw contract passed\n";
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
