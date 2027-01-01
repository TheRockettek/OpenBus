#include "audio/audio.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

void check(bool ok, const char* condition) {
    if (!ok) throw std::runtime_error(condition);
}

void environment(const Content& game) {
    Config cfg;
    cfg.bus=game.require("Vehicles/MAN_NL_NG/MAN_GN92_main.bus");
    cfg.depot=game.require("Vehicles/MAN_NL_NG/Grundorf.hof");
    cfg.fonts=game.require("Fonts");
    Bus bus(cfg);
    const auto* tail=bus.trailer();
    check(tail!=nullptr,"GN92 articulation");
    audio::Mixer mix(game,cfg.bus);
    mix.configure({tail->bus,game.require("Vehicles/MAN_SD202/MAN_D92.bus"),true});
    const auto& stats=mix.stats();
    check(stats.trailer_nodes>=20 && stats.traffic_nodes>=10,"GN92 rear and installed AI graphs");
    std::array<audio::Mobile,2> actors{{
        {41,false,Mat4::translation({5,0,0}),12},
        {42,true,Mat4::translation({-4,0,6}),0,0,true}
    }};
    bus.set_event_sink([&](auto kind,auto name){ mix.event(kind,name); });
    bus.set_weather(7,.5f,1);
    check(bus.machine().system.at("weather_precipitation")==.5f,"outdoor precipitation input");
    bus.command(Action::ToggleDoorRear);
    std::size_t maximum=0;
    for (int i=0;i<180;++i) {
        bus.step(.02f,{});
        actors[0].transform=Mat4::translation({5,0,static_cast<float>(i)*.24f-18});
        actors[1].doors=std::min(1.0f,static_cast<float>(i)*.02f);
        audio::Scene scene{bus.state().transform(),tail->transform(),{1,0,0},actors};
        std::array<audio::Walker,1> walkers{{
            {3,scene.vehicle.point({3,0,static_cast<float>(i)*.026f-5})}
        }};
        scene.walkers=walkers;
        mix.update(bus.machine(),{1,1,-4},false,.8f,false,scene);
        std::array<float,1920> samples;
        mix.render(samples);
        maximum=std::max(maximum,mix.stats().active);
        for (auto s:samples) check(std::isfinite(s) && std::abs(s)<=1,"installed traffic sample bounds");
    }
    check(stats.nearby==2 && maximum>=4 && stats.events>0,"installed traffic activation");
    check(stats.walkers_nearby==1 && stats.outdoor_steps==6,"installed pedestrian step graph");
    std::cout<<"GN92 rear nodes="<<stats.trailer_nodes<<" AI nodes="<<stats.traffic_nodes
             <<" nearby="<<stats.nearby<<" peak active="<<maximum<<" missing="<<stats.missing<<'\n';
}

void profiles(const Content& game) {
    audio::Mixer mixer(game,game.require("Vehicles/MAN_SD202/MAN_D92.bus"));
    mixer.configure({});
    Machine host;
    int ticks=0;
    for (const auto* file:{"Vehicles/BR275/br275.ovh","Vehicles/BR275/br875.ovh",
                          "Vehicles/BR218/BR218_AR.ovh","Vehicles/BR243/BR243.ovh",
                          "Vehicles/BR132/br132.ovh","Vehicles/A3/A3L_67_K.ovh",
                          "Vehicles/BR146_X10/DBpza780.ovh","Vehicles/BR481_X10_FF/BR481_highA.ovh",
                          "Vehicles/YC_Tram/CR4000_F.ovh",
                          "Vehicles/Citr_BX/BX.ovh","Vehicles/Trabant/Trabant.ovh",
                          "Vehicles/MAN_SD202/MAN_D92.bus"}) {
        const auto path=game.find(file);
        if (path.empty()) continue;
        const bool bus=path.extension()==".bus";
        const auto group=path.parent_path().filename().string();
        const bool train=!bus && group!="Citr_BX" && group!="Trabant";
        const auto id=mixer.profile(path);
        check(id!=0 && mixer.profile(file)==id,"installed traffic sound graph");
        std::array actors{audio::Mobile{77,bus,Mat4::translation({5,0,0}),0,0,false,id,train,true}};
        audio::Scene scene;
        scene.traffic=actors;
        std::size_t peak=0;
        for (int i=0;i<180;++i) {
            host.system["gettime"]=static_cast<float>(ticks++)*.02f;
            auto& actor=actors.front();
            actor.speed=i<90 ? 13.f+.07f*static_cast<float>(i) : i<120 ? .6f*static_cast<float>(120-i) : 0;
            actor.braking=i>=90 && i<125;
            actor.doors=i>=125 ? std::clamp(.04f*static_cast<float>(i-125),0.f,1.f) : 0;
            mixer.update(host,{},false,.75f,false,scene);
            std::array<float,1920> out;
            mixer.render(out);
            peak=std::max(peak,mixer.stats().traffic_active);
            check(std::ranges::all_of(out,[](float value){return std::isfinite(value) && std::abs(value)<=1;}),
                  "nonfinite mobile effects");
        }
        const auto& stats=mixer.stats();
        std::cout<<path.filename()<<" rail="<<stats.rail_nearby<<" script="<<stats.scripted_nearby
                 <<" peak="<<peak<<" script_errors="<<stats.traffic_script_errors<<'\n';
        check(stats.nearby==1 && stats.rail_nearby==static_cast<std::size_t>(train) && peak>0,
              "no audible vehicle effect");
        check(bus || stats.scripted_nearby==1,"installed mobile script did not run");
    }
    check(!mixer.stats().traffic_script_errors && !mixer.stats().profile_errors,"traffic profile diagnostics");
}

