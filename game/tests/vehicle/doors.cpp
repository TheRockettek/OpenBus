#include "content.hpp"
#include "passengers/passenger.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

struct Totals {
    std::array<unsigned,6> counts{};
    unsigned files=0,errors=0,attempts=0,success=0;
};

// Exercise the stationary service sequence with the same authored controls
// and passenger requests as AUTO. Retry failures with the parking brake and
// then neutral to distinguish missing prerequisites from other script issues.
std::string service(const Config& cfg, const passengers::Layout& cabin,
                    bool force_park, bool neutral, bool detail) {
    Bus bus(cfg);
    const Controls stopped{.brake=.8f};
    const auto& s=bus.state();
    bus.step(.5f,stopped);
    if (neutral) bus.set_gear(Gear::Neutral);
    else if (!s.manual) bus.set_gear(Gear::Drive);
    if (s.parking_brake!=force_park) bus.command(Action::ToggleParkingBrake);
    bus.step(2,stopped);
    if (!s.traction_ready) return "startup";
    if (std::abs(s.speed)>.15f) return "moving";
    const auto numbers=cabin.door_map();
    const bool individual=!numbers.empty() &&
        *std::max_element(numbers.begin(),numbers.end())==bus.door_count();
    const auto available=[&] {
        if (cabin.exits.empty()) return s.door_front>=.65f;
        for (std::size_t i=0;i<cabin.exits.size();++i) {
            const auto door=numbers[cabin.exits[i].point];
            const auto& vars=bus.machine().locals;
            const auto flag=vars.find("pax_exit"+std::to_string(i)+"_open");
            const auto opening=individual?bus.door_opening(door):door==1?s.door_front:s.door_rear;
            if (opening>=(door==1?.65f:.60f) &&
                (flag==vars.end() || flag->second>.5f)) return true;
        }
        return false;
    };
    const auto park=[&] {
        if (!s.parking_brake) bus.command(Action::ToggleParkingBrake);
        bus.step(1,stopped);
    };
    if (bus.front_requires_parking()) park();
    bus.command(Action::DoorRequest);
    for (int i=0;i<600 && s.door_front<.65f;++i) {
        if (i%150==0 && s.door_front<.25f) bus.command(Action::ToggleDoorFront);
        bus.step(.02f,stopped);
    }
    const auto failure=[&](const char* stage) {
        if (detail) {
            std::cerr<<cfg.bus.filename().string()<<' '<<stage<<" park="<<s.parking_brake
                     <<" front="<<s.door_front<<" rear="<<s.door_rear;
            const auto& vars=bus.machine().locals;
            for (const auto key:{"elec_busbar_main","elec_busbar_avail","bremse_halte_sw",
                                 "bremse_halte","bremse_feststell_sw","door_20h_sw",
                                 "bremse_p_tank01","bremse_p_tank02","bremse_p_tank04",
                                 "bremse_p_tank05","doortarget_0","doortarget_1","doortarget_23",
                                 "door_canopenfront","door_canopenmidrear","safe_door_opening",
                                 "pax_exit0_open","pax_exit1_open"})
                if (const auto it=vars.find(key);it!=vars.end()) std::cerr<<' '<<key<<'='<<it->second;
            std::cerr<<'\n';
        }
        return std::string(stage);
    };
    if (s.door_front<.65f) {
        const auto result=failure("front");
        if (detail) {
            const bool triggered=bus.trigger("bus_doorfront0");
            bus.step(2,stopped);
            std::cerr<<"  direct front trigger="<<triggered<<" opening="<<s.door_front<<'\n';
        }
        return result;
    }
    if (!available() && bus.rear_requires_parking()) park();
    for (int i=0;i<600 && !available();++i) {
        if (bus.door_count()>1 && i%150==0 && s.door_rear<.1f)
            bus.command(Action::ToggleDoorRear);
        for (std::size_t lane=0;lane<cabin.exits.size() && lane<8;++lane)
            bus.request_exit(lane);
        bus.step(.02f,stopped);
    }
    if (!available()) return failure("exit");
    int retry=0;
    for (int i=0;i<1500 && (s.door_front>.05f || s.door_rear>.05f);++i) {
        const auto front=s.door_front,rear=s.door_rear;
        if (retry<=0) {
            bus.command(front>.05f?Action::ToggleDoorFront:Action::ToggleDoorRear);
            retry=200;
        }
        bus.step(.02f,stopped);
        --retry;
        if (s.door_front<front || s.door_rear<rear) retry=std::max(retry,15);
    }
    return s.door_front>.05f || s.door_rear>.05f ? failure("close") : "pass";
}

int service_audit(const Content& game,std::string_view filter) {
    namespace fs=std::filesystem;
    std::map<std::string,unsigned> totals;
    for (const auto& entry:fs::recursive_directory_iterator(game.require("Vehicles"))) {
        if (!entry.is_regular_file() || key(entry.path().extension().string())!=".bus") continue;
        const auto path=entry.path();
        const auto label=path.lexically_relative(game.root()).string();
        if (!filter.empty() && label.find(filter)==std::string::npos) continue;
        std::string result,parked,neutral;
        try {
            const auto spec=Spec::load(path);
            if (spec.script_shared) result="linked";
            else if (spec.driver_cameras.empty()) result="no-cab";
            else {
                Config cfg;
                cfg.bus=path;
                cfg.depot=game.find(path.parent_path(),"Grundorf.hof");
                if (cfg.depot.empty()) cfg.depot=game.find("Vehicles/MAN_SD202/Grundorf.hof");
                cfg.schedule=game.find("maps/Grundorf/TTData/76.ttl");
                cfg.fonts=game.find("Fonts");
                cfg.tickets=game.find("TicketPacks/Berlin_1/Berlin_1.otp");
                const auto cabin=passengers::Layout::linked(game,path);
                const bool detail=!filter.empty();
                result=service(cfg,cabin,false,false,detail);
                if (result!="pass") parked=service(cfg,cabin,true,false,detail);
                if (!parked.empty() && parked!="pass") neutral=service(cfg,cabin,true,true,detail);
            }
        } catch (const std::exception& e) {
            result="error";
            parked=e.what();
            std::replace(parked.begin(),parked.end(),'\n',' ');
        }
        ++totals[result];
        std::cout<<label<<'\t'<<result<<'\t'<<parked<<'\t'<<neutral<<'\n';
    }
    for (const auto& [result,count]:totals) std::cerr<<result<<'='<<count<<' ';
    std::cerr<<'\n';
    return totals.empty()?1:0;
}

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
    if (argc<2 || argc>4) throw std::runtime_error("expected an OMSI installation and vehicle-fleet TSV on stdin or --service-audit [filter]");
    const Content game(argv[1]);
    if (argc>=3 && std::string_view(argv[2])=="--service-audit") return service_audit(game,argc==4?argv[3]:"");
    if (argc!=2) throw std::runtime_error("unknown door probe option");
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
