#include "assets/assets.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
namespace fs = std::filesystem;

struct Results {
    std::map<std::string,unsigned> outcomes;
    std::map<std::string,unsigned> callbacks;
    unsigned driven = 0, total = 0, controlled = 0;
    ScriptPolicy policy = ScriptPolicy::Installed;

    void examine(const Content& game,const fs::path& file) {
        ++total;
        const auto label = file.lexically_relative(game.root()).string();
        std::ostringstream details;
        std::string stage = "definition";
        auto result = [&](const std::string& code) {
            ++outcomes[code];
            std::cout << code << '\t' << label << '\t' << details.str() << '\n';
        };
        try {
            const auto spec = Spec::load(file);
            if (spec.script_shared) return result("linked");
            stage = "program";
            const auto program = Program::vehicle(file,{},policy);
            if (!program.blocks.contains("frame")) return result("no-frame");
            if (spec.driver_cameras.empty()) return result("no-cab");
            stage = "content";
            Config c;
            c.bus = file;
            c.script_policy = policy;
            c.depot = game.find(c.bus.parent_path(),"Grundorf.hof");
            if (c.depot.empty()) c.depot = game.require("Vehicles/MAN_SD202/Grundorf.hof");
            c.schedule = game.require("maps/Grundorf/TTData/76.ttl");
            c.fonts = game.require("Fonts");
            c.tickets = game.require("TicketPacks/Berlin_1/Berlin_1.otp");
            assets::Library library(game);
            try { c.script_textures = library.model(file)->info().script_textures; }
            catch (const std::exception&) { details<<"model-missing "; }
            c.glyph = [&](std::string_view font,char16_t ch)->std::optional<ScriptGlyph>{
                const auto g = library.glyph(font,ch);
                if (!g) return {};
                return ScriptGlyph{g->atlas,g->x,g->y,g->width,g->height,g->advance};
            };
            c.texture_source = [&](std::string_view name)->std::shared_ptr<const Image>{
                const auto source = library.texture(file,name);
                return source.empty() ? nullptr : library.image(source);
            };
            stage = "startup";
            Bus bus(c);
            const auto& s = bus.state();
            stage = "commands";
            bus.command(Action::HornOn);
            bus.command(Action::HornOff);
            bus.command(Action::ToggleHeadlights);
            bus.command(Action::IndicatorLeft);
            bus.command(Action::IndicatorsOff);
            bus.step(.2f,{0,1});
            const bool drive = bus.set_gear(Gear::Drive);
            if (s.parking_brake) bus.command(Action::ToggleParkingBrake);
            bus.step(2,{0,1});
            bus.step(5,{1});
            const float top = s.speed_kmh;
            const bool started = s.engine_on && drive;
            const bool moving = std::isfinite(top) && top>4;
            driven += moving;
            details << "engine=" << s.engine_on << " drive=" << drive << " park=" << s.parking_brake
                    << " speed=" << top << " gear=" << s.transmission_gear;
            bus.step(5,{0,1});
            const bool stopped = std::abs(s.speed)<.1f;
            if (!s.parking_brake) bus.command(Action::ToggleParkingBrake);
            bus.set_gear(Gear::Neutral);
            bus.step(1,{});
            bus.command(Action::ToggleDoorFront);
            bus.step(6,{});
            const auto front = s.door_front;
            if (bus.has_rear_door()) bus.command(Action::ToggleDoorRear);
            // Passenger-operated doors may already have timed out at
            // five seconds. Check travel throughout the identical window.
            float peak=0;
            for(int i=0;i<25;++i) {
                bus.step(.2f,{});
                peak=std::max(peak,s.door_rear);
            }
            const auto rear = s.door_rear;
            if (bus.has_rear_door()) bus.command(Action::ToggleDoorRear);
            bus.command(Action::ToggleDoorFront);
            bus.step(12,{});
            const bool shut = s.door_front<.05f && s.door_rear<.05f;
            details << " stop=" << stopped << " front=" << front << " rear=" << rear
                    << " rear_peak=" << peak << " closed=" << shut;
            const bool complete = started && moving && stopped && front>.8f &&
                                  (!bus.has_rear_door() || peak>.8f) && shut;
            controlled += complete;
            std::map<std::string,std::size_t> missing;
            for (const auto& [id,n] : bus.machine().unhandled) {
                missing[id]=n;
                ++callbacks[id];
            }
            for (const auto& [id,n] : missing) details << ' ' << id << '=' << n;
            for (const auto& [id,n] : bus.machine().locals) if (!std::isfinite(n)) {
                details << " invalid=" << id;
                return result("nonfinite");
            }
            result(complete ? (bus.has_rear_door() ? "controlled" : "single-door") :
                              moving ? "partial" : "stationary");
        } catch(const std::exception& e) {
            std::string error = e.what();
            const auto prefix = game.root().string()+"/Vehicles/";
            for (auto idx=error.find(prefix);idx!=std::string::npos;idx=error.find(prefix)) error.erase(idx,prefix.size());
            if (error.size()>250) error = error.substr(0,60)+" ... "+error.substr(error.size()-180);
            std::replace(error.begin(),error.end(),'\n',' ');
            details << error;
            result(stage);
        }
    }
};
}

int main(int argc,char** argv) try {
    if (argc<2 || argc>4) throw std::runtime_error("expected installation, optional --strict-scripts and vehicle filter");
    const Content game(argv[1]);
    Results results;
    std::string filter;
    for(int i=2;i<argc;i++) {
        if (std::string_view(argv[i])=="--strict-scripts") results.policy=ScriptPolicy::Strict;
        else if (filter.empty()) filter=argv[i];
        else throw std::runtime_error("expected one vehicle filter");
    }
    std::set<fs::path> files;
    for (const auto& folder : fs::directory_iterator(game.require("Vehicles"))) {
        if (!folder.is_directory() || folder.is_symlink()) continue;
        for (const auto& file : fs::directory_iterator(folder)) {
            if (!file.is_regular_file() || file.is_symlink() || key(file.path().extension().string())!=".bus") continue;
            if (!filter.empty() && file.path().lexically_relative(game.root()).string().find(filter)==std::string::npos) continue;
            files.insert(file.path());
        }
    }
    for (const auto& file:files) results.examine(game,file);
    std::cerr << "definitions=" << results.total << " moving=" << results.driven << " controlled=" << results.controlled << '\n';
    for (const auto& [key,n] : results.outcomes) std::cerr << key << '=' << n << ' ';
    std::cerr << "\nUnhandled callbacks by vehicle count";
    for (const auto& [key,n] : results.callbacks) std::cerr << ' ' << key << '=' << n;
    std::cerr << '\n';
    return results.total==0 ? 1 : 0;
} catch(const std::exception& e) {
    std::cerr<<"Fleet probe failed: "<<e.what()<<'\n';
    return 1;
}
