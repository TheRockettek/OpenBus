#include "approach.hpp"
#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
void check(bool ok,const char* message) {if (!ok) throw std::runtime_error(message);}
void near(double observed,double expected,double tolerance=.0002) {
    if (!(std::abs(observed-expected)<=tolerance))
        throw std::runtime_error("expected "+std::to_string(expected)+", got "+std::to_string(observed));
}

Config config(const Content& installation,const std::string& bus) {
    Config c;
    c.bus=installation.require(bus);
    if (c.bus.parent_path().parent_path()!=installation.require("Vehicles") || key(c.bus.extension().string())!=".bus")
        throw std::invalid_argument("expected local vehicle definition");
    c.depot=installation.find(c.bus.parent_path(),"Grundorf.hof");
    if (c.depot.empty()) c.depot=installation.require("Vehicles/MAN_SD202/Grundorf.hof");
    c.schedule=installation.require("maps/Grundorf/TTData/76.ttl");
    c.tickets=installation.require("TicketPacks/Berlin_1/Berlin_1.otp");
    c.position={10,0,25};
    c.heading=.35f;
    c.time=5;
    c.service_day=std::chrono::year{1992}/std::chrono::May/31;
    c.surface=[](float,float){return Surface{0,{0,1,0}};};
    return c;
}

using openbus::vehicle::test::approach;

void verify(const Bus& bus,const Config& config,float speed,float curvature=0) {
    const auto& s=bus.state();
    const auto& vars=bus.machine().locals;
    const bool direct=vars.contains("elfa2_busbar_drive_v") && vars.at("elfa2_busbar_drive_v")>500 &&
                      vars.at("elfa2_powered")>0 && vars.at("elfa2_initialised")>0;
    check(s.traction_ready && !s.parking_brake && s.gear==Gear::Drive && (s.transmission_gear>0 || direct),
          "inconsistent selector");
    check(!s.contact && !s.surface_missing && !s.manual,"unsupported simulated state");
    near(s.speed,speed);
    near(s.speed_kmh,3.6*speed);
    near(s.position.x,config.position.x);
    near(s.position.z,config.position.z);
    near(s.heading,config.heading);
    near(s.elapsed,0);
    near(s.distance,0);
    near(s.brake,0);
    near(s.throttle,0);
    near(s.time,config.time);
    check(s.date==config.date && bus.host().schedule && !s.next_stop,"handoff changed the clock or service");
    near(bus.host().delay_seconds,86400+config.time-bus.host().schedule->stops.front().departure,.01);
    const auto& machine=bus.machine();
    near(machine.locals.at("velocity_ground"),s.speed_kmh);
    near(s.curvature,curvature);
    const auto& axles=bus.spec().axles;
    if (curvature==0) {
        near(machine.locals.at("velocity"),s.speed_kmh,.005);
        near(machine.locals.at("n_wheel"),speed*60/(std::numbers::pi*axles.front().diameter),.003);
    }
    for (std::size_t i=0;i<axles.size()+bus.trailers().size();++i) for (int side:{-1,1}) {
        const auto id=std::to_string(i)+(side<0?"_l":"_r");
        const auto* t=i>=axles.size()?&bus.trailers()[i-axles.size()]:nullptr;
        const auto& a=t?t->spec.axles.front():axles[i];
        const auto x=static_cast<float>(side)*a.track*.5f;
        const auto dz=a.longitudinal-bus.spec().pivot;
        const auto rolling=t?t->speed-x*t->coupling.yaw_rate:speed*std::hypot(1-curvature*x,curvature*dz);
        near(machine.locals.at("wheel_rotationspeed_"+id),rolling*60/(std::numbers::pi*a.diameter),.003);
        near(machine.locals.at("axle_steering_"+id),t?0:std::atan2(curvature*dz,1-curvature*x));
    }
    auto origin=s.transform();
    auto pin=bus.spec().coupling_back;
    for (std::size_t i=0;i<bus.trailers().size();++i) {
        const auto& t=bus.trailers()[i];
        check(!t.coupling.valid && std::abs(t.speed-speed)<.1f*speed,"invalid initial trailer speed");
        near(length(origin.point(*pin)-t.transform().point(*t.spec.coupling_front)),0);
        near(machine.locals.at("articulation_"+std::to_string(i)+"_alpha"),t.joint_yaw*180/std::numbers::pi);
        if (curvature!=0) check(curvature*t.joint_yaw>0,"trailer turn sign");
        else near(t.joint_yaw,0);
        pin=t.spec.coupling_back;
        origin=t.transform();
    }
}

