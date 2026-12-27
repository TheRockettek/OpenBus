#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

struct Totals {
    std::array<unsigned,6> counts{};
    unsigned files=0,errors=0,attempts=0,success=0;
};

void examine(const Content& game,const std::filesystem::path& path,Totals& totals) {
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
    const auto count=bus.door_count();
    ++totals.counts.at(count);
    if (bus.door_opening(0)!=0 || bus.door_opening(count+1)!=0 ||
        bus.trigger("vehicle_door_0") || bus.trigger("vehicle_door_"+std::to_string(count+1)))
        throw std::runtime_error("bad door bounds");
    std::cout<<path.string()<<'\t'<<count;
    for (std::size_t n=1;n<=count;++n) {
        const auto button="vehicle_door_"+std::to_string(n);
        const bool press=bus.trigger(button);
        float highest=0,other=0;
        // Give the slowest pneumatic and memory controllers their full
        // travel. Sample the peak as automatic doors can already be closing.
        for (int i=0;i<25;++i) {
            bus.step(.2f,stopped);
            highest=std::max(highest,bus.door_opening(n));
            for (std::size_t j=1;j<=count;++j)
                if (j!=n) other=std::max(other,bus.door_opening(j));
        }
        const bool release=bus.trigger(button);
        bus.step(12,stopped);
        const float closed=bus.door_opening(n);
        const bool success=press && release && highest>.8f && closed<.05f && other<.05f;
        ++totals.attempts;
        if (success) ++totals.success;
        std::cout<<'\t'<<(success ? "pass" : "fail")<<','<<press<<','<<release
                 <<','<<highest<<','<<other<<','<<closed;
    }
    std::cout<<'\t'<<bus.machine().unhandled.size()<<'\n';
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
    std::cerr<<"files="<<totals.files<<" errors="<<totals.errors;
    for (std::size_t i=1;i<totals.counts.size();++i) std::cerr<<" doors"<<i<<'='<<totals.counts[i];
    std::cerr<<" isolated="<<totals.success<<'/'<<totals.attempts<<'\n';
    return !totals.files || totals.errors ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr<<"Door probe failed: "<<e.what()<<'\n';
    return 1;
}
