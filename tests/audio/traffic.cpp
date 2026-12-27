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

struct Totals {
    unsigned found=0,declared=0,loaded=0,scripted=0,audible=0,errors=0,horns=0;
};

void emergency(const Content& game,ScriptPolicy policy) {
    const auto file=game.find("Vehicles/X10 Ambulanz/Ambulanz_active.ovh");
    if (file.empty()) return;
    Mixer mixer(game,game.require("Vehicles/MAN_SD202/MAN_D92.bus"));
    mixer.configure({});
    const auto profile=mixer.profile(file,policy);
    if (!profile) return;
    std::array actors{Mobile{7,false,Mat4::translation({3,0,0}),10,0,false,profile}};
    Scene scene;
    scene.traffic=actors;
    Machine host;
    std::array<float,1920> out{};
    std::size_t base=0,alert=0,held=0,released=0;
    for (int i=0;i<235;++i) {
        host.system["gettime"]=.02f*static_cast<float>(i);
        actors[0].priority_warning=i==20;
        mixer.update(host,{},false,.6f,false,scene);
        mixer.render(out);
        const auto active=mixer.stats().traffic_active;
        if (!mixer.stats().scripted_nearby) return;
        if (i==10) base=active;
        if (i==22) alert=active;
        if (i==155) held=active;
        if (i==230) released=active;
    }
    if (!(alert>base && held==alert && released==base && !mixer.stats().traffic_horns))
        throw std::runtime_error("X10 emergency script warning duration");
    std::cerr<<"X10 priority signal voices "<<base<<" -> "<<alert<<" -> "<<held<<" -> "<<released<<'\n';
}

void probe(Mixer& mixer,const Content& game,const fs::path& path,ScriptPolicy policy,
           std::array<Totals,2>& result) {
    const auto relative=path.lexically_relative(game.root()).string();
    std::istringstream input(read_text(path));
    int type=0;
    bool declared=false;
    for (std::string line;std::getline(input,line);) {
        if (line.ends_with('\r')) line.pop_back();
        const auto tag=key(line);
        if (tag=="[type]") input>>type;
        else if (tag=="[sound]") declared=true;
    }
    if (type==3) return; // Aircraft are outside the road and rail scheduler.
    const bool rail=type==2;
    auto& totals=result[rail ? 1 : 0];
    ++totals.found;
    const auto horns=mixer.stats().traffic_horns;
    const auto emit=[&](const char* status,std::size_t active,std::size_t scripted,std::size_t errors) {
        std::cout<<relative<<'\t'<<(rail ? "rail" : "other")<<'\t'<<status<<'\t'
                 <<active<<'\t'<<scripted<<'\t'<<errors<<'\t'<<mixer.stats().traffic_horns-horns<<'\n';
    };
    if (!declared) return emit("no-graph",0,0,0);
    ++totals.declared;
    const auto before=mixer.stats().traffic_script_errors;
    const auto id=mixer.profile(path,policy);
    if (!id) return emit("unavailable",0,0,0);
    ++totals.loaded;
    std::array actors{Mobile{1,false,Mat4::translation({3,0,0}),0,0,false,id,rail,true}};
    Scene scene;
    scene.traffic=actors;
    Machine host;
    std::size_t peak=0;
    for (int i=0;i<150;++i) {
        host.system["gettime"]=static_cast<float>(i)*.02f;
        auto& actor=actors.front();
        actor.speed=i<60 ? 8.f+.12f*static_cast<float>(i) : std::max(0.f,.4f*static_cast<float>(98-i));
        actor.braking=i>=60 && i<100;
        actor.horn_distance=i>=60 && i<66 ? 2.f : -1.f;
        actor.priority_warning=!rail && i>=65 && i<70;
        actor.doors=i>=100 ? std::clamp(.05f*static_cast<float>(i-100),0.f,1.f) : 0;
        actor.transform=Mat4::translation({3,0,std::min(8.f,static_cast<float>(i)*.16f-6)});
        mixer.update(host,{},false,.7f,false,scene);
        std::array<float,1920> out;
        mixer.render(out);
        if (i>2) peak=std::max(peak,mixer.stats().traffic_active);
        if (!std::ranges::all_of(out,[](float s){return std::isfinite(s) && std::abs(s)<=1;}))
            throw std::runtime_error("invalid mixed sample in "+relative);
    }
    const auto& stats=mixer.stats();
    if (stats.traffic_script_errors>before) ++totals.errors;
    if (stats.scripted_nearby) ++totals.scripted;
    if (stats.traffic_horns>horns) ++totals.horns;
    if (stats.traffic_horns-horns>1 || (rail && stats.traffic_horns!=horns))
        throw std::runtime_error("unexpected traffic horn in "+relative);
    if (peak) ++totals.audible;
    emit(peak ? "active" : "silent",peak,stats.scripted_nearby,stats.traffic_script_errors-before);
}
}

int main(int argc,char**argv) try {
    if (argc<2 || argc>3 || (argc==3 && std::string_view(argv[2])!="--strict"))
        throw std::runtime_error("expected an OMSI installation and optional --strict");
    const Content game(argv[1]);
    std::vector<fs::path> files;
    for (const auto& dir:fs::directory_iterator(game.require("Vehicles"))) {
        if (dir.is_symlink() || !dir.is_directory()) continue;
        for (const auto& file:fs::directory_iterator(dir.path())) {
            if (file.is_symlink() || !file.is_regular_file() || key(file.path().extension().string())!=".ovh")
                continue;
            files.push_back(file.path());
        }
    }
    std::sort(files.begin(),files.end());
    std::array<Totals,2> result{};
    std::unique_ptr<Mixer> mixer;
    const auto policy=argc==3 ? ScriptPolicy::Strict : ScriptPolicy::Installed;
    emergency(game,policy);
    for (const auto& file:files) {
        // Use batches smaller than the production profile and PCM caps.
        if (!mixer || mixer->stats().profiles>=32 || mixer->stats().bytes>256*1024*1024) {
            mixer=std::make_unique<Mixer>(game,game.require("Vehicles/MAN_SD202/MAN_D92.bus"));
            mixer->configure({});
        }
        probe(*mixer,game,file,policy,result);
    }
    for (std::size_t i=0;i<2;++i) {
        const auto& t=result[i];
        std::cerr<<(i ? "rail" : "other")<<" found="<<t.found<<" declared="<<t.declared
                 <<" loaded="<<t.loaded<<" audible="<<t.audible<<" scripted="<<t.scripted
                 <<" script_errors="<<t.errors<<" horns="<<t.horns<<'\n';
    }
    return files.empty() ? 1 : 0;
} catch(const std::exception& e) {
    std::cerr<<"Traffic sound survey failed: "<<e.what()<<'\n';
    return 1;
}