void dual_joint(const Content& game) {
    Config cfg;
    cfg.bus=game.require("Vehicles/VanHool_A3xx/VHA32598_Main.bus");
    cfg.fonts=game.require("Fonts");
    Bus bus(cfg);
    auto tails=bus.trailers();
    check(tails.size()==2,"A325 linked sections");
    audio::Mixer mix(game,cfg.bus);
    mix.configure({tails[0].bus,{},false});
    const auto middle=mix.stats().trailer_nodes;
    mix.configure({tails[0].bus,{},false,{tails[1].bus}});
    const auto& stats=mix.stats();
    check(middle>0 && stats.trailer_nodes>middle,"A325 both sound graphs");
    bus.set_event_sink([&](auto kind,auto name){ mix.event(kind,name); });
    bus.command(Action::HornOn);
    bus.command(Action::ToggleDoorFront);
    std::size_t peak=0;
    for(int i=0;i<250;++i) {
        if (i==20) bus.command(Action::HornOff);
        if (i==100) bus.command(Action::ToggleDoorRear);
        bus.step(.02f,{});
        std::array extra{tails[1].transform()};
        audio::Scene scene{bus.state().transform(),tails[0].transform(),{1,0,0},{},extra};
        mix.update(bus.machine(),{0,1,-16},false,.8f,false,scene);
        std::array<float,1920> samples;
        mix.render(samples);
        peak=std::max(peak,mix.stats().active);
        for (auto s:samples) check(std::isfinite(s) && std::abs(s)<=1,"A325 sound sample bounds");
    }
    std::cout<<"A325 middle nodes="<<middle<<" tail nodes="<<stats.trailer_nodes-middle
             <<" peak active="<<peak<<" events="<<stats.events<<" missing="<<stats.missing<<'\n';
    check(stats.events && peak>0,"A325 graph activation");
}

