#include "world/traffic.hpp"
#include "world/following.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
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

void seamless_spawning() {
    Tile tile;
    auto road=lane(1,0,500);
    road.spline=true;
    tile.paths={road};
    Traffic traffic;
    traffic.add(tile,{});
    traffic.set_seamless_spawning(true);
    traffic.step(0,Mat4::translation({0,0,250}));
    traffic.spawn(5,0,{0,0,250},200);
    CHECK(!traffic.agents().empty());
    for (const auto& actor:traffic.agents()) {
        CHECK(length(actor.transform.point({})-Point3{0,0,250})>=130.f);
        CHECK(actor.speed>=8.f);
        for (const auto& other:traffic.agents())
            if (actor.id!=other.id)
                CHECK(length(actor.transform.point({})-other.transform.point({}))>20.f);
    }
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

void adaptive_response() {
    constexpr auto far=std::numeric_limits<float>::infinity();
    Driver hold;
    CHECK(hold.advance(0,{0,far,0,far},1,.02f).distance==0);
    // Equal spacing with different closing speeds requires a different response.
    Driver stopped, moving, signal;
    const auto red=stopped.advance(10,{15,12,0,12},.9f,.04f);
    const auto open=moving.advance(10,{15,12,11,far},.9f,.04f);
    const auto hidden=signal.advance(10,{15,12,11,16},.9f,.04f);
    CHECK(red.speed<open.speed && stopped.brake_lights() && hidden.speed<open.speed);
    for (float dt:{.02f,.04f}) {
        Driver driver;
        float speed=0, room=100, previous_acceleration=0;
        bool moving_brakes=false;
        for (int i=0;i<int(30/dt);++i) {
            const auto motion=driver.advance(speed,{12,room,0,room},.9f,dt);
            CHECK(std::isfinite(motion.speed) && motion.speed>=0 && motion.speed<=12.01f);
            CHECK(motion.distance>=0 && motion.distance<=room);
            const auto acceleration=(motion.speed-speed)/dt;
            if (i<int(3/dt))
                CHECK(std::abs(acceleration-previous_acceleration)<=3.51f*dt);
            previous_acceleration=acceleration;
            moving_brakes|=driver.brake_lights() && speed>2;
            room-=motion.distance;
            speed=motion.speed;
        }
        CHECK(moving_brakes && speed==0 && room<.15f);
        CHECK(driver.advance(0,{12,far,0,far},.9f,dt).speed==0);
        for (int i=0;i<int(2/dt);++i)
            speed=driver.advance(speed,{12,far,0,far},.9f,dt).speed;
        CHECK(speed>1 && speed<4 && !driver.brake_lights());
        const auto intrusion=driver.advance(speed,{12,.001f,0,.001f},.9f,dt);
        CHECK(intrusion.distance<=.001f && driver.brake_lights());
    }
}

void adaptive_queue() {
    for (unsigned interval:{1u,2u}) {
        Tile tile;
        tile.paths.push_back(lane(100,0,100));
        tile.paths.back().spline=true;
        auto controlled=lane(200,0,200);
        controlled.points.front().z=100;
        controlled.signal=0;
        tile.paths.push_back(controlled);
        tile.signals.push_back({200,90,{{"Main",{{0,58},{3,2},{6,27},{9,0}}}}});
        Traffic traffic(7);
        traffic.set_model(TrafficModel::Adaptive);
        traffic.set_update_interval(interval);
        traffic.add(tile,{});
        traffic.connect();
        traffic.spawn(4,0,{0,0,38},34);
        const auto player=Mat4::translation({50,0,0});
        bool braking=false;
        for (int i=0;i<1600;++i) {
            traffic.step(.02f,player);
            const auto& cars=traffic.agents();
            CHECK(cars.size()==4);
            for (std::size_t j=0;j<cars.size();++j) {
                CHECK(cars[j].object_id==100 && cars[j].speed>=0);
                braking|=cars[j].braking && !cars[j].stopped;
                for (std::size_t k=0;k<j;++k)
                    CHECK(!footprints_overlap(cars[j],cars[k]));
            }
        }
        CHECK(braking);
        std::vector<Agent> queue(traffic.agents().begin(),traffic.agents().end());
        auto z=[](const Agent& a){return a.transform.point({}).z;};
        std::ranges::sort(queue,std::greater<>{},z);
        CHECK(z(queue.front())>96 && z(queue.front())<98);
        for (std::size_t j=0;j<queue.size();++j) {
            CHECK(queue[j].stopped);
            if (j) {
                const float gap=z(queue[j-1])-z(queue[j])-queue[j].length;
                CHECK(gap>=1.29f && gap<1.7f);
            }
        }
        traffic.set_time(60);
        traffic.step(.2f,player);
        CHECK(std::ranges::all_of(traffic.agents(),&Agent::stopped));
        traffic.step(.8f,player);
        const auto released=std::ranges::find(traffic.agents(),queue.front().id,&Agent::id);
        CHECK(released!=traffic.agents().end() && released->speed>0);
        CHECK(std::ranges::any_of(traffic.agents(),&Agent::stopped));
        traffic.step(9,player);
        CHECK(traffic.agents().size()==4 && std::ranges::all_of(traffic.agents(),
              [](const Agent& car){return car.speed>.5f;}));
    }
}

void following_around_bend(bool split) {
    // The car ahead has already turned and is outside the follower's
    // straight-line footprint. Try both a bend and a path boundary.
    auto first=lane(100,0,100);
    auto next=lane(101,0,180);
    next.points={{0,0,100},{60,0,180}};
    Tile tile;
    if (split) tile.paths={first,next};
    else {
        first.points.push_back(next.points.back());
        tile.paths={first};
    }
    for (unsigned seed=1;seed<=500;++seed) {
        Traffic traffic(seed);
        traffic.set_model(TrafficModel::Adaptive);
        traffic.add(tile,{});
        traffic.spawn(2,0,{0,0,100},8);
        const auto& cars=traffic.agents();
        if (cars.size()!=2) continue;
        auto rear=cars[0], front=cars[1];
        if (rear.transform.point({}).x>0) std::swap(rear,front);
        const auto a=rear.transform.point({}), b=front.transform.point({});
        if (a.z>=100 || b.x<3.6f || 100-a.z+b.x/.6f>10 || rear.speed<front.speed)
            continue;
        traffic.step(.02f,Mat4::translation({50,0,20}));
        const auto follower=std::ranges::find(cars,rear.id,&Agent::id);
        CHECK(follower!=cars.end() && follower->speed<rear.speed);
        return;
    }
    CHECK(false);
}

void clear_exit() {
    Tile tile;
    auto through=lane(300,0,150);
    auto cross=lane(300,0,150);
    cross.points={{-60,0,55},{60,0,55}};
    cross.index=1;
    tile.paths={through,cross};
    auto run=[&](TrafficModel model) {
        Traffic traffic(1234);
        traffic.set_model(model);
        traffic.add(tile,{});
        traffic.spawn(1,0,{0,0,20},17);
        CHECK(traffic.agents().size()==1 && traffic.agents()[0].path==0);
        // The rear of this bus leaves room for a car only inside the crossing.
        traffic.step(20,Mat4::translation({0,0,68}),12,2.5f);
        CHECK(traffic.agents()[0].stopped);
        const float stopped=position(traffic).z;
        traffic.step(8,Mat4::translation({15,0,68}),12,2.5f);
        CHECK(position(traffic).z>70);
        return stopped;
    };
    const float adaptive=run(TrafficModel::Adaptive);
    CHECK(adaptive>48 && adaptive<50 && run(TrafficModel::Vanilla)>58);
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

void service_neighbours() {
    // A train beyond the contact radius can still occupy our lane. Adaptive
    // following responds before a car gets close enough to risk contact.
    const auto speed=[](bool train, float offset) {
        Tile tile;
        tile.paths.push_back(lane(16,0,500));
        Traffic traffic(8);
        traffic.set_model(TrafficModel::Adaptive);
        traffic.add(tile,{});
        traffic.spawn(1,0,{0,0,18},17);
        const auto observer=Mat4::translation({50,0,0});
        traffic.step(4,observer);
        const auto here=position(traffic);
        Agent service;
        service.length=18;
        service.width=2.8f;
        service.kind=train ? 3 : 2;
        service.transform=Mat4::translation(here+Point3{offset,0,75})*
                          Mat4::rotation({0,1,0},1.57079633f);
        if(train)
            traffic.set_rail(std::span(&service,1),{});
        else
            traffic.set_buses({service});
        traffic.step(1,observer);
        return traffic.agents().at(0).speed;
    };
    const float clear=speed(true,12);
    CHECK(speed(true,8)<clear && speed(false,8)<clear);
    CHECK(speed(false,-18)==clear);

    // Retain long rail cars after the service buses in the combined list.
    for(auto model:{TrafficModel::Vanilla,TrafficModel::Adaptive}) {
        Tile tile;
        tile.paths.push_back(lane(17,0,200));
        Traffic traffic;
        traffic.set_model(model);
        traffic.add(tile,{});
        traffic.spawn(1,0,{0,0,15},14);
        Agent part;
        part.kind=2;
        part.length=12;
        part.width=2.5f;
        part.transform=Mat4::translation({35,0,55});
        traffic.set_buses(std::vector<Agent>(70,part));
        part.kind=3;
        part.length=32;
        part.transform=Mat4::translation({14,0,60})*Mat4::rotation({0,1,0},1.57079633f);
        traffic.set_rail(std::span(&part,1),{});
        const auto observer=Mat4::translation({50,0,15});
        traffic.step(18,observer);
        CHECK(traffic.agents().at(0).stopped && position(traffic).z>53 && position(traffic).z<56);
        CHECK(!footprints_overlap(part,traffic.agents()[0],.049f));
        traffic.set_rail({},{});
        traffic.step(5,observer);
        CHECK(position(traffic).z>62);
        // A service moving in from behind fails the final footprint test
        // even though it is absent from the forward headway measurement.
        const auto stopped_at=position(traffic);
        part.transform=Mat4::translation(stopped_at+Point3{0,0,-2});
        traffic.set_rail(std::span(&part,1),{});
        traffic.step(.02f,observer);
        CHECK(position(traffic).z==stopped_at.z && traffic.agents().at(0).stopped);
    }
}

void crossing_clearance(bool dense = false) {
    Tile tile;
    tile.index=7;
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
        if(dense) {
            // Loading a lower tile index shifts both crossing lane addresses.
            // The same drivers still need to yield in the original junction.
            Tile before;
            before.index=2;
            before.paths.push_back(lane(400,0,100));
            traffic.add(before,{500,0,0});
            traffic.connect();
            CHECK(actors.size()==2 && traffic.stats().lanes==3);
        }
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

void external_waits_are_not_deadlocks() {
    for (auto model : {TrafficModel::Vanilla,TrafficModel::Adaptive}) {
        for (bool signal : {false,true}) {
            Tile tile;
            auto approach=lane(710,0,100);
            approach.spline=true;
            auto exit=lane(711,0,300);
            exit.points.front().z=100;
            if (signal) {
                exit.signal=0;
                tile.signals.push_back({711,90,{{"Main",{{0,58},{3,2},{6,27},{9,0}}}}});
            }
            tile.paths={approach,exit};
            Traffic traffic(7);
            traffic.set_model(model);
            traffic.add(tile,{});
            const auto waiting_player=Mat4::translation({0,0,94});
            const auto clear_player=Mat4::translation({50,0,94});
            traffic.step(0,signal?clear_player:waiting_player);
            traffic.spawn(4,0,{0,0,38},34);
            CHECK(traffic.agents().size()==4);
            std::vector<std::uint32_t> ids;
            for (const auto& car:traffic.agents()) ids.push_back(car.id);
            // Hold the queue much longer than the ten-second cycle timeout.
            for(int tick=0;tick<2000;++tick) traffic.step(.02f,signal?clear_player:waiting_player);
            CHECK(traffic.agents().size()==ids.size());
            CHECK(std::ranges::all_of(traffic.agents(),&Agent::stopped));
            for (auto id:ids) CHECK(std::ranges::find(traffic.agents(),id,&Agent::id)!=traffic.agents().end());
            if (signal) traffic.set_time(60);
            traffic.step(5.f,clear_player);
            CHECK(traffic.agents().size()==ids.size());
            CHECK(std::ranges::any_of(traffic.agents(),[](const Agent& car){return car.speed>.1f;}));
        }
    }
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
    const auto approach=[](const Agent& car) {
        return (car.path==0?-1:1)*car.transform.point({}).x;
    };
    for(auto model:{TrafficModel::Vanilla,TrafficModel::Adaptive}) {
        for(unsigned interval:{1u,2u}) {
            Traffic traffic(4);
            traffic.set_model(model);
            traffic.set_update_interval(interval);
            traffic.add(tile,{});
            traffic.spawn(2,0,{},38);
            const auto& actors=traffic.agents();
            CHECK(actors.size()==2 && actors[0].path!=actors[1].path);
            const auto initial=actors;
            int waiting=0;
            bool released=false,overlap=false,cleared=false;
            for(int tick=0;tick<1500 && !cleared;++tick) {
                traffic.step(.02f,observer);
                CHECK(actors.size()==2 && actors[0].id==initial[0].id && actors[1].id==initial[1].id);
                if(!released) {
                    if(actors[0].stopped && actors[1].stopped) ++waiting;
                    else if(waiting>100) {
                        CHECK(waiting>=495 && waiting<600);
                        CHECK(actors[0].stopped!=actors[1].stopped);
                        released=true;
                    } else waiting=0;
                }
                overlap |= footprints_overlap(actors[0],actors[1],0);
                cleared=std::max(approach(actors[0]),approach(actors[1])) < -8;
            }
            CHECK(released && overlap && cleared && !actors[0].stopped && !actors[1].stopped);
        }
    }

    // A second opposing car pins the passing car before its tail clears.
    // Only a fresh sustained cycle may retire that car.
    {
        Traffic traffic(21);
        traffic.add(tile,{});
        traffic.spawn(4,0,{},55);
        const auto& actors=traffic.agents();
        CHECK(actors.size()==4);
        const auto selected=actors.front().id;
        int contact=-1,tick=0;
        for(;tick<800 && actors.size()==4;++tick) {
            traffic.step(.05f,observer);
            if(actors.size()==4 && contact<0)
                for(const auto& other:actors)
                    if(other.id!=selected && footprints_overlap(actors.front(),other,0))
                        contact=tick;
        }
        CHECK(contact>=200 && tick-contact>=200 && actors.size()==3);
        CHECK(std::ranges::find(actors,selected,&Agent::id)==actors.end());
    }

    // Two independent deadlocks can mature in the same tick. The
    // second must stay intact until the first has had time to clear.
    auto c=a,d=b;
    c.object_id=d.object_id=501;
    for(auto* path:{&c,&d})
        for(auto& point:path->points) point.z+=90;
    tile.paths={a,b,c,d};
    Traffic traffic(109);
    traffic.add(tile,{});
    traffic.spawn(4,0,{0,0,45},100);
    const auto& actors=traffic.agents();
    CHECK(actors.size()==4);
    std::array<int,2> contact{-1,-1};
    for(int tick=0;tick<900 && (contact[0]<0 || contact[1]<0);++tick) {
        traffic.step(.05f,observer);
        for(const auto& car:actors) {
            auto& start=contact.at(car.object_id-500);
            for(const auto& other:actors)
                if(start<0 && car.id!=other.id && footprints_overlap(car,other,0))
                    start=tick;
        }
    }
    CHECK(contact[0]>=0 && contact[1]>=0 && std::abs(contact[0]-contact[1])>=199);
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

void retained_occupancy() {
    // Approach along both axes. The crossing is in the next lane, so a
    // change of aspect affects membership before a vehicle reaches the seam.
    Tile tile;
    auto approach=lane(1,0,-10);
    approach.points.front().z=-70;
    auto front=lane(2,0,60);
    front.points.front().z=-10;
    front.signal=0;
    auto side=front;
    side.signal=-1;
    side.index=1;
    side.blinker=2;
    side.points={{-70,0,0},{60,0,0}};
    tile.paths={approach,front,side};
    tile.signals.push_back({2,8,{{"Main",{{0,4},{6,4}}}}});
    const auto far=Mat4::translation({90,0,100});
    for(auto model:{TrafficModel::Vanilla,TrafficModel::Adaptive})
        for(unsigned interval:{1u,2u}) {
            Traffic retained(17),rebuilt(17);
            for(auto* traffic:{&retained,&rebuilt}) {
                traffic->set_model(model);
                traffic->set_update_interval(interval);
                traffic->add(tile,{});
                traffic->spawn(12,0,{-20,0,-20},45);
                CHECK(traffic->agents().size()>=6 && traffic->stats().connections==1);
            }
            for(int tick=0;tick<600;++tick) {
                if(tick%67==0)
                    for(auto* traffic:{&retained,&rebuilt})
                        traffic->set_time((tick/67)%2 ? 4.5 : 1.);
                const auto player=tick==320 && !retained.agents().empty()
                                     ?retained.agents().front().transform:far;
                if(tick==330)
                    for(auto* traffic:{&retained,&rebuilt})
                        traffic->spawn(10,0,{},70);
                // Republish identical membership to force a fresh index.
                // No actor leaves this area and no spawn draws random values.
                rebuilt.spawn(rebuilt.agents().size(),0,{},200);
                retained.step(.02f,player);
                rebuilt.step(.02f,player);
                CHECK(retained.agents().size()==rebuilt.agents().size());
                // Sweep across the queue and over its overpass. Check both
                // retained and republished membership against a full scan.
                Agent probe;
                probe.length=12;
                probe.width=2.45f;
                probe.transform=Mat4::translation({float(tick%70-35),tick%5==0?3.f:0.f,-2});
                const auto verify=[&](const Traffic& traffic,float gap) {
                    const bool expected=std::ranges::any_of(traffic.agents(),[&](const Agent& agent) {
                        return footprints_overlap(probe,agent,gap);
                    });
                    CHECK(traffic.overlaps_population(probe,gap)==expected);
                    CHECK(traffic.overlaps_population(probe,gap,true)==expected);
                };
                verify(retained,.04f);
                verify(rebuilt,1.f);
                for(std::size_t j=0;j<retained.agents().size();++j) {
                    const auto& a=retained.agents()[j];
                    const auto& b=rebuilt.agents()[j];
                    CHECK(a.id==b.id && a.speed==b.speed && a.transform.m==b.transform.m &&
                          a.braking==b.braking && a.travelled==b.travelled &&
                          a.stopped==b.stopped && a.priority_warning==b.priority_warning);
                }
            }
        }
}

void moving_neighbours() {
    // Mixed speeds, bends and opposing traffic cross cell boundaries in
    // both directions. Compare reuse against a fresh index on every step.
    Tile tile;
    for(int i=-8;i<=8;++i) {
        auto path=lane(static_cast<unsigned>(i+9),0,500);
        path.kind=i%3==0 ? 1 : 0;
        path.direction=path.kind ? 2 : (i&1);
        path.spline=true;
        path.rules.front().value=(i&2) ? 84.f : 30.f;
        path.points.clear();
        for(int j=-25;j<=25;++j)
            path.points.push_back({float(i)*4.f+std::sin(.6f*float(j)),0,float(j)*20.f});
        tile.paths.push_back(std::move(path));
    }
    for(auto model:{TrafficModel::Vanilla,TrafficModel::Adaptive})
        for(unsigned interval:{1u,2u}) {
            Traffic cached(173),fresh(173);
            const auto bus=Mat4::translation({-120,0,0});
            for(auto* sim:{&cached,&fresh}) {
                sim->set_model(model);
                sim->set_update_interval(interval);
                sim->add(tile,{});
                sim->step(0,bus);
                sim->spawn(96,48,{},155);
                CHECK(sim->agents().size()>120);
            }
            for(int tick=0;tick<350;++tick) {
                if(tick==121)
                    for(auto* sim:{&cached,&fresh}) sim->spawn(82,50,{},180);
                const auto cars=static_cast<std::size_t>(
                    std::ranges::count(fresh.agents(),0,&Agent::kind));
                fresh.spawn(cars,fresh.agents().size()-cars,{},800);
                cached.step(.02f,bus);
                fresh.step(.02f,bus);
                CHECK(cached.agents().size()==fresh.agents().size());
                for(std::size_t i=0;i<cached.agents().size();++i) {
                    const auto &a=cached.agents()[i], &b=fresh.agents()[i];
                    CHECK(a.id==b.id && a.speed==b.speed && a.travelled==b.travelled &&
                          a.transform.m==b.transform.m && a.stopped==b.stopped &&
                          a.braking==b.braking && a.priority_warning==b.priority_warning);
                }
                Agent probe;
                probe.length=tick%9==0 ? 72.f : 12.f;
                probe.width=2.55f;
                probe.transform=Mat4::translation({float(tick%90-45),tick%7==0 ? 3.f : 0.f,
                                                   float(tick-175)})*
                                Mat4::rotation({0,1,0},float(tick)*.22f);
                if(tick%11==0) probe.transform.m[8]=probe.transform.m[0];
                const float clearance=tick%13==0 ? 18.f : .04f;
                CHECK(cached.overlaps_population(probe,clearance)==
                      std::ranges::any_of(cached.agents(),[&](const Agent& other) {
                          return footprints_overlap(probe,other,clearance);
                      }));
            }
        }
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

void worker_traffic(TrafficModel model=TrafficModel::Vanilla) {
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
            traffic->set_model(model);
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
                      a[i].stopped==b[i].stopped && a[i].braking==b[i].braking);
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

void changing_neighbours() {
    Tile first, second, alternate;
    first.index=9; second.index=4; alternate.index=11;
    auto road=lane(201,0,30);
    road.spline=true;
    first.paths={road};
    road.object_id=202;
    second.paths={road};
    road.object_id=203;
    alternate.paths={road};
    for(auto model:{TrafficModel::Vanilla,TrafficModel::Adaptive}) {
        Traffic traffic(12);
        traffic.set_model(model);
        traffic.add(first,{});
        traffic.add(second,{0,0,30.95f});
        traffic.connect();
        CHECK(traffic.stats().lanes==2 && traffic.stats().connections==1);
        traffic.spawn(1,0,{0,0,10},9);
        CHECK(traffic.agents().size()==1 && traffic.agents()[0].object_id==201);
        const auto id=traffic.agents()[0].id;
        const auto start=position(traffic);
        // The old repaired endpoint would join both continuations directly.
        // From the authored endpoint there is no unique seam repair.
        traffic.add(alternate,{0,0,31.1f});
        traffic.connect();
        CHECK(traffic.stats().connections==0 && traffic.stats().sources==3);
        traffic.remove(second.index);
        traffic.connect();
        CHECK(traffic.stats().connections==1 && traffic.stats().sources==1);
        CHECK(traffic.agents().size()==1 && traffic.agents()[0].id==id && position(traffic)==start);
        traffic.remove(alternate.index);
        traffic.connect();
        CHECK(traffic.stats().connections==0 && traffic.stats().lanes==1);
        // A replacement can preserve the source path number and change
        // the direction, which must remove an actor on the deleted lane.
        first.paths[0].direction=2;
        traffic.add(first,{});
        traffic.connect();
        CHECK(traffic.stats().lanes==2 && traffic.agents().size()==1 && traffic.agents()[0].id==id);
        first.paths[0].direction=1;
        traffic.add(first,{});
        traffic.connect();
        CHECK(traffic.stats().lanes==1 && traffic.agents().empty());
        first.paths[0].direction=0;
    }
}

void preview_clearance() {
    // The first three half-metre poses clear an oncoming bus. The fourth
    // overlaps. Stopping the search after the minimum would miss the bus.
    Tile tile;
    tile.paths={lane(401,0,120)};
    for(float side:{0.f,2.09f}) {
        Traffic traffic(17);
        traffic.add(tile,{});
        traffic.spawn(1,0,{0,0,25},8);
        CHECK(traffic.agents().size()==1);
        const auto actor=traffic.agents().front();
        const auto before=position(traffic);
        const auto bus=Mat4::translation(before+Point3{side,0,actor.length/2+1.45f+2})*
                       Mat4::rotation({0,1,0},3.14159265f);
        traffic.step(.05f,bus,4,2.2f);
        const float travel=position(traffic).z-before.z;
        // At 2.09 m the tangent check still runs, but all preview
        // footprints clear the bus by 9 cm.
        if(side==0) CHECK(std::abs(travel-.15f)<.001f && traffic.agents().front().stopped);
        else CHECK(travel>.24f && !traffic.agents().front().stopped);
    }
}

void graded_indicators() {
    // The same turn crosses the indicator threshold only on level ground.
    // Projecting the current tangent onto the horizontal loses that distinction.
    for(float rise:{0.f,12.f}) {
        Tile tile;
        auto approach=lane(402,0,24);
        approach.points.back().y=rise;
        auto turn=lane(403,0,46);
        turn.points={{0,rise,24},{12,rise,46}};
        tile.paths={approach,turn};
        Traffic traffic(17);
        traffic.add(tile,{});
        traffic.spawn(1,0,{0,rise/2,12},3);
        traffic.step(.02f,Mat4::translation({90,0,90}));
        CHECK(traffic.agents().size()==1);
        const auto& actor=traffic.agents().front();
        CHECK(actor.object_id==402 && actor.blinker==(rise==0 ? 2 : 0));
        std::array<Mat4,40> poses;
        CHECK(traffic.preview(actor.id,poses,.5f)==poses.size());
        CHECK(poses.front().m==actor.transform.m);
        CHECK(poses.back().point({}).x>1 && poses.back().point({}).y==rise);
    }
}

void spline_seam() {
    Tile tile;
    auto first=lane(1,0,30);
    auto continuation=lane(2,0,90);
    continuation.points.front().z=30.95f;
    continuation.blinker=1;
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
    bool continued=false, signalled=false;
    for(int i=0;i<180 && !continued;++i) {
        const auto before=position(traffic);
        traffic.step(.02f,Mat4::translation({50,0,15}));
        CHECK(traffic.agents().size()==1 && traffic.agents().front().id==id);
        CHECK(length(position(traffic)-before)<.4f);
        continued=traffic.agents().front().object_id==2;
        signalled |= !continued && traffic.agents().front().blinker==1;
    }
    CHECK(continued && signalled);
}

} // namespace

int main() {
    try {
        signals_and_streaming(); avoidance(); warnings(); scheduled_footprints(); service_neighbours();
        crossing_clearance();
        crossing_clearance(true); queue_beyond_crossing();
        opposing_turns(); deadlock_recovery(); external_waits_are_not_deadlocks(); pedestrian_clearance(); oblique_walks(); pedestrian_at_bumper(); scheduled_flank();
        closed_lane(); preview_clearance(); graded_indicators(); spline_seam(); changing_neighbours();
        retained_occupancy(); moving_neighbours(); parallel_traffic(); worker_traffic(); interpolated_traffic();
        road_observer(); merging_car(); articulated_player();
        seamless_spawning(); adaptive_response(); adaptive_queue(); clear_exit();
        following_around_bend(false); following_around_bend(true);
        worker_traffic(TrafficModel::Adaptive);
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::cout << "Native lane traversal, signals, streaming and avoidance tests passed\n";
}
