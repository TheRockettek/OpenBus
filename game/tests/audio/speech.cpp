#include "audio/audio.hpp"
#include "passengers/passenger.hpp"
#include "ticketing/ticketing.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace openbus;
void check(bool ok,const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void exercise(const Content& content) {
    vehicle::Config c;
    c.bus = content.require("Vehicles/MAN_SD202/MAN_D92.bus");
    c.tickets = content.require("TicketPacks/Berlin_1/Berlin_1.otp");
    c.depot = content.require(c.bus.parent_path(),"Grundorf.hof");
    c.fonts = content.require("Fonts");
    c.schedule = content.require("maps/Grundorf/TTData/76.ttl");
    vehicle::Bus bus(c);
    audio::Mixer mixer(content,c.bus);
    mixer.speech({content.require("maps/Grundorf"),c.tickets,17});
    ticketing::Desk desk(content,"Money/DM/DM.cfg",c.tickets);
    const auto listener = bus.spec().driver_cameras.at(bus.spec().default_camera).position;
    std::size_t messages = 0;
    std::set<std::string> cues;
    bus.set_event_sink([&](std::string_view kind,std::string_view value) {
        if (kind=="voice") {
            ++messages;
            cues.insert(std::string(value.substr(value.find(' ')+1)));
            mixer.event(kind,value);
        }
        if (kind=="step") mixer.event(kind,value);
        desk.event(kind,value);
    });
    auto play = [&](unsigned ticks) {
        std::array<float,1920> buffer;
        for (unsigned i=0;i<ticks;++i) {
            bus.step(.02f,{});
            desk.update(.02f,bus);
            mixer.update(bus.machine(),listener,true,.7f,false);
            mixer.render(buffer);
            for (float n : buffer) check(std::isfinite(n) && std::abs(n)<=1,"invalid speech mix");
        }
    };
    check(bus.trigger("driver_hello"),"driver greeting");
    play(100);
    check(bus.trigger("driver_thanks"),"driver thanks");
    play(100);
    for (std::uint64_t i=0; i<36; ++i) {
        bool accepted = desk.admit(bus,i);
        if (!accepted) {
            play(60);
            accepted = desk.admit(bus,i);
        }
        check(accepted,"buyer unable to leave the ticket desk");
        play(85);
    }
    play(250);
    passengers::Cabin cabin(content,c.bus);
    for (unsigned i=0;i<500;++i) {
        cabin.update(.02f,3,bus,3,0);
        play(1);
    }
    const auto& stats = mixer.stats();
    check(stats.footsteps>0 && stats.steps_dropped==0,"passenger footsteps on installed graph");
    check(cues.contains("hello") && cues.contains("thanks") && cues.contains("ticket_1"),"missing speech messages");
    check(desk.stats().sold>0 && stats.spoken==messages && !stats.speech_missing && !stats.speech_dropped,
          "voice coverage or queue");
    std::cout << "Driver and passenger voices played=" << stats.spoken << " cues=" << cues.size()
              << " sales=" << desk.stats().sold << " missing=" << stats.speech_missing
              << " steps=" << stats.footsteps << " dropped=" << stats.speech_dropped << '\n';
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("expected OMSI directory");
    exercise(Content(argv[1]));
    return 0;
} catch (const std::exception& e) {
    std::cerr<<"Voice check failed: "<<e.what()<<'\n';
    return 1;
}
