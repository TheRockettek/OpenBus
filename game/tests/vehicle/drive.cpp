#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;

void check(bool ok, const char* condition) {
    if (!ok) throw std::runtime_error(condition);
}

Config configure(const Content& game, const char* file) {
    Config c;
    c.bus = game.require(file);
    c.depot = game.find(c.bus.parent_path(), "Grundorf.hof");
    if (c.depot.empty()) c.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    c.schedule = game.require("maps/Grundorf/TTData/76.ttl");
    c.fonts = game.require("Fonts");
    c.tickets = game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    return c;
}

void workshop(Config cfg) {
    bool depot=false;
    cfg.on_depot=[&](const Mat4&,Point3 size,Point3) {
        check(size.z>9 && size.x>2,"vehicle footprint at depot");
        return depot;
    };
    Bus bus(cfg);
    auto& vm=bus.machine();
    const auto initial=bus.maintenance();
    check(initial.fuel && initial.refuel && initial.repair && initial.capacity==250 &&
          initial.litres_per_hour>0 && initial.battery,"D92 maintenance capabilities");
    check(!bus.trigger("vehicle_refuel") && bus.set_fuel_fraction(.8f),"D92 off-depot refuel");
    bus.step(1,{});
    const auto idle=bus.maintenance();
    const float consumed=idle.litres_used-initial.litres_used;
    check(consumed>0 && std::abs(200-idle.litres-consumed)<.00002f,"D92 fuel accounting");
    vm.system["coll_pos_y"]=-5;
    vm.system["coll_pos_z"]=.9f;
    vm.system["coll_energy"]=1100;
    check(bus.trigger("collision"),"D92 collision trigger");
    const auto seed=vm.seed;
    const auto damage=bus.maintenance();
    // The installed D92 stores 1 for the transmission, then tests that
    // stack top against the engine threshold. This impact leaves the
    // engine flag clear. It quotes 75 + 20 and a 10 minute callout.
    check(!damage.engine_fault && damage.electrical_fault && damage.transmission_fault &&
          damage.repair_minutes==105 && damage.callout_minutes==10 && vm.seed==seed,
          "D92 rear impact and offsite quote");
    depot=true;
    check(bus.maintenance().repair_minutes==95 && bus.trigger("vehicle_repair"),"D92 depot repair");
    const auto repaired=bus.maintenance();
    check(!repaired.engine_fault && !repaired.transmission_fault && !repaired.electrical_fault &&
          repaired.repair_minutes==0 && vm.locals.at("collision_energy")==0 &&
          vm.locals.at("collision_energy_eng")==0,"D92 repaired faults");
    check(bus.trigger("vehicle_fault_door") && bus.trigger("vehicle_fault_lamp") &&
          !bus.trigger("vehicle_fault_door") && !bus.trigger("vehicle_fault_unknown"),
          "D92 incident triggers");
    const auto minor=bus.maintenance();
    check(minor.door_fault && minor.failed_lamps==1 && minor.repair_minutes==10 &&
          bus.maintain(MaintenanceAction::Repair),"D92 door and lamp service");
    check(!bus.maintenance().door_fault && !bus.maintenance().failed_lamps,"D92 lamp replacement");
    vm.locals["dirt_norm"]=.75f;
    vm.locals["dirt_wiped"]=.5f;
    check(bus.trigger("vehicle_wash") && !bus.trigger("vehicle_refuel"),"D92 depot washing");
    bus.step(.2f,{});
    check(std::abs(vm.locals.at("dirt_norm")-.55f)<.001f &&
          std::abs(vm.locals.at("dirt_wiped")-.3f)<.001f &&
          bus.trigger("vehicle_wash_stop"),"D92 exterior and scripted glass cleaning");
    check(bus.trigger("vehicle_wash"),"D92 restart wash");
    bus.step(1,{});
    check(vm.locals.at("vehicle_washing")==0 && vm.locals.at("dirt_norm")==0 &&
          vm.locals.at("dirt_wiped")==0,"D92 completed washing");
    check(bus.trigger("vehicle_fault_engine") && !bus.trigger("vehicle_fault_battery") &&
          bus.maintenance().engine_fault && bus.maintenance().repair_minutes==75 &&
          bus.maintain(MaintenanceAction::Repair) && !bus.maintenance().engine_fault,
          "D92 isolated engine repair");
    check(bus.trigger("vehicle_fault_transmission") && bus.trigger("vehicle_fault_electrical") &&
          bus.maintenance().repair_minutes==95 && bus.maintain(MaintenanceAction::Repair),
          "D92 isolated transmission and electrical repairs");
    check(bus.set_fuel_fraction(0),"D92 empty tank");
    bus.step(4,{});
    check(!bus.state().engine_on && bus.maintenance().litres==0,"D92 cutout on empty tank");
    check(bus.trigger("vehicle_refuel") && !bus.trigger("vehicle_fault_engine"),"D92 pump command");
    bus.step(1,{});
    check(std::abs(bus.maintenance().litres-3)<.001f && bus.trigger("vehicle_refuel_stop"),
          "D92 3 litre per second refill");
    bus.step(.5f,{});
    check(!bus.maintenance().refuelling && std::abs(bus.maintenance().litres-3)<.001f,"D92 pump stop");
    check(bus.command(Action::StartEngine),"D92 manual restart after fuel stop");
    bus.step(5,{});
    check(bus.state().engine_on && bus.maintenance().litres<3,"D92 restored combustion");
    check(bus.command(Action::StopEngine),"D92 switch off for battery test");
    bus.step(5,{});
    check(bus.trigger("vehicle_fault_battery"),"D92 discharged battery");
    bus.step(.2f,{});
    check(bus.maintenance().flat_battery && bus.maintenance().repair_minutes==40 &&
          bus.trigger("vehicle_repair") && !bus.maintenance().flat_battery,"D92 battery replacement");
    bus.step(2,{});
    check(bus.state().engine_on && bus.maintenance().battery_fraction>.9f,"D92 scripted jump start");
    check(bus.trigger("vehicle_fault_engine"),"D92 forced engine failure");
    bus.step(5,{});
    check(!bus.state().engine_on && bus.maintenance().engine_fault &&
          bus.trigger("vehicle_repair") && !bus.maintenance().engine_fault,"D92 script engine cutout");
    std::cout<<"D92 fuel idle="<<consumed<<" L/s, repair="<<damage.repair_minutes
             <<" min, depot="<<damage.repair_minutes-damage.callout_minutes<<" min, 3 L/s pump\n";
}

