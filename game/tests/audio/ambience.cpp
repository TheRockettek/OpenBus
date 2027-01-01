#include "audio/audio.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::audio;
namespace fs=std::filesystem;

void check(bool ok,const char* why) {if (!ok) throw std::runtime_error(why);}

struct Scenario {
    Mixer mixer;
    Machine vm;
    Scene scene;
    std::array<Emitter,1> objects{};
    std::array<float,9600> block{};

    explicit Scenario(const Content& game) : mixer(game,game.require("Vehicles/MAN_SD202/MAN_D92.bus")) {
        mixer.configure({});
        scene.emitters=objects;
        vm.system["year"]=1992;
        vm.system["weather_temperature"]=18;
    }
    void select(std::uint32_t id,std::uint16_t profile) {
        objects.front()={id,Mat4::translation({4,0,0}),profile};
    }
    std::size_t sample(float seconds,float altitude,int signal=0,int rain=0,float day=153) {
        vm.system["dayofyear"]=day;
        vm.system["day"]=day>300 ? day-335 : day-152;
        vm.system["month"]=day>300 ? 12.f : 6.f;
        vm.system["sunalt"]=altitude;
        vm.locals["preciptype"]=static_cast<float>(rain);
        objects[0].signal=signal;
        // The renderer normally supplies these gates with per-placement
        // timing variation. Use a fixed daytime window on the test workdays.
        const auto mode=mixer.ambience_mode(objects[0].profile);
        objects[0].in_use=mode<2 || (seconds>=28800 && seconds<50400 && day<300);
        objects[0].night=altitude<0 ? 1.f : 0.f;
        for (int i=0;i<3;++i) {
            vm.system["time"]=seconds+.1f*static_cast<float>(i);
            vm.system["gettime"]+=.1f;
            mixer.update(vm,{},false,.6f,false,scene);
            mixer.render(block);
            check(std::ranges::all_of(block,[](float x){return std::isfinite(x) && std::abs(x)<=1;}),
                  "unbounded ambient samples");
        }
        return mixer.stats().ambient_active;
    }
};

void grundorf(const Content& game,ScriptPolicy policy) {
    Scenario sim(game);
    const auto forest=sim.mixer.ambience("Sceneryobjects/Generic/sound_forest.sco",policy);
    const auto cock=sim.mixer.ambience("Sceneryobjects/Generic/sound_cock.sco",policy);
    const auto field=sim.mixer.ambience("Sceneryobjects/Generic/sound_field.sco",policy);
    check(forest && cock && field,"missing installed ambient graph");
    sim.select(8783,forest);
    const auto morning=sim.sample(8*3600,20);
    const auto noon=sim.sample(12.5f*3600,60);
    const auto night=sim.sample(23*3600,-10);
    const auto winter=sim.sample(8*3600,20,0,0,336);
    check(morning==1 && !noon && night==1 && !winter,"seasonal forest selection");
    sim.select(8788,cock);
    const auto before=sim.mixer.stats().ambient_events;
    sim.sample(4*3600,-1);
    const auto dawn=sim.mixer.stats().ambient_events-before;
    sim.sample(4*3600+.3f,0);
    sim.sample(18*3600,0);
    check(dawn==1 && sim.mixer.stats().ambient_events==before+1,"rooster timing");
    sim.select(55,field);
    check(sim.sample(8*3600,20)==1 && !sim.sample(23*3600,-10),"daytime field audio");
    const auto& stats=sim.mixer.stats();
    check(!stats.ambient_errors && !stats.ambient_script_errors && stats.ambient_profiles==3,
          "installed controller diagnostics");
    std::cerr<<"Grundorf forest morning="<<morning<<" noon="<<noon<<" night="<<night<<" winter="<<winter
             <<" dawn calls="<<dawn<<" field day=1 night=0\n";
}

void census(const Content& game, ScriptPolicy policy) {
    std::vector<fs::path> files;
    const auto folder=game.require("Sceneryobjects");
    for (const auto& file:fs::recursive_directory_iterator(folder)) {
        if (file.is_symlink() || !file.is_regular_file() || key(file.path().extension().string())!=".sco") continue;
        std::istringstream rows(read_text(file.path()));
        for (std::string line;std::getline(rows,line);) {
            line.erase(line.find_last_not_of(" \t\r")+1);
            if (key(line)=="[sound]") {files.push_back(file.path());break;}
        }
    }
    std::sort(files.begin(),files.end());
    std::uint32_t serial=0;
    unsigned loaded=0,skipped=0,active=0,scripted=0,failed=0,script_errors=0,triggered=0,replaced=0;
    std::unique_ptr<Scenario> sim;
    for (const auto& file:files) {
        if (!sim || sim->mixer.stats().ambient_profiles>=24 || sim->mixer.stats().bytes>160*1024*1024)
            sim=std::make_unique<Scenario>(game);
        const auto before=sim->mixer.stats();
        const auto id=sim->mixer.ambience(file,policy);
        ++serial;
        std::size_t peak=0;
        if (id) {
            ++loaded;
            sim->select(serial,id);
            peak=std::max({sim->sample(28800,20),sim->sample(28800.3f,20,6),
                           sim->sample(28800.6f,20,9),sim->sample(82800,-10,1),
                           sim->sample(14400,-1,6),sim->sample(36000,30,0,1),
                           sim->sample(77520,-5,0,0,155), // Wednesday, 3 June 1992 at 21:32
                           sim->sample(86370,-30,0,0,366)});
            // Some clock controllers wait for all four quarter intervals
            // before raising the first non-musical activity event.
            if (!peak && sim->mixer.stats().ambient_scripted) {
                for (int i=0;i<40 && !peak;++i)
                    peak=sim->sample(28800+.3f*static_cast<float>(i),20);
            }
        }
        const auto& stats=sim->mixer.stats();
        const bool controller=id && stats.ambient_scripted;
        const auto event_count=stats.ambient_events-before.ambient_events;
        const auto errors=stats.ambient_script_errors-before.ambient_script_errors;
        const bool filtered=stats.ambient_skipped>before.ambient_skipped;
        const bool replacement=stats.ambient_replacements>before.ambient_replacements;
        replaced+=replacement;
        if (filtered) ++skipped;
        else if (!id) ++failed;
        active+=peak>0;
        scripted+=controller;
        script_errors+=errors>0;
        triggered+=event_count>0;
        std::cout<<file.lexically_relative(game.root()).string()<<'\t'
                 <<(filtered?"skipped":!id?"unavailable":peak?"active":"silent")
                 <<'\t'<<peak<<'\t'<<controller<<'\t'<<event_count<<'\t'<<errors
                 <<'\t'<<stats.bytes-before.bytes<<'\t'<<replacement<<'\n';
    }
    std::cerr<<"Scenery effects found="<<files.size()<<" loaded="<<loaded<<" skipped="<<skipped
             <<" failed="<<failed<<" active="<<active<<" scripted="<<scripted
             <<" script_errors="<<script_errors<<" triggered="<<triggered<<" replaced="<<replaced<<'\n';
}
}

int main(int argc,char** argv) try {
    if (argc<2 || argc>3 || (argc==3 && std::string_view(argv[2])!="--strict"))
        throw std::runtime_error("expected OMSI root [--strict]");
    const Content game(argv[1]);
    const auto policy=argc==3 ? ScriptPolicy::Strict : ScriptPolicy::Installed;
    grundorf(game,policy);
    census(game,policy);
    return 0;
} catch (const std::exception& e) {
    std::cerr<<"Ambience test failed: "<<e.what()<<'\n';
    return 1;
}