void exercise(const Content& game, const char* path, bool announcements) {
    Config config;
    config.bus = game.require(path);
    config.depot = game.require(config.bus.parent_path(), "Grundorf.hof");
    config.schedule = game.require("maps/Grundorf/TTData/76.ttl");
    config.tickets = game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    config.fonts = game.require("Fonts");
    audio::Mixer mix(game, config.bus);
    Bus bus(config);
    const auto& spec = bus.spec();
    const auto listener = spec.driver_cameras.at(spec.default_camera).position;
    std::size_t spoken = 0, horns = 0;
    bus.set_event_sink([&](auto kind, auto value) {
        if (kind == "soundfile") ++spoken;
        if (value == "ev_hupe_an" || value == "ev_hupe_aus") ++horns;
        mix.event(kind, value);
    });
    auto run = [&](int ticks, Controls input = {}, bool cab = true) {
        std::array<float,1920> block;
        double sum = 0;
        for (int i = 0; i < ticks; ++i) {
            bus.step(0.02f, input);
            mix.update(bus.machine(), listener, cab, 0.65f, false);
            mix.render(block);
            for (const auto sample : block) {
                check(std::isfinite(sample) && std::abs(sample) <= 1, "invalid output sample");
                sum += sample * sample;
            }
        }
        return std::sqrt(sum/(static_cast<double>(ticks)*static_cast<double>(block.size())));
    };
    const auto idle = run(50);
    bus.command(Action::HornOn);
    const auto horn = run(40);
    bus.command(Action::HornOff);
    run(30);
    bus.command(Action::ToggleDoorFront);
    const auto door = run(200);
    bus.command(Action::ToggleDoorFront);
    run(230);
    if (announcements) {
        const auto before = mix.stats().loaded;
        bus.command(Action::NextStop);
        bus.command(Action::NextStop);
        run(100);
        check(spoken > 0 && mix.stats().loaded > before &&
              mix.stats().announcements==1 && !mix.stats().announcement_fallbacks,
              "dynamic stop announcement");
    }
    bus.set_gear(Gear::Drive);
    bus.command(Action::ToggleParkingBrake);
    const auto accelerate = run(300, {1});
    const auto brake = run(150, {0,1}, false);
    const auto& stats = mix.stats();
    std::cout << spec.model << " nodes=" << stats.nodes << " clips=" << stats.loaded
              << " missing=" << stats.missing << " bytes=" << stats.bytes
              << " events=" << stats.events << " dropped=" << stats.dropped
              << " announcements=" << spoken << " frames=" << stats.frames
              << " rms idle=" << idle << " horn=" << horn << " door=" << door
              << " drive=" << accelerate << " brake=" << brake << '\n';
    check(stats.loaded > 50 && stats.events > 5, "insufficient graph coverage");
    check(idle > 1e-4 && horn > 1e-4 && door > 1e-4 && accelerate > 1e-4 &&
          brake > 1e-4 && horns == 2, "expected engine, horn, door and brake output");
}

struct Result {
    bool request=false, lit=false, synchronized=true;
    std::size_t distinct=0, accepted=0, fallback=0;
};

Result stops_on_route(const Content& game,const std::filesystem::path& file) {
    Config cfg;
    cfg.bus=file;
    cfg.schedule=game.require("maps/Grundorf/TTData/76.ttl");
    cfg.prepared_schedule=std::make_shared<Schedule>(Schedule::load(cfg.schedule,cfg.selection));
    cfg.time=cfg.prepared_schedule->stops.at(0).departure;
    cfg.depot=game.find(cfg.bus.parent_path(),"Grundorf.hof");
    if (cfg.depot.empty()) cfg.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.fonts=game.require("Fonts");
    cfg.tickets=game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    Bus bus(cfg);
    audio::Mixer mixer(game,cfg.bus);
    if (const auto* tail=bus.trailer()) {
        audio::SceneConfig scene{tail->bus,{},false};
        const auto sections=bus.trailers();
        for (std::size_t i=1;i<sections.size();++i) scene.additional_trailers.push_back(sections[i].bus);
        mixer.configure(scene);
    }
    const auto& stats=mixer.stats();
    bus.set_event_sink([&](auto kind,auto value){mixer.event(kind,value);});
    const auto& stops=bus.host().schedule->stops;
    const auto update=[&] {
        mixer.update(bus.machine(),{},true,.5f,false);
        std::array<float,1920> block;
        mixer.render(block);
        for (const auto sample:block)
            check(std::isfinite(sample) && std::abs(sample)<=1,"announcement sample range");
    };
    Result result;
    result.request=bus.command(Action::DoorRequest);
    bus.step(.2f,{});
    result.lit=bus.state().stop_requested;
    update();
    for (std::size_t i=1;i<stops.size();++i) {
        check(bus.command(Action::NextStop),"advance to selected stop");
        if (stops[i].name!=stops[i-1].name) ++result.distinct;
        // Rendering can happen before the printer runs another frame.
        update();
        for (int tick=0;tick<5;++tick) {
            bus.step(.02f,{});
            update();
        }
        if (stats.announcements!=result.distinct) result.synchronized=false;
    }
    result.accepted=stats.announcements;
    result.fallback=stats.announcement_fallbacks;
    return result;
}