void return_service(Config cfg) {
    auto merged=std::make_shared<Schedule>(Schedule::load(cfg.schedule,cfg.selection));
    cfg.selection.trip=1;
    const auto back=Schedule::load(cfg.schedule,cfg.selection);
    check(!merged->stops.empty() && !back.stops.empty() && merged->stops.back().name==back.stops.front().name,
          "Grundorf turnaround stop");
    const auto boundary=merged->stops.size()-1;
    merged->stops.back().departure=back.stops.front().departure;
    merged->stops.insert(merged->stops.end(),back.stops.begin()+1,back.stops.end());
    cfg.prepared_schedule=merged;
    cfg.service_boundaries={boundary,merged->stops.size()-1};
    cfg.schedule="unused-file-must-not-be-opened.ttl";
    Bus bus(cfg);
    bus.set_stop(boundary);
    bus.set_passengers(11);
    bus.step(.12f,{});
    const auto& s=bus.state();
    auto& vm=bus.machine();
    const auto delay=bus.host().delay_seconds;
    const auto position=s.position;
    const auto clock=s.elapsed;
    const auto rpm=s.rpm;
    const auto* stops=bus.host().schedule->stops.data();
    check(vm.locals.at("ibis_busstop")>0 && s.destination=="Krankenhaus","outbound terminus");
    check(vm.callback("getttbusstopcount",vm) && vm.take_number()==static_cast<float>(boundary+1) &&
          vm.callback("getttbusstopindex",vm) && vm.take_number()==static_cast<float>(boundary),
          "outbound timetable script view");
    bus.set_service(back.line,back.target,back.profile);
    check(&vm==&bus.machine() && s.engine_on && s.elapsed==clock && s.rpm==rpm &&
          length(s.position-position)<1e-5f && vm.locals.at("humans_count")==11,"preserved bus state");
    check(merged->target!=back.target && bus.host().schedule->target==back.target &&
          bus.host().schedule->profile==back.profile && bus.host().schedule->stops.data()==stops &&
          bus.host().delay_seconds==delay,"merged schedule ownership");
    check(s.destination=="Bauernhof" && s.next_stop==boundary && bus.host().next_stop==boundary &&
          s.stop=="Krankenhaus" && vm.locals.at("ibis_busstop")==0 &&
          vm.locals.at("ibis_terminuscode")==107,"return IBIS at shared terminus");
    check(vm.callback("getttbusstopcount",vm) && vm.take_number()==static_cast<float>(back.stops.size()) &&
          vm.callback("getttbusstopindex",vm) && vm.take_number()==0,"return timetable script view");
    const auto next=std::find_if(back.stops.begin(),back.stops.end(),[&](const auto& stop){
        return stop.name!=back.stops.front().name;
    });
    check(next!=back.stops.end(),"return stop");
    while(s.next_stop<boundary+static_cast<std::size_t>(next-back.stops.begin()))
        check(bus.command(Action::NextStop),"step into return service");
    check(vm.string_vars.at("act_busstop")==next->name && vm.locals.at("ibis_busstop")==1,
          "return stop synchronization");
    bus.set_stop(boundary);
    auto& stops_live=bus.host().schedule->stops;
    const auto waypoint=boundary+static_cast<std::size_t>(next-back.stops.begin());
    stops_live.at(waypoint).stopping=2;
    int announced=0;
    bus.set_event_sink([&](auto type,auto) {
        if (type=="announcement" || type=="soundfile") ++announced;
    });
    while (s.next_stop<waypoint) check(bus.command(Action::NextStop),"advance to pass waypoint");
    bus.step(.1f,{});
    check(!announced && vm.locals.at("ibis_busstop")==1,"pass waypoint must be silent");
    check(bus.command(Action::NextStop) && announced>0,"resume passenger announcements");
    const auto before=s;
    const auto saved_stop=vm.locals.at("ibis_busstop");
    const auto saved_route=vm.locals.at("ibis_routeindex");
    bus.clear_schedule();
    check(!bus.host().schedule && !s.next_stop && s.stop.empty() && vm.string_vars.at("act_busstop").empty() &&
          s.time==before.time && s.elapsed==before.elapsed && vm.locals.at("humans_count")==11 &&
          s.destination==before.destination && s.line==before.line && vm.locals.at("ibis_terminuscode")==107 &&
          vm.locals.at("ibis_busstop")==saved_stop && vm.locals.at("ibis_routeindex")==saved_route,
          "detached timetable retained independent sign and occupancy");
    bus.step(.5f,{});
    check(s.engine_on && s.destination=="Bauernhof" && vm.locals.at("schedule_active")==0 &&
          vm.callback("getttbusstopindex",vm) && vm.take_number()==-1 &&
          vm.callback("getttbusstopcount",vm) && vm.take_number()==0 &&
          vm.callback("getttdelay",vm) && vm.take_number()==0,"free drive script view");
    check(bus.trigger("terminal_silent") && !bus.host().schedule && s.stop.empty() &&
          vm.locals.at("ibis_busstop")>saved_stop,"manual IBIS after cancellation");
    std::cout<<"Grundorf merged stops="<<merged->stops.size()<<" turnaround="<<boundary
             <<" first returning stop="<<to_utf8(next->name)<<'\n';
}

