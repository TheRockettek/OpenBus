#include "app/landscape.hpp"
#include "assets/depot_sites.hpp"
#include "assets/standins.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::app;

void check(bool value,const std::string& what) {
    if (!value) throw std::runtime_error(what);
}
void write(const fs::path& file,std::string_view data) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file,std::ios::binary);
    check(bool(out << data),"write fixture");
}
void grid(const fs::path& file) {
    std::ofstream out(file,std::ios::binary);
    auto word = [&](std::uint32_t n) {
        for (int i=0;i<32;i+=8) out.put(static_cast<char>((n>>i)&255));
    };
    word(60);
    for (int i=0;i<61*61;++i) word(std::bit_cast<std::uint32_t>(1.f));
    check(bool(out),"write grid");
}
struct Fixture {
    fs::path root = fs::temp_directory_path() /
      ("omsi-depot-site-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path map = root/"maps/Test";
    Fixture() {
        check(fs::create_directory(root),"test directory");
        write(map/"global.cfg","[description]\n[repair_time_min]\n99\n[end]\n[repair_time_min]\n4.5\n"
              "[map]\n0\n0\ntile.map\n[map]\n1\n0\nother.map\n"
              "[entrypoints]\n1\n-1\n0\n0\n100\n1\n100\n0\n0\n0\n1\n0\nGarage\n");
        write(map/"tile.map","[version]\n14\n[terrain]\n"
              "[object]\n0\nSceneryobjects\\garage.sco\n14\n100\n100\n0\n45\n0\n0\n0\n"
              "[object]\n0\nSceneryobjects\\pump.sco\n15\n298\n180\n0\n0\n0\n0\n0\n"
              "[object]\n0\nSceneryobjects\\other.sco\n16\n140\n120\n0\n0\n0\n0\n0\n");
        write(map/"other.map","[version]\n14\n[terrain]\n"
              "[object]\n0\nSceneryobjects\\lights.sco\n17\n90\n80\n0\n0\n0\n0\n0\n");
        grid(map/"tile.map.terrain");
        grid(map/"other.map.terrain");
        write(root/"Sceneryobjects/garage.sco","[depot]\n[boundingbox]\n2\n40\n5\n0\n0\n2.5\n");
        write(root/"Sceneryobjects/pump.sco","[petrolstation]\n[nocollision]\n[mesh]\npump.x\n");
        write(root/"Sceneryobjects/lights.sco","[petrolstation]\n[nocollision]\n[surface]\n"
              "[maplight]\n9\n2.5\n5.5\n0.5\n0.45\n0.4\n10\n[mesh]\nabsent.o3d\n");
        write(root/"Sceneryobjects/other.sco","  [depot]\n  [petrolstation]\n[fixed]\n");
        write(root/"Sceneryobjects/model/pump.x","xof 0303txt 0032\n"
              "Mesh pump { 3; -3;0;-2;, 3;0;4;, 0;6;0;; 1;3;0,1,2;; }");
    }
    ~Fixture() { std::error_code ec; fs::remove_all(root,ec); }
};
void synthetic() {
    Fixture f;
    const Content c(f.root);
    assets::Library library(c);
    Selection s;
    s.map = f.map;
    Options options;
    options.headless = true;
    options.range = 300;
    Landscape scene(c,s,options,library);
    check(scene.repair_time_min==4.5f,"map repair time");
    const auto origin = scene.spawn(0).position;
    const auto list=scene.service_sites(0), other=scene.service_sites(1);
    check(scene.loaded.empty() && scene.revision==0 && list.size()==2 && other.size()==1,
          "list without streaming a scene");
    const auto& lamp=other.front();
    const auto point=lamp.world.point(lamp.centre);
    check(lamp.petrolstation && lamp.approximate && lamp.size.x==24 && lamp.size.y==6.5f &&
          point.x==399 && point.y==4.25f && point.z==82.5f,"lamp-centred estimate in second tile");
    scene.stream(origin);
    const auto& r = scene.loaded.at(0);
    check(r.geometry.empty() && r.depots.size()==2,"display-free service triggers");
    const auto& garage = r.depots.front();
    const auto& pump = r.depots.back();
    check(garage.depot && !garage.petrolstation && garage.size.z==40 && garage.centre.y==2.5f,
          "SCO dimensions and tag");
    check(!pump.depot && pump.petrolstation && !pump.approximate && pump.size.x==6 && pump.size.y==6 &&
          pump.size.z==6 && pump.centre.z==1,"visual envelope for no-collision station");
    const auto& live=scene.loaded.at(1);
    check(live.depots.size()==1 && live.depots.front().world.point(lamp.centre).x==point.x &&
          scene.service_sites(1).front().id==lamp.id,"workshop listing matches stream");
    check(scene.on_depot(Mat4::translation({point.x,1,point.z}),{2,3,12},{0,1.5f,0}),"unavailable station trigger");
    const Point3 small{1,1,1};
    check(scene.on_depot(Mat4::translation(origin),small,{0,2,0}),"body origin");
    check(!scene.on_depot(Mat4::translation({110,2,90}),small,{}),"rotated separating axis");
    check(scene.on_depot(Mat4::translation({110,2,110}),small,{}),"rotated site length");
    check(!scene.on_depot(Mat4::translation({100,7,100}),small,{}),"vertical separation");
    check(scene.on_depot(Mat4::translation({297,2,181}),small,{}),"petrol area");
    check(!scene.on_depot(Mat4::translation({300.25f,2,181}),small,{}),"current tile restriction");
    check(!scene.on_depot(Mat4::translation({140,2,120}),small,{}),"ignore indented sample tags");
    check(assets::boxes_overlap({},small,{},Mat4::translation({1,0,0}),small,{}),"touching boxes");
    check(!assets::boxes_overlap({},small,{},Mat4::translation({1.01f,0,0}),small,{}),"box separation");
    check(!assets::boxes_overlap({},{},{},{},small,{}),"ignore missing dimensions");
    const auto tilted=Mat4::rotation({1,0,0},std::numbers::pi_v<float>*.25f);
    check(assets::boxes_overlap(tilted,{1,1,40},{},Mat4::translation({0,-8,8}),small,{}),"pitched station");
    check(!assets::boxes_overlap(tilted,{1,1,40},{},Mat4::translation({0,8,8}),small,{}),"pitched clearance");
    options.inspect_frame=true;
    Landscape visible(c,s,options,library);
    visible.stream(origin);
    const auto canopy=visible.substitutes.at(lamp.file);
    check(canopy && !canopy->indices.empty() && canopy->indices.size()<5000,"compact pump model");
    render::validate(*canopy);
    check(!assets::standin_bindings(*canopy).empty(),"canopy light strips");
    for (const auto& vertex:canopy->vertices) {
        const auto p=vertex.position;
        if (p.y>.05f && p.y<4.2f) check(std::abs(p.z-lamp.centre.z)>2.f,"open bus lane");
    }
    check(visible.loaded.at(1).tile.surfaces.size()==0,"no drivable roof");
    render::Frame snapshot;
    snapshot.camera.position=origin;
    visible.render_static(snapshot);
    for(std::size_t i=0;i<2;++i) {
        const auto& region=visible.loaded.at(i);
        const auto lighting=region.ground_light();
        check(lighting && lighting->width==300 && lighting->origin.x==region.origin.x,"lamp footprint anchor");
        const auto image=snapshot.images.at(lighting->image);
        check(image->width==256 && image->height==256,"dynamic terrain bake in adjacent regions");
        const auto x=std::lround((1+(point.x-region.origin.x)/300)*256/3);
        const auto y=std::lround((2-point.z/300)*256/3);
        const auto intensity=image->rgba.at(static_cast<std::size_t>((y*256+x)*4));
        check(intensity==127,"neighbouring image projects the same lamp");
    }
    options.standins=false;
    Landscape plain(c,s,options,library);
    plain.stream(origin);
    check(plain.substitutes.empty() && plain.on_depot(Mat4::translation(point),small,{}),
          "visual substitutes optional for depot detection");
    write(f.map/"global.cfg","[repair_time_min]\n100000\n[map]\n0\n0\ntile.map\n"
          "[entrypoints]\n1\n-1\n0\n0\n100\n1\n100\n0\n0\n0\n1\n0\nGarage\n");
    Landscape invalid(c,s,options,library);
    check(invalid.repair_time_min==10 && !invalid.warnings.empty(),"unusable repair delay resets to default");
}

// Exercise the installed D92's tank script through the live terrain and
// depot callbacks. No presentation, desktop driver or graphics context.
void fuel_check(const Content& content,Landscape& scene,const Spawn& spawn,bool expected) {
    scene.stream(spawn.position);
    vehicle::Config cfg;
    cfg.bus=content.require("Vehicles/MAN_SD202/MAN_D92.bus");
    cfg.depot=content.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.fonts=content.require("Fonts");
    cfg.tickets=content.require("TicketPacks/Berlin_1/Berlin_1.otp");
    cfg.position=spawn.position;
    cfg.heading=spawn.heading;
    cfg.repair_time_min=scene.repair_time_min;
    cfg.surface=[&](float x,float z) { return scene.sample(x,z); };
    cfg.on_depot=[&](const Mat4& m,Point3 size,Point3 centre) { return scene.on_depot(m,size,centre); };
    vehicle::Bus bus(cfg);
    check(bus.set_fuel_fraction(.5f),"D92 tank");
    bus.step(.12f,{});
    const auto before=bus.maintenance();
    check(before.on_depot==expected,"D92 service eligibility");
    check(bus.trigger("vehicle_refuel")==expected,"D92 fuel trigger");
    bus.step(.5f,{});
    const auto after=bus.maintenance();
    const auto gain=after.litres-before.litres;
    std::cout << "  on_depot=" << after.on_depot << " fuel_delta_l=" << gain << '\n';
    check(after.on_depot==expected && (expected ? gain>.01f : gain<=0),"D92 fuel change");
    if (expected) check(bus.trigger("vehicle_refuel_stop"),"D92 pump stop");
}

void survey(const Content& content,std::string_view name,const vehicle::Spec& spec) {
    Options options;
    options.headless = true;
    options.range = 5;
    options.map = name;
    Selection s;
    s.map = app::map_folder(content,options.map);
    assets::Library library(content);
    Landscape scene(content,s,options,library);
    std::cout << name << " repair_minutes=" << scene.repair_time_min << '\n';
    std::size_t matched = 0;
    for (std::size_t i=0;i<scene.map.spawns.size();++i) {
        const auto spawn = scene.spawn(i);
        const auto p = spawn.position;
        scene.stream(p);
        const auto body = Mat4::translation(p)*Mat4::rotation({0,1,0},spawn.heading);
        if (scene.on_depot(body,spec.size,spec.centre)) {
            std::cout << "  entry=" << i << ' ' << scene.map.spawns[i].name << '\n';
            ++matched;
        }
    }
    std::cout << "  active_entries=" << matched << '/' << scene.map.spawns.size() << '\n';
    const bool berlin=name=="Berlin-Spandau";
    if (berlin || name=="Grundorf") {
        const auto index=berlin ? scene.map.find(2399,11274) : scene.map.find(1,1);
        const auto sites=scene.service_sites(index);
        check(!sites.empty(),"missing service area");
        const auto& site=sites.front();
        const auto point=site.world.point(site.centre);
        const auto local=point-scene.origins[index];
        const auto direction=site.world.vector({1,0,0});
        const auto clearance=scene.map.sample(index,local.x,local.z);
        Spawn approach{{point.x,clearance.elevation,point.z},std::atan2(direction.x,direction.z)};
        if (berlin) {
            // A depot can encompass a building or parked buses at the exact
            // centre of its envelope. Use a verified, nearby garage bay.
            check(matched>0,"Spandau depot must cover a start");
            approach=scene.spawn(20);
        }
        const auto bay=approach.position-scene.origins[index];
        std::cout << "  station=" << site.file.filename() << " id=" << site.id
                  << " centre=" << local.x << ',' << local.y << ',' << local.z
                  << " approximate=" << site.approximate
                  << " bay=" << bay.x << ',' << bay.y << ',' << bay.z
                  << " yaw_deg=" << approach.heading*180/std::numbers::pi_v<float> << '\n';
        scene.stream(approach.position);
        const auto body=Mat4::translation(approach.position)*Mat4::rotation({0,1,0},approach.heading);
        check(scene.on_depot(body,spec.size,spec.centre),"workshop spawn intersection");
        fuel_check(content,scene,approach,true);
        if (!berlin) {
            // A station on the edge of a carriageway must not refuel buses
            // driving past. Project onto the nearest car lane for this test.
            Spawn through{};
            float distance=100;
            for (const auto& lane:scene.loaded.at(index).tile.paths) {
                if (!lane.spline || lane.kind!=0) continue;
                for (std::size_t i=1;i<lane.points.size();++i) {
                    const auto a=lane.points[i-1], v=lane.points[i]-a;
                    if (dot(v,v)<.0001f) continue;
                    const auto q=a+v*std::clamp(dot(bay-a,v)/dot(v,v),0.f,1.f);
                    const auto d=length(q-bay);
                    if (d>=distance) continue;
                    distance=d;
                    through={scene.origins[index]+q,std::atan2(v.x,v.z)};
                }
            }
            check(distance<25,"no through lane alongside pump");
            std::cout << "  nearest_lane_m=" << distance << '\n';
            fuel_check(content,scene,through,false);
        }
    }
}
}
int main(int argc,char** argv) try {
    if (argc==1) synthetic();
    else {
        Content content(argv[1]);
        const auto spec = vehicle::Spec::load(content.require("Vehicles/MAN_SD202/MAN_D92.bus"));
        for (int i=2;i<argc;++i) survey(content,argv[i],spec);
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
