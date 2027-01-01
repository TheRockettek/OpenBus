#include "passengers/passenger.hpp"
#include "world/world.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::passengers;

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

void density(const Content& game) {
    const auto grundorf=Density::load(game,"maps/Grundorf");
    const auto peak=grundorf.at(7*3600);
    const auto late=grundorf.at(10*3600);
    check(grundorf.size()==11 && grundorf.at(4*3600)==0 && grundorf.at(5*3600)==.5f &&
          grundorf.at(8*3600)==1 && peak==1.2f && late==.6f &&
          demand(10,100,peak)==12 && demand(10,50,peak)==6 && demand(10,100,late)==6,
          "Grundorf daytime demand");
    std::cout<<"Grundorf base 10 -> "<<demand(10,100,peak)<<" at 07:00, "
             <<demand(10,100,late)<<" at 10:00 and "<<demand(10,100,grundorf.at(4*3600))
             <<" at 04:00\n";
    for (const auto& dir:std::filesystem::directory_iterator(game.require("maps"))) {
        if (dir.is_symlink() || !dir.is_directory()) continue;
        const auto file=game.find(dir.path(),"global.cfg");
        if (file.empty()) continue;
        const auto map=Density::load(game,file);
        std::uint64_t before=0,after=0;
        for (int i=0;i<1440;++i) {
            const auto factor=map.at(static_cast<float>(i*60));
            check(std::isfinite(factor) && factor>=0,"invalid passenger density");
            before+=10;
            after+=demand(10,100,factor);
        }
        std::cout<<dir.path().filename()<<" passenger points="<<map.size()
                 <<" daily base="<<before<<" adjusted="<<after<<'\n';
    }
}

void handoff(const Content& game) {
    const auto folder=game.require("maps/Grundorf");
    const auto map=TerrainMap::load(folder);
    world::Loader loader(game,folder,map);
    std::map<std::uint32_t,world::Stop> platforms;
    for (std::size_t i=0;i<map.tiles.size();++i) {
        if (map.tiles[i].terrain.empty()) continue;
        for (const auto& p:loader.load(i).stops) platforms.emplace(p.id,p);
    }
    const auto density=Density::load(game,folder);
    const auto schedule=Schedule::load(game.require(folder,"TTData/76.ttl"));
    check(schedule.stops.size()==8,"expected eight calls on Grundorf 76");
    std::vector<Call> calls;
    for (const auto& s:schedule.stops) {
        if (s.stopping==2) continue;
        const auto& p=platforms.at(s.object_id);
        calls.push_back({p.id,p.boarding_min,p.boarding_max,p.alighting,s.arrival,false});
    }
    check(calls.size()==8 && calls[2].id==129,"Grundorf pickup at Nordspitze");
    calls.back().final=true;
    const auto previous=std::span(calls).first(2);
    const auto dawn=estimate_load(previous,1,79,100,density);
    const auto constant=estimate_load(previous,1,79,100,Density{});
    const auto shift=7*3600-calls.front().arrival;
    for (auto& stop:calls) stop.arrival+=shift;
    const auto rush=estimate_load(previous,1,79,100,density);
    std::cout<<"Grundorf handoff after two calls, dawn="<<dawn<<" constant="<<constant<<" peak="<<rush<<'\n';
    check(dawn==0 && constant==4 && rush==5,"unexpected Grundorf seeding or service clock");
    for (unsigned count:{1u,17u,79u,182u}) {
        unsigned aboard=0;
        for (std::size_t n=0;n<calls.size();++n) {
            const auto next=exchange(calls[n],1,aboard,count,100,density);
            check(next.board<=count-aboard && next.leave<=aboard,"invalid passenger transfer");
            aboard+=next.board;
            aboard-=next.leave;
            check(aboard==estimate_load(std::span(calls).first(n+1),1,count,100,density),
                  "onboard count differs from live stop sequence");
        }
        check(!aboard,"passengers left at terminus");
    }
    for (const auto* file:{"Vehicles/MAN_SD202/MAN_D92.bus","Vehicles/MAN_NL_NG/MAN_GN92_main.bus",
                           "Vehicles/VanHool_A3xx/VHA32598_Main.bus"}) {
        if (game.find(file).empty()) continue;
        vehicle::Config c;
        c.bus=game.require(file);
        vehicle::Bus bus(c);
        Cabin cabin(game,file);
        const auto seed=bus.machine().seed;
        const auto count=std::min(36u,cabin.capacity());
        const auto restore=[&](unsigned number) {
            cabin.restore(count,bus,number);
            check(cabin.onboard()==count && cabin.outside().empty() &&
                  bus.host().seat_occupants.size()==count && bus.host().path_occupants.empty() &&
                  bus.machine().locals.at("humans_count")==static_cast<float>(count),
                  "restored occupancy mismatch");
            std::vector<std::size_t> seats;
            std::set<std::size_t> sections;
            for (const auto& rider:cabin.riders()) {
                const auto& seat=cabin.layout().seats.at(rider.seat);
                check(rider.seated && !rider.walking && rider.section==seat.section &&
                      length(rider.position-seat.position)<.001f,"rider outside transferred seat");
                seats.push_back(rider.seat);
                sections.insert(rider.section);
            }
            check(sections.size()==1+bus.trailers().size(),"handover concentrated in one body");
            cabin.update(.02f,count,bus,0,0);
            check(bus.machine().seed==seed && cabin.onboard()==count,"restore consumed VM random state");
            return seats;
        };
        const auto initial=restore(17);
        check(initial==restore(17) && initial!=restore(31),"seeded seat allocation");
        cabin.update(.02f,count-1,bus,0,1);
        check(cabin.onboard()==count-1,"first alighting after transfer");
        std::cout<<file<<" restored="<<count<<" sections="<<bus.trailers().size()+1<<'\n';
    }
}

