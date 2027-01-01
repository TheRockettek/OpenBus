#include "approach.hpp"
#include "platform/platform.hpp"
#include <fstream>
#include "vehicle/vehicle.hpp"
#include "vehicle/dynamics.hpp"
#include "vehicle/script_texture.hpp"
#include "vehicle/equipment.hpp"
#include "vehicle/climate.hpp"
#include "vehicle/maintenance.hpp"
#include "vehicle/terminal.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
constexpr float pi = std::numbers::pi_v<float>;

void check(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}
void near(double actual, double expected, double tolerance = 1e-4) {
    if (!(std::abs(actual - expected) <= tolerance)) {
        throw std::runtime_error("expected " + std::to_string(expected) +
                                 ", received " + std::to_string(actual));
    }
}

void player_script_cadence(Config config) {
    config.script_interval=2;
    Bus bus(config);
    const auto initial_frames=bus.machine().locals["frames"];
    const auto initial_clock=bus.machine().system.at("gettime");
    check(bus.request_entry(0),"player script request fixture");
    bus.step(.02f,{});
    near(bus.machine().locals["frames"],initial_frames);
    near(bus.machine().locals["pax_entry0_req"],1);
    near(bus.state().elapsed,.02);
    bus.step(.02f,{});
    near(bus.machine().locals["frames"],initial_frames+1);
    near(bus.machine().locals["test_entry_read"],1);
    near(bus.machine().locals["pax_entry0_req"],0);
    near(bus.machine().system.at("gettime"),initial_clock+.04);
    near(bus.machine().system.at("timegap"),.02);
    bus.step(.96f,{});
    near(bus.state().elapsed,1);
    near(bus.machine().locals["frames"],initial_frames+25);
    near(bus.machine().system.at("gettime"),initial_clock+1);
    config.script_hz=60;
    Bus fast(config);
    const auto fast_frames=fast.machine().locals["frames"];
    const auto fast_clock=fast.machine().system.at("gettime");
    const auto script_elapsed=fast.machine().locals["test_script_elapsed"];
    check(fast.request_entry(0),"60 Hz player script request fixture");
    for(int tick=1;tick<=50;++tick) {
        fast.step(.02f,{});
        near(fast.machine().locals["frames"],fast_frames+(tick*60)/50);
        near(fast.state().elapsed,tick*.02);
        near(fast.machine().locals["test_script_clock"],
             fast_clock+((tick*60)/50-1)/60.0);
        if(tick==1) near(fast.machine().locals["test_entry_read"],1);
    }
    near(fast.machine().locals["test_script_elapsed"],script_elapsed+1,.0005);
    near(fast.machine().system.at("gettime"),fast_clock+1);
    near(fast.machine().system.at("timegap"),.02);
}
template<class T> void rejects(T f) {
    try { f(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("invalid input accepted");
}
void drive(Bus& bus) {
    check(bus.set_gear(Gear::Drive), "could not select drive");
    check(bus.command(Action::ToggleParkingBrake), "parking brake release failed");
}

void ignition(const Config& c) {
    Bus bus(c);
    auto& values=bus.machine().locals;
    auto key=bus.ignition();
    check(!key.starting && !key.stopping && !key.powered && key.pressure_1_bar==-1 &&
          key.pressure_2_bar==-1,"missing pressure and ignition data");
    values["elec_busbar_main"]=.98f;
    values["bremse_p_tank01"]=625000;
    values["vorratsdruck_kreis1"]=1;
    values["vorratsdruck_kreis2"]=8.3f;
    key=bus.ignition();
    check(key.powered,"powered circuit");
    near(key.pressure_1_bar,6.25);
    near(key.pressure_2_bar,8.3);
    values["bremse_p_tank02"]=std::numeric_limits<float>::infinity();
    near(bus.ignition().pressure_2_bar,8.3);
    check(bus.command(Action::StopEngine) && !bus.command(Action::StopEngine) &&
          !bus.set_gear(Gear::Drive),"shutdown interlock");
    bus.step(1.9f,{});
    near(bus.state().elapsed,1.9,1e-9);
    check(bus.ignition().stopping && bus.state().engine_on,"short hold would cancel pending stop");
    bus.step(.2f,{});
    near(bus.state().elapsed,2.1,1e-9);
    check(!bus.ignition().stopping && !bus.state().engine_on &&
          !values.contains("cancelled_shutdown"),"countdown stops before button release");
    check(bus.command(Action::StartEngine) && !bus.command(Action::StartEngine),"start interlock");
    bus.step(.4f,{});
    key=bus.ignition();
    check(key.starting && !key.holding && !bus.state().engine_on,"key preparation");
    near(key.elapsed,.4);
    near(key.starter_delay,.4);
    check(bus.command(Action::StopEngine) && !bus.ignition().starting &&
          !values.contains("test_starter"),"cancel before starter edge");
    check(bus.command(Action::StartEngine),"key after cancellation");
    bus.step(.7f,{});
    key=bus.ignition();
    check(key.starting && key.holding && bus.state().engine_on &&
          values.at("test_starter")==1 && !bus.set_gear(Gear::Drive),"starter held");
    near(key.starter_delay,.6);
    near(key.elapsed,.7);
    bus.step(2.7f,{});
    key=bus.ignition();
    check(!key.starting && !key.holding && values.at("test_starter")==0,"starter released");
    near(key.elapsed,0);
    near(key.starter_delay,.6);
}

void specification(const Config& config) {
    const auto s = Spec::load(config.bus);
    check(s.model == "Bench coach", "friendly name");
    check(s.odometer_year==1984 && s.odometer_per_year==50000,"vehicle mileage parameters");
    const auto linked=Spec::load(config.bus.parent_path()/"chain.bus");
    check(linked.odometer_year==1980 && linked.odometer_per_year==60000,"default mileage parameters");
    near(s.mass_kg, 5000);
    near(s.size.y, 3);
    near(s.centre.z, -0.5);
    near(s.inertia.z, 9000);
    near(s.inertia.y, 30000);
    near(s.axles.at(0).track, 1.8);
    near(s.axles.at(1).stiffness, 100000);
    near(s.axles.at(1).max_force, 35000);
    check(!s.axles.at(0).driven && s.axles.at(1).driven, "wrong driven axle");
    const auto& c = s.driver_cameras.at(s.default_camera);
    near(c.position.y, 1.6);
    near(c.position.z, 2.8);
    near(c.yaw, pi/2);
    near(c.pitch, -pi/12);
    near(c.fov, 55);
    near(s.mirrors.at(0).distance, 0.2);
    rejects([&]{ Spec::load(config.bus.parent_path() / "test.osc"); });
}

void equipment() {
    Program program;
    program.add_script(R"(
{trigger:cp_kneel_down_toggle}
1 (S.L.cp_kneel_down_mode)
{end}
{trigger:cp_kneel_up_toggle}
0 (S.L.cp_kneel_down_mode)
{end}
{trigger:bus_20h-switch}
(M.L.trg_bus_20h-switch)
{end}
{macro:trg_bus_20h-switch}
(L.L.door_20h_sw) ! (S.L.door_20h_sw)
{end}
{macro:bremse_frame}
(L.L.vdv_kneeling_man) (L.L.bremse_p_tank04)
8 (S.L.vorratsdruck_kreis1) 9 (S.L.vorratsdruck_kreis2)
{end}
{trigger:cp_retarder_direkt_toggle}
(L.L.cp_retarder_sw_direkt) ! (S.L.cp_retarder_sw_direkt)
{end}
{trigger:ticketprinter_button_enter}
1 (S.L.submitted)
{end}
{trigger:ticketprinter_button_ticket_0}
0 (S.L.product)
{end}
{trigger:ticketprinter_button_ticket_11}
11 (S.L.product)
{end}
)","probe");
    Machine vm;
    State s;
    s.engine_on=true;
    auto& v=vm.locals;
    v["bremse_p_tank01"]=800000;
    v["bremse_p_tank02"]=900000;
    v["elec_busbar_main"]=1;
    detail::EquipmentController strict(program,vm,s,ScriptPolicy::Strict);
    s.speed=.21f;
    check(!strict.command("kneel_down") && !strict.snapshot().kneeling_requested,"kneeling inhibited above walking threshold");
    s.speed=0;
    check(!strict.uses_auxiliary() && strict.command("kneel_down") &&
          !v.contains("vdv_kneeling_man") && !v.contains("bremse_p_tank04") &&
          strict.command("kneel_up"),"strict script must retain unassigned inputs");
    detail::EquipmentController controls(program,vm,s,ScriptPolicy::Installed);
    v["bremse_p_tank01"]=550000;
    check(controls.uses_auxiliary() && !controls.command("kneel_down") &&
          !v.contains("door_20h_sw"),"low auxiliary pressure");
    v["bremse_p_tank01"]=800000;
    check(controls.command("kneel_down") && controls.snapshot().kneeling_requested &&
          v.at("vdv_kneeling_man")==1 && v.at("bremse_p_tank04")==800000 &&
          v.at("door_20h_sw")==1,"auxiliary inputs");
    v["kneeling_locked"]=1;
    check(controls.command("kneel_up") && !controls.snapshot().kneeling_requested &&
          !controls.command("kneel_down"),"deferred kneeling release");
    for (int i=0;i<49;++i) controls.after_frame();
    check(v.at("door_20h_sw")==1,"premature stop brake release");
    controls.after_frame();
    check(v.at("door_20h_sw")==0 && v.at("cp_kneel_down_mode")==0 &&
          v.at("vdv_kneeling_man")==0,"bounded release at power loss");
    check(controls.command("retarder") && !controls.snapshot().retarder_active &&
          controls.snapshot().retarder_level==1,"lever alone does not imply deceleration");
    v["antrieb_retardermoment"]=-500;
    check(controls.snapshot().retarder_active && controls.command("retarder_less"),
          "measured retarder torque");
    program.add_script("{trigger:vdv_input}\n1 (S.L.vdv_kneeling_man)\n{end}\n","new button");
    detail::EquipmentController corrected(program,vm,s,ScriptPolicy::Installed);
    check(!corrected.uses_auxiliary(),"replaced button writer");
    VehicleHost host;
    detail::TerminalController panel(program,vm,host,s);
    check(panel.snapshot().fare_mask==0x801 && panel.button("fare_1").empty() &&
          !panel.button("fare_11").empty(),"sparse fare slots");
}

void odometer(Config config) {
    auto reading=[](const Bus& bus) {
        const auto& v=bus.machine().locals;
        return v.at("kmcounter_km")+v.at("kmcounter_m")/1000.;
    };
    // Fleet 3899, seed 1 draws 84 and 50. June 1 is day 153 in 1992.
    Bus fresh(config);
    near(reading(fresh),16.4+(8+153./365.)*50000);
    near(fresh.state().distance,0);
    config.instruments.odometer_km=152207.999;
    Bus imported(config);
    near(reading(imported),152207.999);
    check(fresh.machine().seed==imported.machine().seed,"odometer changed the script RNG");
    drive(imported);
    imported.step(2,{1});
    const auto& v=imported.machine().locals;
    near(imported.state().distance,2.2);
    near(v.at("kmcounter_km"),152207);
    near(v.at("kmcounter_m"),1001.2,.001);
    imported.teleport({1250,0,0},0);
    near(reading(imported),152208.0012);
    near(imported.state().distance,2.2);
    config.instruments.odometer_km.reset();
    config.number="3120"; // 65, 82
    near(reading(Bus(config)),14.5+(8+153./365.)*50000*1.128);
    config.date=std::chrono::year{1982}/std::chrono::December/31;
    near(reading(Bus(config)),14.5);
    config.instruments.odometer_km=-1;
    rejects([&]{ Bus invalid(config); });
    config.instruments.odometer_km=std::numeric_limits<double>::quiet_NaN();
    rejects([&]{ Bus invalid(config); });
    config.instruments={};
    config.instruments.rain=CabInstruments::Glass{1,.5f,-.01f};
    rejects([&]{ Bus invalid(config); });
    config.instruments.rain=CabInstruments::Glass{1,.5f,0};
    config.instruments.parking_lights=config.instruments.battery_only=true;
    config.instruments.ibis_target_only=231;
    Config independent=config;
    independent.instruments={};
    Bus unsupported(config),control(independent);
    check(unsupported.machine().locals==control.machine().locals &&
          unsupported.state().engine_on,"incompatible dashboard adopted imported readings");
}

void instruments(Config config) {
    config.bus=config.bus.parent_path()/"instruments.bus";
    auto& saved=config.instruments;
    saved.battery_only=saved.parking_lights=true;
    saved.rain=CabInstruments::Glass{.8f,.6f,.4f};
    saved.fuel_litres=111;
    Bus bus(config);
    const auto& v=bus.machine().locals;
    check(!bus.state().engine_on && bus.ignition().powered && !bus.ignition().starting &&
          bus.state().parking_brake && !bus.state().headlights,"saved key position");
    near(bus.state().elapsed,0);
    near(v.at("lights_stand"),.4);
    near(v.at("cockpit_light_masterfailure"),.8);
    near(v.at("cockpit_light_batterie"),.8);
    near(bus.maintenance().litres,111);
    near(v.at("rain_window_front_wetness"),.8);
    near(v.at("rain_window_norm_wetness"),.6);
    near(v.at("rain_window_wiped_wetness"),.4);
    bus.step(.02f,{});
    near(v.at("rain_window_front_wetness"),.7);
    near(v.at("rain_window_norm_wetness"),.4);
    near(v.at("rain_window_wiped_wetness"),.1);
    auto& depot=bus.host().depot.emplace();
    depot.termini.push_back({7,u"Park",false,{}});
    depot.routes.push_back({305,u"Morning",7,u"3",{u"Market",u"Park"}});
    check(bus.set_sign("3",7,true) && bus.state().line=="3" && bus.state().destination=="Park",
          "advertised line independent of IBIS route");
    near(v.at("ibis_terminuscode"),7);
    near(v.at("ibis_routeindex"),-1);
    near(v.at("display_number"),0);
    check(bus.set_sign("3",7),"manual IBIS sign selection");
    near(v.at("ibis_routeindex"),0);
    near(v.at("ibis_route"),5);
    near(v.at("display_number"),3);
    depot.routes.push_back({81601,u"Circular",7,u"XXX",{u"Market",u"Park"}});
    check(bus.set_sign("8P",7),"encoded alphanumeric HOF route");
    near(v.at("ibis_liniekurs"),8);
    near(v.at("ibis_linie_suffix"),16);
    near(v.at("ibis_linie_complex"),816);
    near(v.at("ibis_route"),1);
    near(v.at("ibis_routeindex"),1);
    depot.termini.push_back({8,u"Return",false,{}});
    check(bus.set_sign("8P",8),"alphanumeric line without a return HOF route");
    near(v.at("ibis_linie_complex"),816);
    near(v.at("ibis_terminuscode"),8);
    near(v.at("ibis_routeindex"),-1);
    check(bus.command(Action::StartEngine),"parked starter");
    bus.step(4,{});
    check(bus.state().engine_on && !bus.ignition().starting,"start from battery power");
    near(v.at("cockpit_light_masterfailure"),0);
    near(v.at("cockpit_light_batterie"),0);
    near(v.at("lights_stand"),.4);
    saved.fuel_litres=201;
    near(Bus(config).maintenance().litres,45); // out of range for this model
    config.auto_start=false;
    Bus cold(config);
    check(!cold.ignition().powered && !cold.state().engine_on,"cold start wins over saved key");
    config.auto_start=true;
    saved={};
    Bus fresh(config);
    check(fresh.ignition().powered && fresh.state().engine_on,"default startup still starts engine");
    near(fresh.machine().locals.at("lights_stand"),0);
}

void rotary_headlights(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-rotary-lights-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    {
        std::ofstream script(root/"test.osc",std::ios::app);
        script<<R"(
{trigger:kw_scheinwerfer_toggle}
(L.L.mmc_dashlightswitch_rot_mode) 1 + 2 min (S.L.mmc_dashlightswitch_rot_mode)
{end}
{trigger:kw_standlicht_toggle}
(L.L.mmc_dashlightswitch_rot_mode) 1 - 0 max (S.L.mmc_dashlightswitch_rot_mode)
{end}
)";
    }
    config.bus=root/"test.bus";
    Bus bus(config);
    check(bus.command(Action::ToggleHeadlights) &&
          bus.machine().locals.at("mmc_dashlightswitch_rot_mode")==2,
          "rotary headlight command reaches dipped-beam detent");
    check(bus.command(Action::ToggleHeadlights) &&
          bus.machine().locals.at("mmc_dashlightswitch_rot_mode")==0,
          "rotary headlight command returns through parking-light detent");
}

void door_interlock(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-door-interlock-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    {
        std::ofstream script(root/"test.osc",std::ios::app);
        script<<"\n{trigger:bus_doorfront0}\n(L.L.test_door_presses) 1 + (S.L.test_door_presses)\n{end}\n";
        check(bool(script),"write door fixture");
    }
    config.bus=root/"test.bus";
    Bus bus(config);
    auto& vars=bus.machine().locals;
    vars["elec_busbar_main"]=1;
    check(bus.command(Action::ToggleDoorFront) && vars.at("test_door_presses")==1,
          "stationary powered door receives its script pulse");
    drive(bus);
    bus.step(1,{1});
    check(bus.state().speed>.35f && bus.state().speed<35.f,"moving door fixture speed");
    check(!bus.command(Action::ToggleDoorFront) && vars.at("test_door_presses")==1,
          "moving vehicle cannot pulse the door");
}
void automatic_rear_closure(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-rear-timer-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    {
        std::ofstream script(root/"test.osc",std::ios::app);
        script << R"(
{trigger:bus_dooraft}
1 (S.L.bremse_halte_sw)
{end}
{trigger:cp_schalter_kinderwagen}
(L.L.test_rear_holds) 1 + (S.L.test_rear_holds)
{end}
{trigger:door_haltewunsch}
{end}
)";
    }
    config.bus=root/"test.bus";
    Bus bus(config);
    check(!bus.rear_requires_parking(),"ordinary automatic rear door has no parking interlock");
    auto& vars=bus.machine().locals;
    vars["elec_busbar_main"]=1;
    vars["door_2"]=.5f;
    bus.step(.02f,{});
    check(bus.state().door_rear>.05f && bus.command(Action::ToggleDoorRear),
          "automatic door is finishing its closure");
    check(!vars.contains("test_rear_holds"),"closure must not re-latch rear hold");
    vars["door_2"]=0;
    bus.step(.02f,{});
    check(bus.command(Action::ToggleDoorRear) && vars.at("test_rear_holds")==1,
          "fully closed rear door permits a new opening request");
}

