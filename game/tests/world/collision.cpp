#include "world/collision.hpp"

#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace openbus;
using namespace openbus::world;
namespace {
void require(bool ok,int line) {
    if(!ok) throw std::runtime_error("collision assertion failed at line "+std::to_string(line));
}
#define CHECK(value) require(bool(value),__LINE__)
bool close(float a,float b,float eps=1e-4f) {return std::abs(a-b)<eps;}
Mat4 pose(float x,float z,float heading=0) {
    return Mat4::translation({x,0,z})*Mat4::rotation({0,1,0},heading);
}
constexpr Point3 size{2,3,4},centre{0,2,0};
constexpr float quarter=std::numbers::pi_v<float>*.5f;

void boxes() {
    CollisionIndex index;
    index.add_box(0,2,pose(0,30),{10,2,1},{0,1,0});
    index.add_box(0,1,pose(0,10),{10,2,.01f},{0,1,0});
    auto first=index.sweep({},pose(0,100),size,centre);
    CHECK(first && first->id==1 && first->kind==ContactKind::scenery);
    CHECK(close(first->fraction,.07995f) && close(first->normal.z,-1));
    CHECK(close(first->point.z,9.995f));
    auto back=index.sweep(pose(0,20),{},size,centre);
    CHECK(back && close(back->fraction,7.995f/20) && close(back->normal.z,1));
    CHECK(!index.sweep(pose(0,7.995f),{},size,centre));
    CHECK(!index.sweep(pose(0,8.1f),pose(3,8.1f),size,centre));
    CHECK(!index.sweep(pose(0,8.1f),pose(0,7.8f),size,centre));
    CHECK(!index.sweep(pose(0,8.1f),pose(0,8.1f),size,centre));
    auto deeper=index.sweep(pose(0,8.1f),pose(0,8.4f),size,centre);
    CHECK(deeper && deeper->fraction==0);
    index.remove(0);
    CHECK(!index.sweep({},pose(0,100),size,centre));
    // Two contacts in the same spatial cell, with the farther registered first.
    index.add_box(0,100,pose(0,10),{2,2,1},{0,1,0});
    index.add_box(0,101,pose(0,6),{2,2,1},{0,1,0});
    const auto nearest=index.sweep({},pose(0,20),size,centre);
    CHECK(nearest && nearest->id==101 && close(nearest->fraction,.175f));
    index.remove(0);
    index.add_box(1,20,pose(0,10,quarter),{.4f,5,30},{0,2.5f,0},ContactKind::parked);
    auto lateral=index.sweep({},pose(0,20),size,{0,2,1});
    CHECK(lateral && close(lateral->fraction,.34f) && lateral->kind==ContactKind::parked);
    auto high=index.sweep({},pose(0,20),size,{0,7,0});
    CHECK(!high);
    auto tall=index.sweep({},pose(0,20),size,{0,6,0});
    CHECK(tall && close(tall->fraction,.39f));
    CHECK(index.stats().boxes==1 && index.stats().tiles==1);
    bool rejected=false;
    try { (void)index.sweep({},pose(0,20),{},centre); }
    catch(const std::invalid_argument&) { rejected=true; }
    CHECK(rejected);
}

void rotating() {
    CollisionIndex index;
    // The post is clear at both endpoint poses. A front corner hits it
    // while turning in place through the first quadrant.
    index.add_box(0,10,pose(3,3),{.1f,3,.1f},{0,1.5f,0});
    const Point3 body{2,3,10};
    const auto turn=index.sweep({},pose(0,0,quarter),body,centre);
    CHECK(turn && turn->fraction>.3f && turn->fraction<.5f && close(length(turn->normal),1));
    CHECK(!index.sweep({},pose(0,0,-.5f),body,centre));
    CHECK(!index.sweep({},pose(0,0,.3f),body,centre));
    // Vehicle centre offset rotates about the vehicle origin too.
    const auto offset=index.sweep({},pose(0,0,quarter),size,{0,2,3});
    CHECK(offset && std::abs(offset->fraction-turn->fraction)<.001f);
    index.remove(0);
    index.add_box(0,11,pose(1.5f,8),{2,3,2},{0,1.5f,0});
    const auto angled=index.sweep({},pose(0,12,.1f),size,centre);
    CHECK(angled && angled->fraction>.38f && angled->fraction<.5f);
}

void meshes() {
    CollisionIndex index;
    Tile tile;
    tile.index=17;
    Instance wall;
    wall.id=33;
    wall.collision="wall";
    wall.transform=pose(0,10);
    tile.objects.push_back(wall);
    auto mesh=std::make_shared<Mesh>();
    for(Point3 p:std::array<Point3,4>{{{-4,0,0},{4,0,0},{-4,4,0},{4,4,0}}})
        mesh->vertices.push_back({p,{0,0,-1},0,0});
    mesh->indices={0,1,2,2,1,3};
    auto read=[&](const std::filesystem::path& file) {
        CHECK(file=="wall");
        return mesh;
    };
    index.add(tile,{10,0,20},read);
    CHECK(index.stats().meshes==1 && index.stats().faces==2);
    auto direct=index.sweep(pose(10,20),pose(10,35),size,centre);
    CHECK(direct && direct->id==33 && close(direct->fraction,8.f/15));
    CHECK(close(direct->point.z,30) && close(direct->normal.z,-1));
    CHECK(!index.sweep(pose(15.2f,20),pose(15.2f,35),size,centre));
    CHECK(!index.sweep(pose(10,20),pose(10,35),size,{0,6,0}));
    CHECK(!index.sweep(pose(10,28),pose(10,22),size,centre));
    tile.objects[0].visual_collision=true; // a single flat visual card cannot establish solid volume
    index.add(tile,{10,0,20},read);
    CHECK(index.stats().meshes==0 && index.stats().faces==0);
    index.add(tile,{},[](auto)->std::shared_ptr<const Mesh>{throw std::runtime_error("unavailable");});
    CHECK(index.stats().unavailable==1);
    tile.objects.push_back(wall);
    mesh->indices[1]=10'000;
    int reads=0;
    index.add(tile,{},[&](auto){++reads;return mesh;});
    CHECK(reads==1 && index.stats().unavailable==2 && index.stats().faces==0);
    tile.objects.clear();
    for(int i=0;i<9;++i) {
        auto& o=tile.objects.emplace_back();
        o.id=static_cast<unsigned>(i);
        o.box_size={1,1,1};
        o.box_centre={0,1,0};
        o.no_collision=i==0;
        o.tree=i==1;
        o.surface=i==2;
        o.editor_only=i==3;
        o.help_arrow=i==4;
        o.carpark_p=i==5;
        o.breakaway=i==6;
        o.signal_head=i==7;
        if(i==8) o.box_size={.03f,.08f,.01f};
    }
    index.add(tile,{});
    CHECK(index.stats().boxes==0);
}

void moving() {
    Traffic traffic;
    Agent service;
    service.kind=2;
    service.transform=pose(0,10);
    service.speed=5;
    service.length=6;
    service.width=2.5f;
    service.id=101;
    traffic.set_buses({service});
    CollisionIndex index;
    const auto hit=index.sweep({},pose(0,20),size,centre,&traffic,1);
    CHECK(hit && hit->kind==ContactKind::bus && hit->id==101);
    CHECK(close(hit->fraction,1.f/3) && close(hit->velocity.z,5));
    CHECK(close(hit->point.z,7+5.f/3) && close(hit->normal.z,-1));
    CHECK(!index.sweep({},pose(0,9),size,centre,&traffic,1));
    service.transform=pose(0,10,2*quarter);
    service.speed=10;
    traffic.set_buses({service});
    const auto approaching=index.sweep({},{},size,centre,&traffic,1);
    CHECK(approaching && close(approaching->fraction,.5f));
    traffic.set_buses({});
    Tile ground;
    Path lane;
    lane.points={{0,0,10},{0,0,35}};
    ground.paths.push_back(lane);
    traffic.add(ground,{});
    traffic.spawn(1,0,{0,0,20},12);
    const auto car=index.sweep({},pose(0,45),size,centre,&traffic,0);
    CHECK(car && car->kind==ContactKind::car && car->fraction>0 && car->fraction<1);
}
}
int main() {
    try { boxes(); rotating(); meshes(); moving(); }
    catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
    std::cout<<"Native swept body and scenery tests passed\n";
}