void queue(const Content& game) {
    vehicle::Config cfg;
    cfg.bus=game.require("Vehicles/MAN_SD202/MAN_D92.bus");
    cfg.position={-8,0,32};
    cfg.heading=-.74f;
    vehicle::Bus bus(cfg);
    Cabin cabin(game,cfg.bus);
    const vehicle::Controls stopped{.brake=1};
    bus.step(.5f,stopped);
    const auto marker=bus.state().transform().point(
        cabin.layout().points[cabin.layout().entries.front().point]+Point3{.6f,-.3f,0});
    cabin.queue(3,marker,cfg.heading);
    cabin.update(.1f,0,bus,0,0);
    const auto first=cabin.outside().at(0).id,second=cabin.outside().at(1).id,third=cabin.outside().at(2).id;
    check(bus.trigger("vehicle_door_1"),"D92 queue release");
    for (int i=0;i<180;++i) {
        bus.step(.02f,stopped);
        cabin.update(.02f,0,bus,0,0);
    }
    const auto& v=bus.machine().locals;
    check(v.at("pax_entry0_open")>.5f && v.at("pax_entry0_req")==1,"entry lane signals");
    const auto start=cabin.outside().front().position;
    cabin.buyer(true);
    cabin.update(.02f,0,bus,0,0);
    check(cabin.riders().size()==1 && cabin.riders().front().id==first &&
          cabin.riders().front().buying && !cabin.onboard() && cabin.outside().size()==2 &&
          cabin.outside().front().id==second,"D92 buyer queue identity");
    check(length(bus.state().transform().point(cabin.riders().front().position)-start)<.04f,
          "D92 buyer queue continuity");
    cabin.update(5,0,bus,0,0);
    check(!cabin.riders().front().walking,"D92 buyer arrival");
    cabin.queue(2,marker,cfg.heading);
    cabin.buyer(false);
    cabin.update(.02f,1,bus,1,0);
    check(cabin.riders().front().id==first && !cabin.riders().front().buying && cabin.onboard()==1 &&
          cabin.outside().size()==2 && cabin.outside().front().id==second,"D92 paid transfer");
    cabin.queue(1,marker,cfg.heading);
    cabin.update(.72f,2,bus,2,0);
    check(cabin.riders().back().id==second && cabin.outside().size()==1 &&
          cabin.outside().front().id==third,"D92 following rider");
    cabin.queue(0,marker,cfg.heading);
    cabin.update(.72f,3,bus,3,0);
    check(cabin.riders().back().id==third && cabin.outside().empty(),"D92 last rider");
    cabin.update(15,3,bus,3,0);
    check(bus.host().seat_occupants.size()==3 && bus.host().path_occupants.empty(),"D92 queue seated");
    std::cout<<"D92 queue, request lanes, counter, transfer and seated identities passed\n";
}