void rear_parking_interlock(Config config, bool auxiliary=true) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-rear-parking-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    {
        std::ofstream script(root/"test.osc",std::ios::app);
        script << R"(
{trigger:bus_dooraft}
(L.L.door_2) !
{if} (M.L.trg_bus_dooraft) {else} (M.L.trg_bus_dooraftclose) {endif}
{end}
{macro:trg_bus_dooraft}
(L.L.bremse_feststell_sw) 1 = )";
        if (auxiliary) script<<"(L.L.bremse_small_handbrake_on) ||";
        script<<R"(
{if} 1 (S.L.door_2) {endif}
{end}
{macro:trg_bus_dooraftclose}
(L.L.bremse_feststell_sw) 1 = (L.L.bremse_small_handbrake_on) ||
{if} 0 (S.L.door_2) {endif}
{end}
)";
    }
    config.bus=root/"test.bus";
    Bus bus(config);
    check(bus.rear_requires_parking() && !bus.front_requires_parking(),
          "rear-only parking interlock recognized from authored controls");
    auto& vars=bus.machine().locals;
    vars["elec_busbar_main"]=1;
    vars["bremse_feststell_sw"]=0;
    bus.command(Action::ToggleDoorRear);
    bus.step(.02f,{});
    check(bus.state().door_rear<.05f,"rear opening interlocked");
    vars["bremse_feststell_sw"]=1;
    check(bus.command(Action::ToggleDoorRear),"secured rear door request");
    bus.step(.02f,{});
    check(bus.state().door_rear>.95f,"secured rear door opens");
    check(bus.command(Action::ToggleDoorRear),"secured rear door close request");
    bus.step(.02f,{});
    check(bus.state().door_rear<.05f,"secured rear door closes");
}