int d92(const Content& content) {
    auto c=config(content,"Vehicles/MAN_SD202/MAN_D92.bus");
    c.fonts=content.require("Fonts");
    unsigned sweeps=0;
    c.collision_query=[&](auto&&...)->std::optional<Contact>{++sweeps;return {};};
    float largest=0;
    bool low=false,middle=false,high=false;
    for (float speed:{.001f,.1f,.5f,1.f,2.f,3.4f,4.3f,6.f,7.f,8.f,9.f,10.f,11.11f,12.f,13.4f}) {
        Bus bus(c);
        check(!bus.shift_requires_brake() && !bus.front_requires_parking(),"D92 false interlock");
        sweeps=0;
        check(bus.rolling_start(speed),"failed D92 startup");
        check(!bus.rolling_start(speed),"allowed repeat takeover");
        verify(bus,c,speed);
        check(!sweeps,"handoff swept the map");
        const auto& s=bus.state();
        const auto& vm=bus.machine();
        float brakes=0;
        for (const auto& [name,force]:vm.locals)
            if (name=="brakeforce" || name.starts_with("axle_brakeforce_")) brakes+=std::max(force,0.f);
        check(brakes<500.f+speed*speed*6,"service brake still applied");
        check(vm.unhandled.empty(),"unexpected callback");
        low|=s.transmission_gear==1;
        middle|=s.transmission_gear==2;
        high|=s.transmission_gear==3;
        const auto gear=s.transmission_gear;
        const auto rpm=s.rpm;
        bus.step(.02f,{});
        check(sweeps && s.distance>0 && s.position.z>c.position.z,"no first step");
        largest=std::max(largest,std::abs(s.speed-speed));
        check(s.engine_on && std::abs(s.speed-speed)<.015f,"first frame discontinuity");
        std::cout<<speed<<'\t'<<gear<<'\t'<<rpm<<'\t'<<s.speed<<'\t'<<s.acceleration<<'\n';
        bus.step(6,{.brake=1});
        check(s.engine_on && s.speed<.1f,"unable to brake after takeover");
    }
    check(low && middle && high,"gear coverage");

    Bus a(c),b(c);
    check(a.rolling_start(11.11f) && b.rolling_start(11.11f),"replay handoff");
    for (auto* bus:{&a,&b}) {
        bus->set_stop(3);
        bus->set_passengers(25);
        bus->step(1,{.throttle=.6f,.steer=.09f});
        bus->step(.5f,{.brake=.24f,.steer=-.16f});
    }
    check(a.machine().locals==b.machine().locals && a.machine().string_vars==b.machine().string_vars &&
          a.machine().seed==b.machine().seed && a.state().distance==b.state().distance &&
          a.state().transform().m==b.state().transform().m,"nonrepeatable handoff");
    Bus modified(c);
    modified.set_weather(-3,.4f);
    check(!modified.rolling_start(6),"lost changes to preconfigured bus");
    Bus attached(c);
    attached.set_event_sink([](auto,auto){throw std::runtime_error("unexpected startup sink event");});
    check(!attached.rolling_start(6),"accepted attached sink");
    Bus moved(c);
    moved.step(.01f,{});
    check(!moved.rolling_start(6),"accepted partial elapsed tick");
    c.auto_start=false;
    Bus cold(c);
    check(!cold.rolling_start(5),"accepted cold engine");
    std::cout<<"D92 handoff tests passed, max first-step difference_mps="<<largest<<'\n';
    return 0;
}