void exits(const Content& game,const std::string& file,std::size_t count) {
    Cabin cabin(game,file);
    const auto& layout=cabin.layout();
    const auto map=layout.door_map();
    vehicle::Config cfg;
    cfg.bus=game.require(file);
    vehicle::Bus bus(cfg);
    check(bus.door_count()==count && *std::max_element(map.begin(),map.end())==count,file+" door count");
    std::vector<std::size_t> spoken;
    bus.set_event_sink([&](std::string_view kind,std::string_view text) {
        if (kind!="voice_at" || !text.ends_with(" goodbye")) return;
        std::istringstream input{std::string(text)};
        std::size_t section;
        Point3 p;
        check(static_cast<bool>(input>>section>>p.x>>p.y>>p.z),"departure point");
        for (auto door:layout.exits) {
            if (layout.section(door.point)!=section || std::abs(layout.points[door.point].z-p.z)>.01f) continue;
            spoken.push_back(map[door.point]);
            return;
        }
        throw std::runtime_error("passenger left outside declared portal");
    });
    const auto capacity=cabin.capacity();
    const vehicle::Controls stopped{.brake=1};
    bus.step(.5f,stopped);
    for (std::size_t i=2;i<=count;++i) {
        const auto key="vehicle_door_"+std::to_string(i);
        check(bus.trigger(key),"open single exit");
        bus.step(3,stopped);
        check(bus.door_opening(i)>.8f && bus.state().door_front==0,"single exit motion");
        cabin.reset(capacity);
        cabin.update(12,capacity-1,bus);
        check(spoken.size()==1 && spoken.front()==i,file+" walked to a closed exit");
        spoken.clear();
        cabin.reset(capacity);
        cabin.update(0,capacity,bus,0,0);
        check(bus.trigger(key),"release exit");
        bus.step(12,stopped);
        check(bus.state().door_rear<.05f,"exit closure");
        cabin.update(12,capacity-1,bus,0,1);
        check(spoken.size()==1 && spoken.front()==i,file+" lost final crossing");
        spoken.clear();
    }
    std::cout<<file<<" isolated departure paths="<<count-1<<" including accepted late crossings\n";
}