void timed_door_control(Config config, bool dual=false) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-timed-doors-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    auto source=read_text(config.bus.parent_path()/"test.osc");
    source.insert(source.find("{frame}")+7,"\n(M.L.door_frame)");
    std::ofstream(root/"test.osc")<<source<<R"(
{trigger:bus_doorfront0}
)"<<(dual?"(L.L.door_0) {if} 1 (S.L.StartDoorCloseTimer) {else} 1 (S.L.StartDoorOpenTimer) {endif}\n":"1 (S.L.StartDoorOpenTimer)\n")<<R"({end}
{trigger:bus_doorfront0_off}
(L.L.DoorOpenTimer) 0.3 < {if} 0 (S.L.StartDoorOpenTimer) {endif}
{end}
{trigger:bus_doorfront1}
)"<<(dual?"(L.L.door_2) {if} 0 (S.L.door_2) {else} 1 (S.L.StartMidDoorOpenTimer) {endif}\n":"1 (S.L.StartDoorCloseTimer)\n")<<R"({end}
{trigger:bus_doorfront1_off}
(L.L.DoorCloseTimer) 1 < {if} 0 (S.L.StartDoorCloseTimer) {endif}
{end}
{macro:door_frame}
(L.L.StartDoorOpenTimer)
{if}
  (L.L.DoorOpenTimer) (L.S.Timegap) + (S.L.DoorOpenTimer) 0.3 >=
  {if} 1 (S.L.door_0) 0 (S.L.StartDoorOpenTimer) {endif}
{endif}
(L.L.StartDoorCloseTimer)
{if}
  (L.L.DoorCloseTimer) (L.S.Timegap) + (S.L.DoorCloseTimer) 1 >=
  {if} 0 (S.L.door_0) (S.L.StartDoorCloseTimer) {endif}
{endif}
)"<<(dual?"(L.L.StartMidDoorOpenTimer) (L.L.bremse_feststell) && {if} 1 (S.L.door_2) 0 (S.L.StartMidDoorOpenTimer) {endif}\n":"")<<R"(
{end}
)";
    config.bus=root/"test.bus";
    for (const auto hz:{25u,50u,60u}) {
        config.script_hz=hz;
        Bus bus(config);
        bus.machine().locals["elec_busbar_main"]=1;
        check(bus.door_count()==(dual?2u:1u) && bus.command(Action::ToggleDoorFront),"timed front door opening control");
        bus.step(.5f,{});
        check(bus.state().door_front>.95f,"opening timer survives button release");
        check(bus.command(Action::ToggleDoorFront),"timed single door closing control");
        bus.step(1.4f,{});
        check(bus.state().door_front<.05f,"closing timer survives button release");
        if (dual) {
            check(bus.rear_requires_parking(),"timed middle door requires handbrake");
            check(bus.command(Action::ToggleDoorRear),"timed middle door control");
            bus.step(.5f,{});
            check(bus.state().door_rear>.95f && bus.state().door_front<.05f,"middle door opens independently");
        }
    }
}

void direct_stop_brake_door(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-direct-stop-door-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    std::ofstream(root/"test.bus",std::ios::app)<<"\n[constfile]\n1\ndoor.txt\n";
    std::ofstream(root/"door.txt")<<"[const]\ndoor_needs_stopbrake\n1\n";
    auto source=read_text(config.bus.parent_path()/"test.osc");
    source.insert(source.find("{frame}")+7,"\n(L.L.bremse_halte_sw) (S.L.bremse_halte)");
    std::ofstream(root/"test.osc")<<source<<R"(
{trigger:bus_doorfront0}
(L.L.bremse_halte_sw) (L.L.bremse_halte) (C.L.door_needs_stopbrake) && ||
{if} (L.L.door_0) ! (S.L.door_0) (S.L.doortarget_0) {endif}
{end}
{trigger:bus_doorfront1}
(M.L.trg_bus_doorback23)
{end}
{macro:trg_bus_doorback23}
(L.L.door_2) ! (S.L.door_2) (S.L.doortarget_23)
{end}
{trigger:bus_dooraft}
(M.L.trg_bus_dooraft)
{end}
{macro:trg_bus_dooraft}
(L.L.bremse_halte_sw) ! (S.L.bremse_halte_sw)
{end}
)";
    config.bus=root/"test.bus";
    Bus bus(config);
    bus.machine().locals["elec_busbar_main"]=1;
    check(bus.command(Action::ToggleDoorFront),"direct front control secures stop brake");
    bus.step(.5f,{});
    check(bus.state().door_front>.95f && bus.state().door_rear<.05f,
          "deferred front command opens only front door");
    check(bus.command(Action::ToggleDoorFront),"direct front door closure");
    bus.step(1,{});
    check(bus.state().door_front<.05f && bus.machine().locals.at("bremse_halte_sw")==0,
          "direct front closure releases automatically engaged stop brake");
}

void frame_door_parking(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-frame-door-parking-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    auto source=read_text(config.bus.parent_path()/"test.osc");
    source.insert(source.find("{frame}")+7,"\n(M.L.door_frame)");
    std::ofstream(root/"test.osc")<<source<<R"(
{macro:door_frame}
(L.L.bremse_feststell_sw) (S.L.safe_door_opening)
(L.L.bremse_feststell) (S.L.door_canopenmidrear)
{end}
{trigger:bus_doorfront0}
(L.L.safe_door_opening)
{if} (L.L.door_0) ! (S.L.door_0) {endif}
{end}
{trigger:bus_doorfront1}
(L.L.door_canopenmidrear)
{if} (M.L.trg_bus_doorback23) {endif}
{end}
{macro:trg_bus_doorback23}
(L.L.door_2) ! (S.L.door_2)
{end}
)";
    config.bus=root/"test.bus";
    Bus bus(config);
    check(bus.front_requires_parking() && bus.rear_requires_parking(),
          "frame-derived front and rear permissions require parking brake");
    auto& vars=bus.machine().locals;
    vars["elec_busbar_main"]=1;
    vars["bremse_feststell"]=vars["bremse_feststell_sw"]=1;
    bus.step(.02f,{});
    check(bus.command(Action::ToggleDoorFront) && bus.command(Action::ToggleDoorRear),
          "authored frame permissions allow both controls");
    bus.step(.02f,{});
    check(bus.state().door_front>.95f && bus.state().door_rear>.95f,
          "both frame-gated doors open");
}

void all_door_warning(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-door-warning-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    std::ofstream(root/"test.osc",std::ios::app)<<R"(
{trigger:bus_doorfront1}
(M.L.trg_bus_doorfront0open)
{end}
{macro:trg_bus_doorfront0open}
1 (S.L.door_0)
{end}
{trigger:bus_doorallopen}
1 (S.L.door_0) (S.L.door_2)
{end}
{trigger:bell}
1 (S.L.door_bell)
{end}
{trigger:bus_doorallclose}
(M.L.trg_bus_doorallclose)
{end}
{macro:trg_bus_doorallclose}
(L.L.door_bell)
{if} 0 (S.L.door_0) (S.L.door_2) (S.L.door_bell) {endif}
{end}
)";
    config.bus=root/"test.bus";
    Bus bus(config);
    bus.machine().locals["elec_busbar_main"]=1;
    check(bus.command(Action::ToggleDoorFront),"dedicated front open button");
    bus.step(.02f,{});
    check(bus.state().door_front>.95f && bus.state().door_rear<.05f,"front opens alone");
    check(bus.command(Action::ToggleDoorRear),"all-door open button");
    bus.step(.02f,{});
    check(bus.state().door_rear>.95f,"rear opens");
    check(bus.command(Action::ToggleDoorFront),"closure warning button");
    bus.step(.02f,{});
    check(bus.state().door_front>.95f && bus.machine().locals.at("door_bell")==1,"warning before closing");
    check(bus.command(Action::ToggleDoorFront),"all-door close button");
    bus.step(.02f,{});
    check(bus.state().door_front<.05f && bus.state().door_rear<.05f,"warned doors close");
}

void rear_release_interlock(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-rear-release-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    std::ofstream(root/"test.osc",std::ios::app)<<R"(
{trigger:bus_doorfront1}
(L.L.door_20h_sw) {if} (L.L.door_2) ! (S.L.door_2) {endif}
{end}
{trigger:bus_dooraft}
(L.L.door_20h_sw) {if} (M.L.trg_bus_dooraft45) {endif}
{end}
{macro:trg_bus_dooraft45}
(L.L.door_2) ! (S.L.door_2) (S.L.doortarget_45)
{end}
{trigger:bus_20h-switch}
(M.L.trg_bus_20h-switch)
{end}
{macro:trg_bus_20h-switch}
(L.L.door_20h_sw) ! (S.L.door_20h_sw)
{end}
)";
    config.bus=root/"test.bus";
    Bus bus(config);
    auto& vars=bus.machine().locals;
    vars["elec_busbar_main"]=1;
    check(bus.command(Action::ToggleDoorRear),"rear command enables release switch");
    bus.step(.02f,{});
    check(bus.state().door_rear>.95f && vars.at("door_20h_sw")==1,"rear release permits opening");
    check(bus.command(Action::ToggleDoorRear),"rear close command");
    bus.step(.1f,{});
    check(bus.state().door_rear<.05f && vars.at("door_20h_sw")==0,"automatic release disabled after closure");
}

void sign_controller(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-sign-controller-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    {
        std::ofstream script(root/"test.osc",std::ios::app);
        script << R"(
{macro:signController_init}
{end}
{macro:powerblind_frame}
{end}
{macro:powerblind_settarget}
(L.L.ai_target_index) (S.L.test_blind_target)
{end}
{trigger:ai_scheduled_settarget}
(M.L.powerblind_settarget)
{end}
)";
    }
    config.bus=root/"test.bus";
    config.auto_start=false;
    Bus bus(config);
    auto& depot=bus.host().depot.emplace();
    depot.termini.push_back({7,u"Park",false,{}});
    depot.termini.push_back({8,u"Town",false,{}});
    depot.routes.push_back({201,u"Park",7,u"2",{}});
    depot.routes.push_back({202,u"Town",8,u"2",{}});
    auto& vars=bus.machine().locals;
    near(vars.at("powerblind_signcontroller_input"),-1);
    check(bus.set_sign("3",8),"select ICU400 display independent of HOF index");
    near(vars.at("_signcontroller_routeindex"),2);
    near(vars.at("_signcontroller_destinationindex"),2);
    near(vars.at("test_blind_target"),1);
    near(vars.at("_signcontroller_sentdatatosign"),1);
    near(vars.at("powerblind_signcontroller_input"),-1);
}