void manual(Config cfg) {
    cfg.manual_transmission=true;
    Bus bus(cfg);
    const auto& s=bus.state();
    check(s.engine_on && s.manual && s.parking_brake && s.manual_gear==0,"manual startup");
    check(!bus.equipment().ranges && !bus.trigger("vehicle_range_1"),"automatic range on manual");
    check(!bus.shift(1) && !bus.shift(7),"manual pedal and range interlocks");
    bus.step(.30f,{0,1,0,1});
    check(bus.shift(1) && s.manual_gear==1 && s.transmission_gear==0,"first gear request");
    bus.step(.30f,{0,1,0,1});
    check(s.transmission_gear==1 && s.clutch==1,"first gear with clutch in");
    check(bus.command(Action::ToggleParkingBrake),"manual parking brake");
    bus.step(3,{.60f});
    const auto first=s.speed_kmh;
    check(first>7 && s.engine_on && !bus.shift(2),"manual launch");
    bus.step(.26f,{0,0,0,1});
    check(!bus.shift(-1) && bus.shift(2),"reverse interlock and second gear");
    bus.step(2,{.60f});
    const auto second=s.speed_kmh;
    check(second>first && s.transmission_gear==2,"manual second gear acceleration");
    bus.step(.4f,{0,1,0,1});
    check(bus.shift(0),"manual neutral");
    bus.step(3,{0,1,0,1});
    check(std::abs(s.speed)<.01f && bus.shift(-1),"manual reverse selection");
    bus.step(3,{.45f});
    check(s.transmission_gear==-1 && s.speed_kmh< -3 && s.engine_on,"manual reverse");
    std::cout<<"IVECO manual first="<<first<<" second="<<second<<" reverse="<<s.speed_kmh<<'\n';
}

void terminal(const Config& cfg,bool printer,bool efad=false) {
    Bus bus(cfg);
    const auto& vm=bus.machine();
    const auto& state=bus.state();
    int announcements=0;
    bus.set_event_sink([&](auto kind,auto){
        if (kind=="soundfile" || kind=="announcement") ++announcements;
    });
    const auto press=[&](std::string_view id) {
        const auto name="terminal_"+std::string(id);
        if (!bus.trigger(name)) throw std::runtime_error("missing terminal button "+name);
    };
    const auto digits=[&](std::string_view s){
        for (const char c:s) press(std::string(1,c));
    };
    bus.step(efad?16.0f:.10f,{});
    auto t=bus.terminal();
    check(t.ibis!=efad && t.efad==efad && t.printer==printer,"installed terminal type");
    check(printer ? (t.fare_mask & 31)==31 : !t.fare_mask,"installed product slots");
    check(t.line==76 && t.route==1 && t.destination==105 && !t.panel.empty() &&
          !t.interior.empty() && !bus.trigger("terminal_unknown"),"initial terminal display");
    if (!efad) {
        press("next");
        press("silent");
        bus.step(.1f,{});
        check(state.next_stop==2 && state.stop=="Nordspitze" && !announcements,"silent IBIS advance");
        press("next");
        check(state.next_stop==3 && state.stop=="Elsterplatz" && (!printer || announcements>0),
              "linked IBIS advance");
        check(bus.trigger("trigger:IBIS_rueck") && state.next_stop==2,"raw IBIS button");
        bus.set_stop(0);
        press("line");
        digits("07600");
        bus.step(.02f,{});
        t=bus.terminal();
        check(t.mode==1 && t.input==7600 && t.digits==5 && t.panel.find("07600")!=t.panel.npos,
              "IBIS keyboard and leading zeros");
        press("enter");
        press("route");
        digits("02");
        press("enter");
        bus.step(.02f,{});
        t=bus.terminal();
        check(t.route==2 && t.destination==107 && state.destination=="Bauernhof" &&
              bus.host().schedule->target==u"Krankenhaus" && vm.string_vars.at("act_busstop")==u"Krankenhaus",
              "manual return sign preserves dispatcher's assignment");
        press("next");
        check(state.next_stop==0 && vm.string_vars.at("act_busstop")==u"Einsteindorf Ausbau",
              "manual route progress is separate from assigned duty");
        press("route");
        digits("99");
        press("enter");
        bus.step(.1f,{});
        check(bus.terminal().mode==4 && state.destination=="Bauernhof","route error preserves destination");
        press("clear");
        press("destination");
        digits("105");
        press("enter");
        check(state.destination=="Krankenhaus","manual destination");
    } else {
        check(vm.locals.at("efad_routeactive")==1 && vm.string_vars.at("efad_dlinie")==u"76",
              "EFAD sign survives panel startup");
        press("destination");
        bus.step(2,{});
        digits("107");
        bus.step(.1f,{});
        check(bus.terminal().input==107 && bus.terminal().digits==3,"EFAD destination input");
        press("enter");
        bus.step(.1f,{});
        check(state.destination=="Bauernhof" && bus.terminal().destination==107,"EFAD confirmation");
    }
    bus.set_service(u"76",u"Krankenhaus",u"test");
    bus.step(.1f,{});
    check(state.next_stop==0 && bus.terminal().destination==105 && bus.terminal().mode==0,
          "service refresh from physical panel");
    if (printer) {
        if (!efad) check(bus.terminal().ticket_display.find("BAUERNHOF")!=std::string::npos,"idle printer stop");
        press("fare_1");
        bus.step(.10f,{});
        t=bus.terminal();
        check(t.fare==1 && t.ticket_display.find("1.70")!=t.ticket_display.npos,
              "selected ticket price from installed callbacks");
        press("cancel");
        bus.step(.1f,{});
        check(bus.terminal().fare==-1,"printer selection cancelled");
        for (int i=0;i<5;++i) {
            press("fare_"+std::to_string(i));
            press("print");
            bus.step(.1f,{});
            check(bus.terminal().printing && !bus.trigger("terminal_take"),"printer engaged and empty");
            bus.step(1.2f,{});
            check(!bus.terminal().printing && vm.locals.at("giventicket")==static_cast<float>(i),
                  "physical printer completion");
            press("take");
            bus.step(.1f,{});
            check(vm.locals.at("giventicket")==-1,"ticket handover");
        }
    } else check(!bus.trigger("terminal_print") && !bus.trigger("terminal_fare_0"),"manual ticket block");
    if (!vm.unhandled.empty()) {
        std::string names;
        for (const auto& [id,count]:vm.unhandled) names+=' '+id+'='+std::to_string(count);
        throw std::runtime_error("unhandled terminal script callbacks"+names);
    }
    std::cout<<cfg.bus.filename()<<" terminal, sign and "<<(printer?5:0)<<" ticket slots passed\n";
}

