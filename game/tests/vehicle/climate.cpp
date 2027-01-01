#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
namespace fs=std::filesystem;

struct Totals {
    unsigned files=0, errors=0;
    std::array<unsigned,9> tested{},passed{};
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

    bus.set_weather(12,.8f,1);
    bus.set_dewpoint(8);
    const auto hardware=bus.climate();
    std::array<int,9> status{};
    const auto test=[&](int i,bool available,const auto& invoke) {
        if (!available) return;
        auto& n=totals.tested.at(static_cast<std::size_t>(i));
        ++n;
        const bool ok=invoke();
        status.at(static_cast<std::size_t>(i))=ok ? 1 : -1;
        if (ok) ++totals.passed.at(static_cast<std::size_t>(i));
    };
    const auto press=[&](const char* button,float time=.1f) {
        const bool ok=bus.trigger(std::string("vehicle_")+button);
        bus.step(time,stopped);
        return ok;
    };
    const auto flip=[&](const char* button,bool Climate::*field) {
        const bool original=bus.climate().*field;
        const bool first=press(button) && bus.climate().*field!=original;
        const bool second=press(button) && bus.climate().*field==original;
        return first && second;
    };
    test(0,hardware.heater,[&]{return flip("heater",&Climate::heater_on);});
    test(1,hardware.fan,[&]{
        const float old=bus.climate().fan_setting;
        const bool up=old<.99f;
        return press(up?"fan_more":"fan_less") &&
               ((bus.climate().fan_setting-old)*(up ? 1.f : -1.f)>.001f);
    });
    test(2,hardware.temperature_control,[&]{
        const float old=bus.climate().temperature_setting;
        const bool up=old<.99f;
        return press(up?"temp_more":"temp_less",.6f) &&
               ((bus.climate().temperature_setting-old)*(up ? 1.f : -1.f)>.001f);
    });
    test(3,hardware.defrost,[&]{return flip("defrost",&Climate::defrost_on);});
    test(4,hardware.aircon,[&]{return flip("aircon",&Climate::aircon_on);});
    test(5,hardware.stop_brake,[&]{return flip("stop_brake",&Climate::stop_brake_on);});
    bool stop_active=false;
    if (hardware.stop_brake) {
        press("stop_brake",.2f);
        stop_active=bus.climate().stop_brake_active;
        press("stop_brake",.2f);
    }
    std::string sequence;
    test(6,hardware.wiper_modes>0,[&]{
        bool ok=true;
        const auto step=[&](const char* button,int expected) {
            const bool accepted=press(button);
            const int mode=bus.climate().wiper_mode;
            sequence+=std::to_string(mode);
            if (!accepted || expected!=mode) ok=false;
        };
        if (bus.climate().wiper_mode!=0) press("wiper_off");
        for (int i=1;i<=hardware.wiper_modes;++i) step("wiper_more",i);
        for (int i=hardware.wiper_modes-1;i>=1;--i) step("wiper_less",i);
        step("wiper_off",0);
        return ok;
    });
    float peak=0;
    test(8,hardware.wiper_modes>0,[&]{
        bool ok=bus.trigger("vehicle_wiper_more");
        ok &= bus.trigger("vehicle_wiper_more");
        float lo=1,hi=0;
        for (int i=0;i<100;++i) {
            bus.step(.02f,stopped);
            const auto value=bus.climate().wiper_position;
            lo=std::min(lo,value);
            hi=std::max(hi,value);
        }
        press("wiper_off");
        return ok && hi-lo>.1f;
    });
    test(7,hardware.washer,[&]{
        bool ok=press("washer") && bus.climate().washing;
        for (int i=0;i<60;++i) {
            bus.step(.02f,stopped);
            peak=std::max(peak,bus.climate().wiper_position);
        }
        return ok && !bus.climate().washing;
    });
    const auto climate=bus.climate();
    if (!(std::isfinite(climate.relative_humidity) && std::isfinite(climate.cabin_temperature) &&
          std::isfinite(climate.precipitation_rate))) throw std::runtime_error("invalid climate state");
    std::cout<<path.string();
    for (int x:status) std::cout<<'\t'<<x;
    std::cout<<'\t'<<sequence<<'\t'<<peak<<'\t'<<stop_active<<'\t'<<bus.machine().unhandled.size()<<'\n';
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
    const std::array names{"heater","fan","temp","defrost","aircon","stop","modes","washer","motion"};
    std::cerr<<"files="<<totals.files<<" errors="<<totals.errors;
    for (std::size_t i=0;i<names.size();++i)
        std::cerr<<' '<<names[i]<<'='<<totals.passed[i]<<'/'<<totals.tested[i];
    std::cerr<<'\n';
    return !totals.files || totals.errors ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr<<"Climate probe failed: "<<e.what()<<'\n';
    return 1;
}