void scheduled_matrix(Config config) {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-scheduled-matrix-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::copy_file(config.bus,root/"test.bus");
    fs::copy_file(config.bus.parent_path()/"test.osc",root/"test.osc");
    {
        std::ofstream script(root/"test.osc",std::ios::app);
        script << R"(
{macro:matrix_setsteckschild}
(L.L.ai_target_index) (S.L.test_board_target)
{end}
{trigger:ai_scheduled_settarget}
1 (S.L.elec_busbar_main_sw)
1 (S.L.elec_v_battery)
(M.L.matrix_setsteckschild)
{end}
)";
    }
    auto schedule=std::make_shared<Schedule>();
    schedule->line=u"1";
    schedule->target=u"Town";
    schedule->stops={{u"Park",0,0,0},{u"Town",100,20,20}};
    config.bus=root/"test.bus";
    config.prepared_schedule=schedule;
    Bus bus(config);
    auto& depot=bus.host().depot.emplace();
    depot.termini={{7,u"Park",false,{}},{8,u"Town",false,{}}};
    auto& vars=bus.machine().locals;
    vars["elec_busbar_main_sw"]=0;
    vars["elec_v_battery"]=24;
    bus.set_service(u"1",u"Town",u"Day");
    near(vars.at("test_board_target"),1);
    near(vars.at("elec_busbar_main_sw"),0);
    near(vars.at("elec_v_battery"),24);
}

void forces(Config config) {
    config.instruments.odometer_km=0;
    Bus a(config);
    check(!a.trailer(), "unexpected coupled vehicle");
    const auto hardware=a.equipment();
    check(!hardware.kneeling && !hardware.retarder && !hardware.ranges &&
          !hardware.retarder_level && !hardware.retarder_levels && !hardware.range &&
          !a.terminal().fare_mask,"unfitted hardware");
    near(hardware.suspension_left,a.machine().locals.at("axle_suspension_0_l"));
    near(hardware.suspension_right,a.machine().locals.at("axle_suspension_0_r"));
    for (auto key:{"vehicle_kneel_down","vehicle_kneel_up","vehicle_retarder","vehicle_retarder_more",
                   "vehicle_retarder_less","vehicle_range_0","vehicle_range_1","vehicle_range_4",
                   "vehicle_range_11","vehicle_unknown"})
        check(!a.trigger(key),"unfitted trigger");
    near(a.state().position.y, -5000*9.81/400000);
    check(a.state().parking_brake && a.set_gear(Gear::Drive), "startup");
    a.step(1, {1});
    near(a.state().distance, 0);
    near(a.state().brake_force, 20000);
    check(a.command(Action::ToggleParkingBrake), "release");
    a.step(2, {1});
    const auto& s = a.state();
    const auto& v = a.machine().locals;
    near(s.drive_force, 6000);
    near(s.acceleration, 1.1);
    near(s.speed, 2.2);
    near(s.position.z, 2.2);
    near(s.speed_kmh, 7.92);
    near(v.at("n_wheel"), 2.2*60/pi);
    near(v.at("wheel_rotationspeed_0_l"), v.at("wheel_rotationspeed_1_l"));
    near(v.at("kmcounter_m"), 2.2);
    check(!a.set_gear(Gear::Reverse), "reversed while moving forward");
    a.step(1, {0,1});
    near(s.speed, 0);
    check(a.set_gear(Gear::Reverse), "reverse");
    const double distance = s.distance;
    a.step(2, {1});
    near(s.drive_force, -3000);
    near(s.speed, -1);
    near(s.distance - distance, 1);
    near(v.at("kmcounter_m"),distance+1);
    check(!a.set_gear(Gear::Drive), "drive while moving backwards");
    a.step(1, {0,1});
    near(s.speed, 0);
    a.set_passengers(20);
    check(a.set_gear(Gear::Drive), "drive after stopping");
    a.step(1, {1});
    near(s.speed, 5500.0/6500);
    near(v.at("humans_count"), 20);
    rejects([&]{ a.set_passengers(1001); });
}

void articulated_chain(Config config) {
    config.bus=config.bus.parent_path()/"chain.bus";
    Bus bus(config);
    drive(bus);
    const auto& state=bus.state();
    const auto tails=bus.trailers();
    check(tails.size()==2 && &tails[0]==bus.trailer(),"two-joint exposure");
    const auto patches=bus.wheel_contacts();
    check(patches.size()==2*(bus.spec().axles.size()+tails.size()) &&
          patches.back().section==2 && patches.back().right &&
          patches[patches.size()-3].section==1,"trailer contact order");
    auto aligned=[&] {
        auto pose=state.transform();
        auto spec=&bus.spec();
        for(const auto& t:tails) {
            near(length(pose.point(*spec->coupling_back)-t.transform().point(*t.spec.coupling_front)),0,.00005);
            check(std::abs(t.joint_yaw)<=t.spec.max_joint_yaw+1e-5f,"joint yaw constraint");
            check(t.coupling.valid,"chain observer missing");
            near(length(pose.vector(t.coupling.parent)-t.coupling.world),0,.02);
            pose=t.transform();
            spec=&t.spec;
        }
    };
    aligned();
    bus.set_passengers(10);
    bus.step(5,{1,0,.4f});
    aligned();
    check(tails.back().speed>0 && bus.machine().locals.at("wheel_rotationspeed_3_l")>0,"last driven axle");
    near(bus.machine().locals.at("articulation_1_alpha"),tails.back().joint_yaw*180/pi);
    bus.teleport({},0);
    bus.step(2,{1});
    const auto before=state.position;
    const auto rear=tails.back().position;
    bus.set_surface([&](float,float z)->std::optional<Surface>{
        return z<rear.z+.01f ? std::nullopt : std::optional<Surface>{{0,{0,1,0}}};
    });
    bus.step(.02f,{1,0,.4f});
    check(state.surface_missing && state.speed==0 && tails.back().speed==0,"last axle missing");
    check(!tails[0].coupling.valid && !tails[1].coupling.valid,"stale pin loads");
    near(length(state.position-before),0);
    near(length(tails.back().position-rear),0);
    bus.set_surface({});
    bus.step(1,{1});
    std::size_t swept=0;
    bus.set_collision_query([&](auto,auto,auto,auto,bool coupled,float) -> std::optional<Contact>{
        const auto index=swept++;
        check(coupled==(index>0),"coupled sweep flag");
        return Contact{.9f-static_cast<float>(index)*.3f,{0,0,-1},{},{},static_cast<std::uint32_t>(index)};
    });
    bus.step(.02f,{1});
    check(swept==3 && state.contact && state.contact_section==2 && state.contact->id==2,"third body impact");
    near(state.speed,0);
    aligned();
    bus.set_collision_query({});
    check(bus.set_gear(Gear::Reverse),"chain reverse");
    bus.step(2,{1,0,.3f});
    check(tails.back().speed<0,"reverse trailing body");
    aligned();
}

void articulation(Config config) {
    config.bus = config.bus.parent_path() / "joint.bus";
    Bus bus(config);
    const auto* t = bus.trailer();
    const auto& s = bus.state();
    const auto& v = bus.machine().locals;
    check(t && t->bus.filename() == "tail.bus", "case-insensitive link");
    check(t->spec.script_shared && t->spec.joint_type == 1 && t->spec.axles[0].driven, "trailer spec");
    auto coupled = [&] {
        const auto anchor = s.transform().point(*bus.spec().coupling_back);
        const auto hitch = t->transform().point(*t->spec.coupling_front);
        near(length(anchor-hitch), 0, 0.00002);
        near(std::remainder(s.heading-t->heading,2*pi),t->joint_yaw);
        near(v.at("articulation_0_alpha"),t->joint_yaw*180/pi);
        near(v.at("articulation_0_beta"),t->joint_pitch*180/pi);
        check(std::abs(t->joint_yaw) <= t->spec.max_joint_yaw+1e-5f, "yaw stop");
        check(t->joint_pitch <= t->spec.max_joint_pitch && t->joint_pitch >= t->spec.min_joint_pitch, "pitch stop");
    };
    coupled();
    near(v.at("axle_suspension_2_l"),-2250*9.81/200000);
    check(t->coupling.valid,"initial pin load");
    near(t->coupling.world.y,-750*9.81,.02);
    near(t->coupling.world.z,0);
    near(t->coupling.tyre_effort,0);
    drive(bus);
    bus.step(2, {1});
    near(s.speed, 2.0*(6000-500-100)/8000);
    near(t->coupling.wheel_torque,3000);
    near(t->coupling.tyre_effort,5900);
    near(t->coupling.world.x,0);
    near(t->coupling.world.z,5900-3000*(6000.-500-100)/8000,.1);
    near(t->coupling.world.y,-750*9.81,.02);
    near(t->speed, s.speed);
    near(v.at("wheel_rotationspeed_2_l"),v.at("n_wheel"));
    near(v.at("wheel_rotationspeed_2_r"),v.at("n_wheel"));
    near(t->joint_yaw, 0);
    bus.teleport({1,7,25}, pi-0.1f);
    coupled();
    for (int i=0; i<300; ++i) {
        bus.step(.02f,{1,0,1});
        coupled();
    }
    near(t->joint_yaw,35*pi/180);
    check(std::abs(t->coupling.parent.x)>1,"lateral constraint force");
    near(length(s.transform().vector(t->coupling.parent)-t->coupling.world),0,.02);
    check(v.at("wheel_rotationspeed_2_l")>v.at("wheel_rotationspeed_2_r"), "differential speeds");
    bus.step(5,{0.2f});
    check(std::abs(t->joint_yaw)<0.05f,"trailer did not straighten");
    bus.teleport({0,0,0},0);
    check(bus.set_gear(Gear::Reverse),"reverse with trailer");
    bus.step(4,{1,0,0.4f});
    coupled();
    check(t->speed<0 && t->joint_yaw<0 && v.at("n_wheel")<0,"reverse tracking");
    bus.teleport({0,0,0},0);
    bus.set_surface([](float x,float z) {return Surface{.1f*z-.03f*x,{.03f,1,-.1f}};});
    coupled();
    check(t->pitch>0.05f && t->roll<-.01f, "trailer grade and bank");
    bus.set_surface([](float,float z) -> std::optional<Surface> {
        if (z < -6) return std::nullopt; // only the trailing axle
        return Surface{0,{0,1,0}};
    });
    const auto old = t->position;
    bus.step(1,{1});
    check(s.surface_missing, "rear surface gap");
    near(length(t->position-old),0);
    near(s.speed,0);
    near(t->speed,0);
    near(v.at("n_wheel"),0);
    bus.set_surface({});
    bus.step(1,{1});
    coupled();
    check(!s.surface_missing && s.speed<0,"rear surface recovery");
}