void service_printer(Config cfg) {
    cfg.prepared_schedule=std::make_shared<Schedule>(Schedule::load(cfg.schedule));
    cfg.time=cfg.prepared_schedule->stops.front().departure;
    Bus bus(cfg);
    const auto panel=bus.terminal();
    const auto& vm=bus.machine();
    check(panel.printer && (panel.atron || panel.wayfarer || panel.ticketer),"matched service printer");
    check((panel.fare_mask&31)==31 && !(panel.fare_mask&0xf000) &&
          (!panel.atron || panel.fare_mask==0x1bf),"matched fare key mask");
    check(bus.state().time==cfg.time && bus.state().elapsed==0,"stationary printer initialization");
    int spoken=0;
    bus.set_event_sink([&](auto kind,auto) {if (kind=="soundfile") ++spoken;});
    if (panel.atron) {
        check(panel.mode==1 && vm.locals.at("atron_fahrt_aktiviert")==1,"ATRON active duty");
        check(bus.command(Action::NextStop),"ATRON duplicate stand");
        bus.step(.1f,{});
        check(!spoken,"ATRON duplicate announcement");
        check(bus.command(Action::NextStop),"ATRON passenger stop");
        bus.step(.1f,{});
        check(spoken==1 && bus.terminal().mode==2,"ATRON normal announcement");
        check(bus.command(Action::PreviousStop),"ATRON reverse selection");
        bus.step(.1f,{});
        check(spoken==1,"ATRON silent reverse selection");
    }
    for (int index:{4,0,3}) {
        check(bus.trigger("terminal_fare_"+std::to_string(index)) &&
              bus.terminal().fare==index,"scroll to fare");
        check(bus.trigger("terminal_print") && bus.terminal().printing,"issue physical ticket");
        check(bus.terminal().fare_mask==panel.fare_mask,"fare mask changed while printing");
        bus.step(1.6f,{});
        check(vm.locals.at("giventicket")==static_cast<float>(index),"physical ticket identity");
        check(bus.trigger("terminal_take"),"collect physical ticket");
        bus.step(.10f,{});
        check(vm.locals.at("giventicket")==-1,"empty ticket tray");
    }
    check(vm.unhandled.empty(),"unhandled service printer callback");
    std::cout<<cfg.bus.filename()<<" duty and nonsequential ticket controls passed\n";
}

void profile(const Config& cfg) {
    Bus bus(cfg);
    const auto& s=bus.state();
    std::cout<<cfg.bus.filename()<<" ";
    bus.step(.20f,{0,1});
    check(s.engine_on && bus.set_gear(Gear::Drive),"profile drive selection");
    if (s.parking_brake) bus.command(Action::ToggleParkingBrake);
    bus.step(2,{0,1});
    bus.step(5,{1});
    const auto speed=s.speed_kmh;
    check(speed>4 && !s.parking_brake,"profile acceleration");
    check(bus.command(Action::DoorRequest),"profile request button");
    bus.step(.2f,{});
    check(s.stop_requested,"profile passenger stop request");
    bus.step(5,{0,1});
    check(std::abs(s.speed)<.1f,"profile braking");
    if (!s.parking_brake) bus.command(Action::ToggleParkingBrake);
    bus.set_gear(Gear::Neutral);
    bus.step(1,{});
    bus.command(Action::ToggleDoorFront);
    bus.step(6,{});
    const auto front=s.door_front;
    if (bus.has_rear_door()) bus.command(Action::ToggleDoorRear);
    float rear=0;
    for (int i=0;i<25;++i) {
        bus.step(.2f,{});
        rear=std::max(rear,s.door_rear);
    }
    if (bus.has_rear_door()) bus.command(Action::ToggleDoorRear);
    bus.command(Action::ToggleDoorFront);
    bus.step(12,{});
    std::cout<<"speed="<<speed<<" front="<<front<<" rear="<<rear<<'\n';
    check(front>.8f && (!bus.has_rear_door() || rear>.8f),"profile doors opened");
    check(s.door_front<.05f && s.door_rear<.05f,"profile doors closed");
}

void cycle(Config cfg) {
    cfg.auto_start=false;
    Bus bus(cfg);
    const auto& state=bus.state();
    const auto& v=bus.machine().locals;
    std::cout<<cfg.bus.filename()<<" ignition ";
    check(!state.engine_on && bus.command(Action::StartEngine),"cold engine key");
    bus.step(8,{});
    const auto power=bus.ignition();
    check(state.engine_on && !power.starting && power.powered && power.starter_delay>.5f &&
          power.pressure_1_bar>0 && power.pressure_2_bar>0,"powered and pressurized");
    if (v.contains("clever_logged_in")) {
        check(v.at("clever_logged_in")==1 && state.elapsed==8,"dispatcher on real frame clock");
        Bus operator_bus(cfg);
        check(operator_bus.command(Action::StartEngine),"second cold key");
        operator_bus.step(2.6f,{});
        check(operator_bus.trigger("clever_click_5"),"operator key during startup");
        operator_bus.step(5.4f,{});
        check(operator_bus.machine().locals.at("clever_logged_in")==0,"respect operator keypad input");
    }
    check(bus.command(Action::StopEngine) && bus.ignition().stopping,"alternate shutdown control");
    bus.step(16,{});
    check(!state.engine_on && state.rpm<50 && !bus.ignition().stopping,"engine spin-down");
    check(bus.command(Action::StartEngine),"restart request");
    bus.step(8,{});
    check(state.engine_on && !bus.ignition().starting,"engine restart");
    std::cout<<"delay="<<power.starter_delay<<" s, air="<<power.pressure_1_bar
             <<"/"<<power.pressure_2_bar<<" bar\n";
}

