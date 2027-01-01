#include "passengers/passenger.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::passengers;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void density(const Content& game) {
    check(demand(14)==14 && demand(14,0)==0 && demand(14,200)==28,"station percentages");
    check(demand(1,50)==0 && demand(3,50)==2 && demand(5,50)==2 && demand(7,50)==4,
          "ties to even");
    check(demand(1,50,2,.75f)==1 && demand(20,100,1.5f,.5f)==15 &&
          demand(20,100,1,2)==20,"single rounding and short-time saturation");
    check(demand(2,500)==10 && demand(1,-50)==0 &&
          demand(10,100,std::numeric_limits<float>::infinity())==0 &&
          demand(std::numeric_limits<unsigned>::max(),200)==std::numeric_limits<unsigned>::max(),
          "bounded station demand");
    const auto curve=Density::load(game,"curve.cfg");
    check(curve.size()==5 && curve.at(3.25f*3600)==.5f && curve.at(6.5f*3600)==.75f &&
          curve.at(7*3600)==2 && curve.at(-3600)==2 && curve.at(86400)==0,
          "authored order, descending points, steps and midnight");
    const auto constant=Density::load(game,"fixture.bus");
    check(constant.size()==1 && constant.at(1)==1 && Density{}.at(0)==1,"density fallback");

    const Call stand{42,1,7,2,0,false};
    const auto first=exchange(stand,17,4,10,100,constant);
    check(first.board==5 && first.leave==1,"did not preserve seeded route draw");
    const auto second=exchange(stand,99,4,10,100,constant);
    check(second.board==6 && second.leave==1,"admitted passengers to unavailable seats");
    const auto simultaneous=exchange(stand,17,10,10,100,constant);
    check(!simultaneous.board && simultaneous.leave==1,"capacity must precede departures");
    const auto overflow=exchange(stand,std::numeric_limits<unsigned>::max(),5,10,100,constant);
    check(overflow.board==5 && overflow.leave==3,"departure seed wraps");
    const std::array calls{
        Call{42,6,6,0,3.25f*3600,false},  // 3 board
        Call{42,6,6,2,7*3600,false},      // 7 board, one leaves
        Call{42,6,6,2,24*3600,false},     // zero at midnight, one leaves
        Call{42,6,6,2,31*3600,false},     // two free places at the start
        Call{42,6,6,2,32*3600,true}
    };
    const auto load=[&](std::size_t count) {
        return estimate_load(std::span(calls).first(count),17,10,100,curve);
    };
    check(load(0)==0 && load(1)==3 && load(2)==9 && load(3)==8 && load(4)==9 && !load(5),
          "clocked passenger history or final discharge");
    check(!estimate_load(std::span(calls).first(4),17,0,100,curve) &&
          !estimate_load(std::span(calls).first(4),17,10,0,curve),"disabled boarding");
    const Call bad{1,std::numeric_limits<float>::quiet_NaN(),-5,-2,1,false};
    check(!exchange(bad,0,10,30,100,constant).board && !exchange(bad,0,10,30,100,constant).leave,
          "malformed station bounds");
}

void restored(const Content& game,const vehicle::Config& config) {
    vehicle::Bus bus(config);
    Cabin a(game,"fixture.bus"),b(game,"fixture.bus");
    auto& vm=bus.machine();
    const auto seed=vm.seed;
    const auto events=vm.event_count;
    for (auto* cabin:{&a,&b}) {
        cabin->restore(2,bus,47);
        check(cabin->onboard()==2 && cabin->riders().size()==2 && cabin->outside().empty() &&
              bus.host().seat_occupants.size()==2 && bus.host().path_occupants.empty() &&
              vm.locals.at("humans_count")==2,"restored occupancy");
        for (const auto& p:cabin->riders())
            check(p.seated && !p.walking && !p.buying && !p.alighting && p.link==none,
                  "restoration must settle existing riders");
        cabin->update(.02f,2,bus,0,0);
        check(cabin->onboard()==2 && cabin->riders().size()==2 && vm.seed==seed && vm.event_count==events,
              "restore credited crossings or emitted events");
    }
    for (std::size_t i=0;i<2;++i)
        check(a.riders()[i].id==b.riders()[i].id && a.riders()[i].seat==b.riders()[i].seat,
              "nonrepeatable restored rider");
    bool rejected=false;
    try { a.restore(4,bus,47); }
    catch (const std::out_of_range&) { rejected=true; }
    check(rejected && a.onboard()==2 && vm.locals.at("humans_count")==2,"over-capacity restore");
    a.restore(3,bus,47);
    check(a.riders().size()==3 && !a.riders().back().seated,"standing capacity after seats");
    a.update(.02f,2,bus,0,1);
    check(a.onboard()==2 && vm.locals.at("humans_count")==2,"alighting a transferred rider");
    a.restore(0,bus,47);
    check(a.riders().empty() && bus.host().seat_occupants.empty() &&
          vm.locals.at("humans_count")==0,"reset existing cabin");
}