void steering(const Config& config) {
    Bus a(config);
    drive(a);
    a.step(3, {1,0,0.6f});
    const auto& s = a.state();
    const auto& v = a.machine().locals;
    check(s.heading > 0 && s.position.x > 0 && s.position.z > 0, "right turn");
    near(s.curvature, 0.12);
    near(v.at("axle_steering_0_r"), std::atan(4*0.12 / (1-0.9*0.12)));
    check(v.at("axle_steering_0_r") > v.at("axle_steering_0_l"), "inner steering lock");
    near(v.at("axle_steering_1_r"), 0);
    check(v.at("wheel_rotationspeed_1_l") > v.at("wheel_rotationspeed_1_r"), "outer wheel speed");
    check(s.roll > 0 && v.at("a_trans_x") > 0, "lateral acceleration");
    a.teleport({3,5,9}, pi/2);
    near(s.speed, 0);
    near(s.steer, 0);
    const auto m = s.transform();
    const auto front = m.point({0,0,1});
    near(front.x, 4);
    near(front.y, 5-5000*9.81/400000);
    near(front.z, 9);
    near(a.host().height_above_point(0,0.5f,0), 0.5-5000*9.81/400000);
    a.step(2, {1});
    near(s.position.x, 5.2);
    near(s.position.z, 9);
}

void terrain(Config config) {
    bool available = true;
    config.surface = [&](float x, float z) -> std::optional<Surface> {
        if (!available) return std::nullopt;
        return Surface{30 + 0.1f*z - 0.03f*x, {0.03f,1,-0.1f}};
    };
    Bus a(config);
    const auto& s = a.state();
    near(s.position.y, 30-5000*9.81/400000);
    near(s.pitch, 0.1);
    near(s.roll, -0.03);
    const auto patches=a.wheel_contacts();
    check(patches.size()==4 && !patches.front().right && patches[1].right &&
          patches[2].axle==1,"both sides of every axle");
    float support=0;
    for(const auto& wheel:patches) {
        near(wheel.patch.y,30+.1f*wheel.patch.z-.03f*wheel.patch.x);
        near(length(wheel.normal),1);
        near(wheel.travel,-5000*9.81/400000);
        support+=wheel.load;
    }
    near(support,5000*9.81,1);
    a.step(1, {});
    near(s.speed, 0);
    a.command(Action::ToggleParkingBrake);
    a.step(1, {});
    check(s.speed < -0.8f && s.position.z < 0, "rollback");
    const auto last = s.position;
    available = false;
    a.step(1, {});
    check(s.surface_missing, "missing surface flag");
    check(a.wheel_contacts().empty(),"no stale contacts during a failed survey");
    near(s.position.z, last.z);
    near(s.speed, 0);
    available = true;
    a.step(1, {});
    check(!s.surface_missing && s.speed < 0, "surface recovery");
    check(a.wheel_contacts().size()==4,"complete contact survey restored");
    a.set_surface([](float, float) {return Surface{std::numeric_limits<float>::quiet_NaN(), {}};});
    check(s.surface_missing, "invalid elevation");
    a.set_surface({});
    check(!s.surface_missing, "flat fallback");
}

void contacts(Config c) {
    c.collision_query = [](const Mat4& a,const Mat4& b,Point3 size,Point3 centre,bool rear,float dt)
            -> std::optional<Contact> {
        near(size.z,6);
        near(centre.z,-.5);
        near(dt,.02);
        check(!rear,"rigid sweep");
        const float from = a.point({}).z, to = b.point({}).z;
        if (to<=from || to<3) return {};
        return Contact{std::clamp((3-from)/(to-from),0.0f,1.0f),{0,0,-1},{0,0,5.5f},{},42};
    };
    Bus bus(c);
    const auto& s = bus.state();
    const auto& v = bus.machine().locals;
    drive(bus);
    bus.step(5,{1});
    check(s.contact && s.contact->id==42 && !s.trailer_contact,"wall collision");
    near(s.position.z,2.9999,.0002);
    near(s.distance,s.position.z,.0001);
    near(s.speed,0);
    near(v.at("impacts"),1);
    check(v.at("hit_energy")>10 && v.at("hit_forward")>2,"impact variables");
    check(bus.set_gear(Gear::Reverse),"reverse at wall");
    bus.step(2,{1});
    check(!s.contact && s.speed<0 && s.position.z<2.5f,"separation");
    bus.set_collision_query([](auto&&...)->std::optional<Contact>{
        return Contact{.6f,{0,0,1},{},{0,0,-.4f},43};
    });
    bus.step(.02f,{1});
    near(s.speed,-.4);
    bus.set_collision_query({});
    check(!s.contact,"query reset");
    c.bus = c.bus.parent_path()/"joint.bus";
    c.collision_query = {};
    Bus linked(c);
    drive(linked);
    linked.step(2,{1});
    const auto distance = linked.state().distance;
    linked.set_collision_query([](const Mat4& a,const Mat4& b,Point3,Point3,bool rear,float)
            -> std::optional<Contact> {
        check(b.point({}).z>a.point({}).z,"trailer test advance");
        return Contact{rear ? .25f : .75f,{0,0,-1},{},{},rear ? 13u : 12u};
    });
    linked.step(.02f,{1});
    const auto& last = linked.state();
    check(last.contact && last.trailer_contact && last.contact->id==13,"earliest trailer contact");
    near(last.contact->fraction,.25);
    near(last.distance-distance,.00668,.00015);
    near(last.speed,0);
    near(linked.trailer()->speed,0);
    linked.teleport({},0);
    check(!last.contact,"teleport collision reset");
}

void calendar(Config config) {
    using namespace std::chrono;
    config.date = year{2000}/February/28;
    config.time = 86399;
    config.sun_altitude=[](year_month_day date,float seconds) {
        if (seconds==1234) return std::numeric_limits<float>::quiet_NaN();
        if (seconds==43200) return 95.0f;
        return static_cast<float>(static_cast<unsigned>(date.day()))+(seconds>72000 ? -60.f : 0.f);
    };
    Bus bus(config);
    const auto& state = bus.state();
    const auto& clock = bus.machine().system;
    check(state.date == config.date && clock.at("dayofyear") == 59, "calendar initialization");
    near(clock.at("sunalt"),-32);
    near(bus.machine().locals.at("startup_sun"),-32);
    bus.step(1,{});
    near(clock.at("sunalt"),29);
    near(bus.machine().locals.at("frame_sun"),-32);
    check(state.date == year{2000}/February/29 && clock.at("dayofyear") == 60, "leap day");
    near(state.time,0);
    bus.set_date(year{1999}/December/31);
    near(clock.at("sunalt"),31);
    bus.set_time(-1);
    near(clock.at("sunalt"),-29);
    near(state.time,86399);
    bus.step(1.5f,{});
    near(state.time,.5f);
    check(state.date == year{2000}/January/1 && clock.at("year")==2000 && clock.at("month")==1 &&
          clock.at("day")==1 && clock.at("dayofyear")==1, "year rollover");
    rejects([&]{bus.set_date(year{1900}/February/29);});
    check(state.date == year{2000}/January/1, "invalid date modified state");
    near(clock.at("sunalt"),1);
    near(bus.machine().locals.at("frame_sun"),1);
    bus.set_time(1234);
    near(clock.at("sunalt"),0);
    bus.set_time(43200);
    near(clock.at("sunalt"),90);
}

void weather(const Config& config) {
    Bus bus(config);
    near(bus.climate().cabin_temperature,20);
    near(bus.climate().absolute_humidity,9);
    near(bus.climate().relative_humidity,9/17.2824242);
    near(bus.climate().precipitation_rate,-.05);
    const float nan=std::numeric_limits<float>::quiet_NaN();
    rejects([&]{bus.set_humidity(nan);});
    rejects([&]{bus.set_dewpoint(nan);});
    rejects([&]{bus.set_weather(nan,1);});
    rejects([&]{bus.set_wind(0,nan);});
    bus.set_weather(20,1.5f,1);
    bus.set_dewpoint(10);
    near(bus.climate().outside_relative_humidity,.5251681);
    near(bus.climate().outside_absolute_humidity,9.076177);
    near(bus.machine().system.at("weather_abshum"),9.076177);
    near(bus.climate().precipitation_rate,.1739564);
    bus.set_weather(20,.5f,1);
    near(bus.climate().precipitation_rate,.03044237);
    bus.set_weather(20,1,1);
    bus.set_wind(0,3);
    near(bus.climate().precipitation_rate,0);
    bus.set_wind(0,-10);
    check(bus.climate().precipitation_rate>2,"rain with headwind");
    bus.set_wind(0,0);
    bus.set_weather(-5,1,2);
    bus.set_dewpoint(-10);
    near(bus.climate().outside_relative_humidity,.6788749);
    near(bus.climate().outside_absolute_humidity,2.3115725);
    near(bus.climate().precipitation_rate,.038657);
    bus.set_humidity(.5f);
    bus.set_weather(18,0);
    near(bus.climate().outside_absolute_humidity,7.679985);
    near(bus.climate().absolute_humidity,9);
    bus.machine().locals["cabinair_abshum"]=18;
    bus.step(.02f,{});
    near(bus.climate().relative_humidity,18/17.2824242);
    Program p;
    p.add_script("{frame}\n0.75 (S.L.cabinair_relhum) 0.6 (S.L.preciprate)\n{end}\n","local weather");
    Machine vm;
    State s;
    detail::ClimateController local(p,vm,s);
    local.weather(18,0,0);
    vm.run(p,"frame");
    local.after_frame();
    local.before_frame();
    near(local.snapshot().relative_humidity,.75);
    near(local.snapshot().precipitation_rate,.6);
}

