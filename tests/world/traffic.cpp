#include "world/traffic.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace openbus;
using namespace openbus::world;

namespace {

void check(bool pass, int line) {
    if (!pass) throw std::runtime_error("traffic assertion failed on line "+std::to_string(line));
}
#define CHECK(condition) check(bool(condition),__LINE__)

Path lane(std::uint32_t owner, float x, float end) {
    Path p;
    p.object_id = owner;
    p.kind = 0;
    p.width = 3.5f;
    p.points = {{x,0,0},{x,0,end}};
    p.rules.push_back({"speedlimit",36,0});
    return p;
}

Point3 position(const Traffic& traffic) {
    CHECK(!traffic.agents().empty());
    return traffic.agents().front().transform.point({});
}

void road_observer() {
    Tile tile;
    auto first=lane(1,0,30);
    auto second=lane(2,0,50);
    second.points[0].z=30;
    second.signal=0;
    second.rules[0].value=18;
    auto bridge=lane(3,0,70);
    bridge.points[0].y=bridge.points[1].y=5;
    bridge.rules[0].value=72;
    tile.paths={first,second,bridge};
    tile.signals.push_back({2,20,{{"Main",{{0,6},{3,2},{6,10},{9,2}}},
                                  {"Bus",{{0,6},{6,6},{0,0}}},
                                  {"Wrap",{{0,5},{6,0}}},
                                  {"Pulse",{{6,1},{0,18},{6,1}}},
                                  {"Continuous",{{6,5},{7,6},{8,0}}},
                                  {"Short",{{0,5},{7,10},{8,10},{9,1}}}},{}});
    Traffic traffic;
    traffic.add(tile,{});
    traffic.connect();
    RoadMonitor monitor;
    constexpr Point3 forward{0,0,1};
    const auto& result=monitor.report();
    auto drive=[&](float station,float speed) {
        monitor.step(traffic,{.2f,0,station},forward,speed,.02f);
    };
    CHECK(!result.located && result.signal_aspect==-1);
    CHECK(traffic.road({0,5,22},forward).speed_limit==20);
    CHECK(traffic.road({0,0,22},-1.f*forward).speed_limit==0);
    CHECK(traffic.road({3,0,22},forward).speed_limit==0);
    drive(28,10);
    CHECK(result.located && !result.guided && !result.speeding && result.speed_limit==10);
    CHECK(result.signal_distance==2 && result.signal_aspect==0 && result.signal_object==2);
    drive(28.5f,11);
    drive(29,10.3f);
    drive(29.25f,10.6f);
    CHECK(result.speeding && result.overspeed_events==1 && result.peak_excess==1);
    CHECK(std::abs(result.overspeed_seconds-.04)<1e-6);
    drive(29.5f,5);
    drive(30.1f,5);
    CHECK(!result.speeding && result.red_entries==1 && result.signals_passed==1);
    CHECK(result.speed_limit==5 && result.signal_aspect==-1 && result.signal_distance==-1);
    drive(30.3f,5);
    drive(29.9f,-2);
    CHECK(result.signals_passed==1);
    traffic.set_time(11);
    CHECK(!traffic.direct_red(2,0));
    CHECK(traffic.direct_red(2,1)==1);
    CHECK(traffic.direct_red(2,2)==9);
    CHECK(!traffic.direct_red(2,4));
    CHECK(traffic.direct_red(2,5)==9);
    traffic.set_time(19.5);
    CHECK(traffic.direct_red(2,3)==1.5f);
    CHECK(!traffic.direct_red(2,4));
    traffic.set_time(20.5);
    CHECK(traffic.direct_red(2,3)==.5f);
    CHECK(!traffic.direct_red(1,0) && !traffic.direct_red(2,-1));
    traffic.set_time(32);
    CHECK(!traffic.direct_red(2,1));
    traffic.set_time(11);
    drive(30.2f,4);
    CHECK(result.red_entries==1 && result.signals_passed==2);
    drive(22,0);
    drive(35,5);
    CHECK(result.signals_passed==2); // placement is not a continuous crossing
    auto other=second;
    other.signal=1;
    other.points[1].x=8;
    tile.paths.push_back(other);
    traffic.add(tile,{});
    traffic.connect();
    drive(27,5);
    CHECK(result.located && result.signal_index==-1); // ambiguous branch
    const RoadReading guide{10,.2f,3,2,0,{0,0,30},forward};
    monitor.step(traffic,{.2f,0,27},forward,5,.02f,guide);
    CHECK(result.guided && result.signal_index==0 && result.signal_aspect==6);
    // The guide can end just before the stop plane. Keep it over a
    // sub-metre seam and sample the actual aspect at the crossing tick.
    drive(29.3f,5);
    CHECK(!result.guided && result.signal_index==0 && std::abs(result.signal_distance-.7f)<.001f);
    traffic.set_time(19);
    drive(30.1f,5);
    CHECK(result.signals_passed==3 && result.red_entries==1); // amber
    traffic.set_time(7);
    monitor.step(traffic,{.2f,0,29.9f},forward,-1,.02f,guide);
    drive(30.1f,4);
    CHECK(result.signals_passed==4 && result.red_entries==2); // red-yellow
    monitor.step(traffic,{.2f,0,29.9f},forward,-1,.02f,guide);
    traffic.remove(tile.index);
    traffic.connect();
    drive(30.1f,5);
    CHECK(!result.located && !result.guided && result.signals_passed==4);
}

void signals_and_streaming() {
    Tile approach;
    Tile crossing;
    crossing.index = 1;
    approach.paths.push_back(lane(100,0,100));
    auto controlled = lane(200,0,80);
    controlled.signal = 0;
    crossing.paths.push_back(controlled);
    crossing.signals.push_back({200,90,{{"Main",{{0,58},{3,2},{6,27},{9,0}}}}});
    Traffic traffic(7);
    traffic.add(approach,{});
    traffic.add(crossing,{0,0,100});
    traffic.connect();
    CHECK(traffic.stats().lanes==2 && traffic.stats().connections==1 && traffic.stats().signals==1);
    CHECK(traffic.stats().sources==1 && traffic.stats().exits==1);
    CHECK(traffic.aspect(201,0)==-1 && traffic.aspect(200,1)==-1 && traffic.aspect(200,0)==0);
    traffic.set_time(58.5);
    CHECK(traffic.aspect(200,0)==3);
    traffic.set_time(-1);
    CHECK(traffic.aspect(200,0)==9);
    traffic.set_time(90);
    CHECK(traffic.aspect(200,0)==0);
    traffic.spawn(1,0,{0,0,20},18);
    CHECK(traffic.agents().size()==1 && traffic.agents().front().object_id==100);
    const auto bus = Mat4::translation({50,0,0});
    traffic.step(30,bus);
    CHECK(position(traffic).z>96 && position(traffic).z<98 && traffic.agents()[0].stopped);
    const auto car=traffic.agents().front().id;
    std::array<Mat4,8> poses;
    CHECK(traffic.preview(car,poses)==3 && traffic.preview(0,poses)==0);
    CHECK(length(poses.front().point({})-position(traffic))<.001f);
    traffic.set_time(60);
    CHECK(traffic.aspect(200,0)==6);
    CHECK(traffic.preview(car,poses,.5f)==8);
    CHECK(std::abs(poses.back().point({}).z-position(traffic).z-3.5f)<.001f);
    traffic.step(3,bus);
    CHECK(position(traffic).z>100 && traffic.agents().front().object_id==200);
    traffic.remove(0);
    traffic.connect();
    CHECK(traffic.stats().lanes==1 && traffic.stats().connections==0 && traffic.agents().size()==1);
    traffic.step(20,bus);
    CHECK(traffic.agents().empty());
    CHECK(traffic.preview(car,poses)==0);
    bool bad_spacing=false;
    try { traffic.preview(car,poses,0); } catch(const std::invalid_argument&) { bad_spacing=true; }
    CHECK(bad_spacing);
    traffic.remove(1);
    traffic.connect();
    CHECK(traffic.stats().lanes==0 && traffic.aspect(200,0)==-1);
}

void avoidance() {
    Tile tile;
    tile.paths.push_back(lane(300,0,150));
    auto excluded = lane(400,5,100);
    excluded.rules.push_back({"no_cars",0,0});
    tile.paths.push_back(excluded);
    auto side = lane(500,12,100);
    side.kind = 1;
    side.direction = 2;
    tile.paths.push_back(side);
    Traffic traffic(1234);
    traffic.add(tile,{});
    traffic.spawn(1,0,{0,0,20},17);
    CHECK(traffic.stats().lanes==3 && traffic.agents().size()==1);
    const auto bus = Mat4::translation({0,0,60});
    traffic.step(20,bus);
    CHECK(position(traffic).z>49 && position(traffic).z<51 && traffic.agents()[0].stopped);
    traffic.step(3,Mat4::translation({15,0,60}));
    CHECK(position(traffic).z>54 && traffic.agents().front().speed>0);
    traffic.step(0,Mat4::translation(position(traffic)));
    CHECK(traffic.agents().empty());
    traffic.spawn(0,3,{12,0,50},40);
    CHECK(traffic.agents().size()==3);
    auto first = position(traffic);
    traffic.step(0.1f,bus);
    CHECK(length(position(traffic)-first)>0.01f);
    traffic.spawn(0,0,{},10);
    CHECK(traffic.agents().empty());
    bool failed = false;
    try { traffic.step(-1,bus); } catch (const std::invalid_argument&) { failed = true; }
    CHECK(failed);
}

void warnings() {
    Tile tile;
    tile.paths.push_back(lane(305,0,150));
    Traffic traffic;
    traffic.add(tile,{});
    traffic.spawn(1,0,{0,0,20},14);
    const auto car=[&]{return traffic.agents().front();};
    const auto test=[&](Point3 offset,float angle) {
        const auto bus=Mat4::translation(position(traffic)+offset)*Mat4::rotation({0,1,0},angle);
        traffic.step(.02f,bus);
        CHECK(traffic.agents().size()==1);
    };
    test({0,0,12},0);
    CHECK(car().priority_warning && car().horn_distance<0);
    test({0,0,12},1.5707963f);
    CHECK(car().priority_warning && std::abs(car().horn_distance-(12-1.275f-car().length*.5f))<.001f);
    test({0,0,12},3.14159265f);
    CHECK(car().priority_warning && std::abs(car().horn_distance-(6-car().length*.5f))<.001f);
    test({0,4,12},1.5707963f);
    CHECK(!car().priority_warning && car().horn_distance<0);
    test({15,0,12},1.5707963f);
    CHECK(!car().priority_warning && car().horn_distance<0);
}

void scheduled_footprints() {
    Tile tile;
    tile.paths.push_back(lane(15,0,150));
    Traffic traffic;
    traffic.add(tile,{});
    Agent bus;
    bus.kind=2;
    bus.length=11.5f;
    bus.width=2.5f;
    bus.transform=Mat4::translation({0,0,60});
    traffic.set_buses({bus});
    traffic.spawn(1,0,{0,0,15},14);
    CHECK(traffic.buses().size()==1 && traffic.agents().size()==1);
    const auto observer=Mat4::translation({30,0,15});
    traffic.step(25,observer);
    CHECK(position(traffic).z>49 && position(traffic).z<52 && traffic.agents()[0].stopped);
    CHECK(!footprints_overlap(bus,traffic.agents()[0]));
    CHECK(footprints_overlap(bus,traffic.agents()[0],2));
    auto crossing=bus;
    crossing.transform=Mat4::translation({5,0,60})*Mat4::rotation({0,1,0},1.5707963f);
    CHECK(footprints_overlap(bus,crossing));
    crossing.transform=Mat4::translation({0,5,60});
    CHECK(!footprints_overlap(bus,crossing));
    traffic.set_buses({});
    traffic.step(4,observer);
    CHECK(position(traffic).z>60 && traffic.buses().empty());
    bool failed=false;
    try { traffic.set_buses({Agent{}}); } catch(const std::invalid_argument&) { failed=true; }
    CHECK(failed);
}

void crossing_clearance(bool dense = false) {
    Tile tile;
    auto vertical=lane(300,0,60);
    vertical.points[0].z=-60;
    auto turning=vertical;
    turning.points={{-60,0,0},{60,0,0}};
    turning.index=1;
    turning.blinker=2;
    if(dense) {
        // Keep the crossing inside segments, with many disjoint segment pairs.
        // Broad-phase rejection must retain the same early yielding decision.
        vertical.points.clear();
        turning.points.clear();
        for(int s : {-60,-56,-52,-48,-44,-40,-36,36,40,44,48,52,56,60}) {
            vertical.points.push_back({0,0,float(s)});
            turning.points.push_back({float(s),0,0});
        }
    }
    tile.paths={vertical,turning};
    const auto observer=Mat4::translation({100,0,100});
    // Search a small deterministic seed range for two simultaneous
    // approaches. This avoids depending on a specific RNG implementation.
    bool exercised=false;
    for(unsigned seed=1;seed<=160 && !exercised;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(2,0,{},32);
        const auto& actors=traffic.agents();
        if(actors.size()!=2 || actors[0].path==actors[1].path) continue;
        auto station=[](const Agent& a) {auto p=a.transform.point({});return p.x+p.z;};
        const auto a=station(actors[0]), b=station(actors[1]);
        if(std::max(a,b)>-12 || std::abs(a-b)>4) continue;
        exercised=true;
        bool waited=false;
        for(int i=0;i<450;++i) {
            traffic.step(.05f,observer);
            if(actors.size()!=2) continue;
            CHECK(!footprints_overlap(actors[0],actors[1]));
            const auto& yielding=actors[actors[0].path==1?0:1];
            waited|=yielding.stopped && station(yielding)<-5;
        }
        CHECK(waited && actors.empty());
    }
    CHECK(exercised);
}

void queue_beyond_crossing() {
    Tile tile;
    auto through=lane(301,0,60);
    through.points[0].z=-60;
    auto turning=through;
    turning.points={{-60,0,0},{60,0,0}};
    turning.index=1;
    turning.blinker=2;
    tile.paths={through,turning};
    for(const float stop:{2.75f,5.f}) {
        bool exercised=false;
        for(unsigned seed=1;seed<=160 && !exercised;++seed) {
            Traffic traffic(seed);
            traffic.add(tile,{});
            traffic.spawn(2,0,{},32);
            const auto& actors=traffic.agents();
            if(actors.size()!=2 || actors[0].path==actors[1].path) continue;
            const auto through_id=actors[0].path==0?0u:1u;
            const auto a=actors[through_id].transform.point({}).z;
            const auto b=actors[1-through_id].transform.point({}).x;
            if(std::max(a,b)>-12 || std::abs(a-b)>4) continue;
            exercised=true;
            // Stop one car a known distance beyond the crossing.
            const auto gap=1.3f+1+.5f*actors[through_id].length;
            const auto leader=Mat4::translation({0,0,stop+gap});
            for(int i=0;i<420;++i) {
                traffic.step(.05f,leader,2,2);
                if(actors.size()==2) CHECK(!footprints_overlap(actors[0],actors[1]));
            }
            // A protruding tail must still hold the turning vehicle.
            // A clear but stationary tail must release it.
            CHECK(actors.size()==(stop<3?2u:1u));
            const auto& held=actors[actors.size()==1?0u:through_id];
            CHECK(held.path==0 && held.stopped && std::abs(held.transform.point({}).z-stop)<.02f);
            traffic.step(18,Mat4::translation({90,0,90}));
            CHECK(actors.empty());
        }
        CHECK(exercised);
    }
}

void opposing_turns() {
    auto lhs=lane(320,0,60);
    lhs.points={{-60,0,-4},{-9,0,-2},{-4,0,-.5f},{0,0,-.25f},{4,0,-.5f},{9,0,-2},{60,0,-4}};
    lhs.blinker=2;
    auto rhs=lhs;
    rhs.index=1;
    rhs.blinker=3;
    for(auto& p:rhs.points) { p.x=-p.x; p.z=-p.z; }
    Tile tile;
    tile.paths={lhs,rhs};
    const auto observer=Mat4::translation({100,0,100});
    bool exercised=false;
    for(unsigned seed=1;seed<=512 && !exercised;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(2,0,{},34);
        const auto& actors=traffic.agents();
        if(actors.size()!=2 || actors[0].path==actors[1].path) continue;
        const auto approach=[](const Agent& a) {
            return (a.path==0?-1:1)*a.transform.point({}).x;
        };
        const float a=approach(actors[0]),b=approach(actors[1]);
        if(std::min(a,b)<16 || std::abs(a-b)>3) continue;
        exercised=true;
        bool waited=false;
        for(int i=0;i<750 && !actors.empty();++i) {
            traffic.step(.05f,observer);
            if(actors.size()!=2) continue;
            CHECK(!footprints_overlap(actors[0],actors[1]));
            waited|=actors[1].stopped && approach(actors[1])>8;
        }
        CHECK(waited && actors.empty());
    }
    CHECK(exercised);
}

void deadlock_recovery() {
    Tile tile;
    // Two opposed approaches share a narrow middle section. Neither
    // car can proceed without physically intersecting the other.
    auto a=lane(500,0,60);
    a.points={{-60,0,-4},{-12,0,-2},{-3,0,0},{3,0,0},{12,0,2},{60,0,4}};
    auto b=a;
    b.index=1;
    std::reverse(b.points.begin(),b.points.end());
    tile.paths={a,b};
    const auto observer=Mat4::translation({100,0,100});
    bool exercised=false;
    for(unsigned seed=1;seed<=512 && !exercised;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(2,0,{},38);
        const auto& actors=traffic.agents();
        if(actors.size()!=2 || actors[0].path==actors[1].path) continue;
        const auto approach=[](const Agent& car) {
            return (car.path==0?-1:1)*car.transform.point({}).x;
        };
        if(std::min(approach(actors[0]),approach(actors[1]))<15) continue;
        float waiting=0;
        for(int i=0;i<800 && actors.size()==2;++i) {
            const bool stopped=actors[0].stopped && actors[1].stopped;
            const auto prior=actors;
            traffic.step(.05f,observer);
            if(stopped) waiting+=.05f;
            else waiting=0;
            if(actors.size()==1 && waiting>9.5f) {
                CHECK(waiting>=9.95f && waiting<10.5f);
                CHECK(std::abs(prior[0].transform.point({}).x)<20 &&
                      std::abs(prior[1].transform.point({}).x)<20);
                const auto survivor=actors.front().id;
                traffic.step(1,observer);
                CHECK(actors.size()==1 && actors.front().id==survivor);
                traffic.step(20,observer);
                CHECK(actors.empty());
                exercised=true;
                break;
            }
        }
    }
    CHECK(exercised);

    // Two independent deadlocks can mature in the same tick. The
    // second must stay intact until the first has had time to clear.
    auto c=a,d=b;
    c.object_id=d.object_id=501;
    for(auto* path:{&c,&d})
        for(auto& point:path->points) point.z+=90;
    tile.paths={a,b,c,d};
    exercised=false;
    for(unsigned seed=1;seed<=2048 && !exercised;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(4,0,{0,0,45},100);
        const auto& actors=traffic.agents();
        if(actors.size()!=4) continue;
        std::array<bool,4> present{};
        bool approaching=true;
        for(const auto& car:actors) {
            present[2*(car.object_id-500)+car.path]=true;
            const auto x=car.transform.point({}).x;
            approaching &= (car.path==0?-x:x)>15;
        }
        if(!approaching || !std::ranges::all_of(present,[](bool p){return p;})) continue;
        int first=-1,second=-1;
        for(int tick=0;tick<900 && second<0;++tick) {
            const auto prior=actors;
            traffic.step(.05f,observer);
            unsigned removed=0;
            for(const auto& car:prior) {
                if(std::abs(car.transform.point({}).x)>20) continue;
                if(std::ranges::none_of(actors,[&](const Agent& current){return current.id==car.id;}))
                    ++removed;
            }
            CHECK(removed<=1);
            if(removed) {
                if(first<0) first=tick;
                else second=tick;
            }
        }
        if(second>=0) {
            CHECK(second-first>=199);
            exercised=true;
        }
    }
    CHECK(exercised);
}

void pedestrian_clearance() {
    Tile tile;
    // Two one-way walks converge onto the same centreline. The walkers
    // must first stop, give one another space and then resume, without
    // leaving a permanent queue or intersecting during a lateral step.
    auto a=lane(321,0,12);
    a.points.front().z=-12;
    a.kind=1;
    auto b=a;
    b.object_id=322;
    std::reverse(b.points.begin(),b.points.end());
    tile.paths={a,b};
    const auto observer=Mat4::translation({100,0,100});
    bool exercised=false;
    for(unsigned seed=1;seed<=128 && !exercised;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(0,2,{},10);
        const auto& actors=traffic.agents();
        if(actors.size()!=2 || actors[0].object_id==actors[1].object_id) continue;
        const auto coming=[](const Agent& p) {
            return dot(p.transform.point({}),p.transform.vector({0,0,1}))<0;
        };
        if(!coming(actors[0]) || !coming(actors[1])) continue;
        exercised=true;
        bool stopped=false,passing=false;
        for(int i=0;i<1000 && !actors.empty();++i) {
            const auto before=actors[0].transform.point({});
            traffic.step(.05f,observer);
            if(actors.size()<2) continue;
            const auto after=actors[0].transform.point({});
            stopped|=actors[0].stopped && actors[1].stopped;
            passing|=std::abs(after.x)>.25f;
            CHECK(!footprints_overlap(actors[0],actors[1]));
            CHECK(length(after-before)<.12f && std::abs(after.x)<=.48f);
        }
        CHECK(stopped && passing && actors.empty());
    }
    CHECK(exercised);
}

void oblique_walks() {
    Tile tile;
    auto a=lane(323,0,12);
    a.points.front().z=-12;
    a.kind=1;
    auto b=a;
    b.object_id=324;
    for(auto& p:b.points) p=Mat4::rotation({0,1,0},2.00713f).point(p);
    tile.paths={a,b};
    const auto observer=Mat4::translation({100,0,100});
    bool yielded=false;
    for(unsigned seed=1;seed<1024 && !yielded;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(0,2,{},10);
        const auto& actors=traffic.agents();
        if(actors.size()!=2 || actors[0].object_id==actors[1].object_id) continue;
        for(int i=0;i<900 && !actors.empty();++i) {
            const auto before=actors.back().transform.point({});
            traffic.step(.05f,observer);
            if(actors.size()!=2) continue;
            const auto& after=actors.back().transform;
            const auto delta=after.point({})-before;
            CHECK(!footprints_overlap(actors[0],actors[1]));
            CHECK(length(delta)<.12f);
            CHECK(std::abs(dot(after.point({}),after.vector({1,0,0})))<=.821f);
            yielded|=dot(delta,after.vector({0,0,1}))<-.01f;
        }
        CHECK(actors.empty());
    }
    CHECK(yielded);
}

void pedestrian_at_bumper() {
    Tile tile;
    auto road=lane(325,0,25);
    road.points.front().z=-25;
    auto walk=road;
    walk.object_id=326;
    walk.kind=1;
    for(auto& p:walk.points) p=Mat4::rotation({0,1,0},2.268928f).point(p);
    tile.paths={road,walk};
    const auto observer=Mat4::translation({100,0,100});
    bool passed=false;
    for(unsigned seed=1;seed<=512 && !passed;++seed) {
        Traffic traffic(seed);
        traffic.add(tile,{});
        traffic.spawn(1,1,{},14);
        const auto& actors=traffic.agents();
        if(actors.size()!=2 || actors.back().kind!=1) continue;
        const auto coming=[](const Agent& p) {
            return dot(p.transform.point({}),p.transform.vector({0,0,1}))<0;
        };
        if(!coming(actors[0]) || !coming(actors[1])) continue;
        for(int i=0;i<800 && !actors.empty();++i) {
            traffic.step(.05f,observer);
            if(actors.size()!=2) continue;
            const auto& walker=actors.back().transform;
            const float side=std::abs(dot(walker.point({}),walker.vector({1,0,0})));
            CHECK(!footprints_overlap(actors[0],actors[1]));
            CHECK(side<=.821f);
            passed|=side>.21f;
        }
        CHECK(actors.empty());
    }
    CHECK(passed);
}

void scheduled_flank() {
    Tile tile;
    auto path=lane(328,0,90);
    path.kind=1;
    tile.paths.push_back(path);
    for(const float sign:{1.f,-1.f}) {
        Traffic traffic;
        traffic.add(tile,{});
        traffic.spawn(0,1,{0,0,15},14);
        CHECK(traffic.agents().size()==1);
        const auto& walker=traffic.agents().front();
        const auto initial=position(traffic);
        Agent bus;
        bus.kind=2;
        bus.width=2.5f;
        bus.length=11.5f;
        const float side=.5f*(bus.width+walker.width)+.075f;
        bus.transform=Mat4::translation(initial+Point3{sign*side,0,2});
        CHECK(!footprints_overlap(bus,walker,.05f) && footprints_overlap(bus,walker,.1f));
        traffic.set_buses({bus});
        bool escaped=false;
        for(unsigned i=0;i<430;++i) {
            traffic.step(.05f,Mat4::translation({100,0,100}));
            CHECK(traffic.agents().size()==1);
            const auto delta=position(traffic)-initial;
            CHECK(!footprints_overlap(bus,traffic.agents()[0],.049f));
            CHECK(std::abs(delta.x)<.821f);
            if(i<25) CHECK(std::abs(delta.x)+std::abs(delta.z)<.001f);
            escaped|=delta.x*sign<-.04f;
        }
        CHECK(escaped && position(traffic).z>initial.z+12);
        CHECK(std::abs(position(traffic).x-initial.x)<.01f);
    }
}

void merging_car() {
    // The car overtakes a slower bus, then its own lane merges into
    // the bus's lane. Keep the turning nose clear while the bus passes,
    // then rejoin the through lane. A parallel continuation stays free.
    for(const float side:{-3.f,3.f}) for(const bool merge:{true,false}) {
        Tile tile;
        const float end=merge?0:side;
        auto road=lane(200,side,160);
        road.points={{side,0,0},{side,0,40},{end,0,55},{end,0,160}};
        tile.paths.push_back(road);
        for(const auto seed:{1u,6u,8u}) for(bool scheduled:{false,true}) {
            Traffic traffic(seed);
            traffic.add(tile,{});
            traffic.spawn(1,0,{side,0,26},6);
            const auto first=position(traffic).z;
            Agent bus;
            bus.kind=2;
            bus.id=0x80000000u;
            bus.speed=3;
            bus.width=2.5f;
            bus.length=11.5f;
            bool waited=false,cleared=false;
            for(int i=0;i<1100;++i) {
                bus.transform=Mat4::translation({0,0,first+6+float(i)*.06f});
                if(scheduled) {
                    traffic.set_buses({bus});
                    traffic.step(i?.02f:0,Mat4::translation({100,0,10}),bus.length,bus.width);
                } else traffic.step(i?.02f:0,bus.transform,bus.length,bus.width);
                CHECK(traffic.agents().size()==1);
                const auto& car=traffic.agents().front();
                CHECK(!footprints_overlap(bus,car,.2f));
                waited|=car.stopped;
                if(position(traffic).z>72) {
                    CHECK(std::abs(position(traffic).x-end)<.01f && car.speed>1);
                    cleared=true;
                    break;
                }
            }
            CHECK(cleared && waited==merge);
        }
    }
}

void articulated_player() {
    Tile tile;
    tile.paths.push_back(lane(201,0,140));
    Traffic traffic;
    traffic.add(tile,{});
    const auto head=Mat4::translation({19,0,62});
    std::array<Agent,2> trailing;
    for(auto& rear:trailing) {
        rear.kind=2;
        rear.width=2.5f;
        rear.length=8;
    }
    trailing[0].transform=Mat4::translation({10,0,61})*Mat4::rotation({0,1,0},1.55f);
    trailing[1].transform=Mat4::translation({1,0,60})*Mat4::rotation({0,1,0},1.45f);
    traffic.step(0,head,10,2.5f,trailing);
    traffic.spawn(1,0,{0,0,60},4);
    CHECK(traffic.agents().empty() && traffic.trailers().size()==2);
    traffic.spawn(1,0,{0,0,15},12);
    for(int i=0;i<600;++i) {
        traffic.step(.02f,head,10,2.5f,trailing);
        CHECK(traffic.agents().size()==1 && traffic.buses().empty());
        CHECK(!footprints_overlap(traffic.agents().front(),trailing[1],.05f));
    }
    CHECK(traffic.agents().front().stopped && position(traffic).z>51 && position(traffic).z<57);
    trailing[1].transform=Mat4::translation({0,4,60});
    for(int i=0;i<300;++i) traffic.step(.02f,head,10,2.5f,trailing);
    CHECK(position(traffic).z>72);
    bool rejected=false;
    trailing[1].width=-1;
    try { traffic.step(.02f,head,10,2.5f,trailing); }
    catch(const std::invalid_argument&) {rejected=true;}
    CHECK(rejected);
    traffic.step(0,head,10,2.5f);
    CHECK(traffic.trailers().empty());
}

// The worker may only change preparation timing, never solver order.
void parallel_traffic() {
    Tile tile;
    for (unsigned i=0;i<32;++i)
        tile.paths.push_back(lane(i+1,float(i)*8,400));
    Traffic parallel(42), serial(42);
    serial.set_parallel_preparation(false);
    for (auto* traffic : {&parallel,&serial}) {
        traffic->add(tile,{});
        traffic->step(0,Mat4::translation({-100,0,0}));
        traffic->spawn(350,0,{120,0,200},300);
        CHECK(traffic->agents().size()>=256);
    }
    for (int tick=0;tick<20;++tick) {
        parallel.step(.02f,Mat4::translation({-100,0,0}));
        serial.step(.02f,Mat4::translation({-100,0,0}));
        const auto& a=parallel.agents();
        const auto& b=serial.agents();
        CHECK(a.size()==b.size());
        for (std::size_t i=0;i<a.size();++i) {
            CHECK(a[i].id==b[i].id && a[i].speed==b[i].speed &&
                  a[i].stopped==b[i].stopped);
            const auto p=a[i].transform.point({}), q=b[i].transform.point({});
            CHECK(p.x==q.x && p.y==q.y && p.z==q.z);
        }
    }
}

void worker_traffic() {
    Tile tile;
    for (unsigned i=0;i<32;++i)
        tile.paths.push_back(lane(i+1,float(i)*8,400));
    for (unsigned interval : {1u,2u}) {
        Traffic threaded(42), serial(42);
        TrafficWorker worker, synchronous(false);
        Agent player;
        player.transform=Mat4::translation({-100,0,0});
        player.length=12;
        player.width=2.55f;
        Agent trailer=player;
        trailer.kind=2;
        trailer.transform=Mat4::translation({-100,0,-10});
        for (auto* traffic : {&threaded,&serial}) {
            traffic->add(tile,{});
            traffic->set_update_interval(interval);
        }
        for (int tick=0;tick<24;++tick) {
            std::optional<TrafficWorker::Spawn> spawn;
            if (tick%6==0)
                spawn=TrafficWorker::Spawn{tick==0?20u:350u,0,{120,0,200},300};
            worker.begin(threaded,.02f,player,std::span(&trailer,1),spawn);
            synchronous.begin(serial,.02f,player,std::span(&trailer,1),spawn);
            synchronous.finish();
            worker.finish();
            const auto& a=threaded.agents();
            const auto& b=serial.agents();
            CHECK(a.size()==b.size() && a.size()>0);
            if (tick>=6)
                CHECK(a.size()>=256);
            CHECK(threaded.trailers().size()==1);
            for (std::size_t i=0;i<a.size();++i) {
                CHECK(a[i].id==b[i].id && a[i].speed==b[i].speed &&
                      a[i].stopped==b[i].stopped);
                const auto p=a[i].transform.point({}), q=b[i].transform.point({});
                CHECK(p.x==q.x && p.y==q.y && p.z==q.z);
            }
        }
        bool failed=false;
        try {
            worker.begin(threaded,-1,player);
            worker.finish();
        } catch (const std::invalid_argument&) {
            failed=true;
        }
        CHECK(failed);
        worker.begin(threaded,.02f,player);
        worker.finish();
    }
}

void interpolated_traffic() {
    Tile tile;
    tile.paths.push_back(lane(1,0,200));
    Traffic traffic(3);
    traffic.add(tile,{});
    const auto player=Mat4::translation({100,0,0});
    traffic.step(0,player);
    traffic.spawn(1,0,{0,0,40},30);
    traffic.set_update_interval(2);
    const auto initial=position(traffic);
    traffic.step(.02f,player);
    CHECK(position(traffic).z==initial.z);
    traffic.step(.02f,player);
    const auto latest=position(traffic);
    CHECK(latest.z>initial.z);
    std::vector<Agent> sample;
    traffic.interpolate(0,sample);
    CHECK(sample.front().transform.point({}).z==initial.z);
    traffic.step(.02f,player);
    traffic.interpolate(0,sample);
    CHECK(std::abs(sample.front().transform.point({}).z-(initial.z+latest.z)*.5f)<1e-4f);
    const auto halfway=sample.front();
    CHECK(halfway.travelled>0 && halfway.travelled<traffic.agents().front().travelled);
    traffic.spawn(1,0,{0,0,40},30);
    traffic.interpolate(0,sample);
    CHECK(sample.front().id==halfway.id && sample.front().travelled==halfway.travelled);
    CHECK(sample.front().transform.point({}).z==halfway.transform.point({}).z);
    traffic.interpolate(1,sample);
    CHECK(sample.front().transform.point({}).z==latest.z);
    traffic.step(0,player);
    traffic.interpolate(0,sample);
    CHECK(sample.front().transform.point({}).z==latest.z);
}

void closed_lane() {
    Tile tile;
    tile.paths.push_back(lane(310,0,55));
    tile.paths.back().spline=true;
    auto blocked=lane(311,0,110);
    blocked.spline=true;
    blocked.points.front().z=55;
    blocked.rules.push_back({"trafficdensity",0,0});
    tile.paths.push_back(blocked);
    Traffic traffic;
    traffic.add(tile,{});
    traffic.spawn(1,0,{0,0,15},14);
    CHECK(traffic.agents().size()==1);
    bool waited=false;
    for(int i=0;i<800 && !traffic.agents().empty();++i) {
        CHECK(traffic.agents().front().object_id==310);
        if (traffic.agents().front().stopped) waited=true;
        traffic.step(.05f,Mat4::translation({50,0,25}));
    }
    CHECK(waited && traffic.agents().empty());
}

void spline_seam() {
    Tile tile;
    auto first=lane(1,0,30);
    auto continuation=lane(2,0,90);
    continuation.points.front().z=30.95f;
    first.spline=continuation.spline=true;
    auto other=lane(3,2.5f,100);
    other.points.front().z=30.95f;
    other.spline=true;
    tile.paths={first,continuation,other};
    Traffic traffic(17);
    traffic.add(tile,{});
    traffic.connect();
    CHECK(traffic.stats().connections==1 && traffic.stats().exits==2);
    traffic.spawn(1,0,{0,0,10},9);
    CHECK(traffic.agents().size()==1 && traffic.agents().front().object_id==1);
    const auto id=traffic.agents().front().id;
    bool continued=false;
    for(int i=0;i<180 && !continued;++i) {
        const auto before=position(traffic);
        traffic.step(.02f,Mat4::translation({50,0,15}));
        CHECK(traffic.agents().size()==1 && traffic.agents().front().id==id);
        CHECK(length(position(traffic)-before)<.4f);
        continued=traffic.agents().front().object_id==2;
    }
    CHECK(continued);
}

} // namespace

int main() {
    try {
        signals_and_streaming(); avoidance(); warnings(); scheduled_footprints(); crossing_clearance();
        crossing_clearance(true); queue_beyond_crossing();
        opposing_turns(); deadlock_recovery(); pedestrian_clearance(); oblique_walks(); pedestrian_at_bumper(); scheduled_flank();
        closed_lane(); spline_seam(); parallel_traffic(); worker_traffic(); interpolated_traffic(); road_observer(); merging_car(); articulated_player();
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::cout << "Native lane traversal, signals, streaming and avoidance tests passed\n";
}