void layout(const Cabin& cabin) {
    const auto& l = cabin.layout();
    check(l.door_map()==std::vector<std::size_t>({1,0,0,0,2}),"door numeration");
    check(cabin.capacity() == 3 && l.drivers.size() == 1, "seat and driver counts");
    check(l.entries.size() == 1 && !l.entries[0].ticket_sale, "ticket gate");
    check(l.points.size() == 5 && l.links.size() == 4 && l.links[1].one_way, "network");
    check(l.links[0].step_sound == 0 && l.links[3].room_height == 1.85f, "path metadata");
    check(l.step_sounds.at(0).at(0) == "step.wav", "step sound list");
    check(l.validator && l.ticket_sale && l.change && l.change->attachment == "counter", "ticketing points");
    check(l.seats[0].point == 1 && l.seats[1].point == 2 && l.seats[2].point == 3, "aisle anchors");
    check(l.seats[0].script_index == 1 && l.seats[0].lights[2] == 7, "seat ABI");
    check(l.seats[0].transform().vector({0,0,1}).x < -0.99f, "seat heading");
}

void mapped_queue(const Content& game,vehicle::Config config) {
    config.position={12,0,-2};
    config.heading=1.25f;
    vehicle::Bus bus(config);
    Cabin cabin(game,"fixture.bus");
    const auto pose=bus.state().transform();
    const auto marker=pose.point({1.65f,.12f,2});
    const auto seated=pose.point({2.3f,.82f,2});
    const auto standing=pose.point({2.5f,.22f,3});
    WaitingLayout places{{{seated,1.2f,.6f},{standing,-.3f,0},{standing,-.3f,0}},1};
    unsigned samples=0;
    cabin.set_ground([&](float,float)->std::optional<float>{++samples;return 0.f;});
    for(int step=0;step<10;++step) {
        cabin.queue(10,marker,config.heading,0,places);
        cabin.update(.02f,0,bus,0,0);
    }
    const auto people=cabin.outside();
    check(samples==0 && people.size()==2,"mapped crowd capacity and authored height");
    check(people[0].seated!=people[1].seated,"duplicate waiting place");
    for(const auto& person:people) {
        check(!person.walking && person.id<=2 && person.seat==none,"stable waiting IDs and no cabin allocation");
        check(length(person.position-(person.seated?seated:standing))<.001f &&
              person.heading==(person.seated?1.2f:-.3f) && person.waiting_height==(person.seated?.6f:0.f),
              "waiting seat, foot, height or yaw");
    }
    bus.machine().locals["door_0"]=1;
    bus.step(.02f,{});
    cabin.update(.04f,0,bus,0,0);
    const auto& outside=cabin.outside();
    check(outside.front().walking && !outside.front().seated &&
          outside.back().walking && !outside.back().seated,
          "mapped queue stages both riders at the entrance");
    const auto lead=outside.front();
    cabin.queue(9,marker,config.heading,0,places);
    cabin.update(.02f,1,bus,1,0);
    check(cabin.onboard()==1 && cabin.riders()[0].id==lead.id &&
          cabin.riders()[0].waiting_place==none,"transfer from map to vehicle");
    cabin.update(.02f,1,bus,1,0);
    // The two standing records share a physical place. Either index is valid.
    check(cabin.outside().size()==2 && cabin.outside()[0].id==people[1].id &&
          cabin.outside()[0].waiting_place==people[1].waiting_place && cabin.outside()[1].id==3 &&
          length(cabin.outside()[1].position-people[0].position)<.2f,
          "waiting overflow must refill the free place without reallocating other riders");

    cabin.reset(0);
    bus.teleport({50,0,-2},config.heading);
    cabin.queue(2,marker,config.heading,0,WaitingLayout{{},-1});
    cabin.update(.02f,0,bus,0,0);
    check(cabin.outside().empty(),"mapped timing point must not invent a queue");
    cabin.queue(1,marker,config.heading,0,WaitingLayout{{{standing,-.3f,0}},-1});
    cabin.update(.02f,0,bus,0,0);
    check(cabin.outside().size()==1 &&
          length(cabin.outside().front().position-standing)<.001f,"streamed waiting positions were not refreshed");
}