void multiple_joints(const Config& c) {
    Bus bus(c);
    const auto& state=bus.state();
    const auto tails=bus.trailers();
    check(tails.size()==2 && &tails.front()==bus.trailer(),"two coupled sections");
    check(bus.set_gear(Gear::Drive) && bus.command(Action::ToggleParkingBrake),"chain gear");
    bus.step(1,{});
    for (int i=0;i<500;++i) {
        bus.step(.02f,{.9f,0,.4f});
        auto parent=state.transform();
        const auto* spec=&bus.spec();
        for (const auto& t:tails) {
            const auto rear=t.transform();
            check(length(parent.point(*spec->coupling_back)-rear.point(*t.spec.coupling_front))<.0001f,"chain pin");
            check(std::abs(t.joint_yaw)<=t.spec.max_joint_yaw+.0001f,"chain joint bounds");
            parent=rear;
            spec=&t.spec;
        }
    }
    const auto& v=bus.machine().locals;
    check(state.speed_kmh>10 && tails[1].speed>1,"two-joint drive");
    check(std::abs(v.at("articulation_1_alpha"))>1 && v.at("wheel_rotationspeed_3_l")>1,"final axle feedback");
    std::cout<<c.bus.filename()<<" km/h="<<state.speed_kmh<<" joint degrees="
             <<v.at("articulation_0_alpha")<<","<<v.at("articulation_1_alpha")<<'\n';
}

void controls(Config c) {
    c.auto_start = false;
    Bus bus(c);
    const auto& s = bus.state();
    const auto& v = bus.machine().locals;
    std::set<std::string> sounds;
    bus.set_event_sink([&](auto kind, auto name) {
        if (kind == "sound") sounds.emplace(name);
    });
    auto act = [&](Action action) {
        check(bus.command(action), "missing control trigger");
    };
    check(!s.engine_on && !bus.set_gear(Gear::Drive), "cold start state");
    act(Action::StartEngine);
    bus.step(.8f,{});
    const auto key=bus.ignition();
    check(key.starting && key.holding && key.powered && std::abs(key.starter_delay-.6f)<.001f &&
          std::abs(key.pressure_1_bar-v.at("bremse_p_tank01")/100000)<.001f &&
          std::abs(key.pressure_2_bar-v.at("bremse_p_tank02")/100000)<.001f,
          "cold pressure units and starter hold");
    bus.step(3.2f,{});
    check(s.engine_on && s.rpm > 400 && s.rpm < 800, "engine start");
    check(s.parking_brake && s.gear == Gear::Neutral, "startup interlocks");
    act(Action::HornOn);
    bus.step(.4f, {});
    act(Action::HornOff);
    check(sounds.contains("ev_hupe_an") && sounds.contains("ev_hupe_aus"), "horn events");
    act(Action::ToggleHeadlights);
    act(Action::IndicatorRight);
    bus.step(1, {});
    check(s.headlights && v.at("lights_sw_blinker") == 2, "lighting");
    act(Action::IndicatorsOff);
    act(Action::ToggleDoorFront);
    bus.step(4, {});
    check(s.door_front > 0.9f && v.at("bremse_halte") > 0, "front door interlock");
    act(Action::ToggleDoorFront);
    bus.step(5, {});
    check(s.door_front < 0.02f && v.at("bremse_halte") == 0, "front door closure");
    act(Action::DoorRequest);
    bus.step(.1f, {});
    check(s.stop_requested && sounds.contains("ev_stop"), "stop request");
    act(Action::ToggleDoorRear);
    bus.step(4, {});
    check(s.door_rear > 0.9f, "rear doors");
    act(Action::ToggleDoorRear);
    bus.step(10, {});
    check(s.door_rear < 0.02f && v.at("bremse_halte") == 0, "rear door release");
    check(s.line == "76" && s.destination == "Krankenhaus", "schedule selection");
    const auto& text = bus.machine().string_vars;
    check(text.at("matrix_nr").find(u"76") != Text::npos, "matrix line");
    check(text.at("matrix_terminus").find(u"KRANKENHAUS") != Text::npos, "matrix target");
    bus.set_stop(0);
    act(Action::NextStop);
    act(Action::NextStop);
    check(s.stop == "Nordspitze" && bus.host().next_stop == 2, "timetable progression");
    check(text.at("act_busstop") == u"Nordspitze" && v.at("ibis_busstop") == 1, "IBIS alignment");
    check(bus.set_sign("76", 107) && s.destination == "Bauernhof", "return service");
    check(!bus.set_sign("76", 99999) && s.destination == "Bauernhof", "unknown terminus");
    act(Action::StopEngine);
    bus.step(4, {});
    check(!s.engine_on && s.rpm < 1, "shutdown");
    check(bus.machine().unhandled.empty(), "unexpected unhandled D92 callback");
    std::cout << "D92 controls, sign, schedule and " << sounds.size() << " sound events passed\n";
}

