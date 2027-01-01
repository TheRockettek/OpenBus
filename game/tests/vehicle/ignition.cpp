#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

struct Totals {
    unsigned files=0,cold=0,first=0,extended=0,stop=0,restart=0,powered=0,pressure=0,errors=0,unsupported=0;
};

// The recovered MAN tutorial watches the shaft cross 450 and 50 rpm.
// Report those observations separately from the script's engine_on flag.
float crank(Bus& bus,float& shaft) {
    if (!bus.command(Action::StartEngine)) return -1;
    const auto& state=bus.state();
    if (!bus.ignition().starting || bus.set_gear(Gear::Drive))
        throw std::runtime_error("starter interlock did not engage");
    float started=-1;
    for (int i=1;i<=700;++i) {
        bus.step(.1f,{});
        if (shaft<0 && state.rpm>450) shaft=static_cast<float>(i)*.1f;
        if (started<0 && state.engine_on) started=static_cast<float>(i)*.1f;
        // Allow three seconds for the crank, key return and initial idle.
        // Keep the actual key engaged longer if an authored test needs it.
        if (started>=0 && static_cast<float>(i)*.1f>=started+3-.001f && !bus.ignition().starting)
            return state.engine_on ? started : -1;
    }
    return -1;
}

void inspect(const Content& content,const std::string& relative,Totals& t,bool manual) {
    Config cfg;
    cfg.bus=content.require(relative);
    if (cfg.bus.parent_path().parent_path()!=content.require("Vehicles") ||
        key(cfg.bus.extension().string())!=".bus") throw std::runtime_error("unexpected vehicle path");
    cfg.depot=content.find(cfg.bus.parent_path(),"Grundorf.hof");
    if (cfg.depot.empty()) cfg.depot=content.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.schedule=content.require("maps/Grundorf/TTData/76.ttl");
    cfg.fonts=content.require("Fonts");
    cfg.tickets=content.require("TicketPacks/Berlin_1/Berlin_1.otp");
    cfg.auto_start=false;
    cfg.manual_transmission=manual;
    Bus bus(cfg);
    const auto& s=bus.state();
    if (s.engine_on) throw std::runtime_error("initially running");
    float shaft=-1,restart_shaft=-1;
    const float start=crank(bus,shaft);
    const auto status=bus.ignition();
    const float idle=s.rpm;
    t.cold+=start>=0;
    t.powered+=status.powered;
    t.pressure+=status.pressure_1_bar>=0 && status.pressure_2_bar>=0;
    const Controls brake{.brake=1,.clutch=s.manual ? 1.f : 0.f};
    bus.step(.3f,brake);
    const bool drive=bus.set_gear(Gear::Drive);
    if (s.parking_brake) bus.command(Action::ToggleParkingBrake);
    bus.step(2,brake);
    bus.step(5,{1});
    const float first=s.speed_kmh;
    t.first+=drive && first>4;
    // Simulate further air buildup on a restrained vehicle. Do not alter
    // low-pressure or spring-brake flags to force the wheels to turn.
    for (int i=0;i<30 && s.speed_kmh<=4;++i) bus.step(.5f,{1});
    const float speed=s.speed_kmh;
    t.extended+=drive && speed>4;
    bus.step(6,brake);
    bus.set_gear(Gear::Neutral);
    if (!s.parking_brake) bus.command(Action::ToggleParkingBrake);
    bus.step(1,{});
    const auto stopped=bus.command(Action::StopEngine);
    int ticks=0;
    while (++ticks<=200) {
        bus.step(.1f,{});
        if (!s.engine_on && s.rpm<50 && !bus.ignition().stopping) break;
    }
    const auto stop=stopped && ticks<=200 ? static_cast<float>(ticks)*.1f : -1;
    t.stop+=stop>=0;
    bus.step(1,{});
    const float restart=stop>=0 ? crank(bus,restart_shaft) : -1;
    t.restart+=restart>=0;
    std::cout<<relative<<'\t'<<status.starter_delay<<'\t'<<start<<'\t'<<shaft<<'\t'<<idle
             <<'\t'<<status.powered<<'\t'<<status.pressure_1_bar<<'\t'<<status.pressure_2_bar
             <<'\t'<<drive<<'\t'<<first<<'\t'<<speed<<'\t'<<stop<<'\t'<<restart
             <<'\t'<<restart_shaft<<'\t'<<bus.machine().unhandled.size()<<'\n';
}
}

int main(int argc,char** argv) try {
    if (argc<2 || argc>3 || (argc==3 && std::string_view(argv[2])!="--manual"))
        throw std::runtime_error("expected OMSI root, optional --manual and vehicle-fleet TSV on stdin");
    const Content game(argv[1]);
    Totals t;
    for (std::string line;std::getline(std::cin,line);) {
        if (!line.starts_with("controlled\t") && !line.starts_with("single-door\t")) continue;
        const auto first=line.find('\t')+1;
        const auto path=line.substr(first,line.find('\t',first)-first);
        ++t.files;
        try {inspect(game,path,t,argc==3);}
        catch(const std::exception& e) {
            if (argc==3 && std::string_view(e.what()).find(": no compatible manual transmission script")!=
                           std::string_view::npos) ++t.unsupported;
            else {++t.errors;std::cerr<<path<<" "<<e.what()<<'\n';}
        }
    }
    std::cerr<<"files="<<t.files<<" errors="<<t.errors<<" cold="<<t.cold<<" powered="<<t.powered
             <<" pressure="<<t.pressure<<" drive_5s="<<t.first<<" drive_20s="<<t.extended
             <<" stop="<<t.stop<<" restart="<<t.restart<<" unsupported="<<t.unsupported<<'\n';
    const auto expected=t.files-t.unsupported;
    return !expected || t.errors || t.cold!=expected || t.extended!=expected || t.restart!=expected ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr<<"Ignition diagnostic failed: "<<e.what()<<'\n';
    return 1;
}