void queue(const Content& game,vehicle::Config config) {
    config.position={12,0,-2};
    config.heading=1.25f;
    vehicle::Bus bus(config);
    Cabin cabin(game,"fixture.bus");
    const auto pose=bus.state().transform();
    const auto marker=pose.point({1.65f,.12f,2});
    unsigned samples=0;
    cabin.set_ground([&](float x,float)->std::optional<float>{++samples;return .01f*x;});
    bool rejected=false;
    try {cabin.queue(3,marker,std::numeric_limits<float>::infinity());}
    catch (const std::invalid_argument&) {rejected=true;}
    check(rejected,"bad queue pose");
    bus.teleport({50,0,-2},config.heading);
    cabin.queue(3,marker,config.heading);
    cabin.update(.02f,0,bus,0,0);
    check(cabin.outside().size()==3 && cabin.riders().empty() && cabin.onboard()==0,"approach preview");
    const auto approach=cabin.outside();
    for (const auto& p:approach)
        check(std::abs(p.position.y-.01f*p.position.x)<.001f && !p.walking &&
              dot(p.position-marker,pose.vector({1,0,0}))>1.25f,"ground sampling or clear curb");
    check(length(approach[0].position-approach[1].position)>.80f &&
          approach[0].cycle!=approach[1].cycle && approach[0].heading!=approach[1].heading,
          "queue separation and posture");
    cabin.update(.3f,0,bus,0,0);
    check(samples==3 && cabin.outside().front().id==approach[0].id,"stationary queue cache");
    bus.teleport(config.position,config.heading);
    cabin.queue(3,marker,config.heading);
    cabin.update(.02f,0,bus,0,0);
    check(!cabin.outside()[0].walking && length(cabin.outside()[0].position-approach[0].position)<.001f,
          "approach before door opened");
    cabin.update(.9f,0,bus,0,0);
    auto& v=bus.machine().locals;
    check(v.at("pax_entry0_req")==1 && bus.request_entry(7) && bus.request_exit(7) &&
          !bus.request_entry(8) && !bus.request_exit(8),"entry request and lane limits");
    v["door_0"]=1;
    bus.step(.02f,{});
    check(v.at("test_entry_read")==1 && v.at("test_final_lanes")==2 &&
          v.at("pax_entry0_req")==0 && v.at("pax_exit7_req")==0,"request timing");
    bus.step(.02f,{});
    check(v.at("test_entry_read")==0 && v.at("test_final_lanes")==0,"stale request");
    cabin.update(.02f,0,bus,0,0);
    check(cabin.outside()[0].walking && !cabin.outside()[1].walking &&
          !cabin.outside()[2].walking && length(cabin.outside()[0].position-approach[0].position)<.03f,
          "lead rider approach");
    const auto before=cabin.outside()[0];
    cabin.queue(2,marker,config.heading);
    cabin.update(.02f,1,bus,1,0);
    check(cabin.onboard()==1 && cabin.riders().size()==1 && cabin.outside().size()==2 &&
          cabin.outside()[0].id==approach[1].id && cabin.riders()[0].id==before.id,"queue identity");
    check(length(bus.state().transform().point(cabin.riders()[0].position)-before.position)<.03f,
          "world to cabin jump");
    check(cabin.crossing_doors(),"accepted passenger still approaching door");
    cabin.queue(0,marker,config.heading,1);
    cabin.update(5,1,bus,1,0);
    check(!cabin.crossing_doors(),"completed threshold crossing releases automatic departure");
    check(cabin.riders()[0].seated && cabin.outside().empty(),"settle after queue");
    v["door_0"]=0;
    v["door_2"]=1;
    bus.step(.02f,{});
    cabin.update(.02f,0,bus,1,1);
    bus.step(.02f,{});
    check(v.at("test_exit_read")==1 && v.at("pax_exit0_req")==0,"exit request edge");
    cabin.queue(0,marker,config.heading,0);
    bool walked=false;
    for (int i=0;i<500;++i) {
        cabin.update(.02f,0,bus,1,1);
        if (cabin.outside().empty()) continue;
        check(cabin.outside().size()==1 && cabin.riders().empty() &&
              cabin.outside()[0].id==before.id && cabin.outside()[0].walking &&
              cabin.outside()[0].alighting,"departure identity");
        walked=true;
    }
    check(walked,"no visible outdoor departure");
    check(cabin.outside().empty(),"departure timed out");
    cabin.queue(100000,marker,config.heading);
    cabin.update(0,0,bus);
    check(cabin.outside().size()==32,"unbounded crowd");
    cabin.reset(0);
    check(cabin.outside().empty(),"reset crowd");
}