void selector(const Content& content) {
    for (const auto* file:{"Vehicles/YC_Masterdeck/YCV_Streetdeck.bus",
                           "Vehicles/YC_Veiling/YCV_Eclipse3B8RLE_E3.bus",
                           "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_ADL_10.3m_ZF.bus",
                           "Vehicles/[SP] Studio Polygon Lite/EuropeanLite_11.5m_C.bus"}) {
        if (content.find(file).empty()) continue;
        Bus bus(config(content,file));
        const auto& s=bus.state();
        check(!bus.shift_requires_brake() && bus.set_gear(Gear::Drive),"select D from N");
        bus.step(.02f,{.brake=.8f});
        check(bus.shift_requires_brake() && s.gear==Gear::Drive && !s.transmission_gear,
              "selector waiting for pedal sample");
        if (std::string_view(file).ends_with("YCV_Streetdeck.bus")) {
            check(bus.command(Action::ToggleParkingBrake),"release parking");
            bus.step(.02f,{.brake=.8f});
            bus.step(2,{.throttle=.83f});
            check(!s.transmission_gear && !bus.shift_requires_brake() && s.gear==Gear::Drive &&
                  std::abs(s.speed)<.01f,"early brake release incorrectly engaged D");
            check(bus.set_gear(Gear::Neutral),"reset missed engagement");
            bus.step(1,{.brake=.8f});
            check(!bus.shift_requires_brake() && bus.set_gear(Gear::Drive),"retry D from N");
            bus.step(.02f,{.brake=.8f});
        }
        int held=1;
        while (held<100 && bus.shift_requires_brake()) {
            bus.step(.02f,{.brake=.8f});
            ++held;
        }
        check(held>2 && held<100 && !bus.shift_requires_brake(),"selector delay");
        if (s.parking_brake) check(bus.command(Action::ToggleParkingBrake),"release parking");
        bus.step(3,{.throttle=.83f});
        check(s.speed>1 && s.transmission_gear>0,"braked selector pull-away");
        std::cout<<file<<" pedal held "<<held<<" ticks, speed_mps="<<s.speed<<'\n';
        bus.step(3,{.brake=.8f});
        check(std::abs(s.speed)<.01f && bus.front_requires_parking(),"front handbrake predicate");
        check(bus.command(Action::ToggleDoorFront),"door switch dispatch");
        bus.step(3,{.brake=.8f});
        check(s.door_front==0,"handbrake interlock bypassed");
        check(bus.command(Action::ToggleParkingBrake),"secure parking brake");
        bus.step(1,{.brake=.8f});
        check(bus.command(Action::ToggleDoorFront),"open secured door");
        bus.step(3,{.brake=.8f});
        check(s.door_front>.8f && bus.command(Action::ToggleDoorFront),"close secured door");
        bus.step(4,{.brake=.8f});
        check(s.door_front<.05f && s.engine_on,"remain powered at closed doors");
    }
    for (const auto* file:{"Vehicles/[SP] Studio Polygon 400MMC/E400MMC_ADL_10.3m_Voith.bus",
                           "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_Scania_10.9m_ZF.bus"}) {
        if (content.find(file).empty()) continue;
        Bus bus(config(content,file));
        check(bus.front_requires_parking() && bus.set_gear(Gear::Drive),"station brake controller");
        bus.step(1,{.brake=.8f});
        check(bus.command(Action::ToggleDoorFront),"station brake open");
        bus.step(3,{.brake=.8f});
        check(bus.state().door_front>.8f && bus.command(Action::ToggleDoorFront),"station brake close");
        bus.step(4,{});
        const bool scania=bus.machine().locals.at("is_scania")!=0;
        check(bus.state().door_front==0 && bus.machine().locals.at("stationbrake")!=0 &&
              bus.shift_requires_brake()!=scania,"released pedal during door travel");
        bus.step(.1f,{.brake=.8f});
        check(!bus.shift_requires_brake() && (bus.machine().locals.at("stationbrake")!=0)==scania,
              "wrong chassis-specific station release");
        check(bus.command(Action::ToggleParkingBrake),"station departure parking release");
        bus.step(.02f,{.brake=.8f});
        check(!bus.state().parking_brake,"parking release with pedal held");
        bus.step(3,{.throttle=.8f});
        check(bus.machine().locals.at("stationbrake")==0 && bus.state().speed>1,"station departure throttle");
    }
}