void host(const Config& config) {
    Bus a(config), b(config);
    drive(a);
    drive(b);
    for (int i = 0; i < 500; ++i) a.step(0.02f, {1});
    b.step(10, {1});
    near(a.state().elapsed, 10, 1e-9);
    near(a.state().distance, b.state().distance, 1e-9);
    near(a.machine().locals.at("frames"), 500);
    a.step(0.01f, {});
    near(a.state().elapsed, 10);
    a.step(0.01f, {});
    near(a.state().elapsed, 10.02);
    for (int i=0; i<100; ++i) b.step(.01f,{});
    near(b.state().elapsed,11,1e-9);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    rejects([&]{ a.step(-0.1f, {}); });
    rejects([&]{ a.step(nan, {}); });
    rejects([&]{ a.step(3601, {}); });
    rejects([&]{ a.teleport({0,0,0}, nan); });
    rejects([&]{ a.set_time(nan); });
    rejects([&]{ a.set_stop(0); });
    check(!a.set_sign("50", 1), "missing depot");
    a.step(.02f, {nan,5,-9,nan});
    near(a.state().brake, 1);
    near(a.state().throttle, 0);
    a.set_time(86399);
    a.step(2, {});
    near(a.state().time, 1);
    near(a.machine().system.at("time"), 1);
    a.set_weather(-2, 1.5f, 2);
    check(a.machine().locals.at("preciprate")>.1f,"snow exposure while moving");
    near(a.machine().locals.at("streetcond"), 2);
    unsigned events = 0;
    a.set_event_sink([&](auto kind, auto name) {
        if (kind == "sound" && name == "test_tone") ++events;
    });
    Bus moved(std::move(a));
    check(moved.command(Action::HornOn), "horn command");
    check(moved.trigger("TRIGGER:HORN"), "case-insensitive trigger");
    check(!moved.trigger("not_a_trigger"), "missing trigger");
    check(events == 2, "sound callback");
    check(moved.machine().callback("getttbusstopcount", moved.machine()), "callback after move");
    near(moved.machine().stack.front(), 0);
}

void services(Config config) {
    Bus no_schedule(config);
    const auto empty=no_schedule.machine().locals;
    no_schedule.clear_schedule();
    check(no_schedule.machine().locals==empty && !no_schedule.host().schedule,
          "cancelling free drive changed script state");
    rejects([&]{no_schedule.set_service(u"1",u"End",u"day");});
    auto trip=std::make_shared<Schedule>();
    trip->line=u"1";
    trip->target=u"C";
    for(const auto* name : {u"A",u"A",u"B",u"A",u"C"}) trip->stops.push_back({name,0,10,20});
    config.prepared_schedule=trip;
    Bus bus(config);
    auto& host=bus.host();
    host.depot.emplace();
    host.depot->termini.push_back({7,u"C",false,{}});
    host.depot->routes.push_back({101,u"Loop",7,u"1",{u"A",u"B",u"A",u"C"}});
    bus.set_service(u"1",u"C",u"loop");
    const auto& vm=bus.machine();
    check(bus.command(Action::NextStop) && !vm.locals.contains("requested_index"),
          "adjacent stands do not announce twice");
    near(vm.locals.at("ibis_busstop"),0);
    check(bus.command(Action::NextStop),"announce next distinct stop");
    near(vm.locals.at("requested_index"),2);
    check(bus.command(Action::PreviousStop),"prior distinct stop");
    near(vm.locals.at("requested_index"),1);
    host.schedule->stops[2].stopping=2;
    check(bus.command(Action::NextStop) && bus.state().next_stop==2 && bus.state().stop=="B",
          "pass waypoint keeps schedule alignment");
    near(vm.locals.at("requested_index"),1);
    near(vm.locals.at("silent_index"),2);
    near(vm.locals.at("silent_delay"),host.delay_seconds);
    near(vm.locals.at("ibis_busstop"),1);
    check(bus.command(Action::NextStop),"pass waypoint followed by a passenger stop");
    near(vm.locals.at("requested_index"),3);
    bus.set_stop(3);
    near(vm.locals.at("ibis_busstop"),2);
    bus.set_service(u"N2",u"Other",u"late");
    near(vm.locals.at("ibis_routeindex"),-1);
    check(vm.string_vars.at("act_route").empty() && vm.string_vars.at("act_busstop")==u"A" &&
          bus.state().destination=="Other" && bus.state().line=="N2" && bus.state().next_stop==3,
          "unmatched service retains active stop");
    check(host.schedule->line==u"N2" && trip->line==u"1" && host.schedule->stops.size()==5,
          "copy prepared timetable");
    bus.clear_schedule();
    check(!host.schedule && host.depot && host.depot->routes.size()==1 && host.next_stop==0 &&
          !bus.state().next_stop && bus.state().stop.empty() && vm.string_vars.at("act_busstop").empty() &&
          vm.locals.at("schedule_active")==0 && host.delay_seconds==0 &&
          bus.state().line=="N2" && bus.state().destination=="Other","detached single timetable");
    check(bus.set_sign("1",7) && bus.state().destination=="C","independent sign after cancellation");
    bus.clear_schedule();
    check(bus.state().destination=="C" && bus.state().line=="1","repeated cancellation changed sign");
    rejects([&]{bus.set_stop(0);});
    rejects([&]{bus.set_service(u"1",u"C",u"loop");});

    config.service_boundaries={2,2,4};
    rejects([&]{Bus bad(config);});
    config.service_boundaries={1,2};
    rejects([&]{Bus bad(config);});
    config.service_boundaries={2,4};
    trip->stops[3].arrival=31;
    trip->stops[3].departure=32;
    Bus legs(config);
    auto& machine=legs.machine();
    const auto read=[&](std::string_view callback) {
        check(machine.callback(callback,machine),"leg timetable callback");
        return machine.take_number();
    };
    const auto name=[&](float i) {
        machine.push(i);
        check(machine.callback("getttbusstopname",machine),"leg stop name callback");
        return machine.take_string();
    };
    near(read("getttbusstopcount"),3);
    check(name(2)==u"B" && name(3).empty(),"first leg end");
    rejects([&]{legs.set_service(u"2",u"Other",u"back",1);});
    check(legs.state().line=="1","failed selection preserves service");
    legs.set_stop(2);
    near(read("getttbusstopindex"),2);
    legs.set_service(u"2",u"C",u"back");
    near(read("getttbusstopindex"),0);
    check(name(0)==u"B" && name(1)==u"A" && name(2)==u"C" && name(-1).empty() &&
          name(3).empty() && name(std::numeric_limits<float>::infinity()).empty(),"local names");
    machine.push(1);
    near(read("getttbusstoparr"),31);
    machine.push(1);
    near(read("getttbusstopdep"),32);
    check(legs.command(Action::NextStop) && legs.state().next_stop==3,"merged service advance");
    near(machine.locals.at("requested_index"),1);
    legs.set_stop(2);
    legs.set_service(u"1",u"B",u"out",0);
    near(read("getttbusstopindex"),2);
    legs.set_service(u"2",u"C",u"back",1);
    legs.set_stop(3);
    drive(legs);
    legs.step(1,{.throttle=.75f,.steer=.2f});
    const auto live=legs.state();
    const auto seed=machine.seed;
    check(live.speed>0 && !live.parking_brake,"moving cancellation fixture");
    legs.clear_schedule();
    check(!legs.host().schedule && !legs.state().next_stop && legs.state().stop.empty() &&
          legs.state().transform().m==live.transform().m && legs.state().speed==live.speed &&
          legs.state().elapsed==live.elapsed && legs.state().time==live.time &&
          legs.state().engine_on==live.engine_on && legs.state().gear==live.gear &&
          legs.state().parking_brake==live.parking_brake && legs.state().distance==live.distance &&
          legs.state().line==live.line && legs.state().destination==live.destination && machine.seed==seed,
          "cancellation disturbed live vehicle");
    near(read("getttbusstopindex"),-1);
    near(read("getttbusstopcount"),0);
    near(read("getttdelay"),0);
    near(read("getttterminusindex"),-1);
    check(name(0).empty() && name(1).empty() && machine.callback("getttlinestring",machine) &&
          machine.take_string().empty(),"joined-leg callback survived cancellation");
    machine.push(1);
    near(read("getttbusstoparr"),0);
    machine.push(1);
    near(read("getttbusstopdep"),0);
    check(legs.command(Action::NextStop),"independent IBIS trigger unavailable");
    near(machine.locals.at("requested_index"),-1);
    legs.step(.2f,{});
    near(read("getttdelay"),0);
    near(machine.locals.at("schedule_active"),0);
    check(legs.state().distance>live.distance && trip->stops.size()==5 && trip->line==u"1",
          "vehicle stopped or shared trip mutated");
    config.service_boundaries.clear();

    trip->stops={{u"A",0,90710,90720},{u"B",200,90749,90750}};
    config.time=4320;
    Bus night(config);
    near(night.host().delay_seconds,0);
    night.step(.1f,{});
    check(night.command(Action::NextStop),"after-midnight advance");
    near(night.machine().locals.at("requested_delay"),-29.9);
    near(night.host().schedule->stops.front().departure,90720);
    trip->stops={{u"A",0,86396,86399},{u"B",200,86400,86402}};
    config.time=86399;
    Bus crossing(config);
    crossing.step(1.5f,{});
    crossing.set_stop(1);
    near(crossing.state().time,.5);
    near(crossing.host().delay_seconds,-1.5);

    using namespace std::chrono;
    config.date=year{1993}/January/1;
    config.time=1;
    config.service_day=year{1992}/December/31;
    Bus duty(config);
    duty.set_stop(1);
    near(duty.host().delay_seconds,-1);
    duty.set_time(5);
    near(duty.host().delay_seconds,3);
    duty.set_date(*config.service_day);
    near(duty.host().delay_seconds,-86397);
    trip->stops={{u"A",0,0,0},{u"B",180,145,150}};
    config.time=86388;
    config.date=year{1992}/December/31;
    config.service_day=year{1993}/January/1;
    Bus early(config);
    near(early.host().delay_seconds,-12);
    early.step(12.2f,{});
    near(early.host().delay_seconds,.2);
    check(early.state().date==*config.service_day,"handoff across midnight");
    config.service_day=year{1993}/February/29;
    rejects([&]{Bus invalid(config);});
}