void platform_interlocks(const Content& game,vehicle::Config config) {
    using vehicle::Action;
    using vehicle::Gear;
    vehicle::Bus bus(config);
    bus.machine().locals["door_0"]=1;
    bus.step(.02f,{});
    auto check_queue=[&](float heading,bool walking) {
        Cabin cabin(game,"fixture.bus");
        const auto marker=bus.state().transform().point({1.65f,.12f,2});
        cabin.queue(2,marker,heading);
        cabin.update(.04f,0,bus,0,0);
        check(cabin.outside().size()==2 && cabin.outside()[0].walking==walking,
              "queue approach requires stopped, correctly oriented bus");
    };
    check_queue(config.heading,true);
    check_queue(config.heading+1.57079633f,false);
    check_queue(config.heading+3.14159265f,false);
    check(bus.set_gear(Gear::Drive) && bus.command(Action::ToggleParkingBrake),"moving queue fixture");
    bus.step(1,{1});
    check(bus.state().speed>.35f && bus.state().speed<35.f,"queue fixture is moving");
    check_queue(bus.state().heading,false);
}

void partial_exit(const Content& game,vehicle::Config config) {
    vehicle::Bus bus(config);
    Cabin cabin(game,"fixture.bus");
    cabin.reset(3);
    const auto rear=cabin.riders().back().id;
    bus.machine().locals["door_0"]=1;
    bus.step(.02f,{});
    check(!cabin.exit_available(bus), "an open front entry is not an exit");
    bus.machine().locals["door_2"]=.7f;
    bus.step(.02f,{});
    check(bus.state().door_front>.95f && bus.state().door_rear>.6f && bus.state().door_rear<.9f,
          "partially open rear exit fixture");
    check(cabin.exit_available(bus), "authored rear exit is available");
    cabin.update(.02f,2,bus,0,1);
    const auto rider=std::find_if(cabin.riders().begin(),cabin.riders().end(),[](const auto& p){return p.alighting;});
    check(rider!=cabin.riders().end() && rider->id==rear,"accepted transfer chooses the open rear exit");
}

void transitions(Cabin& cabin) {
    cabin.update(2, 3, 0, 0);
    check(cabin.riders().empty(), "boarded through closed doors");
    cabin.update(.01f, 3, 1, 0);
    check(cabin.onboard() == 1 && cabin.riders().front().walking, "first boarder");
    const auto first = cabin.riders().front().id;
    cabin.update(5, 3, 0, 0);
    check(cabin.onboard() == 1 && cabin.riders().front().seated, "closing interrupted boarding");
    check(cabin.riders().front().id == first, "unstable identifier");
    cabin.update(10, 10, 1, 0);
    check(cabin.onboard() == 3 && cabin.riders().size() == 3, "capacity");
    const auto& standing = cabin.riders().back();
    check(!standing.seated && !standing.walking, "standing place");
    check(std::abs(standing.transform().point({}).y - .35f) < 1e-4, "standing origin");
    cabin.update(5, 0, 0, 0);
    check(cabin.onboard() == 3, "closed exits");
    cabin.update(5, 0, 1, 0);
    check(cabin.onboard() == 3, "front entry cannot discharge passengers through a closed rear exit");
    cabin.update(10, 0, 0, 1);
    check(cabin.riders().empty(), "rear exit");
}

