#include "vehicle/feedback/wheel.hpp"

#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::vehicle;
using namespace openbus::vehicle::wheel;
void check(bool ok,const char* msg) {if (!ok) throw std::runtime_error(msg);}

struct Tracker {
    int slots=3;
    Uint32 mask=SDL_HAPTIC_SPRING|SDL_HAPTIC_FRICTION|SDL_HAPTIC_SINE;
    std::map<int,SDL_HapticEffect> playing;
    int opened=0,created=0,updates=0,runs=0,stopped=0;
    bool error=false;
};

struct VirtualDevice:Device {
    Tracker& t;
    explicit VirtualDevice(Tracker& tracker):t(tracker) {++t.opened;}
    Uint32 features() const override {return t.mask;}
    int capacity() const override {return t.slots;}
    SDL_HapticEffectID create(const SDL_HapticEffect& e) override {
        check(t.playing.size()<static_cast<unsigned>(t.slots),"effect allocation exceeded device capacity");
        const int id=t.created++; // zero is a valid SDL effect ID
        t.playing.emplace(id,e);
        return id;
    }
    bool update(SDL_HapticEffectID i,const SDL_HapticEffect& e) override {
        t.playing.at(i)=e;
        ++t.updates;
        return !t.error;
    }
    bool run(SDL_HapticEffectID i) override {
        check(t.playing.contains(i),"start without upload");
        ++t.runs;
        return !t.error;
    }
    void release(SDL_HapticEffectID i) override {
        check(t.playing.erase(i)==1,"duplicate release");
        ++t.stopped;
    }
};

void test() {
    SDL_VirtualJoystickDesc wheel{};
    SDL_INIT_INTERFACE(&wheel);
    wheel.type=SDL_JOYSTICK_TYPE_WHEEL;
    wheel.naxes=2;
    wheel.name="OMSI native virtual feedback fixture";
    const auto id=SDL_AttachVirtualJoystick(&wheel);
    const auto spare=SDL_AttachVirtualJoystick(&wheel);
    check(id && spare,"attach virtual wheels");
    input::Devices devices(input::Profile{});
    unsigned index=0;
    while (index<devices.ports().size() && devices.ports()[index].id!=id) ++index;
    check(index<devices.ports().size(),"wheel missing from SDL");
    const auto& p=devices.ports().at(index);
    input::Profile profile;
    profile.devices.push_back({p.guid,p.ordinal,{{input::Axis::Steering,0,30000,1000,-19000,0,1}},{}});
    devices.configure(profile);
    Tracker t;
    auto factory=[&](SDL_JoystickID which) {
        check(which==id,"feedback routed to wrong wheel");
        return std::make_unique<VirtualDevice>(t);
    };
    Adapter adapter(devices,index,factory);
    Feedback f{.25f,.5f,-.5f,.125f,.0625f,80500};
    adapter.update(devices,f,false,0);
    adapter.update(devices,{},true,0);
    check(t.opened==0 && t.playing.empty(),"disabled or idle actuator");
    adapter.update(devices,f,true,1);
    check(t.opened==1 && t.created==3 && t.runs==3 && t.updates==0,"first effects");
    const auto& spring=t.playing.at(0).condition;
    const auto& drag=t.playing.at(1).condition;
    const auto& sine=t.playing.at(2).periodic;
    check(spring.type==SDL_HAPTIC_SPRING && spring.left_coeff[0]==8192 && spring.right_coeff[0]==8192 &&
          spring.left_sat[0]==32768 && spring.right_sat[0]==32768 && !spring.left_sat[1] &&
          spring.center[0]==15500 && spring.direction.type==SDL_HAPTIC_STEERING_AXIS,
          "spring conversion with reversed calibration");
    check(drag.type==SDL_HAPTIC_FRICTION && drag.left_coeff[0]==4096 && drag.right_coeff[0]==4096 &&
          drag.left_sat[0]==65535 && drag.center[0]==0,"drag conversion");
    check(sine.type==SDL_HAPTIC_SINE && sine.period==81 && sine.magnitude==2048 &&
          sine.direction.type==SDL_HAPTIC_STEERING_AXIS,"period in milliseconds");
    check(spring.length==180 && drag.length==180 && sine.length==180,"finite actuator commands");
    adapter.update(devices,f,true,30);
    check(t.runs==3 && !t.updates,"unnecessary refresh");
    f.centre=0;
    adapter.update(devices,f,true,40);
    check(t.runs==3 && t.updates==1 && spring.center[0]==1000,"neutral and changed spring");
    adapter.update(devices,f,true,81);
    check(t.runs==6 && t.updates==1,"watchdog refresh");
    SDL_Event e{};
    e.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    adapter.event(e);
    adapter.update(devices,f,true,90);
    check(t.stopped==3 && t.playing.empty(),"focus loss left effects active");
    e.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    adapter.event(e);
    f.vibration=0;
    adapter.update(devices,f,true,100);
    check(t.playing.size()==2,"muted periodic effect");
    adapter.update(devices,f,false,110);
    check(t.playing.empty() && t.stopped==5,"session pause");
    t.slots=1;
    f.vibration=1;
    adapter.update(devices,f,true,120);
    check(t.playing.size()==1 && t.playing.begin()->second.type==SDL_HAPTIC_SPRING,"limited effect slots");
    f.spring=0;
    adapter.update(devices,f,true,130);
    check(t.playing.size()==1 && t.playing.begin()->second.type==SDL_HAPTIC_FRICTION,"released slot reuse");
    t.mask=SDL_HAPTIC_SINE;
    f.period_us=1;
    adapter.update(devices,f,true,140);
    check(t.playing.size()==1 && t.playing.begin()->second.periodic.period==1,"single sine device");
    e.type=SDL_EVENT_JOYSTICK_REMOVED;
    e.jdevice.which=spare;
    adapter.event(e);
    check(adapter.selected()==id && t.playing.size()==1,"unrelated device removal");
    e.jdevice.which=id;
    adapter.event(e);
    adapter.update(devices,f,true,150);
    check(!adapter.selected() && t.playing.empty() && t.opened==1,"removal did not disarm");
    {
        Adapter failure(devices,index,factory);
        t.error=true;
        failure.update(devices,f,true,160);
        check(!failure.selected() && t.playing.empty(),"failed playback did not disarm");
        t.error=false;
    }
    {
        Adapter changing(devices,index,factory);
        changing.update(devices,f,true,170);
        check(t.playing.size()==1,"new session");
        devices.configure(input::Profile{});
        changing.update(devices,f,true,180);
        check(t.playing.empty() && !changing.selected(),"unmapped steering still armed");
    }
    devices.configure(profile);
    {
        Adapter owned(devices,index,factory);
        owned.update(devices,f,true,190);
        check(t.playing.size()==1,"last virtual upload");
    }
    check(t.stopped==t.created && t.playing.empty(),"owner destruction");
    check(SDL_DetachVirtualJoystick(id),"detach selected wheel");
    devices.scan();
    adapter.update(devices,f,true,200);
    check(t.playing.empty(),"numeric port inherited by another wheel");
    check(SDL_DetachVirtualJoystick(spare),"detach spare");
}
}
int main() try {
    check(SDL_Init(SDL_INIT_JOYSTICK),SDL_GetError());
    test();
    SDL_Quit();
    std::cout<<"Virtual steering feedback passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    SDL_Quit();
    return 1;
}
