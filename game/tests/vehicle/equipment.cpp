#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
namespace fs=std::filesystem;

struct Totals {
    unsigned files=0, errors=0, kneeling=0, lowered=0, retarder=0, lever=0, ranges=0, selected=0;
};

void examine(const Content& game,const fs::path& path,Totals& totals) {
    Config cfg;
    cfg.bus=game.require(path);
    if (cfg.bus.parent_path().parent_path()!=game.require("Vehicles") ||
        key(cfg.bus.extension().string())!=".bus") throw std::runtime_error("unexpected vehicle path");
    cfg.depot=game.find(cfg.bus.parent_path(),"Grundorf.hof");
    if (cfg.depot.empty()) cfg.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.schedule=game.require("maps/Grundorf/TTData/76.ttl");
    cfg.fonts=game.require("Fonts");
    cfg.tickets=game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    Bus bus(cfg);
    const Controls stopped{.brake=1};
    bus.step(.5f,stopped);
    const auto capabilities=bus.equipment();
    bool lever=false, selected=false;
    if (capabilities.retarder) {
        ++totals.retarder;
        const auto click=[&](std::string_view key,int position){
            if (!bus.trigger(key)) return false;
            bus.step(.16f,stopped);
            return bus.equipment().retarder_level==position;
        };
        lever=true;
        for (int i=1;i<=capabilities.retarder_levels;++i) lever &= click("vehicle_retarder_more",i);
        for (int i=capabilities.retarder_levels-1;i>=0;--i) lever &= click("vehicle_retarder_less",i);
        lever &= bus.trigger("vehicle_retarder");
        bus.step(.16f,stopped);
        lever &= bus.equipment().retarder_level>0 && click("vehicle_retarder",0);
        if (lever) ++totals.lever;
    }
    if (capabilities.ranges) {
        ++totals.ranges;
        selected=true;
        for (int i=1;i<=capabilities.ranges;++i) {
            selected &= bus.trigger("vehicle_range_"+std::to_string(i));
            bus.step(.2f,stopped);
            selected &= bus.equipment().range==i && bus.state().gear==Gear::Drive;
        }
        selected &= bus.set_gear(Gear::Drive);
        bus.step(.2f,stopped);
        selected &= bus.equipment().range==0 && bus.state().gear==Gear::Drive;
        selected &= bus.set_gear(Gear::Neutral);
        if (selected) ++totals.selected;
    }
    bool down=false,up=false;
    float lower=0,recover=0;
    if (capabilities.kneeling) {
        ++totals.kneeling;
        // Settle and let the air circuits reach working pressure.
        bus.step(9.5f,stopped);
        const auto before=bus.equipment();
        const auto& blocks=bus.program().blocks;
        const auto writes=[&](const char* name,const char* variable) {
            const auto found=blocks.find(name);
            return found!=blocks.end() && std::ranges::any_of(found->second.instructions,
                [&](const Instruction& op){return op.kind==Instruction::Kind::Store && op.name==variable;});
        };
        const bool door=writes("trigger:cp_kneel_down","cp_kneel_sw") ||
                        writes("trigger:cp_kneel_down_toggle","cp_kneel_down_sw");
        if (door) {
            bus.command(Action::ToggleDoorFront);
            bus.step(2.f,stopped);
        }
        down=bus.trigger("vehicle_kneel_down");
        bus.step(4.f,stopped);
        const auto middle=bus.equipment();
        up=bus.trigger("vehicle_kneel_up");
        if (door && bus.state().door_front>.5f) bus.command(Action::ToggleDoorFront);
        bus.step(4.f,stopped);
        const auto after=bus.equipment();
        const auto left=before.suspension_left-middle.suspension_left;
        const auto right=before.suspension_right-middle.suspension_right;
        lower=std::max(left,right);
        recover=left>right ? after.suspension_left-middle.suspension_left :
                             after.suspension_right-middle.suspension_right;
        if (lower>.005f && recover>.005f) ++totals.lowered;
    }
    std::cout<<path.string()<<'\t'<<capabilities.retarder_levels<<'\t'<<lever<<'\t'
             <<capabilities.ranges<<'\t'<<selected<<'\t'<<capabilities.kneeling<<'\t'
             <<down<<'\t'<<up<<'\t'<<lower<<'\t'<<recover<<'\t'
             <<bus.machine().unhandled.size()<<'\n';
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
    std::cerr<<"files="<<totals.files<<" retarder="<<totals.retarder<<" lever="<<totals.lever
             <<" ranges="<<totals.ranges<<" selected="<<totals.selected<<" kneeling="<<totals.kneeling
             <<" lowered="<<totals.lowered<<" errors="<<totals.errors<<'\n';
    return !totals.files || totals.errors ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr<<"Equipment probe failed: "<<e.what()<<'\n';
    return 1;
}