void weather(const Config& cfg,bool panel) {
    Bus bus(cfg);
    const Controls stopped{.brake=1};
    bus.step(.5f,stopped);
    const auto original=bus.climate();
    check(original.heater && original.fan && original.temperature_control && original.defrost &&
          !original.aircon && original.stop_brake && original.wiper_modes==3 && original.washer,
          "MAN climate hardware");
    auto& vm=bus.machine();
    const auto& v=vm.locals;
    vm.system["mouse_x"]=3;
    vm.system["mouse_y"]=-4;
    bus.set_weather(4,.8f,1);
    bus.set_dewpoint(2);
    bus.set_wind(0,-6);
    check(bus.climate().precipitation_rate>.75f &&
          bus.climate().outside_absolute_humidity<original.absolute_humidity,"cold rain");
    check(!bus.trigger("vehicle_aircon") && bus.trigger("vehicle_heater") &&
          bus.trigger("vehicle_fan_more"),"activate heating");
    bus.step(.1f,stopped);
    check(bus.trigger("vehicle_temp_more"),"temperature adjustment");
    bus.step(2,stopped);
    const auto warm=bus.climate();
    check(warm.heater_on && warm.fan_setting>original.fan_setting &&
          warm.temperature_setting>original.temperature_setting &&
          v.at("cabinair_vrate_fanheater")>0,"fan airflow");
    if (panel) check(v.at("heater_speedmode")==1,"ventilation panel key");
    else check(v.at("cp_klimator_rpm")>10 && v.at("cp_cabinheater_rpm")>50,"both fans spun up");
    check(bus.trigger("vehicle_defrost"),"defrost on");
    bus.step(.1f,stopped);
    check(bus.climate().defrost_on && (!panel || !bus.trigger("vehicle_temp_more")) &&
          bus.trigger("vehicle_defrost"),"defrost interlock");
    bus.step(.1f,stopped);
    check(!bus.climate().defrost_on && vm.system.at("mouse_x")==3 && vm.system.at("mouse_y")==-4,
          "restore mouse input");
    check(bus.trigger("vehicle_stop_brake"),"stop switch");
    bus.step(.3f,stopped);
    check(bus.climate().stop_brake_on && bus.climate().stop_brake_active,"actual stop brake");
    check(bus.door_count()==2 && bus.door_opening(3)==0 && !bus.trigger("vehicle_door_3") &&
          bus.trigger("vehicle_door_1"),"individual door control");
    bus.step(4,stopped);
    check(bus.door_opening(1)>.85f && bus.door_opening(2)==0 &&
          bus.climate().cabin_temperature<original.cabin_temperature,"open front ventilation");
    if (!panel) check(v.at("cabinair_vrate_doorwindow")>.15f &&
                      bus.climate().absolute_humidity<original.absolute_humidity,"door humidity exchange");
    check(bus.trigger("vehicle_door_1"),"close front");
    bus.step(5,stopped);
    check(bus.climate().stop_brake_on && bus.trigger("vehicle_stop_brake") &&
          !bus.climate().stop_brake_on,"preserve driver stop switch");
    for (int i=1;i<=3;++i)
        check(bus.trigger("vehicle_wiper_more") && bus.climate().wiper_mode==i,"wiper detent up");
    float peak=0;
    for (int i=0;i<90;++i) {
        bus.step(.02f,stopped);
        peak=std::max(peak,bus.climate().wiper_position);
    }
    check(peak>.85f && !bus.trigger("vehicle_wiper_more") &&
          bus.trigger("vehicle_wiper_less") && bus.climate().wiper_mode==2 &&
          bus.trigger("vehicle_wiper_off") && bus.climate().wiper_mode==0,"blade movement");
    check(bus.trigger("vehicle_washer") && !bus.trigger("vehicle_wiper_more"),"washer interlock");
    bus.step(.68f,stopped);
    check(bus.climate().washing,"washer held for 34 ticks");
    bus.step(.02f,stopped);
    check(!bus.climate().washing,"washer released on tick 35");
    bus.step(6,stopped);
    check(bus.climate().wiper_position<.05f && vm.unhandled.empty(),"park after washing");
    std::cout<<cfg.bus.filename()<<" heating, airflow, stop brake, wipers and washer passed\n";
}

void retardation(const Config& cfg) {
    const auto speed=[&](bool retard) {
        Bus bus(cfg);
        check(bus.equipment().retarder_levels==1 && !bus.equipment().ranges &&
              !bus.equipment().kneeling,"D92 controls");
        bus.step(.1f,{0,1});
        check(bus.set_gear(Gear::Drive) && bus.command(Action::ToggleParkingBrake),"retarder D");
        bus.step(12,{1});
        bus.step(.5f,{});
        if (retard) {
            check(bus.trigger("TRIGGER:VEHICLE_RETARDER") && bus.equipment().retarder_level==1 &&
                  !bus.trigger("vehicle_retarder_more"),"enable direct retarder");
        }
        bus.step(2,{});
        if (retard) {
            check(bus.equipment().retarder_active && bus.machine().locals.at("antrieb_retardermoment")<0,
                  "direct retarder torque");
            check(bus.trigger("vehicle_retarder_less") && bus.equipment().retarder_level==0 &&
                  !bus.trigger("vehicle_retarder_less"),"release direct retarder");
        }
        return bus.state().speed_kmh;
    };
    const auto coast=speed(false), active=speed(true);
    check(active>10 && active+3<coast,"retarder deceleration");
    std::cout<<"D92 after two seconds coast="<<coast<<" retarder="<<active<<" km/h\n";
}