void hybrid(const Content& content) {
    for (const auto* file:{"Vehicles/MS_G3Pack/G2-B5LH.bus","Vehicles/London Citybus NRM/NRM.bus"}) {
        if (content.find(file).empty()) continue;
        const auto c=config(content,file);
        Bus bus(c);
        check(bus.rolling_start(.5f),"hybrid handoff");
        verify(bus,c,.5f);
        const auto& s=bus.state();
        const auto& vars=bus.machine().locals;
        const bool isam=vars.contains("isam_engineenabled");
        check(s.traction_ready,"electric control not armed");
        if (isam) {
            check(!s.engine_on && s.rpm==0 && s.transmission_gear==7 &&
                  vars.at("isam_engineenabled")>.5f,"armed ISAM without combustion");
        } else check(s.transmission_gear==0 && vars.at("elfa2_initialised")>0,"ELFA2 drive");
        bus.step(1,{.throttle=.5f});
        check(s.traction_ready && s.speed>.65f,"electric pull-away");
        bus.step(2,{.brake=1});
        check(std::abs(s.speed)<.01f && bus.set_gear(Gear::Neutral),"hybrid stop");
        if (!s.parking_brake) check(bus.command(Action::ToggleParkingBrake),"hybrid parking");
        bus.step(.5f,{});
        check(bus.command(Action::StopEngine),"hybrid shutdown request");
        bus.step(8,{});
        check(!s.engine_on && !s.traction_ready,"shutdown left electric drive armed");
        check(bus.command(Action::StartEngine),"hybrid restart request");
        bus.step(8,{});
        check(s.traction_ready,"hybrid restart");
        std::cout<<file<<" hybrid acceptance and shutdown passed\n";
    }
}

void articulated(const Content& content) {
    for (const auto* file:{"Vehicles/MAN_NL_NG/MAN_GN92_main.bus",
                           "Vehicles/VanHool_A120_AG280/VHAG280-1979_Main.bus",
                           "Vehicles/VanHool_A3xx/VHA32598_Main.bus"}) {
        if (content.find(file).empty()) continue;
        auto c=config(content,file);
        Bus parked(c);
        std::string why;
        check(!parked.rolling_start(5,&why) && why.find("approach")!=std::string::npos,"missing lane");
        check(parked.trailer() && parked.state().parking_brake && parked.trailer()->speed==0,"parked tail");
        c.surface=[](float x,float z){return Surface{.025f*z-.012f*x,normalized({.012f,1,-.025f})};};
        for (float turn:{.025f,-.025f}) {
            c.approach=approach(c.heading,turn);
            unsigned checks=0;
            c.collision_query=[&](const auto&,const auto&,Point3,Point3,bool,float dt)->std::optional<Contact>{
                ++checks;
                near(dt,.02f);
                return {};
            };
            Bus a(c),b(c);
            for (auto* bus:{&a,&b}) {
                checks=0;
                why="sentinel";
                if (!bus->rolling_start(4.5f,&why)) throw std::runtime_error(std::string(file)+" "+why);
                check(why.empty() && checks==1+bus->trailers().size(),"unexpected history sweep");
                verify(*bus,c,4.5f,turn);
                const auto rate=bus->trailers().back().coupling.yaw_rate;
                const auto rear=bus->trailers().back().position;
                const auto steering=bus->state().steer;
                bus->set_stop(3);
                bus->set_passengers(34);
                bus->step(.02f,{.steer=steering});
                const auto& tail=bus->trailers().back();
                near(length(tail.position-rear),.09,.008);
                near(tail.coupling.yaw_rate,rate,.01);
                check(tail.coupling.valid && length(tail.coupling.parent)<110000,"unsettled first road tick");
                bus->step(1,{.throttle=.55f,.steer=steering});
                bus->step(.5f,{.brake=.35f,.steer=-steering});
                check(!bus->state().surface_missing && bus->state().traction_ready && bus->state().distance>5,
                      "failed to continue duty");
            }
            check(a.machine().locals==b.machine().locals && a.machine().string_vars==b.machine().string_vars &&
                  a.machine().seed==b.machine().seed && a.state().transform().m==b.state().transform().m &&
                  a.trailers().back().transform().m==b.trailers().back().transform().m &&
                  a.trailers().back().coupling.yaw_rate==b.trailers().back().coupling.yaw_rate,
                  "nonrepeatable articulated handoff");
            std::cout<<file<<" replay, sections="<<a.trailers().size()+1<<" curvature="<<turn<<" passed\n";
        }
        const auto& initial=c.approach;
        c.approach=std::vector<Mat4>(initial.end()-8,initial.end());
        c.collision_query={};
        Bus short_lane(c);
        check(!short_lane.rolling_start(5,&why) && why.find("continuous")!=std::string::npos &&
              short_lane.trailer()->speed==0 && short_lane.state().parking_brake,"short approach accepted");
    }
}

