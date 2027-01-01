#include "audio/audio.hpp"
#include "audio/graph.hpp"
#include "audio/ambient.hpp"
#include "audio/traffic_audio.hpp"
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {
using namespace openbus;
using namespace openbus::audio;
namespace fs = std::filesystem;

void check(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}

void comparison_conditions() {
    using openbus::audio::detail::Condition;
    constexpr std::array<std::array<bool,3>,7> expected{{
        {{true,false,true}}, {{false,true,false}}, {{true,false,false}},
        {{false,false,true}}, {{true,true,false}}, {{false,true,true}}, {{false,false,false}}
    }};
    for(int op=0;op<static_cast<int>(expected.size());++op) {
        const Condition condition{"sample",2.f,op};
        for(std::size_t i=0;i<3;++i)
            check(condition.accepts(1.f+static_cast<float>(i))==expected[static_cast<std::size_t>(op)][i],
                  "sound condition below, at and above its threshold");
    }
}

void script_cadence(const Content& content) {
    check(ScriptCadence{5,0}.interval(0)==5 && ScriptCadence{5,0}.interval(65)==5,
          "zero near range selects 10 Hz at every distance");
    Mixer mixer(content,content.require("pa.bus"));
    mixer.configure({{}, {}, true});
    const auto vehicle=mixer.profile("Vehicles/Rail/train.ovh");
    const auto scenery=mixer.ambience("Sceneryobjects/Ambience/grove.sco");
    check(vehicle && scenery,"script cadence profiles");
    std::array traffic{Mobile{1,false,Mat4::translation({25,0,0}),0,0,false,vehicle,true}};
    std::array objects{Emitter{2,Mat4::translation({25,0,0}),scenery}};
    Scene scene;
    scene.traffic=traffic;
    scene.emitters=objects;
    scene.traffic_scripts={2,20};
    scene.scenery_scripts={5,15};
    Machine host;
    const auto sample=[&](float now) {
        host.system["gettime"]=now;
        host.system["time"]=now;
        mixer.update(host,{},false,1,false,scene);
    };
    for(int tick=0;tick<=50;++tick) {
        sample(static_cast<float>(tick)*.02f);
        sample(static_cast<float>(tick)*.02f); // redraw without advancing time
    }
    const auto& stats=mixer.stats();
    check(stats.traffic_script_calls==26 && stats.ambient_script_calls==11,
          "independent far script intervals and same-tick suppression");
    traffic[0].transform=objects[0].transform=Mat4::translation({5,0,0});
    sample(1.02f);
    check(stats.traffic_script_calls==27 && stats.ambient_script_calls==12,
          "near sources immediately regain native cadence");

    Program program;
    program.add_script("{frame}\n(L.L.total) (L.S.Timegap) + (S.L.total)\n{end}\n","cadence.osc");
    detail::MobileProgram controller(program);
    detail::MobileState mobile;
    detail::AmbientState ambient;
    ambient.assign(objects[0]);
    std::uint64_t mobile_calls=0,ambient_calls=0;
    for(int tick=0;tick<=50;++tick) {
        const double now=tick*.02;
        mobile.update(traffic[0],now,0,{});
        check(mobile.run(controller,host.system,2,mobile_calls,{}),"mobile script execution");
        check(ambient.run(objects[0],&program,host,now,5,ambient_calls,{}),"ambient script execution");
    }
    check(mobile_calls==26 && ambient_calls==11 &&
          std::abs(mobile.vm->locals.at("total")-1.02f)<.0001f &&
          std::abs(ambient.vm.locals.at("total")-1.02f)<.0001f,
          "lower cadence integrates the full elapsed script time");
    objects[0].signal=6;
    check(ambient.run(objects[0],&program,host,1.02,5,ambient_calls,{}) && ambient_calls==12,
          "crossing signal promotes immediate update");
}

// A 100 ms DC step allows exact per-channel mixing checks. Generated
// locally, never routed to a physical playback device by this test.
void fixture(const fs::path& folder) {
    fs::create_directories(folder / "Audio");
    std::ofstream(folder / "sample.bus") << "[sound]\naudio\\graph.cfg\n";
    std::ofstream(folder / "Audio/Graph.cfg") << R"CFG([sound]
sample.wav
0.5
[conditionSingle]
gate
0
3
[volcurve]
control
[pnt]
0
0
[pnt]
2
1
[viewpoint]
2

[sound]
Sample.WAV
1
[3d]
4
0
0
2
[trigger]
pulse
[trigger]
other

[loopsound]
sample.wav
48000
pitch
1
0.5
[trigger]
shifted

[sound]
sample.wav
0.25
[noloop]
[conditionBool]
once
1

[sound]

1
[trigger]
announcement

[sound]
missing.wav
1
[trigger]
absent

[next_random]
17
0
0
[sound]
sample.wav
1
)CFG";
    std::ofstream wave(folder / "Audio/Sample.wav", std::ios::binary);
    auto word = [&](unsigned value, int n) {
        for (int i = 0; i < n; ++i) wave.put(static_cast<char>((value >> (8*i)) & 255));
    };
    wave << "RIFF";
    word(36 + 9600, 4);
    wave << "WAVEfmt ";
    word(16, 4);
    word(1, 2);
    word(1, 2);
    word(48000, 4);
    word(96000, 4);
    word(2, 2);
    word(16, 2);
    wave << "data";
    word(9600, 4);
    for (int i = 0; i < 4800; ++i) word(8192, 2);
    check(static_cast<bool>(wave), "failed to create sample");
    wave.close();
    for (const bool stereo:{true,false}) {
        const auto stride=stereo ? 4u : 1u;
        wave.open(folder/(stereo?"Audio/Stereo.wav":"Audio/Byte.wav"),std::ios::binary);
        wave<<"RIFF";
        word(36+4800*stride,4);
        wave<<"WAVEfmt ";
        word(16,4);
        word(1,2);
        word(stereo ? 2 : 1,2);
        word(48000,4);
        word(48000*stride,4);
        word(stride,2);
        word(stereo ? 16 : 8,2);
        wave<<"data";
        word(4800*stride,4);
        for (int i=0;i<4800;++i) {
            if (stereo) {word(16384,2);word(0xe000,2);}
            else word(160,1);
        }
        wave.close();
        check(static_cast<bool>(wave),"failed to create PCM format fixture");
    }
    fs::create_directories(folder / "Sounds/AI_Cars");
    fs::create_directories(folder / "Sounds/Passengers");
    fs::copy_file(folder/"Audio/Sample.wav",folder/"Sounds/Passengers/Step_Test.wav",fs::copy_options::overwrite_existing);
    std::ofstream(folder/"Sounds/Passengers/sound.cfg")
        <<"[sound]\nStep_Test.wav\n1\n[3d]\n0\n0\n0\n2\n[trigger]\nstep\n"
          "[sound]\nHHStep_1.wav\n1\n[trigger]\nvoice\n"
          "[sound]\n../Step_Test.wav\n1\n[trigger]\nstep\n";
    fs::copy_file(folder/"Audio/Sample.wav",folder/"Sounds/Passengers/London Step-1.wav",fs::copy_options::overwrite_existing);
    fs::copy_file(folder/"Audio/Sample.wav",folder/"Sounds/Passengers/HHStep_1.wav",fs::copy_options::overwrite_existing);
    fs::copy_file(folder/"Audio/Sample.wav",folder/"Sounds/rain_outside.wav",fs::copy_options::overwrite_existing);
    const auto woods=folder/"Sceneryobjects/Ambience";
    fs::create_directories(woods);
    std::ofstream(woods/"grove.sco")<<"[onlyeditor]\n[sound]\ngrove.cfg\n[script]\n1\nbirds.osc\n";
    std::ofstream(woods/"grove.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n.5\n[onlyone]\n[3d]\n0\n0\n0\n4\n"
        "[conditionBool]\nactive\n1\n";
    std::ofstream(woods/"birds.osc")<<"{frame}\n(L.S.DayOfYear) 150 > (L.S.SunAlt) 0 > && "
        "(L.L.PrecipType) 0 = && (S.L.active)\n{end}\n";
    std::ofstream(woods/"cross.sco")<<"[sound]\nsignal.cfg\n[script]\n1\nsignal.osc\n";
    std::ofstream(woods/"signal.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n1\n[3d]\n0\n0\n0\n2\n"
        "[trigger]\nwalk\n";
    std::ofstream(woods/"signal.osc")<<"{init}\n0 (S.L.seen)\n{end}\n"
        "{frame}\n(L.L.TrafficLightPhase) 6 = (L.L.seen) ! && {if} "
        "1 (S.L.seen) (T.L.walk) {endif}\n{end}\n";
    std::ofstream(woods/"broken.sco")<<"[sound]\nsignal.cfg\n[script]\n1\nmissing.osc\n";
    std::ofstream(woods/"school.sco")<<"\t[NightMapMode]\n2\n[sound]\nschool.cfg\n[NightMapMode]\n4\n";
    std::ofstream(woods/"school.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n1\n"
        "[conditionBool]\nInUse\n1\n[conditionBool]\nNightlightA\n0\n";
    std::ofstream(woods/"empty.sco")<<"[sound]\nempty.cfg\n";
    std::ofstream(woods/"empty.cfg")<<"[sound]\nmusic_test.wav\n1\n[sound]\n\n1\n[trigger]\nfoo\n";
    const auto depot=folder/"Vehicles/Announcements/Local PA";
    fs::create_directories(depot);
    fs::copy_file(folder/"Audio/Sample.wav",depot/"Stop One.wav",fs::copy_options::overwrite_existing);
    fs::copy_file(folder/"Audio/Sample.wav",depot/"Last_#terminus.wav",fs::copy_options::overwrite_existing);
    std::ofstream(folder/"pa.bus")<<"[sound]\nAudio/PA.cfg\n";
    std::ofstream(folder/"Audio/PA.cfg")<<"[sound]\n\n1\n[trigger]\nNextStop_Announcement\n";
    std::ofstream(folder/"tail.bus")<<"[sound]\nAudio/tail.cfg\n";
    std::ofstream(folder/"Audio/tail.cfg")<<"[sound]\nSample.wav\n0.4\n[3d]\n0\n0\n0\n8\n[trigger]\ntail\n";
    std::ofstream(folder/"traffic.bus")<<"[sound_ai]\nAudio/bus.cfg\n";
    std::ofstream(folder/"Audio/bus.cfg")<<"[sound]\nSample.wav\n0.4\n[trigger]\nev_doortriggeropen_0\n";
    const auto rail=folder/"Vehicles/Rail";
    fs::create_directories(rail);
    std::ofstream(rail/"train.ovh")<<"[sound]\nrail.cfg\n[script]\n1\nrail.osc\n";
    std::ofstream(rail/"missing.ovh")<<"[sound]\nrail.cfg\n[script]\n1\nnot-present.osc\n";
    const auto coach=folder/"Vehicles/BR146_X10";
    fs::create_directories(coach/"Sound");
    fs::create_directories(coach/"Script");
    for (const auto* filename:{"DBpza780.ovh","unrelated.ovh"})
        std::ofstream(coach/filename)<<"[sound]\nSound\\sound.cfg\n[script]\n1\nscript\\RE160.osc\n";
    std::ofstream(coach/"Script/RE160.osc")<<"{frame}\n1 (S.L.test)\n{end}\n";
    std::ofstream(coach/"Sound/sound_wagen.cfg")<<"[sound]\n..\\..\\..\\Audio\\Sample.wav\n.1\n";
    std::ofstream(rail/"wheel.ovh")<<"[sound]\nrolling.cfg\n";
    std::ofstream(rail/"road.ovh")<<"[sound]\nalert.cfg\n[script]\n1\nalert.osc\n"
        "[ai_brakeperformance]\n2.0\n0\n1\n.2\n0\n";
    std::ofstream(rail/"alert.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n1\n[trigger]\nev_AI_Horn\n"
        "[sound]\n..\\..\\Audio\\Sample.wav\n.2\n[conditionBool]\nalert\n1\n";
    std::ofstream(rail/"alert.osc")<<"{frame}\n(L.L.TrafficPriorityWarningNeeded) "
        "(L.L.AI_Blinker_R) && (L.L.AI_Blinker_L) ! && (S.L.alert)\n{end}\n";
    std::ofstream(rail/"rolling.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n0.5\n"
        "[3d]\n0\n0\n0\n8\n[conditionSingle]\nAbs_Velocity\n10\n3\n";
    std::ofstream(rail/"rail.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n0.5\n"
        "[3d]\n0\n0\n0\n8\n[trigger]\nrail_left\n";
    std::ofstream(rail/"rail.osc")<<"{init}\n0 0 (M.V.GetTerminusString) (S.$.target)\n"
        "7 (M.V.NrSpecRandom) (S.L.variant)\n"
        "\"not-loaded\" (M.V.GetFontIndex) (S.L.font)\n0 (S.L.count)\n{end}\n"
        "{frame}\n(L.L.count) 1 + (S.L.count) 3 = (L.L.CCR_Tueroeffnen_L) &&\n"
        "(L.L.font) -1 = && (L.$.target) \"\" $= &&\n"
        "(L.L.Velocity) 18 = && (L.S.Timegap) 0.02 = &&\n"
        "{if}\n(T.L.rail_left)\n{endif}\n{end}\n";
    std::ofstream(folder/"Sounds/AI_Cars/sound.cfg")<<"[sound]\n..\\..\\Audio\\Sample.wav\n0.5\n"
        "[3d]\n0\n0\n0\n8\n[conditionSingle]\nVelocity\n10\n3\n";
    fs::create_directories(folder / "Map");
    fs::create_directories(folder / "Tickets/A");
    fs::create_directories(folder / "Tickets/B");
    std::ofstream(folder / "Map/humans.txt") << "passenger.hum\n";
    std::ofstream(folder / "Map/drivers.txt") << "driver.hum\n";
    std::ofstream(folder / "passenger.hum") << "[voice]\na\n";
    std::ofstream(folder / "driver.hum") << "[voice]\nb\n";
    std::ofstream(folder / "Tickets/local.otp") << "[ticketpack]\n";
    for (const auto* path : {"A/Hello_1.wav","A/Goodbye_1.wav","B/Thanks_1.wav",
                             "B/Ticket_4_2.wav","A/Ticket_2.wav","A/Other_1.wav"}) {
        fs::copy_file(folder/"Audio/Sample.wav",folder/"Tickets"/path,fs::copy_options::overwrite_existing);
    }
}

void spatial(const Content& content) {
    Mixer mixer(content,content.require("sample.bus"));
    mixer.configure({"tail.bus","traffic.bus",true});
    const auto& stats=mixer.stats();
    check(stats.trailer_nodes==1 && stats.traffic_nodes==2 && stats.loaded==3,"shared clip cache in scene");
    Scene scene{Mat4::translation({10,0,0}), Mat4::translation({6,0,0}),{1,0,0},{}};
    Machine vm;
    std::array<float,9600> samples;
    const auto render=[&](bool paused=false) {
        vm.system["gettime"]+=.1f;
        mixer.update(vm,{},false,1,paused,scene);
        mixer.render(samples);
        return mixer.stats().active;
    };
    mixer.event("sound","tail");
    check(render()==1 && samples[4096]>.1f && samples[4097]==0,"trailer attachment before first update");
    check(stats.dropped==0 && render()==0,"trailer event consumed once");
    mixer.event("step","1 0 0 0 Step_Test.wav");
    mixer.event("step","0 NaN 0 0 Step_Test.wav");
    mixer.event("step","0 0 0 0 Step_../../Audio/Sample.wav");
    check(render()==1 && stats.footsteps==1 && stats.steps_dropped==2 && samples[4096]>0 &&
          samples[4097]==0,"step event at rear pulse, finite values and file restrictions");
    scene.right={-1,0,0};
    mixer.event("sound","tail");
    check(render()==1 && samples[4097]>.1f && samples[4096]==0,"camera orientation panning");
    scene.right={1,0,0};
    std::vector<Mobile> traffic{{7,false,Mat4::translation({14,0,0}),2},
                                {7,true,Mat4::translation({6,0,0}),0},
                                {8,true,Mat4::translation({82,0,0}),6}};
    scene.traffic=traffic;
    check(render()==0 && stats.nearby==2,"AI gate, distance cull and ID spaces");
    traffic[0].speed=8;
    check(render()==1 && samples[4097]>.04f && samples[4096]==0,"moving car in world frame");
    traffic[1].doors=.2f;
    check(render()==2 && samples[4096]>.04f && samples[4097]>.04f,"AI door transition");
    std::swap(traffic[0],traffic[1]);
    check(render()==1 && samples[4096]==0,"stable actor identity after reorder");
    vm.locals["preciprate"]=1;
    vm.locals["preciptype"]=2;
    scene.traffic={};
    render();
    check(render()==0 && stats.nearby==0,"removed actor fades, snow has no rain");
    vm.locals["preciptype"]=1;
    check(render()==1 && samples[4096]>.08f && samples[4097]==samples[4096],"rain layer");
    vm.locals["preciprate"]=0;
    vm.system["weather_precipitation"]=.6f;
    check(render()==1 && samples[4096]>.05f && samples[4096]<.06f,"outdoor rain independent of glass");
    scene.listener_height=10.2f;
    check(render()==1 && samples[4096]>.026f && samples[4096]<.027f,"rain attenuation above road");
    scene.listener_height=0;
    check(render()==1 && samples[4096]>.08f,"rain at ground level");
    scene.listener_height=-1;
    vm.system.erase("weather_precipitation");
    check(render(true)==0 && samples[4096]==0,"pause silences scene");
    for (unsigned i=0;i<24;++i) traffic.push_back({i+10,false,Mat4::translation({float(i),0,0}),5});
    traffic.front().speed=std::numeric_limits<float>::infinity();
    scene.traffic=traffic;
    render();
    check(stats.nearby==12,"nearby channel cap");
    const auto before=stats.missing;
    mixer.configure({"missing.bus","missing.bus",false});
    vm.locals["preciprate"]=0;
    check(render()==0 && stats.missing==before+2 && stats.nearby==0,"missing optional environment");
    mixer.event("sound","pulse");
    check(render()==1,"head still plays after missing environment");
    mixer.configure({"tail.bus",{},false,{"tail.bus"}});
    std::array extra{Mat4::translation({14,0,0})};
    scene.additional_trailers=extra;
    mixer.event("sound","tail");
    check(render()==2 && stats.trailer_nodes==2 && samples[4096]>.1f && samples[4096]==samples[4097],
          "events fan out to each trailer in its section frame");
    mixer.event("step","2 0 0 0 Step_Test.wav");
    check(render()==1 && samples[4097]>0 && samples[4096]==0,
          "second trailer footstep uses second trailer frame");
    mixer.event("step","2 0 0 0 London Step-1.wav");
    mixer.event("step","1 0 0 0 HHStep_1.wav");
    check(render()==2 && samples[4096]>0 && samples[4096]==samples[4097],
          "prefixed step filenames and distinct section frames");
    bool rejected=false;
    try { mixer.configure({{},{},false,{"tail.bus"}}); }
    catch(const std::invalid_argument&) { rejected=true; }
    check(rejected && stats.trailer_nodes==2,"reject gap in linked sound list");
}

void pedestrians(const Content& content) {
    Mixer mixer(content,content.require("sample.bus"));
    mixer.configure({});
    Machine vm;
    Scene scene;
    scene.vehicle=Mat4::translation({10,0,0});
    std::array<Walker,4> actors{{
        {9,{8,0,0},.48f}, {9+(1ULL<<63),{12,0,0}}, {8,{25,0,0}}, {8,{14,0,0},1.f}
    }};
    scene.walkers=actors;
    std::array<float,9600> samples;
    const auto render=[&](float dt=.1f,bool cab=false) {
        vm.system["gettime"]+=dt;
        mixer.update(vm,{},cab,1,false,scene);
        mixer.render(samples);
        return mixer.stats().active;
    };
    const auto& stats=mixer.stats();
    check(!render() && stats.walkers_nearby==2,"no footstep on spawn");
    actors[0].feet.x+=.1f;
    actors[0].cycle=.55f;
    check(render()==1 && samples[4096]>.10f && samples[4097]==0 && stats.outdoor_steps==1,
          "left platform contact");
    check(!render(0),"no duplicate pedestrian pulse on a redraw");
    actors[0].cycle=.98f;
    check(!render(),"no stationary idle loop noise");
    actors[0].cycle=.01f;
    actors[0].feet.x+=.06f;
    check(render(.1f,true)==1 && samples[4096]>0 && samples[4096]<.02f &&
          stats.outdoor_steps==2 && !stats.footsteps,"cycle wrap filtered by closed cab");
    std::swap(actors[0],actors[1]);
    actors[1].feet.x=15;
    actors[1].cycle=.51f;
    for (int i=0;i<4;++i) {
        actors[0].feet.x+=.14f;
        check(!render(),"no teleport or partial stride");
    }
    actors[0].feet.x+=.14f;
    check(render()==1 && samples[4096]==0 && samples[4097]>.05f && stats.outdoor_steps==3,
          "distance based pedestrian after identity reorder");
    actors[1].feet.x+=.1f;
    actors[1].cycle=.01f;
    check(!render(1),"no stale contact after a seek");
    scene.walkers={};
    check(!render() && stats.walkers_nearby==0,"cull outdoor identities");
    scene.walkers=actors;
    actors[1].feet.x+=.1f;
    actors[1].cycle=.51f;
    check(!render(),"do not inherit old phase");
    std::vector<Walker> crowd;
    for (unsigned i=0;i<24;++i) crowd.push_back({i,{float(i),0,0}});
    scene.walkers=crowd;
    check(!render() && stats.walkers_nearby==12,"pedestrian culling budget");
}

void scenery_alias(const fs::path& folder) {
    const auto site=folder/"Sceneryobjects/Numazu_Project/Numazu_Background_Sounds";
    fs::create_directories(site/"sound");
    fs::create_directories(site/"script");
    const auto original=site/"NewRainy_cube.sco";
    const auto alternative=site/"NewRainy_cube1.sco";
    std::ofstream(original)<<"[sound]\nsound\\NewRainy_sound.cfg\n[script]\n1\nNew_Rainy_sound.cfg\n";
    std::ofstream(alternative)<<"[sound]\nsound\\New_Rainy_sound.cfg\n[script]\n1\nscript\\NewRainy.osc\n";
    std::ofstream(site/"script/NewRainy.osc")<<"{frame}\n1 (S.L.raining)\n{end}\n";
    std::ofstream(site/"sound/New_Rainy_sound.cfg")
        <<"[sound]\n../../../../Audio/Sample.wav\n1\n[conditionBool]\nraining\n1\n";
    const Content game(folder);
    Mixer mixer(game,game.require("pa.bus"));
    mixer.configure({});
    check(!mixer.ambience(original,ScriptPolicy::Strict),"strict scenery lookup");
    const auto profile=mixer.ambience(original);
    check(profile && mixer.ambience(original)==profile && mixer.stats().ambient_replacements==1,
          "installed matched sound registration");
    std::array actors{Emitter{1,{},profile}};
    Scene scene;
    scene.emitters=actors;
    mixer.update(Machine{},{},false,1,false,scene);
    std::array<float,9600> block{};
    mixer.render(block);
    check(mixer.stats().ambient_scripted==1 && mixer.stats().ambient_active==1 &&
          block[4096]>.09f,"matching scenery controller");
    std::ofstream(alternative,std::ios::app)<<"[mesh]\nadditional.x\n";
    Mixer changed(game,game.require("pa.bus"));
    check(!changed.ambience(original) && !changed.stats().ambient_replacements,
          "mismatched alternative object rejected");
}

void scenery(const Content& content) {
    Mixer mixer(content,content.require("pa.bus"));
    mixer.configure({});
    const auto forest=mixer.ambience("Sceneryobjects/Ambience/grove.sco");
    const auto signal=mixer.ambience("Sceneryobjects/Ambience/cross.sco");
    const auto& stats=mixer.stats();
    check(forest && signal && signal!=forest && stats.ambient_profiles==2 &&
          mixer.ambience(content.require("Sceneryobjects/Ambience/GROVE.sco"))==forest,
          "sound-only scenery registration");
    const auto missing=stats.missing;
    check(!mixer.ambience("Sceneryobjects/Ambience/empty.sco") && stats.ambient_skipped==1 &&
          stats.missing==missing && !mixer.ambience("sample.bus") &&
          !mixer.ambience("sample.bus") && stats.ambient_errors==1,"filtered object audio");
    check(mixer.ambience("Sceneryobjects/Ambience/broken.sco") && stats.ambient_script_errors==1,
          "unavailable object script retains graph");
    std::array objects{Emitter{112,Mat4::translation({12,0,0}),forest},
                       Emitter{116,Mat4::translation({7,0,0}),signal,0},
                       Emitter{117,Mat4::translation({50,0,0}),signal,6}};
    Scene scene;
    scene.vehicle=Mat4::translation({10,0,0});
    scene.emitters=objects;
    Machine vm;
    vm.system={{"time",24000},{"gettime",0},{"sunalt",12},{"dayofyear",140}};
    std::array<float,9600> samples;
    const auto render=[&](float dt=.1f) {
        vm.system["gettime"]+=dt;
        vm.system["time"]+=dt;
        mixer.update(vm,{},false,1,false,scene);
        mixer.render(samples);
        return mixer.stats().ambient_active;
    };
    check(!render() && stats.ambient_nearby==2 && stats.ambient_scripted==2,"forest season gate");
    vm.system["dayofyear"]=160;
    check(render()==1 && samples[4097]>.06f && samples[4096]==0,"forest day in world coordinates");
    objects[1].signal=6;
    check(render()==2 && samples[4096]>.08f && stats.ambient_events==1,"crossing trigger");
    std::swap(objects[0],objects[1]);
    check(render(0)==1 && stats.ambient_events==1,"object identity on redraw");
    vm.locals["preciptype"]=2;
    render();
    check(!render() && stats.ambient_events==1,"weather and latch");
    vm.system["time"]=70000;
    check(render()==1 && stats.ambient_events==2,"clock seek reinitializes actor");
    vm.system["sunalt"]=-8;
    vm.locals["preciptype"]=0;
    check(!render(),"forest after sunset");
    std::vector<Emitter> many;
    for (unsigned i=0;i<28;++i) many.push_back({i,Mat4::translation({float(i),0,0}),forest});
    scene.emitters=many;
    check(!render() && stats.ambient_nearby==16 && stats.ambient_scripted==16,
          "bounded outdoor sources");
    vm.system["sunalt"]=17;
    check(render()==1 && samples[4097]==samples[4096],"onlyone selects nearest audible source");
    for (auto& actor:many) actor.transform=Mat4::translation({13,0,0});
    render();
    check(render()==1 && samples[4096]==0 && samples[4097]>.06f,
          "onlyone transfers between nearby placements");
    scene.emitters={};
    render();
    check(!render() && !stats.ambient_nearby && vm.locals.size()==1 && vm.system.size()==4,
          "object removal and script isolation");
    const auto school=mixer.ambience("Sceneryobjects/Ambience/school.sco");
    check(school && mixer.ambience_mode(school)==4 && !mixer.ambience_mode(forest) &&
          !mixer.ambience_mode(65535),"scenery activity mode and unknown profile");
    objects[0]={118,Mat4::translation({8,0,0}),school};
    scene.emitters=std::span(objects).first(1);
    check(!render(),"school closed");
    objects[0].in_use=true;
    check(render()==1 && samples[4096]>.13f,"school day");
    objects[0].night=1;
    render();
    check(!render(),"authored night factor");
    objects[0].night=0;
    vm.system["sunalt"]=-8;
    check(render()==1,"explicit daytime override");
    objects[0].night=-1;
    render();
    check(!render(),"solar night fallback");
}

void profiles(const Content& content) {
    Mixer mixer(content,content.require("sample.bus"));
    mixer.configure({{}, {}, true});
    const auto train=mixer.profile("Vehicles/Rail/train.ovh");
    const auto wheel=mixer.profile("Vehicles/Rail/wheel.ovh");
    check(train && wheel && train!=wheel && mixer.profile(content.require("Vehicles/Rail/Train.ovh"))==train,
          "traffic profile lookup");
    const auto& stats=mixer.stats();
    check(stats.profiles==2 && !mixer.profile("Vehicles/Rail/no.ovh") &&
          !mixer.profile("Vehicles/Rail/no.ovh") && !mixer.profile("../escaped.ovh") &&
          !mixer.profile("sample.bus") && stats.profile_errors==3,"traffic graph bounds and cache");
    check(mixer.profile("Vehicles/Rail/missing.ovh")!=0 && stats.traffic_script_errors==1,
          "bad mobile script lost usable sound graph");
    check(mixer.profile("Vehicles/BR146_X10/DBpza780.ovh")!=0 &&
          !mixer.profile("Vehicles/BR146_X10/DBpza780.ovh",ScriptPolicy::Strict) &&
          !mixer.profile("Vehicles/BR146_X10/unrelated.ovh"),"coach alias policy");
    std::array actors{Mobile{0xc0000008u,false,Mat4::translation({4,0,0}),5,1,false,train,true,true},
                      Mobile{7,false,Mat4::translation({-4,0,0}),5,1,false,train,true,false},
                      Mobile{9,false,Mat4::translation({2,0,0}),5,1,false,0,true,true}};
    Machine vm;
    Scene scene;
    scene.traffic=actors;
    std::array<float,9600> samples{};
    const auto render=[&](float t) {
        vm.system["gettime"]=t;
        mixer.update(vm,{},false,1,false,scene);
        mixer.render(samples);
        return mixer.stats().traffic_active;
    };
    check(render(0)==0 && stats.rail_nearby==2 && stats.nearby==2 && stats.scripted_nearby==2,
          "rail actors use their own profile without car fallback");
    check(render(.02f)==0 && render(.02f)==0 && render(.04f)==1 &&
          samples[4096]==0 && samples[4097]>.04f,"fixed-step left-side rail script event");
    check(render(.06f)==0,"replayed rail trigger");
    actors[0].profile=wheel;
    check(render(.08f)==1 && stats.scripted_nearby==1 && samples[4097]>.04f,
          "model change reused old graph");
    actors[0].profile=train;
    check(render(.1f)==0 && render(.14f)==1,"model change did not reset VM");
    check(render(4)==0 && render(4.04f)==1,"seek restarted rail VM");
    check(vm.locals.empty() && vm.system.size()==1,"traffic wrote to the player's VM");
}

void approaching_profiles(const Content& content) {
    Mixer staged(content,content.require("pa.bus"));
    Mixer direct(content,content.require("pa.bus"));
    for(auto* mixer : {&staged,&direct})
        mixer->configure({});
    const auto before=staged.stats();
    const auto stage=[&](const fs::path& file) {
        const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!staged.prefetch_profile(file)) {
            check(std::chrono::steady_clock::now()<end,"profile reader did not complete");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    const auto train=content.require("Vehicles/Rail/train.ovh");
    const auto wheel=content.require("Vehicles/Rail/wheel.ovh");
    const auto coach=content.require("Vehicles/BR146_X10/DBpza780.ovh");
    // Stage in the opposite order to demand, including two scripts using
    // one graph. An unreadable file must not claim an ID or record an error.
    staged.prefetch_profile("../escaped.ovh");
    stage(coach);
    stage(wheel);
    stage("Vehicles/Rail/missing.ovh");
    stage(train);
    check(staged.stats().profiles==0 && !staged.stats().profile_errors &&
          !staged.stats().traffic_script_errors && staged.stats().loaded==before.loaded &&
          staged.stats().bytes==before.bytes && staged.stats().missing==before.missing,
          "a hint published audio state before demand");
    const auto demand=[&](const fs::path& file, ScriptPolicy policy=ScriptPolicy::Installed) {
        const auto id=staged.profile(file,policy);
        check(id==direct.profile(file,policy),"read-ahead changed profile identity");
        const auto& a=staged.stats();
        const auto& b=direct.stats();
        check(a.loaded==b.loaded && a.missing==b.missing && a.bytes==b.bytes &&
              a.profiles==b.profiles && a.profile_errors==b.profile_errors &&
              a.traffic_script_errors==b.traffic_script_errors,
              "read-ahead changed a clip budget or diagnostic");
        return id;
    };
    const auto driver=demand(train);
    check(driver && staged.prefetch_profile(train) && demand("Vehicles/Rail/train.ovh")==driver,
          "repeated prepared profile or canonical alias");
    check(demand("Vehicles/Rail/missing.ovh") && staged.stats().traffic_script_errors==1,
          "bad prepared controller lost its shared graph");
    const auto rolling=demand(wheel);
    check(rolling && !demand(coach,ScriptPolicy::Strict) && demand(coach) &&
          !demand("../escaped.ovh"),"profile read policy or containment");
    check(staged.stats().profiles_prefetched==4 && !direct.stats().profiles_prefetched,
          "only completed matching profile requests count as read-ahead");
    check(staged.stats().loaded==before.loaded+1,"a shared WAV was decoded into multiple live clips");
    std::array actors{Mobile{1,false,Mat4::translation({4,0,0}),5,1,false,driver,true,true},
                      Mobile{2,false,Mat4::translation({-4,0,0}),5,1,false,rolling,true,false}};
    Scene scene;
    scene.traffic=actors;
    Machine vm;
    std::array<float,9600> a{},b{};
    bool heard_train=false;
    for(int i=0;i<7;++i) {
        vm.system["gettime"]=float(i)*.02f;
        staged.update(vm,{},false,1,false,scene);
        direct.update(vm,{},false,1,false,scene);
        staged.render(a);
        direct.render(b);
        check(a==b,"a prepared profile changed mixed samples");
        heard_train|=a[4097]>.04f;
    }
    check(heard_train,"prepared rail script did not trigger");
    // Demand can win a race with the reader. Destruction may also happen
    // while a request is waiting, for instance on a change of service.
    staged.prefetch_profile("Vehicles/Rail/road.ovh");
    check(demand("Vehicles/Rail/road.ovh")!=0,"immediate demand after a profile hint");
    staged.prefetch_profile("traffic.bus");
}

void traffic_alerts(const Content& content) {
    Mixer mixer(content,content.require("pa.bus"));
    mixer.configure({});
    const auto profile=mixer.profile("Vehicles/Rail/road.ovh");
    check(profile!=0,"test road profile");
    std::array actors{Mobile{15,false,Mat4::translation({-2,0,0}),10,0,false,profile}};
    auto& actor=actors[0];
    Machine host;
    Scene scene;
    scene.traffic=actors;
    std::array<float,9600> block{};
    const auto render=[&](float t) {
        host.system["gettime"]=t;
        mixer.update(host,{},false,1,false,scene);
        mixer.render(block);
        return mixer.stats().traffic_active;
    };
    check(!render(0) && !render(.75f),"no traffic horn without permission");
    actor.horn_distance=4;
    check(!render(1),"one second horn gate");
    actor.horn_distance=18;
    check(!render(1.125f),"authored braking distance threshold");
    actor.horn_distance=17.9f;
    check(render(1.25f)==1 && block[4096]>.12f && block[4097]==0,"authorized traffic horn");
    check(!render(1.25f) && !render(2.25f) && mixer.stats().traffic_horns==1,"horn cooldown");
    check(render(2.375f)==1 && mixer.stats().traffic_horns==2,"traffic horn rearm");
    actor.speed=2;
    actor.horn_distance=0;
    check(!render(4),"no low speed horn");
    actor.speed=-10;
    check(!render(5),"no reversing traffic horn");
    actor.speed=10;
    actor.horn_distance=-1;
    check(!render(6),"permission withdrawn");
    actor.priority_warning=true;
    actor.blinker=1;
    check(!render(6.1f),"left indicator");
    actor.blinker=2;
    check(render(6.2f)==1 && block[4096]>.02f && block[4097]==0,"scripted warning and right indicator");
    actor.priority_warning=false;
    render(6.3f);
    check(!render(6.4f) && mixer.stats().traffic_horns==2,"script owns warning release");
    actor.horn_distance=0;
    actor.rail=true;
    check(!render(8),"no road warning on rail");
}

void doppler(const Content& content) {
    const auto duration=[&](float source,float listener,double dt=.1,bool enabled=true) {
        Mixer mixer(content,content.require("sample.bus"));
        mixer.configure({{},"traffic.bus",false});
        Machine vm;
        std::array traffic{Mobile{42,true,Mat4::translation({0,0,12})}};
        Scene scene;
        scene.traffic=traffic;
        scene.doppler=enabled;
        vm.system["gettime"]=0;
        mixer.update(vm,{},false,1,false,scene);
        traffic[0].doors=.2f;
        traffic[0].transform=Mat4::translation({0,0,12+source});
        vm.system["gettime"]=static_cast<float>(dt);
        mixer.update(vm,{0,0,listener},false,1,false,scene);
        std::array<float,12000> samples;
        mixer.render(samples);
        std::size_t end=0;
        for (std::size_t i=0;i<samples.size();i+=2) if (samples[i]>0) end=i/2+1;
        return end;
    };
    check(duration(0,0)==4800,"stationary vehicle");
    check(duration(-3.43f,0,.1,false)==4800 && duration(3.43f,0,.1,false)==4800,
          "disabled Doppler keeps native playback duration");
    const auto approach=duration(-3.43f,0), retreat=duration(3.43f,0);
    check(approach>=4319 && approach<=4321 && retreat>=5279 && retreat<=5281,
          "Doppler shift of moving source");
    const auto observer=duration(0,3.43f);
    check(observer>=4363 && observer<=4365 && duration(3.43f,3.43f)==4800,
          "moving listener and co-moving traffic");
    check(duration(12,0)==4800 && duration(0,12)==4800 && duration(-3,0,.5)==4800,
          "teleport, camera cut and stale motion samples");
}

void speech(const Content& content) {
    Mixer mixer(content,content.require("sample.bus"));
    SpeechConfig config{"Map","Tickets/local.otp"};
    config.driver = {-1,0,0};
    config.counter = {1,0,0};
    config.entrance = {2,0,0};
    config.exit = {0,0,2};
    mixer.speech(config);
    std::array<float,9600> samples;
    Machine machine;
    const auto run = [&](bool paused=false) {
        mixer.update(machine,{},true,1,paused);
        mixer.render(samples);
    };
    mixer.event("voice","0 thanks");
    run(true);
    check(mixer.stats().spoken==0 && samples.back()==0,"paused speech");
    run();
    check(mixer.stats().spoken==1 && samples[4096]>.2f && samples[4097]==0,"driver profile and pan");
    mixer.event("voice","2 goodmorning");
    mixer.event("voice","2 goodbye");
    run();
    check(samples[4096]==0 && samples[4097]>.18f,"passenger greeting fallback");
    run();
    check(samples[4096]==samples[4097] && samples[4097]>.12f,"queued farewell");
    mixer.event("voice","3 ticket_4");
    mixer.event("voice","3 thanks");
    run();
    check(samples[4097]>.2f && samples[4096]==0,"special fare voice fallback");
    run();
    check(mixer.stats().spoken==5 && samples[4097]>.2f,"buyer profile retention");
    mixer.event("voice","2 other");
    mixer.event("voice","0 ../Audio/Sample.wav");
    run();
    check(mixer.stats().speech_missing==2 && samples.back()==0,"speech cue allowlist");
    mixer.configure({"tail.bus",{},false,{"tail.bus"}});
    const std::array extra{Mat4::translation({-2,0,0})};
    Scene scene{{},Mat4::translation({2,0,0}),{1,0,0},{},extra};
    mixer.event("voice_at","2 0 0 0 2 goodbye");
    mixer.event("voice_at","1 0 0 0 2 ticket_2");
    mixer.event("voice_at","2 0 inf 0 2 hello");
    mixer.event("voice_at","32 0 0 0 2 hello");
    mixer.update(machine,{},true,1,false,scene);
    mixer.render(samples);
    check(samples[4096]>.12f && samples[4097]==0 && mixer.stats().speech_missing==4,
          "last section farewell and invalid speech positions");
    mixer.update(machine,{},true,1,false,scene);
    mixer.render(samples);
    check(samples[4097]>.12f && samples[4096]==0 && mixer.stats().spoken==7,
          "middle section cue with unsuffixed ticket file");
    for (int i=0;i<5;++i) mixer.event("voice","2 hello");
    mixer.event("voice","3 ticket_4");
    check(mixer.stats().speech_dropped==2,"bounded speech queue");
}

void announcements(const Content& content) {
    Mixer mixer(content,content.require("pa.bus"));
    Machine vm;
    std::array<float,9600> block;
    const auto& stats=mixer.stats();
    const auto play=[&](bool paused=false){
        mixer.update(vm,{},true,1,paused);
        mixer.render(block);
        vm.system["gettime"]+=.10f;
        return block[4096]>.2f;
    };
    constexpr auto stop="ev_ibis_ansagen,nextstop_announcement 0 0 local pa\tStop One";
    for (const auto* bad:{"nextstop_announcement 0 nan local pa\tStop One",
        "nextstop_announcement 0 -1 local pa\tStop One","ev_ibis_ansagen 0 0 local pa\tStop One","other 0 0 local pa\tStop One",
        "nextstop_announcement 0 0 ../Local PA\tStop One","nextstop_announcement 0 0 local pa\t../Stop One",
        "nextstop_announcement 0 0 local pa\tStop One\textra","nextstop_announcement 0 0 local pa\tLast",
        "nextstop_announcement 1 0 local pa\t","nextstop_announcement 1 0 no-tab"}) {
        mixer.event("announcement",bad);
        check(!play(),"invalid or unindexed PA candidate");
    }
    check(stats.loaded==0 && stats.announcements==0,"invalid announcement file access");
    mixer.event("announcement",stop);
    mixer.event("soundfile","nextstop_announcement unknown.wav");
    check(!play(true) && play() && !play(),"paused local announcement after missing script audio");
    check(stats.announcements==1 && stats.announcement_fallbacks==1 && stats.dropped==1,
          "local announcement accounting");
    mixer.event("announcement","nextstop_announcement 1 0 Local PA\tLast");
    check(play(),"terminal-only clip");
    mixer.event("announcement","nextstop_announcement 1 0 Local PA\tStop One");
    check(play(),"ordinary stop clip at signed terminus");
    vm.system["gettime"]=8;
    mixer.event("announcement","nextstop_announcement 0 8 local pa\tStop One");
    check(!play() && stats.announcements==3,"wait for a vehicle frame before fallback");
    mixer.event("soundfile","nextstop_announcement Sample.wav");
    check(play() && stats.announcements==4 && stats.announcement_fallbacks==3,"script audio priority");
    for (int i=0;i<6;++i) {
        mixer.event("soundfile","nextstop_announcement Sample.wav");
        check(!play(),"sustained PA request must not restart speech");
    }
    check(!play() && !play(),"gap between PA calls");
    mixer.event("soundfile","nextstop_announcement Sample.wav");
    check(play() && stats.announcements==5 && stats.announcement_fallbacks==3,
          "PA replay after release");

    Mixer articulated(content,content.require("tail.bus"));
    articulated.configure({"pa.bus",{},false});
    articulated.event("announcement",stop);
    articulated.update(vm,{},true,1,false);
    articulated.render(block);
    check(block[4096]>.2f && articulated.stats().announcement_fallbacks==1,"tail-only PA speaker");
}

void offline(const Content& content) {
    Mixer m(content, content.require("sample.bus"));
    Machine vm;
    auto& vars = vm.locals;
    vm.string_vars["number"] = u"123";
    std::array<float, 9600> block;
    const auto update = [&](bool cab = true, float volume = 1, bool paused = false) {
        m.update(vm, {}, cab, volume, paused);
        m.render(block);
    };
    const auto quiet = [&] { return std::all_of(block.begin(), block.end(), [](float x) {return x == 0;}); };
    update();
    check(quiet(), "initial silence");
    check(m.stats().nodes == 7 && m.stats().loaded == 1 && m.stats().missing == 1, "source accounting");
    check(m.stats().bytes == 9600, "mono PCM16 length");
    vars["gate"] = 1;
    vars["control"] = 1;
    update();
    check(std::abs(block.back() - 0.0625f) < 0.0001f, "gain curve");
    update(true, 0.5f);
    check(std::abs(block.back() - 0.03125f) < 0.0001f, "master gain");
    const auto now = m.stats().frames;
    update(true, 1, true);
    check(quiet() && m.stats().frames == now, "pause");
    update(false);
    update(false);
    check(quiet(), "viewpoint suppression");
    vars["gate"] = 0;
    m.event("message", "ignored");
    m.event("sound", "OTHER");
    update();
    check(block[4096] == 0 && std::abs(block[4097] - std::sqrt(2.0f)*0.125f) < 0.0001f,
          "distance or stereo placement");
    update();
    check(quiet(), "one-shot repeated");
    vars["pitch"] = 2;
    m.event("sound", "shifted");
    update();
    check(block[2048] > 0.1f && block[6000] == 0, "double speed");
    vars["once"] = 1;
    update();
    check(block.back() > 0.05f, "rising edge");
    update();
    check(quiet(), "noloop condition may only trigger once");
    vars["once"] = 0;
    update();
    vars["once"] = 1;
    update();
    check(block.back() > 0.05f, "noloop rearm");
    m.event("soundfile", "announcement Sample.wav");
    update();
    check(block.back() > 0.24f, "announcement");
    m.event("soundfile", "announcement ../../outside.wav");
    m.event("sound", "absent");
    m.event("sound", "unknown");
    update();
    check(quiet() && m.stats().dropped == 3 && m.stats().events == 6, "unknown events");
    check(m.stats().missing == 2 && m.stats().loaded == 1, "outside root or duplicate sample");
    m.event("soundfile","announcement Stereo.wav");
    update();
    check(std::abs(block[4096]-.5f)<.0001f && std::abs(block[4097]+.25f)<.0001f &&
          m.stats().bytes==9600+19200,"stereo PCM16 storage and signed channel separation");
    m.event("soundfile","announcement Byte.wav");
    update();
    check(std::abs(block[4096]-.25f)<.0001f && block[4096]==block[4097] &&
          m.stats().bytes==9600+19200+38400,"converted PCM8 storage and samples");
}

void device(const Content& content) {
    Player player(content, content.require("sample.bus"));
    player.speech({"Map","Tickets/local.otp"});
    player.event("voice","1 hello");
    Machine vm;
    vm.locals["gate"] = vm.locals["control"] = 1;
    player.event("sound", "other");
    player.update(vm, {}, true, 0.3f, false);
    for (int i = 0; i < 100 && !player.stats().frames; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    check(player.stats().frames > 0, "SDL3 stream did not request audio");
    player.update(vm, {}, true, 0, true);
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("expected a writable fixture directory");
    const fs::path directory(argv[1]);
    comparison_conditions();
    fixture(directory);
    const Content content(directory);
    offline(content);
    announcements(content);
    speech(content);
    spatial(content);
    pedestrians(content);
    scenery(content);
    scenery_alias(directory);
    profiles(content);
    approaching_profiles(content);
    script_cadence(content);
    traffic_alerts(content);
    doppler(content);
    // The fixture includes a DC step. Require the dummy driver explicitly.
    check(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE), "select dummy audio driver");
    device(content);
    std::cout << "Offline mixer and SDL3 dummy device passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Audio test failed: " << e.what() << '\n';
    return 1;
}