void kowloon_doors(const Content& game,const std::string& file) {
    vehicle::Config cfg;
    cfg.bus=game.require(file);
    vehicle::Bus bus(cfg);
    Cabin cabin(game,file);
    const auto& layout=cabin.layout();
    const auto doors=layout.door_map();
    check(bus.door_count()==2 &&
          std::ranges::all_of(layout.entries,[&](const auto& d){return doors[d.point]==1;}) &&
          std::ranges::all_of(layout.exits,[&](const auto& d){return doors[d.point]==2;}),
          "Kowloon authored front entries and middle exits");
    const vehicle::Controls stopped{.brake=1};
    bus.step(.5f,stopped);
    check(bus.trigger("vehicle_door_1"),"Kowloon front control");
    bus.step(5,stopped);
    check(bus.door_opening(1)>.9f && !cabin.exit_available(bus),
          "Kowloon front door cannot discharge passengers");
    check(!cabin.prepare_boarding(bus) && cabin.onboard()==0,
          "Kowloon admission waits for entrance approach");
    float elapsed=0;
    while (!cabin.prepare_boarding(bus) && elapsed<15) {
        cabin.buyer(false);
        cabin.update(.02f,0,bus,0,0);
        elapsed+=.02f;
    }
    check(elapsed>.5f && elapsed<15 && cabin.riders().size()==1 &&
          !cabin.riders().front().walking && cabin.onboard()==0,
          "Kowloon rider reaches the validator before admission");
    const auto id=cabin.riders().front().id;
    cabin.update(.02f,1,bus,1,0);
    check(cabin.onboard()==1 && cabin.riders().front().id==id,
          "Kowloon admitted rider retains identity");
    cabin.update(15,1,bus,1,0);
    check(bus.trigger("vehicle_door_2"),"Kowloon middle door control");
    bus.step(5,stopped);
    check(cabin.exit_available(bus),"Kowloon middle exit becomes available");
    bool left=false;
    bus.set_event_sink([&](std::string_view kind,std::string_view text) {
        if (kind!="voice_at" || !text.ends_with(" goodbye")) return;
        std::istringstream input{std::string(text)};
        std::size_t section;
        Point3 p;
        check(static_cast<bool>(input>>section>>p.x>>p.y>>p.z),"Kowloon exit point");
        check(std::ranges::any_of(layout.exits,[&](const auto& d){
            return doors[d.point]==2 && layout.section(d.point)==section &&
                   std::abs(layout.points[d.point].z-p.z)<.01f;
        }),"Kowloon passenger used the middle exit");
        left=true;
    });
    cabin.update(30,0,bus,1,1);
    check(left && !cabin.onboard() && cabin.riders().empty(),"Kowloon alighting complete");
    std::cout<<"Kowloon entrance pacing and middle exit passed\n";
}