void stop_sequence(const Content& game,const char* path,std::size_t expected,std::size_t replacements) {
    const auto file=game.find(path);
    if (file.empty()) return;
    const auto row=stops_on_route(game,file);
    std::cout<<file.filename()<<" announcements="<<row.accepted<<" HOF replacements="<<row.fallback<<'\n';
    check(row.request && row.lit,"passenger request latch");
    check(!expected || row.synchronized,"one PA event per distinct stop");
    check(row.accepted==expected && row.fallback==replacements,
          "installed PA source selection");
}

// Filter the independently measured driving set. This avoids guessing
// which linked and AI profiles should have passenger service controls.
int fleet(const Content& game) {
    const auto root=game.require("Vehicles");
    std::size_t n=0, requests=0, direct=0, mixed=0, local=0, silent=0, other=0, failed=0;
    for (std::string line;std::getline(std::cin,line);) {
        if (!line.starts_with("controlled\t") && !line.starts_with("single-door\t")) continue;
        const auto first=line.find('\t')+1;
        const auto path=line.substr(first,line.find('\t',first)-first);
        ++n;
        try {
            const auto file=game.require(path);
            if (file.parent_path().parent_path()!=root || key(file.extension().string())!=".bus")
                throw std::runtime_error("expected a file under Vehicles/<folder>");
            const auto row=stops_on_route(game,file);
            if (row.request && row.lit) ++requests;
            if (!row.accepted) ++silent;
            else if (!row.synchronized) ++other;
            else if (!row.fallback) ++direct;
            else if (row.fallback==row.accepted) ++local;
            else ++mixed;
            std::cout<<path<<'\t'<<row.request<<'\t'<<row.lit<<'\t'<<row.distinct<<'\t'
                     <<row.accepted<<'\t'<<row.fallback<<'\t'<<row.synchronized<<'\n';
        } catch (const std::exception& e) {
            ++failed;
            std::cerr<<path<<'\t'<<e.what()<<'\n';
        }
    }
    std::cerr<<"definitions="<<n<<" requests="<<requests<<" direct="<<direct<<" mixed="<<mixed
             <<" local="<<local<<" silent="<<silent<<" other="<<other<<" errors="<<failed<<'\n';
    return n && !failed ? 0 : 1;
}
}

int main(int argc, char** argv) try {
    if (argc<2 || argc>3 || (argc==3 && std::string_view(argv[2])!="--fleet"))
        throw std::runtime_error("expected an OMSI installation directory and optional --fleet");
    const Content game(argv[1]);
    if (argc==3) return fleet(game);
    exercise(game, "Vehicles/MAN_SD202/MAN_D92.bus", true);
    exercise(game, "Vehicles/MAN_SD200/MAN_SD77.bus", false);
    exercise(game, "Vehicles/MAN_NL_NG/MAN_EN92_main.bus", false);
    stop_sequence(game,"Vehicles/MAN_SD202/MAN_D92.bus",6,0);
    stop_sequence(game,"Vehicles/MAN_SD200/MAN_SD77.bus",0,0);
    stop_sequence(game,"Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus",6,0);
    stop_sequence(game,"Vehicles/London Citybus NRM/NRM.bus",6,0);
    stop_sequence(game,"Vehicles/HH109_Stadtbus_HHA/HHStadtbus_HHA.bus",6,2);
    stop_sequence(game,"Vehicles/HH109_Stadtbus_VHHPVG/HHStadtbus_PVG.bus",6,0);
    stop_sequence(game,"Vehicles/BRT_C2-Solo/C2_2T.bus",6,6);
    stop_sequence(game,"Vehicles/Dennis_Enviro500MMC/E500MMCFL_KMB_128_RAS.bus",6,6);
    stop_sequence(game,"Vehicles/MS_G3Pack/G2-B5LH-LWB.bus",6,6);
    stop_sequence(game,"Vehicles/MS_G3Pack_LDN/G2-B5LH_DD.bus",6,0);
    stop_sequence(game,"Vehicles/YC_Masterdeck/YCV_Streetdeck.bus",6,6);
    stop_sequence(game,"Vehicles/[Numazu]Erga_Mio&Ribbon/2KG-LR&KR290JX_Allision_6AT_Suburban_II_Middle_Entrance_Ver.bus",6,0);
    environment(game);
    profiles(game);
    if (!game.find("Vehicles/VanHool_A3xx/VHA32598_Main.bus").empty()) dual_joint(game);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Audio drive test failed: " << e.what() << '\n';
    return 1;
}