void handoff(Config config) {
    // This fixture publishes no engaged automatic gear. All controls
    // must remain parked when a trial fails after script initialization.
    Bus original(config);
    const auto& parked=original.state();
    const auto& before=static_cast<const Bus&>(original).machine();
    const auto count=before.executed;
    const auto seed=before.seed;
    const auto vars=before.locals;
    for (float speed:{-1.f,0.f,13.41f,std::numeric_limits<float>::quiet_NaN(),8.f})
        check(!original.rolling_start(speed),"unsupported takeover");
    check(parked.speed==0 && parked.gear==Gear::Neutral && parked.parking_brake &&
          before.executed==count && before.seed==seed && before.locals==vars,"partial takeover");
    config.bus=config.bus.parent_path()/"joint.bus";
    Bus linked(config);
    std::string why;
    check(!linked.rolling_start(5,&why) && why.find("approach")!=std::string::npos,"articulated handoff without history");
    config.approach=openbus::vehicle::test::approach(config.heading,.03f);
    Bus selector(config);
    const auto parked_tail=selector.trailer()->transform().m;
    check(!selector.rolling_start(5,&why) && selector.trailer()->transform().m==parked_tail &&
          selector.state().speed==0 && selector.state().parking_brake,"partial articulated handoff");
}

void feedback(Config config) {
    const auto spec=Spec::load(config.bus);
    Machine vm;
    State state;
    openbus::vehicle::detail::Dynamics dynamics(spec,state,vm,config);
    const auto dry=vm.locals;
    near(dynamics.feedback(1,1).friction,.53125);
    near(dynamics.feedback(.25f,1).friction,.1328125);
    check(vm.locals==dry,"reading wheel feedback changed script variables");
    vm.locals["streetcond"]=1;
    near(dynamics.feedback(1,1).friction,.34375);
    vm.locals["streetcond"]=2;
    near(dynamics.feedback(1,1).friction,.15625);
    for (float kmh:{0.f,5.f,-5.f,10.f,40.f,-40.f,80.f,110.f}) {
        dynamics.startup_speed(kmh/3.6f);
        auto value=dynamics.feedback(.5f,.5f);
        near(value.spring,.3*std::min(1.,std::abs(kmh)/80.));
        near(value.saturation,.6*std::min(1.,std::abs(kmh)/80.));
        near(value.friction,.078125*std::max(0.,1.-std::abs(kmh)/10.));
        near(value.centre,0);
        near(value.vibration,0);
        check(!value.period_us,"vibration absent");
    }
    vm.locals["ff_vib_period"]=8;
    vm.locals["ff_vib_amp"]=.2f;
    near(dynamics.feedback(0,.5f).vibration,.1);
    near(dynamics.feedback(2,9).vibration,1);
    near(dynamics.feedback(2,9).spring,1);
    check(dynamics.feedback(0,1).period_us==80000,"script period scale");
    vm.locals["ff_vib_period"]=60.f/600.f;
    check(dynamics.feedback(1,1).period_us==1000,"idle period scale");
    const auto nan=std::numeric_limits<float>::quiet_NaN();
    near(dynamics.feedback(nan,1).spring,0);
    near(dynamics.feedback(1,nan).vibration,0);
    vm.locals["ff_vib_amp"]=nan;
    near(dynamics.feedback(1,1).vibration,0);
    vm.locals["ff_vib_period"]=nan;
    vm.locals["ff_vib_amp"]=1;
    check(!dynamics.feedback(1,1).period_us && dynamics.feedback(1,1).vibration==0,"invalid script period");
    vm.locals["ff_vib_period"]=1;
    dynamics.startup_speed(4);
    dynamics.set_collision_query([](const Mat4& a,auto,auto,auto,bool,float)->std::optional<Contact> {
        return Contact{.5f,a.vector({-1,0,-.4f}),a.point({1,.3f,2}),{},42};
    });
    dynamics.update(.02f,0);
    auto hit=dynamics.feedback(.25f,1);
    near(hit.spring,.25);
    near(hit.saturation,.5);
    near(hit.centre,-.5);
    near(dynamics.feedback(0,1).centre,0);
    dynamics.update(.02f,0);
    near(dynamics.feedback(1,1).centre,0);
    dynamics.set_surface([](float,float)->std::optional<Surface>{return {};});
    auto missing=dynamics.feedback(1,1);
    check(state.surface_missing && missing.spring==0 && missing.friction==0 && missing.vibration==0,
          "missing ground force suppression");
}

void lane_projection(Config config) {
    using openbus::vehicle::test::approach;
    config.bus=config.bus.parent_path()/"chain.bus";
    config.heading=3.12f;
    config.position={4,0,-8};
    const auto spec=Spec::load(config.bus);
    const auto valid=approach(config.heading,-.03f);
    auto reject=[&](const std::vector<Mat4>& path,std::string_view reason,float speed=4.f) {
        Machine machine;
        State state;
        openbus::vehicle::detail::Dynamics dynamics(spec,state,machine,config);
        const auto result=dynamics.startup_approach(path,speed);
        if (result.empty() || result.find(reason)==std::string::npos)
            throw std::runtime_error("expected "+std::string(reason)+" rejection, received "+result);
    };
    reject({},"continuous");
    reject({valid.end()-10,valid.end()},"continuous");
    auto invalid=valid;
    invalid.push_back(valid.back());
    reject(invalid,"history limit");
    invalid=valid;
    invalid[142].m[0]=std::numeric_limits<float>::quiet_NaN();
    reject(invalid,"invalid");
    invalid=valid;
    invalid[142].m[14]+=1.5f;
    reject(invalid,"abruptly");
    invalid=valid;
    invalid.back()=invalid.back()*Mat4::rotation({0,1,0},.08f);
    reject(invalid,"heading");
    reject(approach(config.heading,.06f),"scheduled speed",13.4f);
    reject(approach(config.heading,.16f),"steering limit",2);
    config.surface=[](float,float z)->std::optional<Surface>{
        if (z>1) return {};
        return Surface{0,{0,1,0}};
    };
    reject(valid,"support");
    config.surface={};
    config.collision_query=[](auto,auto,auto,auto,bool trailer,float)->std::optional<Contact> {
        if (trailer) return Contact{.5f,{0,0,1},{},{},10};
        return {};
    };
    reject(valid,"Trailer 1 would immediately hit");
    config.collision_query={};
    for (const auto turn:{.03f,-.03f,0.f}) {
        Machine machine;
        State state;
        openbus::vehicle::detail::Dynamics dynamics(spec,state,machine,config);
        const auto result=dynamics.startup_approach(approach(config.heading,turn),4);
        if (!result.empty()) throw std::runtime_error(result);
        dynamics.startup_speed(4);
        near(state.steer,turn/.2f);
        near(state.speed,4);
        near(state.distance,0);
        near(state.position.x,4);
        near(state.position.z,-8);
        check(dynamics.trailers().size()==2,"chain transfer");
        const auto rate=dynamics.trailers()[1].coupling.yaw_rate;
        check(!dynamics.trailers()[1].coupling.valid,"premature force observer");
        near(rate,4*turn,.002);
        const auto last=dynamics.trailers()[1].position;
        dynamics.update(.02f,state.steer);
        const auto& rear=dynamics.trailers()[1];
        check(rear.coupling.valid && !state.surface_missing && !state.contact,"first road observation");
        near(length(last-rear.position),.08,.003);
        near(rear.coupling.yaw_rate,rate,.002);
        check(length(rear.coupling.world)<20000,"impulsive pin load at takeover");
    }
}

void manual(Config config) {
    Bus automatic(config);
    check(!automatic.state().manual && !automatic.shift(1),"manual selector on automatic");
    config.manual_transmission=true;
    rejects([&]{Bus unsupported(config);});
    config.bus=config.bus.parent_path()/"manual.bus";
    Bus bus(config);
    const auto& state=bus.state();
    check(state.manual && !bus.shift(1),"manual clutch interlock");
    bus.step(.1f,{0,0,0,1});
    near(state.clutch,.7f);
    check(!bus.shift(1),"partly depressed clutch interlock");
    bus.step(.1f,{0,0,0,1});
    check(!bus.shift(3) && !bus.shift(-2) && !bus.shift(7),"unsupported selectors");
    check(bus.set_gear(Gear::Drive) && state.manual_gear==1 && state.transmission_gear==0,
          "lever state before frame");
    bus.step(.02f,{1,0,0,1});
    check(state.transmission_gear==1 && state.drive_force==0,"clutch disengaged");
    bus.step(.5f,{1});
    near(state.clutch,.5f);
    check(state.speed>0 && state.drive_force>0,"manual launch");
    bus.step(1,{1});
    check(!bus.shift(2),"clutch required for upshift");
    bus.step(.2f,{0,0,0,1});
    check(!bus.shift(-1) && bus.shift(2),"opposite direction lockout");
    bus.step(.02f,{0,0,0,1});
    check(state.transmission_gear==2 && bus.set_gear(Gear::Neutral),"manual neutral");
    bus.step(2,{0,1,0,1});
    check(bus.set_gear(Gear::Reverse),"manual reverse");
    bus.step(2,{1});
    check(state.speed<0 && state.manual_gear==-1 && state.transmission_gear==-1,"reverse travel");
}