void exercise(const Content& game, const std::string& file, unsigned expected, unsigned expected_standing,
              unsigned rear = 0, unsigned exit_count = 2) {
    Cabin cabin(game, file);
    const auto& l = cabin.layout();
    check(cabin.capacity() == expected, file + " cabin capacity");
    check(l.exits.size() == exit_count, file + " exits");
    check((l.gangway != none) == (rear != 0), file + " gangway");
    if (!l.next_vehicle) {
        check(l.drivers.size() == 1 && l.entries.size() == 2, file + " driver and entries");
        check(l.entries[0].ticket_sale && !l.entries[1].ticket_sale, file + " ticketing gate");
        check(l.validator && l.ticket_sale, file + " ticketing coordinates");
        if (file.find("MAN_") != std::string::npos) check(l.money && l.change, file + " change points");
    }
    if (file.find("GN92_main") != std::string::npos)
        check(l.previous_vehicle == 16, "GN92 front gangway");
    if (file.find("GN92_trail") != std::string::npos)
        check(l.next_vehicle == 0, "GN92 trailer gangway");
    unsigned upper = 0;
    std::set<std::uint64_t> walked, crossed;
    std::set<std::size_t> used_links;
    for (int i = 0; i < 2400; ++i) {
        cabin.update(.1f, expected, 1, 0);
        for (const auto& p : cabin.riders()) {
            if (p.walking) walked.insert(p.id);
            if (p.trailer && p.walking) crossed.insert(p.id);
            if (p.link != none) used_links.insert(p.link);
            check(p.cycle >= 0 && p.cycle < 1 && std::isfinite(p.heading), "gait");
        }
    }
    check(cabin.onboard() == expected && cabin.riders().size() == expected, file + " full boarding");
    check(walked.size() == expected, file + " missing boarding motion");
    check(crossed.size() == rear, file + " missing gangway motion");
    unsigned standing = 0;
    std::set<std::size_t> reservations;
    for (const auto& p : cabin.riders()) {
        check(!p.walking && !p.alighting && p.seat < l.seats.size(), file + " unfinished boarding");
        check(length(p.position - l.seats[p.seat].position) < .001f, "seat anchor");
        check(p.trailer == l.seats[p.seat].trailer && p.section==l.seats[p.seat].section &&
              p.section==l.section(l.seats[p.seat].point), "seat section");
        if (!p.seated) ++standing;
        if (p.position.y > 2.2f) ++upper;
        reservations.insert(p.seat);
    }
    check(standing == expected_standing && reservations.size() == expected, file + " standing allocation");
    if (file.find("MAN_SD") != std::string::npos) check(upper >= 30, "upper deck access");
    cabin.update(2, 0, 0, 0);
    check(cabin.onboard() == expected, "closed door departure");
    // Door numbers are local when the GN92 trailer is exercised by itself.
    // Its sole physical doorway is then door 1, even with two exit lanes.
    const bool isolated = l.next_vehicle.has_value();
    if (isolated) {
        const auto doors = l.door_map();
        for (const auto& exit : l.exits)
            check(doors.at(exit.point) == 1, file + " isolated exit numbering");
        cabin.update(2, 0, 0, 1);
        check(cabin.onboard() == expected, file + " closed local door");
    }
    for (int i = 0; i < 2400; ++i) {
        cabin.update(.1f, 0, isolated ? 1.f : 0.f, isolated ? 0.f : 1.f);
        for (const auto& p : cabin.riders())
            if (p.link != none) used_links.insert(p.link);
    }
    check(!cabin.onboard() && cabin.riders().empty(), file + " all passengers exited");
    std::cout << file << " positions=" << expected << " upper=" << upper << " standing=" << standing
              << " points=" << l.points.size() << " links=" << l.links.size()
              << " walked=" << used_links.size() << '\n';
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("expected an OMSI installation directory");
    const Content game(argv[1]);
    density(game);
    handoff(game);
    queue(game);
    exercise(game, "Vehicles/MAN_SD202/MAN_D92.bus", 79, 0);
    exercise(game, "Vehicles/MAN_SD200/MAN_SD77.bus", 88, 0);
    exercise(game, "Vehicles/MAN_NL_NG/MAN_EN92_main.bus", 40, 6);
    exercise(game, "Vehicles/MAN_NL_NG/MAN_GN92_main.bus", 59, 6, 32, 4);
    exits(game,"Vehicles/MAN_NL_NG/MAN_GN92_main.bus",3);
    exercise(game, "Vehicles/MAN_NL_NG/MAN_GN92_trail.bus", 32, 0);
    const auto* ag79 = "Vehicles/VanHool_A120_AG280/VHAG280-1979_Main.bus";
    const auto* ag81 = "Vehicles/VanHool_A120_AG280/VHAG280-1981_Main.bus";
    if (!game.find(ag79).empty()) exercise(game,ag79,137,86,64,6);
    if (!game.find(ag79).empty()) exits(game,ag79,4);
    if (!game.find(ag81).empty()) exercise(game,ag81,133,82,60,6);
    const auto* a325="Vehicles/VanHool_A3xx/VHA32598_Main.bus";
    const auto* a525="Vehicles/VanHool_A3xx/VHA52501_Main.bus";
    if (!game.find(a325).empty()) exercise(game,a325,182,131,112,8);
    if (!game.find(a325).empty()) exits(game,a325,5);
    if (!game.find(a525).empty()) exercise(game,a525,167,92,97,6);
    const auto* kowloon="Vehicles/Dennis_Eniro500/ATE_MKI_voith.bus";
    if (!game.find(kowloon).empty()) kowloon_doors(game,kowloon);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Installed passenger test failed: " << e.what() << '\n';
    return 1;
}