void kneel(const Config& cfg,bool auxiliary=false) {
    Bus bus(cfg);
    const auto& v=bus.machine().locals;
    bus.step(10,{0,1});
    const auto height=bus.equipment().suspension_right;
    check(bus.equipment().kneeling && !bus.equipment().kneeling_requested,"kneeling hardware");
    check(bus.trigger("vehicle_kneel_down") && bus.trigger("vehicle_kneel_down") &&
          bus.equipment().kneeling_requested,"idempotent kneel request");
    bus.step(4,{0,1});
    const auto low=bus.equipment().suspension_right;
    check(low+.03f<height && bus.state().roll<0,"right suspension did not lower");
    if (auxiliary) check(v.at("vdv_kneeling_man")==1 && v.at("door_20h_sw")==1 &&
                         v.at("bremse_halte")==1,"ancillary circuit");
    check(bus.trigger("vehicle_kneel_up") && !bus.equipment().kneeling_requested,"raise request");
    bus.step(4,{0,1});
    const auto recovered=bus.equipment().suspension_right;
    check(recovered>low+.03f && std::abs(recovered-height)<.012f,"suspension recovery");
    if (auxiliary) {
        check(v.at("vdv_kneeling_man")==0 && v.at("door_20h_sw")==0 &&
              v.at("bremse_halte")==0,"release ancillary brake");
        check(bus.trigger("bus_20h-switch"),"driver-owned stop brake");
        bus.step(.2f,{0,1});
        check(bus.trigger("vehicle_kneel_down"),"manual stop brake kneel");
        bus.step(.5f,{0,1});
        check(bus.trigger("vehicle_kneel_up"),"manual stop brake raise");
        bus.step(.2f,{0,1});
        check(v.at("door_20h_sw")==1,"driver stop brake ownership");
    } else {
        check(bus.set_gear(Gear::Drive) && bus.command(Action::ToggleParkingBrake),"exit kneel");
        bus.step(3,{1});
        check(bus.state().speed>.2f && !bus.trigger("vehicle_kneel_down"),"moving kneel interlock");
    }
    std::cout<<cfg.bus.filename()<<" kneeling drop="<<(height-low)*1000
             <<" recovery="<<(recovered-low)*1000<<" mm\n";
}

void selectors(const Config& cfg,int ranges,int steps) {
    Bus bus(cfg);
    bus.step(.5f,{0,1});
    check(bus.equipment().ranges==ranges && bus.equipment().retarder_levels==steps,"range hardware");
    for (int i=1;i<=ranges;++i) {
        check(bus.trigger("vehicle_range_"+std::to_string(i)) && bus.equipment().range==i &&
              bus.state().gear==Gear::Drive,"limited D");
        bus.step(.2f,{0,1});
    }
    check(!bus.trigger("vehicle_range_"+std::to_string(ranges+1)) &&
          bus.set_gear(Gear::Drive) && !bus.equipment().range && bus.state().gear==Gear::Drive,
          "restore unlimited D");
    for (int i=1;i<=steps;++i) {
        check(bus.trigger("vehicle_retarder_more") && bus.equipment().retarder_level==i,"lever up");
        bus.step(.16f,{0,1});
    }
    check(!bus.trigger("vehicle_retarder_more") && bus.trigger("vehicle_retarder") &&
          !bus.equipment().retarder_level,"lever reset");
    std::cout<<cfg.bus.filename()<<" ranges="<<ranges<<" retarder="<<steps<<'\n';
}

void run_flat(const Config& c) {
    Bus bus(c);
    const auto& s = bus.state();
    check(s.engine_on && s.elapsed == 0 && s.parking_brake, "ready state");
    check(bus.set_gear(Gear::Drive), "drive selection");
    check(bus.command(Action::ToggleParkingBrake), "parking brake release");
    bus.step(1, {});
    bus.step(20, {1});
    check(s.speed_kmh > 35 && s.speed_kmh < 85 && s.transmission_gear >= 2, "automatic shifts");
    std::cout << bus.spec().model << " at " << s.speed_kmh << " km/h in gear " << s.transmission_gear;
    check(!bus.set_gear(Gear::Reverse), "reverse interlock");
    bus.step(7, {0,1});
    check(std::abs(s.speed) < 0.02f && bus.set_gear(Gear::Reverse), "braking");
    bus.step(3.5f, {.8f});
    check(s.speed_kmh < -1, "reverse");
    std::cout << ", reverse " << s.speed_kmh << " km/h\n";
    for (const auto& [id, value] : bus.machine().locals)
        if (!std::isfinite(value)) throw std::runtime_error("nonfinite local " + id);
}

void joint(const Config& config, bool pusher) {
    Bus bus(config);
    const auto* t = bus.trailer();
    const auto& s = bus.state();
    const auto& v = bus.machine().locals;
    check(t && t->spec.axles.front().driven == pusher, "installed trailer drive assignment");
    check(bus.command(Action::ToggleDoorFront), "open front");
    bus.step(4,{});
    check(s.door_front > .9f, "articulated front door");
    check(bus.command(Action::ToggleDoorRear), "open rear");
    bus.step(3,{});
    check(s.door_rear > .9f && v.at("door_4") > .8f, "trailer door");
    check(bus.command(Action::ToggleDoorRear) && bus.command(Action::ToggleDoorFront), "close doors");
    bus.step(10,{});
    check(s.door_rear < .02f && s.door_front < .02f, "articulated door closure");
    check(bus.set_gear(Gear::Drive) && bus.command(Action::ToggleParkingBrake), "articulated gear");
    bus.step(1,{});
    bus.step(8,{.8f,0,.42f});
    const auto pin = s.transform().point(*bus.spec().coupling_back);
    const auto hitch = t->transform().point(*t->spec.coupling_front);
    check(s.speed_kmh > 15 && t->speed > 3 && length(pin-hitch) < .0001f, "coupled travel");
    check(t->joint_yaw > .1f && v.at("articulation_0_alpha") > 5, "joint yaw");
    check(v.at("wheel_rotationspeed_2_l") > v.at("wheel_rotationspeed_2_r"), "axle 2 differential");
    std::cout << t->bus.filename() << " yaw " << v.at("articulation_0_alpha") << " deg at "
              << s.speed_kmh << " km/h\n";
}