int fleet(const Content& game,float speed) {
    int files=0,accepted=0,linked=0,manual=0,declined=0,failed=0;
    for (std::string line;std::getline(std::cin,line);) {
        if (!line.starts_with("controlled\t") && !line.starts_with("single-door\t")) continue;
        const auto first=line.find('\t')+1;
        const auto path=line.substr(first,line.find('\t',first)-first);
        ++files;
        try {
            auto c=config(game,path);
            c.approach=approach(c.heading);
            Bus bus(c);
            if (bus.trailer()) ++linked;
            if (bus.state().manual) {
                check(!bus.rolling_start(speed),"unsupported acceptance");
                ++manual;
                continue;
            }
            std::string why;
            if (!bus.rolling_start(speed,&why)) {
                std::cout<<"parked\t"<<path<<'\t'<<why<<'\n';
                ++declined;
                continue;
            }
            verify(bus,c,speed);
            const auto& s=bus.state();
            const auto rpm=s.rpm;
            const auto gear=s.transmission_gear;
            bus.step(.02f,{});
            const auto next=s.speed;
            bus.step(1,{.throttle=.5f});
            check(s.traction_ready && !s.parking_brake && s.gear==Gear::Drive && std::isfinite(s.speed) &&
                  std::abs(next-speed)<.16f,"drive after handoff");
            std::cout<<"rolling\t"<<path<<'\t'<<gear<<'\t'<<rpm<<'\t'<<next<<'\t'<<s.speed<<'\t'
                     <<bus.machine().unhandled.size()<<'\t'<<s.engine_on<<'\n';
            ++accepted;
        } catch (const std::exception& e) {
            ++failed;
            std::cerr<<path<<'\t'<<e.what()<<'\n';
        }
    }
    std::cerr<<"files="<<files<<" rolling="<<accepted<<" linked="<<linked<<" manual="<<manual
             <<" parked="<<declined<<" failed="<<failed<<'\n';
    return failed || !accepted ? 1 : 0;
}
} // namespace

int main(int argc,char** argv) try {
    if (argc!=2 && (argc!=4 || std::string_view(argv[2])!="--fleet"))
        throw std::invalid_argument("expected installation root and optional --fleet METRES_PER_SECOND");
    Content game(argv[1]);
    if (argc==2) {
        const auto result=d92(game);
        selector(game);
        hybrid(game);
        articulated(game);
        return result;
    }
    const auto speed=std::stof(argv[3]);
    if (!(speed>0 && speed<=13.4f)) throw std::invalid_argument("expected speed in (0,13.4]");
    return fleet(game,speed);
} catch (const std::exception& e) {
    std::cerr<<"Rolling handoff failed: "<<e.what()<<'\n';
    return 1;
}