void counters(Cabin& cabin, vehicle::Bus& bus) {
    cabin.reset(2, 12, 10);
    cabin.update(0, 2, bus, 12, 10);
    auto& h = bus.host();
    check(h.seat_occupants.size() == 2 && !h.seat_occupants.contains(0), "driver excluded");
    check(bus.machine().locals.at("humans_count") == 2, "payload");
    const auto old = cabin.riders()[0].id;
    const auto previous = cabin.riders()[1].id;
    cabin.update(.02f, 2, bus, 13, 11);
    check(cabin.onboard() == 2 && cabin.riders().size() == 3, "equal count turnover");
    check(cabin.riders()[1].alighting && cabin.riders()[1].id == previous, "outgoing rider identity");
    check(cabin.riders()[2].walking && cabin.riders()[2].id > previous, "replacement rider");
    bool walking_count = false;
    for (int i = 0; i < 350; ++i) {
        cabin.update(.02f, 2, bus, 13, 11);
        if (!h.path_occupants.empty()) {
            const auto [link, count] = *h.path_occupants.begin();
            bus.machine().push(static_cast<float>(link));
            check(h.handle("gethumancountonpathlink", bus.machine()), "path callback");
            check(bus.machine().stack[0] == static_cast<float>(count), "path count");
            walking_count = true;
        }
    }
    check(walking_count && h.path_occupants.empty(), "walk not reported");
    check(cabin.riders().size() == 2 && cabin.riders()[0].id == old, "turnover completion");
    check(h.seat_occupants.size() == 2, "seat occupancy");
    bus.machine().push(1);
    check(h.handle("gethumancountonseat", bus.machine()) && bus.machine().stack[0] == 1, "seat callback");
    cabin.update(12, 0, bus, 13, 13);
    check(cabin.riders().empty() && bus.machine().locals.at("humans_count") == 0, "late departures");
    cabin.update(0, 1, bus, 1, 0);
    check(cabin.onboard() == 1 && cabin.riders().front().seated, "counter reset");
    bool rejected = false;
    try { cabin.update(-1, 0, bus); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "negative update accepted");
}

void chain(const std::filesystem::path& tests) {
    Content content(tests);
    vehicle::Config config;
    config.bus=content.require("vehicle/chain.bus");
    vehicle::Bus bus(config);
    check(bus.set_gear(vehicle::Gear::Drive) && bus.command(vehicle::Action::ToggleParkingBrake),"chain gear");
    bus.step(6,{1,0,.4f});
    Cabin cabin(content,config.bus);
    const auto& layout=cabin.layout();
    check(cabin.capacity()==3 && layout.gangways.size()==2 && layout.section_offsets.size()==3,
          "chain capacity and joints");
    check(layout.section_offsets[2].z==-11 && layout.seats[2].section==2,"third section layout");
    int tail_steps=0;
    bool tail_link=false;
    bus.set_event_sink([&](std::string_view kind,std::string_view event) {
        if (kind=="step" && event.starts_with("2 ") && event.ends_with(" Example_Step_1.wav")) ++tail_steps;
    });
    cabin.update(0,3,bus,3,0);
    auto world=[&](const Rider& p){
        const auto pose=p.section==0 ? bus.state().transform() : bus.trailers()[p.section-1].transform();
        return pose.point(p.position);
    };
    auto person=cabin.riders().back();
    auto last=world(person);
    int crossed=0;
    for(int i=0;i<3000;++i) {
        const bool leaving=i>=1500;
        cabin.update(.02f,leaving?0:3,bus,3,leaving?3:0);
        for(const auto& p:cabin.riders()) if(p.id==person.id) {
            const auto here=world(p);
            if(p.section!=person.section) {
                check(length(here-last)<.04f,"section transform jump");
                ++crossed;
            }
            check(p.trailer==(p.section!=0),"legacy rider flag");
            if(p.section==2 && p.link==5) {
                check(bus.host().path_occupants.contains(4) && !bus.host().path_occupants.contains(5),
                      "script path index excludes first gangway");
                tail_link=true;
            }
            last=here;
            person=p;
        }
        if(i==1499) check(person.seated && person.section==2,"last axle seat");
    }
    check(crossed==4 && cabin.riders().empty(),"both gangways in both directions");
    check(tail_steps>0 && tail_link,"last section sound pack and script link");
}

void loaded_sections(const std::filesystem::path& tests) {
    const Content content(tests);
    vehicle::Config config;
    config.bus=content.require("vehicle/joint.bus");
    config.passenger_balance=100;
    vehicle::Bus bus(config);
    Cabin cabin(content,config.bus);
    auto tail_mass=[&] {
        // Refresh to static equilibrium after an immediate service handover.
        bus.set_surface({});
        const auto wheels=bus.wheel_contacts();
        check(wheels.size()==6 && wheels[4].section==1,"linked section survey");
        return (wheels[4].load+wheels[5].load)/9.81f;
    };
    const auto empty=tail_mass();
    cabin.restore(2,bus,47);
    check(bus.uses_passenger_balance() && cabin.onboard()==2,"restore both seats");
    // The rear seat is behind the axle on a body without a bounding box.
    // Its weight stops at that axle. The other rider sits in the front body.
    check(std::abs(tail_mass()-empty-75)<1,"trailer seat supports one rider");
    const auto wheels=bus.wheel_contacts();
    check(wheels[4].load>wheels[5].load,"left-hand seat shifts the trailer load left");
    const std::array<vehicle::PassengerLoad,2> hitch{{{}, {1,0,3}}};
    bus.set_passengers(1,hitch);
    check(std::abs(tail_mass()-empty)<1,"rider over the hitch is supported by the parent");
    cabin.restore(0,bus,47);
    check(std::abs(tail_mass()-empty)<1 && bus.machine().locals.at("humans_count")==0,
          "empty cabin clears the load");
}

