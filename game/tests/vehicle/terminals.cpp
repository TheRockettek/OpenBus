#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
namespace fs=std::filesystem;

struct Totals {
    unsigned files=0, errors=0, ibis=0, selected=0, route_only=0, printers=0, complete=0;
    std::map<std::string,unsigned> models;
};

// Exercise the real, powered entry, printing and collection scripts. A
// generic handover or a write to GivenTicket would invalidate this check.
void examine(const Content& game,const fs::path& path,Totals& totals) {
    Config cfg;
    cfg.bus=game.require(path);
    if (cfg.bus.parent_path().parent_path()!=game.require("Vehicles") ||
        key(cfg.bus.extension().string())!=".bus") throw std::runtime_error("unexpected vehicle path");
    cfg.depot=game.find(cfg.bus.parent_path(),"Grundorf.hof");
    if (cfg.depot.empty()) cfg.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.schedule=game.require("maps/Grundorf/TTData/76.ttl");
    cfg.prepared_schedule=std::make_shared<Schedule>(Schedule::load(cfg.schedule,cfg.selection));
    cfg.time=cfg.prepared_schedule->stops.at(0).departure;
    cfg.fonts=game.require("Fonts");
    cfg.tickets=game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    Bus bus(cfg);
    bus.step(.1f,{});
    const auto hardware=bus.terminal();
    const auto* model=hardware.efad ? "EFAD" : hardware.afr4 ? "AFR4" :
        hardware.atron ? "ATRON" : hardware.wayfarer ? "WF150" :
        hardware.ticketer ? "Ticketer" : hardware.printer ? "button" : "none";
    ++totals.models[model];
    const auto& vm=bus.machine();
    const auto press=[&](std::string_view id) {
        const bool found=bus.trigger("terminal_"+std::string(id));
        bus.step(.04f,{});
        return found;
    };
    unsigned fares=0;
    std::string result="none";
    if (hardware.printer) {
        ++totals.printers;
        result="ok";
        for (int fare=0;fare<5;++fare) {
            if (!press("fare_"+std::to_string(fare))) {result="button";break;}
            if (bus.terminal().fare!=fare) {result="selection";break;}
            if (!press("print")) {result="submit";break;}
            if (!bus.terminal().printing) {result="idle";break;}
            for (int i=0;i<100 && bus.terminal().printing;++i) bus.step(.02f,{});
            if (bus.terminal().printing) {result="timeout";break;}
            if (vm.locals.at("giventicket")!=static_cast<float>(fare)) {result="ticket";break;}
            if (!press("take") || vm.locals.at("giventicket")!=-1) {result="take";break;}
            ++fares;
        }
        if (fares==5) ++totals.complete;
    }
    std::string route="none";
    if (hardware.ibis) {
        ++totals.ibis;
        const auto& depot=bus.host().depot;
        const bool listed=depot && std::ranges::any_of(depot->routes,[](const Route& r){return r.code==7602;});
        route=listed ? "rejected" : "unlisted";
        const auto choose_route=[&] {
            bool accepted=true;
            for (auto key:{"route","0","2","enter"}) accepted=press(key) && accepted;
            const auto panel=bus.terminal();
            return accepted && panel.line==76 && panel.route==2 && bus.state().destination=="Bauernhof" &&
                   bus.host().schedule->target==u"Krankenhaus";
        };
        bool accepted=true;
        for (auto key:{"line","0","7","6","0","0","enter"}) accepted=press(key) && accepted;
        if (accepted && choose_route()) {
            ++totals.selected;
            route="ok";
        } else if (listed) {
            const auto& schedule=*bus.host().schedule;
            bus.set_service(schedule.line,schedule.target,schedule.profile);
            bus.step(.04f,{});
            if (choose_route()) {
                ++totals.route_only;
                route="route-only";
            }
        }
    }
    std::cout<<path.string()<<'\t'<<model<<'\t'<<fares<<'\t'<<result<<'\t'<<route<<'\t'
             <<vm.unhandled.size()<<'\n';
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("expected an OMSI installation and vehicle-fleet TSV on stdin");
    const Content game(argv[1]);
    Totals totals;
    for (std::string line;std::getline(std::cin,line);) {
        if (!line.starts_with("controlled\t") && !line.starts_with("single-door\t")) continue;
        const auto first=line.find('\t')+1;
        const auto path=line.substr(first,line.find('\t',first)-first);
        ++totals.files;
        try {examine(game,path,totals);}
        catch (const std::exception& e) {
            ++totals.errors;
            std::cerr<<path<<'\t'<<e.what()<<'\n';
        }
    }
    std::cerr<<"files="<<totals.files<<" IBIS="<<totals.ibis<<" return="<<totals.selected
             <<" route-only="<<totals.route_only
             <<" printer="<<totals.printers<<" five-fares="<<totals.complete<<" errors="<<totals.errors<<'\n';
    for (const auto& [name,n]:totals.models) std::cerr<<name<<'='<<n<<' ';
    std::cerr<<'\n';
    return !totals.files || totals.errors ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr<<"Terminal probe failed: "<<e.what()<<'\n';
    return 1;
}
