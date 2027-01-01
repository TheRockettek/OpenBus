#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

struct Probe {
    float spring=0,drag=0,vibration=0;
    std::uint32_t shortest=0,longest=0;
    void sample(const Feedback& f) {
        for (float x:{f.spring,f.saturation,f.friction,f.vibration,std::abs(f.centre)})
            if (!(x>=0 && x<=1)) throw std::runtime_error("unnormalized wheel signal");
        if (f.period_us>65535000 || (f.vibration>0 && !f.period_us)) throw std::runtime_error("period");
        spring=std::max(spring,f.spring);
        drag=std::max(drag,f.friction);
        vibration=std::max(vibration,f.vibration);
        if (f.vibration>0) {
            if (!shortest || f.period_us<shortest) shortest=f.period_us;
            longest=std::max(longest,f.period_us);
        }
    }
};

void run(const Content& game,const std::string& relative) {
    Config c;
    c.bus=game.require(relative);
    if (c.bus.parent_path().parent_path()!=game.require("Vehicles") || key(c.bus.extension().string())!=".bus")
        throw std::runtime_error("unexpected bus path");
    c.depot=game.find(c.bus.parent_path(),"Grundorf.hof");
    if (c.depot.empty()) c.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    c.schedule=game.require("maps/Grundorf/TTData/76.ttl");
    c.tickets=game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    Bus bus(c);
    Probe idle,road;
    for (int i=0;i<50;++i) {
        bus.step(.02f,{.brake=.8f});
        idle.sample(bus.feedback());
    }
    if (!bus.set_gear(Gear::Drive)) throw std::runtime_error("Drive request");
    bool pedal=false;
    for (int i=0;i<50;++i) {
        bus.step(.02f,{.brake=.8f});
        pedal|=bus.shift_requires_brake();
    }
    if (bus.state().parking_brake && !bus.command(Action::ToggleParkingBrake))
        throw std::runtime_error("parking release");
    for (int i=0;i<300;++i) {
        bus.step(.02f,{.throttle=.8f});
        road.sample(bus.feedback());
    }
    const auto& v=bus.machine().locals;
    std::cout<<relative<<'\t'<<pedal<<'\t'<<bus.front_requires_parking()<<'\t'
             <<(v.contains("ff_vib_period") && v.contains("ff_vib_amp"))<<'\t'
             <<idle.drag<<'\t'<<idle.vibration<<'\t'<<idle.shortest<<'\t'<<idle.longest<<'\t'
             <<road.spring<<'\t'<<road.vibration<<'\t'<<road.shortest<<'\t'<<road.longest<<'\t'
             <<bus.state().speed_kmh<<'\t'<<bus.machine().unhandled.size()<<'\n';
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::invalid_argument("expected installation root and vehicle-fleet TSV on stdin");
    Content game(argv[1]);
    int files=0,failures=0;
    std::cout<<"bus\tpedal\tparking\tvariables\tidle_drag\tidle_amp\tidle_min_us\tidle_max_us\t"
                "road_spring\troad_amp\troad_min_us\troad_max_us\tkmh\tunhandled\n";
    for (std::string row;std::getline(std::cin,row);) {
        if (!row.starts_with("controlled\t") && !row.starts_with("single-door\t")) continue;
        const auto a=row.find('\t')+1,b=row.find('\t',a);
        const auto file=row.substr(a,b-a);
        ++files;
        try {run(game,file);}
        catch (const std::exception& e) {
            ++failures;
            std::cerr<<file<<": "<<e.what()<<'\n';
        }
    }
    std::cerr<<"files="<<files<<" failures="<<failures<<'\n';
    return !files || failures ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr<<"Feedback probe failed: "<<e.what()<<'\n';
    return 1;
}