void grundorf(const Content& game, Config c) {
    auto map = TerrainMap::load(game.require("maps/Grundorf/global.cfg"));
    const auto& entry = map.spawns.at(0);
    c.position = entry.position;
    const auto f = entry.transform({0,0,1}) - entry.position;
    c.heading = std::atan2(f.x, f.z);
    c.surface = [&](float x, float z) { return map.sample(entry.tile, x, z); };
    Bus bus(c);
    const auto& s = bus.state();
    check(bus.set_gear(Gear::Drive) && bus.command(Action::ToggleParkingBrake), "drive setup");
    bus.step(1, {});
    bus.step(6, {1});
    check(s.distance > 15 && s.speed_kmh > 15 && !s.surface_missing, "terrain drive");
    check(dot(s.position - entry.position, f) > 15, "spawn direction");
    std::cout << entry.name << " travelled " << s.distance << " m at " << s.speed_kmh << " km/h\n";
    bus.step(3, {0,1});
    check(std::abs(s.speed) < .1f, "terrain stop");
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("expected an OMSI installation directory");
    const Content game(argv[1]);
    const auto d92 = configure(game, "Vehicles/MAN_SD202/MAN_D92.bus");
    controls(d92);
    for (const auto* path:{"Vehicles/DBC_Chicago_Citybus/DBC_Citybus_60LF.bus",
                           "Vehicles/London Citybus 400/C400.bus",
                           "Vehicles/London Citybus NRM/NRM.bus",
                           "Vehicles/HH109_Stadtbus_HHA/HHStadtbus_HHA.bus",
                           "Vehicles/MAN_DL05/MAN_DL05.bus",
                           "Vehicles/MAN_NL_NG_263_MVG/MAN_NG313_main.bus"})
        if (!game.find(path).empty()) cycle(configure(game,path));
    workshop(d92);
    weather(d92,false);
    weather(configure(game,"Vehicles/MAN_NL_NG/MAN_EN92_main.bus"),true);
    retardation(d92);
    selectors(configure(game,"Vehicles/MAN_SD200/MAN_SD80.bus"),2,1);
    kneel(configure(game,"Vehicles/MAN_NL_NG/MAN_EN92_main.bus"));
    grundorf(game, d92);
    return_service(d92);
    terminal(d92,true);
    terminal(configure(game,"Vehicles/MAN_SD200/MAN_SD77.bus"),false);
    terminal(configure(game,"Vehicles/MAN_NL_NG/MAN_EN92_main.bus"),true);
    constexpr auto* hh="Vehicles/HH109_Stadtbus_HHA/HHStadtbus_HHA.bus";
    if (!game.find(hh).empty()) {
        terminal(configure(game,hh),true,true);
        selectors(configure(game,hh),3,1);
    }
    for (const auto* file:{"Vehicles/HH109_Stadtbus_VHHPVG/HHStadtbus_PVG.bus",
                           "Vehicles/MS_G3Pack_LDN/G2-B5LH_DD.bus",
                           "Vehicles/YC_Masterdeck/YCV_Streetdeck.bus"})
        if (!game.find(file).empty()) service_printer(configure(game,file));
    run_flat(d92);
    run_flat(configure(game, "Vehicles/MAN_SD200/MAN_SD77.bus"));
    run_flat(configure(game, "Vehicles/MAN_NL_NG/MAN_EN92_main.bus"));
    const auto gn = configure(game,"Vehicles/MAN_NL_NG/MAN_GN92_main.bus");
    kneel(gn);
    run_flat(gn);
    joint(gn,true);
    for (const auto* path : {"Vehicles/VanHool_A120_AG280/VHAG280-1979_Main.bus",
                             "Vehicles/VanHool_A120_AG280/VHAG280-1981_Main.bus"}) {
        if (game.find(path).empty()) continue;
        const auto ag = configure(game,path);
        run_flat(ag);
        joint(ag,false);
    }
    for (const auto* path : {"Vehicles/VanHool_A3xx/VHA32598_Main.bus",
                             "Vehicles/VanHool_A3xx/VHA52501_Main.bus"})
        if (!game.find(path).empty()) multiple_joints(configure(game,path));
    const auto* iveco="Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus";
    if (!game.find(iveco).empty()) {
        manual(configure(game,iveco));
        kneel(configure(game,iveco),true);
        selectors(configure(game,iveco),2,6);
    }
    const auto* drag="Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_04_0_busId0.bus";
    if (!game.find(drag).empty()) kneel(configure(game,drag));
    const auto* automatic="Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_02_0_busId6.bus";
    if (!game.find(automatic).empty()) {
        auto cfg=configure(game,automatic);
        cfg.manual_transmission=true;
        for (const bool warm:{false,true}) {
            cfg.auto_start=warm;
            bool rejected=false;
            try {Bus unsupported(cfg);}
            catch (const std::runtime_error& e) {
                rejected=std::string_view(e.what()).find("dashboard selects an automatic")!=std::string_view::npos;
            }
            check(rejected,"automatic-only manual preset must not report first gear");
        }
    }
    for(const auto* path : {
        "Vehicles/BRT_C2-Solo/C2_2T.bus",
        "Vehicles/DBC_Chicago_Citybus/DBC_Citybus_60LF.bus",
        "Vehicles/Dennis_Eniro500/ATE_MKI_voith.bus",
        "Vehicles/Dennis_Enviro500MMC/E500MMC_E50H.bus",
        "Vehicles/HH109_Stadtbus_HHA/HHStadtbus_HHA.bus",
        "Vehicles/London Citybus Evociti/Evociti.bus",
        "Vehicles/London Citybus NRM/NRM.bus",
        "Vehicles/MAN_NL_NG_263_MVG/MAN_NG313_main.bus",
        "Vehicles/MS_G3Pack/G2-B5LH-LWB.bus",
        "Vehicles/Urbino IV E-Solaris/FL_Urbino_18_Electric_A.bus",
        "Vehicles/VanHool_A120_AG280/VHA120_60.bus",
        "Vehicles/[Numazu]Erga_Mio&Ribbon/2KG-LR&KR290JX_Allision_6AT_Suburban_II_Middle_Entrance_Ver.bus",
        "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_ADL_10.3m_Voith_London.bus",
        "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_Scania_11.4m_ZF_DualDoor.bus",
        "Vehicles/YC_Masterdeck/YCV_Streetdeck.bus"})
        if (!game.find(path).empty()) profile(configure(game,path));
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Drive test failed: " << e.what() << '\n';
    return 1;
}