void linked(const std::filesystem::path& tests) {
    Content content(tests);
    vehicle::Config config;
    config.bus = content.require("vehicle/joint.bus");
    vehicle::Bus bus(config);
    check(bus.set_gear(vehicle::Gear::Drive) && bus.command(vehicle::Action::ToggleParkingBrake), "drive");
    bus.step(5,{1,0,.5f});
    check(bus.trailer() && bus.trailer()->joint_yaw>.2f,"coupled test placement");
    Cabin cabin(content,config.bus);
    const auto& layout = cabin.layout();
    check(layout.gangway==3 && cabin.capacity()==2 && layout.in_trailer(3),"combined layout");
    check(layout.seats[1].trailer && layout.seats[1].script_index==1, "trailing seat index");
    check(std::abs(layout.links[3].distance-.5f)<.001f, "gap length");
    cabin.update(0,2,bus,2,0);
    const auto id = cabin.riders().back().id;
    const auto world = [&](const Rider& p) {
        return (p.trailer ? bus.trailer()->transform() : bus.state().transform()).point(p.position);
    };
    auto last = world(cabin.riders().back());
    bool previous = false;
    int crossings = 0;
    for (int i=0;i<1500;++i) {
        const bool leaving = i >= 750;
        cabin.update(.02f,leaving ? 0 : 2,bus,2,leaving ? 2 : 0);
        for (const auto& p : cabin.riders()) if (p.id==id) {
            const auto position = world(p);
            if (p.trailer != previous) {
                ++crossings;
                check(length(last-position)<.04f,"gangway teleport");
            }
            previous = p.trailer;
            last = position;
        }
        if (i==749) {
            check(cabin.riders().back().seated && previous,"rear seating");
            check(bus.host().seat_occupants.size()==2,"linked seat occupancy");
        }
    }
    check(crossings==2 && cabin.riders().empty(),"round-trip across joint");
    cabin.buyer(true);
    cabin.buyer(true);
    cabin.update(3,0,bus,2,2);
    check(cabin.riders().size()==1 && !cabin.onboard(),"pending buyer count");
    const auto buyer = cabin.riders().front();
    check(buyer.buying && !buyer.walking && buyer.seat==none,"buyer at counter");
    check(length(buyer.position-layout.points.at(1))<.001f,"counter anchor");
    cabin.buyer(false);
    cabin.update(.5f,0,bus,2,2);
    cabin.update(.1f,1,bus,3,2);
    check(cabin.riders().size()==1 && cabin.riders().front().id==buyer.id &&
          !cabin.riders().front().buying && cabin.onboard()==1,"buyer transfer");
    cabin.buyer(true);
    cabin.buyer(false);
    cabin.update(3,1,bus,3,2);
    check(cabin.riders().size()==1 && cabin.onboard()==1,"aborted buyer");
}
}

int main(int argc, char** argv) try {
    if (argc != 3) throw std::runtime_error("expected cabin fixture directory and vehicle");
    const Content game(argv[1]);
    density(game);
    Cabin cabin(game, "fixture.bus");
    layout(cabin);
    transitions(cabin);
    vehicle::Config config;
    config.bus = argv[2];
    restored(game,config);
    queue(game,config);
    mapped_queue(game,config);
    platform_interlocks(game,config);
    partial_exit(game,config);
    vehicle::Bus bus(config);
    counters(cabin, bus);
    loaded_sections(std::filesystem::path(argv[2]).parent_path().parent_path());
    linked(std::filesystem::path(argv[2]).parent_path().parent_path());
    chain(std::filesystem::path(argv[2]).parent_path().parent_path());
    std::cout << "Passenger tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Passenger test failed: " << e.what() << '\n';
    return 1;
}