void maintenance(Config config) {
    constexpr std::array<float,5> coefficients{1500000.f,.01f,.1f,1.f,10.f};
    for (std::size_t i=0;i<coefficients.size();++i) {
        config.wear_lifespan=static_cast<int>(i);
        Bus instance(config);
        near(instance.machine().locals.at("wearlifespan"),coefficients[i]);
    }
    config.wear_lifespan=5;
    rejects([&] {Bus invalid(config);});
    config.wear_lifespan=3;
    Bus no_engine_data(config);
    check(!no_engine_data.maintenance().fuel && !no_engine_data.maintenance().repair &&
          !no_engine_data.trigger("vehicle_fault_engine") &&
          !no_engine_data.trigger("vehicle_refuel") && !no_engine_data.trigger("vehicle_repair"),
          "no maintenance without installed triggers");
    Program p;
    p.constants["engine_tank_capacity"]=400;
    p.add_script(R"(
{init}
200 (S.L.engine_tank_content)
1 (S.L.engine_failure_general) (S.L.elec_failure_general) (S.L.door_malf_autobdoor_reopen_prob)
-1 (S.L.lights_blinker_l_bulb_1_lifetime)
0.25 (S.L.elec_battery_load)
0.08 (S.L.elec_battery_Ri)
{end}
{frame}
(L.L.engine_failure_general) (S.L.observed_fault)
0.72 (S.L.engine_consumption_h) (L.S.Timegap) * 3600 / s0
(L.L.engine_fuel_used) l0 + (S.L.engine_fuel_used)
(L.L.engine_tank_content) l0 - 0 max (S.L.engine_tank_content)
{end}
{trigger:veh_tank}
(L.L.engine_tank_content) (L.S.Timegap) 3 * + 250 min (S.L.engine_tank_content)
{end}
{trigger:veh_wash}
(L.L.dirt_wiped) (L.S.Timegap) - 0 max (S.L.dirt_wiped)
{end}
{trigger:malfunction_gettime}
(M.L.get_minutes)
{end}
{macro:get_minutes}
50 random (S.L.never_set)
(T.L.unwanted)
(L.L.engine_failure_general) 75 *
{end}
{trigger:malfunction_reset}
0 (S.L.engine_failure_general) (S.L.elec_failure_general) (S.L.door_malf_autobdoor_reopen_prob)
20 (S.L.lights_blinker_l_bulb_1_lifetime)
{end}
)","workshop.osc");
    bool depot=false;
    config.repair_time_min=12.5f;
    config.on_depot=[&](const Mat4& pose,Point3 size,Point3 centre) {
        near(pose.point({}).x,12);
        near(size.x,2);
        near(centre.z,-.5);
        return depot;
    };
    auto spec=Spec::load(config.bus);
    Machine vm;
    State state;
    state.position.x=12;
    vm.system["timegap"]=.02f;
    vm.run(p,"init");
    detail::MaintenanceController shop(p,vm,state,spec,config);
    const auto before=vm;
    auto report=shop.snapshot();
    check(report.repair && report.fuel && report.refuel && !report.on_depot &&
          report.engine_fault && report.electrical_fault && report.door_fault &&
          report.flat_battery && report.failed_lamps==1,"reported scripted faults");
    near(report.repair_minutes,87.5);
    near(report.callout_minutes,12.5);
    near(report.capacity,250);
    near(report.fraction,.8);
    near(report.battery_fraction,.25);
    check(vm.seed==before.seed && vm.event_count==before.event_count && vm.locals==before.locals &&
          vm.stack==before.stack && vm.executed==before.executed,"quote must be side-effect free");
    check(!shop.command(MaintenanceAction::Refuel),"offsite service");
    depot=true;
    near(shop.snapshot().repair_minutes,75);
    state.speed=.2f;
    check(!shop.command(MaintenanceAction::Repair) && !shop.command(MaintenanceAction::Refuel) &&
          !shop.set_fraction(.9f),"moving vehicle interlock");
    state.speed=0;
    check(shop.command(MaintenanceAction::Repair),"script reset");
    report=shop.snapshot();
    check(!report.engine_fault && !report.electrical_fault && !report.door_fault &&
          report.failed_lamps==0 && report.repair_minutes==0,"observed repair result");
    state.speed=-.2f;
    check(!shop.fault("engine"),"reversing fault interlock");
    state.speed=0;
    check(!shop.fault("electrical") && shop.fault("engine") && !shop.fault("engine") &&
          shop.command(MaintenanceAction::Repair),"require installed runtime and repair operands");
    for (int i=0;i<100;++i) {
        shop.before_frame();vm.run(p,"frame");shop.after_frame();
    }
    near(shop.snapshot().litres,199.9996,.00001);
    near(shop.snapshot().litres_used,.0004,.0000001);
    check(!shop.set_fraction(1.01f) && !shop.set_fraction(-1) &&
          !shop.set_fraction(std::numeric_limits<float>::quiet_NaN()),"invalid fuel input");
    check(shop.set_fraction(.5f) && shop.command(MaintenanceAction::Refuel),"pump start");
    shop.before_frame();
    near(shop.snapshot().litres,125.06);
    depot=false;
    shop.before_frame();
    check(!shop.snapshot().refuelling,"leaving depot stops pump");
    depot=true;
    check(shop.set_fraction(.9999f) && shop.command(MaintenanceAction::Refuel),"top up");
    shop.before_frame();
    near(shop.snapshot().litres,250);
    check(!shop.snapshot().refuelling && !shop.command(MaintenanceAction::Refuel),"pump limit");
    state.speed=10;
    shop.before_frame();
    near(vm.locals.at("dirtrate"),.00005,1e-8);
    vm.locals["preciptype"]=1;
    state.speed=-10;
    shop.before_frame();
    near(vm.locals.at("dirtrate"),.0002,1e-8);
    vm.system["weather_snow_cover"]=1;
    shop.before_frame();
    near(vm.locals.at("dirtrate"),.001,1e-8);
    near(vm.locals.at("dirt_norm"),.000025,1e-8);
    check(!shop.wash(true),"no washing in motion");
    state.speed=0;
    depot=false;
    check(!shop.wash(true),"no washing away from depot");
    depot=true;
    vm.locals["dirt_wiped"]=.05f;
    check(shop.wash(true),"wash trigger");
    shop.before_frame();
    near(vm.locals.at("dirt_norm"),0);
    near(vm.locals.at("dirt_wiped"),.03);
    near(vm.locals.at("vehicle_washing"),1);
    shop.before_frame();
    shop.before_frame();
    near(vm.locals.at("vehicle_washing"),0);
    near(vm.locals.at("dirt_wiped"),0);
    check(!shop.wash(true),"already clean");
    config.script_policy=ScriptPolicy::Strict;
    detail::MaintenanceController strict(p,vm,state,spec,config);
    strict.set_fraction(.8f);
    for (int i=0;i<100;++i) {
        strict.before_frame();vm.run(p,"frame");strict.after_frame();
    }
    near(strict.snapshot().litres,200,.000001);
    config.repair_time_min=-1;
    rejects([&]{Bus invalid(config);});
}

void script_textures(Config config) {
    {
        Bus headless(config);
        auto& vm=headless.machine();
        vm.run(Program::expression("17 0 (M.V.STLock) 0 1 2 (M.V.STReadPixel) 0 (M.V.STGetR)"),"init");
        near(vm.stack[0],0);
        near(vm.stack[1],17);
        vm.run(Program::expression("\"preserved\" \"missing\" 5 (M.V.TextLength)"),"init");
        near(vm.stack[0],0);
        check(vm.strings[0]==u"preserved" && vm.unhandled.empty() && !headless.script_texture(0),
              "headless texture stack");
        check(!vm.callback("stunknown",vm),"unsupported texture directive");
    }
    const auto atlas = std::make_shared<Image>(Image{2,1,{10,20,30,255,40,50,60,0}});
    config.script_textures = {{8,4}, {2,1}};
    config.glyph = [&](std::string_view font, char16_t c) -> std::optional<ScriptGlyph> {
        if (font == "Fixture" && c == u'A') return ScriptGlyph{atlas, 0, 0, 2, 1, 3};
        return {};
    };
    config.texture_source = [&](std::string_view name) -> std::shared_ptr<const Image> {
        return name == "test" ? atlas : nullptr;
    };
    VehicleHost host;
    host.fonts.emplace(u"Fixture", 7);
    detail::ScriptTextures textures(config);
    textures.bind(host);
    Machine vm;
    vm.callback = [&](auto name, Machine& m) {
        return textures.handle(name, m) || host.handle(name, m);
    };
    const auto run = [&](std::string_view text) {
        vm.run(Program::expression(text), "init");
        check(vm.unhandled.empty(), "unhandled script texture callback");
        return vm.stack[0];
    };
    const auto* canvas = textures.image(0);
    check(canvas && canvas->width == 8 && !textures.image(2), "script canvas dimensions");
    near(run("88 0 (M.V.STNewTex) 0 (M.V.STLock)"), 88);
    const auto first = textures.revision(0);
    near(run("33 0 50 90 100 120 (M.V.STSetColor)"), 33);
    near(run("0 -2 -2 1 1 (M.V.STDrawRect)"), -2);
    near(vm.stack[1], 0);
    check(canvas->rgba[0] == 90 && canvas->rgba[3] == 50 && canvas->rgba[8] == 0, "inclusive clipped rectangle");
    run("0 3 1 (M.V.STDrawPixel) 0 0 0 0 0 (M.V.STSetColor) 0 3 1 (M.V.STReadPixel)");
    near(run("0 (M.V.STGetR)"), 90);
    near(run("0 (M.V.STGetG)"), 100);
    near(run("0 (M.V.STGetB)"), 120);
    near(run("0 (M.V.STGetA)"), 50);
    near(run("0 1 (M.V.STCopyColor) 1 (M.V.STGetA)"), 50);
    near(run("0 5000 -100 (M.V.STReadPixel) 0 (M.V.STGetR)"), 0);
    check(textures.revision(0) == first, "premature upload while locked");
    run("0 (M.V.STUnlock) 0 (M.V.STFilter)");
    check(textures.revision(0) == first + 1, "unlock revision");
    near(run("\"AA\" \"Fixture\" (M.V.GetFontIndex) (M.V.TextLength)"), 5);
    run("0 (M.V.STLock) 0 0 255 0 0 (M.V.STSetColor)");
    near(run("91 0 1 2 7 2 1 \"AA\" (M.V.STTextOut)"), 0);
    near(vm.stack[1], 91);
    run("0 (M.V.STUnlock)");
    check(canvas->rgba[4*17] == 255 && canvas->rgba[4*18] == 0 && canvas->rgba[4*21] == 255,
          "glyph color, mask and tracking");
    run("\"test\" 1 (M.V.STLoadTex)");
    check(textures.image(1)->rgba == atlas->rgba, "texture source");
    near(run("99 (M.V.STGetA)"), 0);
    config.script_textures = {{16384, 4}};
    rejects([&]{ Bus invalid(config); });
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("expected a test vehicle file");
    Config c;
    c.bus = argv[1];
    player_script_cadence(c);
    specification(c);
    odometer(c);
    instruments(c);
    sign_controller(c);
    scheduled_matrix(c);
    ignition(c);
    equipment();
    rotary_headlights(c);
    door_interlock(c);
    automatic_rear_closure(c);
    rear_parking_interlock(c);
    rear_parking_interlock(c,false);
    timed_door_control(c);
    timed_door_control(c,true);
    direct_stop_brake_door(c);
    frame_door_parking(c);
    all_door_warning(c);
    rear_release_interlock(c);
    forces(c);
    steering(c);
    articulation(c);
    articulated_chain(c);
    terrain(c);
    contacts(c);
    calendar(c);
    weather(c);
    host(c);
    services(c);
    handoff(c);
    feedback(c);
    lane_projection(c);
    manual(c);
    maintenance(c);
    script_textures(c);
    std::cout << "Vehicle tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Vehicle test failed: " << e.what() << '\n';
    return 1;
}
