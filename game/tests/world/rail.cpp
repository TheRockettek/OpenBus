#include "world/rail.hpp"
#include "world/collision.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace openbus;
using namespace openbus::world;

namespace {
void check(bool value,int line) {
    if(!value) throw std::runtime_error("rail assertion failed at line "+std::to_string(line));
}
#define CHECK(value) check(bool(value),__LINE__)

template<typename F> void rejected(F f) {
    try { f(); }
    catch(const std::runtime_error&) {return;}
    throw std::logic_error("invalid track accepted");
}

Path path(unsigned id,float from,float to) {
    Path p;
    p.kind=2;
    p.direction=2;
    p.object_id=id;
    p.points={{0,0,from},{0,0,to}};
    return p;
}

void path_orientation() {
    auto a=path(1,100,0),b=path(2,100.2f,200),c=path(3,300,200);
    c.cant_start=c.cant_end=.06f;
    c.points[0].y=2;
    std::array entries{RailEntry{&a,{},100},RailEntry{&b,{},100},RailEntry{&c,{},100}};
    const auto line=RailLine::build(entries);
    CHECK(line.sections.size()==1 && std::abs(line.largest_gap-.2f)<.001f);
    const auto& s=line.sections.front();
    CHECK(s.points.size()==4 && s.points.front().point.z==0 && s.points.back().point.z==300);
    CHECK(std::abs(s.sample(*s.station(150)).point.z-150.05f)<.01f);
    CHECK(!s.station(301) && !s.station(-1));
    const auto pose=s.pose(250,7);
    CHECK(pose.vector({0,0,1}).y>.019f && pose.vector({1,0,0}).y>.02f);
    CHECK(std::abs(length(pose.vector({0,1,0}))-1)<.0001f);
    a.direction=0;
    rejected([&]{RailLine::build(entries);});
    a.direction=2;
    b.points.front().z=103;
    rejected([&]{RailLine::build(entries);});
    b.points.front().z=100;
    c.kind=1;
    rejected([&]{RailLine::build(entries);});
    entries[2].path=nullptr;
    rejected([&]{RailLine::build(entries);});
}

void motion_profile() {
    auto a=path(1,0,300),b=path(2,300,400),c=path(3,400,1000);
    b.signal=0;
    b.rules.push_back({"speedlimit",36,0});
    std::array entries{RailEntry{&a,{},300},RailEntry{&b,{},100},RailEntry{&c,{},600}};
    const auto line=RailLine::build(entries);
    std::array calls{RailCall{500,8,"Town",-1},RailCall{990,10,"East",1}};
    auto run=RailMotion::plan(line,48,150,calls);
    CHECK(run.visits.size()==2 && run.gates.size()==1 && run.stages.size()==1);
    CHECK(std::abs(run.duration-150)<.01f);
    CHECK(run.visits[0].side==-1 && run.visits[1].name=="East");
    bool checked_midpoint=false;
    const auto& knots=run.stages.front().knots;
    for(std::size_t i=1;i<knots.size();++i) {
        const auto& a=knots[i-1]; const auto& b=knots[i];
        if(b.time>a.time && b.distance-a.distance>1 && std::abs(b.speed-a.speed)>.1f) {
            const auto dt=(b.time-a.time)*.5f;
            const auto acceleration=(b.speed-a.speed)/(b.time-a.time);
            auto middle=run.at(a.time+dt);
            CHECK(std::abs(middle.distance-(a.distance+a.speed*dt+.5f*acceleration*dt*dt))<.002f);
            checked_midpoint=true;
            break;
        }
    }
    CHECK(checked_midpoint);
    const auto parked=run.at(run.visits[0].arrival+3);
    CHECK(parked.stop==0 && parked.speed==0 && parked.doors==1 && parked.distance==500);
    CHECK(std::abs(run.at(run.gates.front().enter).distance-300)<.01f);
    CHECK(std::abs(run.at(run.gates.front().exit).distance-448)<.01f);
    auto previous=run.at(0);
    for(int i=1;i<=7500;++i) {
        const auto current=run.at(float(i)*.02f);
        CHECK(current.distance>=previous.distance-.001f && current.speed>=0);
        CHECK(std::abs(current.speed-previous.speed)<.023f);
        CHECK(current.doors==0 || current.speed==0);
        if(current.distance>=300 && current.distance<400) CHECK(current.speed<=10.001f);
        previous=current;
    }
    CHECK(run.at(300).distance==1000 && run.at(-10).distance==48);

    // A stop too close to the entry to fit the full train can be served
    // at the initial pose. A station on the last point stops the nose.
    std::array terminal{RailCall{10,10,"Start",1},RailCall{550,10,"Mid",1},RailCall{1000,10,"End",1}};
    auto local=RailMotion::plan(line,48,210,terminal);
    CHECK(local.visits.size()==3 && local.at(2).doors==1 && local.at(208).doors==1);
    CHECK(std::abs(local.duration-210)<.01f);
}

void shunting() {
    auto a=path(1,0,300),b=path(2,300,320),c=path(3,0,-400);
    std::array entries{RailEntry{&a,{},300},RailEntry{&b,{},20},
                       RailEntry{&a,{},300},RailEntry{&c,{},400}};
    auto line=RailLine::build(entries);
    CHECK(line.sections.size()==2 && line.sections[1].length()==720);
    auto run=RailMotion::plan(line,120,160,{});
    const auto time=run.stages.front().knots.back().time;
    auto prev=run.at(time-2),next=run.at(time+.02f);
    CHECK(prev.section==0 && prev.speed==0 && next.section==1 && next.speed<.03f);
    for(float d=0;d<=120;d+=5) {
        const auto from=line.sections[0].sample(prev.distance-d);
        const auto to=line.sections[1].sample(next.distance-(120-d));
        CHECK(length(from.point-to.point)<.001f);
    }
    rejected([&]{RailMotion::plan(line,400,160,{});});
}

void crossing() {
    Tile tile;
    tile.signals.push_back({50,22,{{"Train",{{0,15},{6,4},{0,3}}},
                                   {"Road",{{6,2},{9,12},{0,5},{3,3}}}},1});
    Traffic traffic;
    traffic.add(tile,{});
    traffic.connect();
    traffic.set_time(17);
    CHECK(traffic.aspect(50,0)==0 && traffic.aspect(50,1)==6);
    auto request=[&](float enter,float exit) {
        const std::array requests{RailRequest{50,0,enter,exit}};
        traffic.set_rail({},requests);
    };
    request(20,40);
    CHECK(traffic.aspect(50,1)==6);
    request(7,23);
    CHECK(traffic.aspect(50,1)==9);
    request(0,16);
    CHECK(traffic.aspect(50,0)==6 && traffic.aspect(50,1)==0);
    request(-14,2);
    CHECK(traffic.aspect(50,0)==6 && traffic.aspect(50,1)==0);
    request(-17,-1);
    CHECK(traffic.aspect(50,0)==0 && traffic.aspect(50,1)==3);
    request(-24,-8);
    CHECK(traffic.aspect(50,1)==6);
    bool invalid_passage=false;
    try {request(10,5);} catch(const std::invalid_argument&) {invalid_passage=true;}
    CHECK(invalid_passage);
    CHECK(traffic.aspect(50,1)==6); // rejected passage leaves the crossing unchanged

    const std::array cars{Agent{7,3,Mat4::translation({0,0,0}),3,16,2.8f}};
    traffic.set_rail(cars,{});
    CollisionIndex obstacles;
    const auto from=Mat4::translation({-10,0,0}),to=Mat4::translation({10,0,0});
    const auto hit=obstacles.sweep(from,to,{2,3,10},{0,1.5f,0},&traffic);
    CHECK(hit && hit->kind==ContactKind::train && hit->id==7 && hit->velocity.z==3);
    traffic.set_rail({},{});
    CHECK(!obstacles.sweep(from,to,{2,3,10},{0,1.5f,0},&traffic));
}
} // namespace

int main() try {
    path_orientation();
    motion_profile();
    shunting();
    crossing();
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
