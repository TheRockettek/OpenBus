#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

struct Totals {
    unsigned files=0,errors=0,tank=0,used=0,pump=0,repair=0,quoted=0,reset=0,battery=0;
    unsigned washed=0,glass=0;
    std::array<unsigned,6> accepted{},cleared{};
};

void inspect(const Content& content,const std::string& relative,Totals& totals) {
    Config cfg;
    cfg.bus=content.require(relative);
    if (cfg.bus.parent_path().parent_path()!=content.require("Vehicles") ||
        key(cfg.bus.extension().string())!=".bus") throw std::runtime_error("unexpected vehicle path");
    cfg.depot=content.find(cfg.bus.parent_path(),"Grundorf.hof");
    if (cfg.depot.empty()) cfg.depot=content.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.schedule=content.require("maps/Grundorf/TTData/76.ttl");
    cfg.fonts=content.require("Fonts");
    cfg.tickets=content.require("TicketPacks/Berlin_1/Berlin_1.otp");
    bool depot=false;
    cfg.on_depot=[&](const Mat4&,Point3,Point3){return depot;};
    Bus bus(cfg);
    const auto initial=bus.maintenance();
    if (bus.maintain(MaintenanceAction::Refuel)) throw std::runtime_error("refuel off depot");
    const bool tank=bus.set_fuel_fraction(.5f);
    const auto half=bus.maintenance();
    bus.step(.5f,{});
    const auto warm=bus.maintenance();
    depot=true;
    const auto enabled=bus.trigger("vehicle_refuel");
    bus.step(.5f,{});
    const auto filled=bus.maintenance();
    const auto stopped=bus.trigger("vehicle_refuel_stop");
    const auto delta=filled.litres-warm.litres;
    const bool gain=enabled && stopped && delta>.01f;
    const bool glass=bus.program().blocks.contains("trigger:veh_wash");
    bus.machine().locals["dirt_norm"]=.1f;
    if (glass) bus.machine().locals["dirt_wiped"]=.06f;
    const bool wash=bus.trigger("vehicle_wash");
    bus.step(.2f,{});
    const auto after_wash=bus.maintenance();
    const bool clean=wash && !after_wash.washing && after_wash.dirt==0;
    totals.washed+=clean;
    totals.glass+=glass && after_wash.dirt_wiped==0;
    depot=false;
    auto& vm=bus.machine();
    if (initial.repair) vm.locals["engine_failure_general"]=1;
    const auto seed=vm.seed;
    const auto quote=bus.maintenance();
    if (seed!=vm.seed) throw std::runtime_error("repair quote changed seed");
    const auto repaired=bus.trigger("vehicle_repair");
    const auto clear=bus.maintenance();
    const bool reset=repaired && quote.engine_fault && !clear.engine_fault;
    totals.tank+=tank && std::abs(half.fraction-.5f)<.001f;
    totals.used+=warm.litres_used>half.litres_used;
    totals.pump+=gain;
    totals.repair+=initial.repair;
    totals.quoted+=quote.repair_minutes>quote.callout_minutes;
    totals.reset+=reset;
    totals.battery+=initial.battery;
    const auto inject=[&](std::size_t i,Bus& target,const char* fault,auto reported) {
        if (!target.trigger(std::string("vehicle_fault_")+fault)) return '-';
        ++totals.accepted[i];
        const auto before=target.maintenance();
        if (!reported(before) || !target.trigger("vehicle_repair") || reported(target.maintenance())) return '!';
        ++totals.cleared[i];
        return '+';
    };
    std::string incidents;
    incidents+=inject(0,bus,"engine",[](const auto& m){return m.engine_fault;});
    incidents+=inject(1,bus,"transmission",[](const auto& m){return m.transmission_fault;});
    incidents+=inject(2,bus,"electrical",[](const auto& m){return m.electrical_fault;});
    incidents+=inject(3,bus,"door",[](const auto& m){return m.door_fault;});
    incidents+=inject(4,bus,"lamp",[](const auto& m){return m.failed_lamps!=0;});
    cfg.auto_start=false;
    Bus cold(cfg);
    incidents+=inject(5,cold,"battery",[](const auto& m){return m.flat_battery;});
    std::cout<<relative<<'\t'<<half.capacity<<'\t'<<initial.litres<<'\t'<<half.litres-warm.litres
             <<'\t'<<warm.litres_used-half.litres_used<<'\t'<<warm.litres_per_hour<<'\t'<<delta
             <<'\t'<<gain<<'\t'<<initial.repair<<'\t'<<quote.repair_minutes<<'\t'<<reset
             <<'\t'<<initial.battery<<'\t'<<vm.unhandled.size()<<'\t'<<incidents
             <<'\t'<<clean<<'\t'<<glass<<'\t'<<after_wash.dirt_wiped<<'\n';
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("expected OMSI root and vehicle-fleet TSV on stdin");
    const Content game(argv[1]);
    Totals totals;
    for (std::string line;std::getline(std::cin,line);) {
        if (!line.starts_with("controlled\t") && !line.starts_with("single-door\t")) continue;
        const auto first=line.find('\t')+1;
        const auto path=line.substr(first,line.find('\t',first)-first);
        ++totals.files;
        try {inspect(game,path,totals);}
        catch(const std::exception& e) {++totals.errors;std::cerr<<path<<" "<<e.what()<<'\n';}
    }
    std::cerr<<"files="<<totals.files<<" errors="<<totals.errors<<" tanks="<<totals.tank
             <<" consumption="<<totals.used<<" refuel="<<totals.pump<<" repair="<<totals.repair
             <<" quoted="<<totals.quoted<<" reset="<<totals.reset<<" batteries="<<totals.battery<<'\n';
    std::cerr<<"Cleared/accepted";
    for (std::size_t i=0;i<totals.accepted.size();++i)
        std::cerr<<' '<<totals.cleared[i]<<'/'<<totals.accepted[i];
    std::cerr<<'\n';
    std::cerr<<"Wash exterior="<<totals.washed<<" scripted glass="<<totals.glass<<'\n';
    return totals.files && !totals.errors ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr<<"Maintenance survey failed: "<<e.what()<<'\n';
    return 1;
}
