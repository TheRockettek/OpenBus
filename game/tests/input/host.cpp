#include "platform/platform.hpp"
#include "../app/rig.hpp"
#include <cstdlib>

namespace openbus::test {
void verify_hardware(Options options,SDL_Window* window,const fs::path& path) {
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type=SDL_JOYSTICK_TYPE_WHEEL;
    desc.naxes=4;desc.nbuttons=14;desc.nhats=1;
    desc.name="Bus controls test";
    auto id=SDL_AttachVirtualJoystick(&desc);
    check(id!=0,"attach input test wheel");
    auto joy=std::unique_ptr<SDL_Joystick,decltype(&SDL_CloseJoystick)>(SDL_OpenJoystick(id),SDL_CloseJoystick);
    check(bool(joy),"open input test wheel");
    const auto folder=fs::absolute(path).string()+"-input-"+std::to_string(SDL_GetTicksNS());
    platform::set_environment("XDG_CONFIG_HOME",folder);
    const auto profile=fs::path(folder)/"omsi-native/controls.conf";
    const auto bus="CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus";
    if(fs::is_regular_file(options.root/"Vehicles"/bus)) {
        options.bus=bus;
        options.manual=true;
    }
    int count=0;
    auto* ids=SDL_GetJoysticks(&count);
    int ordinal=0;
    while(ordinal<count && ids[ordinal]!=id) ++ordinal;
    SDL_free(ids);
    check(ordinal<count,"active controller enumeration");
    auto axis=[&](int i,int v) {
        check(SDL_SetJoystickVirtualAxis(joy.get(),i,static_cast<Sint16>(v)),"move wheel axis");
        SDL_UpdateJoysticks();
    };
    for(int i=1;i<=3;++i) axis(i,32000);
    options.controls="none";
    options.range=250;
    Rig rig(options,window);
    auto pump=[&] {
        SDL_UpdateJoysticks();
        SDL_Event e{};
        while(SDL_PollEvent(&e)) {
            if(e.type==SDL_EVENT_JOYSTICK_BUTTON_DOWN || e.type==SDL_EVENT_JOYSTICK_BUTTON_UP ||
               e.type==SDL_EVENT_JOYSTICK_HAT_MOTION || e.type==SDL_EVENT_JOYSTICK_REMOVED)
                rig.input.event(e);
        }
    };
    auto press=[&](int index,bool down) {
        check(SDL_SetJoystickVirtualButton(joy.get(),index,down),"move wheel button");
        pump();
    };
    auto wait=[&](int ticks) {
        for(int n=0;n<ticks;++n) {
            const auto axes=rig.input.controls(tick);
            rig.advance(1,axes);
        }
    };
    auto go=[&](std::string_view action) {
        rig.key(SDL_SCANCODE_HOME);
        for(auto a:input::actions()) {
            if(a==action) return;
            rig.key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("missing input action");
    };
    rig.key(SDL_SCANCODE_KP_MULTIPLY);
    check(rig.ui.configuring && rig.ui.frozen(),"open devices");
    for(int i=0;i<ordinal;++i) rig.key(SDL_SCANCODE_PAGEDOWN);
    render::Frame frame;
    frame.width=1152;frame.height=675;
    rig.input.draw_setup(frame);
    check(std::ranges::any_of(frame.ui.items,[](const auto& i){return i.text=="Bus controls test";}),
          "device panel has virtual wheel");
    rig.key(SDL_SCANCODE_RETURN);
    rig.key(SDL_SCANCODE_RETURN); // no movement, stays at first step
    axis(0,28000);rig.key(SDL_SCANCODE_RETURN);
    axis(0,-31900);rig.key(SDL_SCANCODE_RETURN);
    axis(0,0);
    for(int i=1;i<=3;++i) {
        rig.key(SDL_SCANCODE_DOWN);
        rig.key(SDL_SCANCODE_RETURN);
        axis(i,-32000);rig.key(SDL_SCANCODE_RETURN);
        axis(i,32000);
    }
    rig.key(SDL_SCANCODE_TAB);
    go("parking");
    rig.key(SDL_SCANCODE_RETURN);
    press(2,true);press(2,false);
    go("gear1");
    rig.key(SDL_SCANCODE_RETURN);
    press(8,true);press(8,false);
    go("parking");
    rig.key(SDL_SCANCODE_K);
    rig.key(SDL_SCANCODE_F12); // reserved, remains in capture mode
    rig.key(SDL_SCANCODE_U);
    rig.key(SDL_SCANCODE_S);
    if(rig.ui.configuring) {
        frame.ui.items.clear();
        rig.input.draw_setup(frame);
        for(const auto& i:frame.ui.items) if(!i.text.empty()) std::cerr<<"setup: "<<i.text<<'\n';
    }
    check(!rig.ui.configuring && !rig.ui.frozen() && rig.sim.frame==0,"save device settings while paused");
    check(rig.ui.hints.format("{parking} {lights}")=="U Unbound","applied profile updates hints and removes shadowed defaults");
    const auto saved=input::Profile::load(profile);
    check(saved.devices.size()==1 && saved.devices.front().axes.size()==4 &&
          saved.devices.front().buttons.size()==2 && saved.keys.size()==1 && saved.keys.front().scancode=="U",
          "profile saved measured ranges, wheel bindings and keyboard override");
    axis(0,28000);axis(1,0);axis(2,32000);axis(3,-32000);
    auto v=rig.input.controls(tick);
    check(v.steer==-1 && v.throttle>.47f && v.throttle<.5f && v.brake==0 && v.clutch==1,
          "calibrated axis mapping");
    axis(0,0);axis(1,32000);axis(2,-32000);
    if(options.manual) {
        press(8,true);
        wait(60);
        check(rig.sim.state().manual_gear==1,"H pattern selects gear once clutch is down");
        press(8,false);
        check(rig.sim.state().manual_gear==0,"H pattern release selects neutral");
    }
    press(2,true);press(2,false);
    wait(40);
    check(!rig.sim.state().parking_brake,"wheel parking brake");
    rig.key(SDL_SCANCODE_U);rig.key(SDL_SCANCODE_U,false);
    wait(40);
    check(rig.sim.state().parking_brake,"bound physical key");
    wait(8);
    rig.key(SDL_SCANCODE_KP_MULTIPLY);
    rig.key(SDL_SCANCODE_DELETE);
    rig.key(SDL_SCANCODE_ESCAPE);
    axis(0,-31900);
    check(rig.input.controls(tick).steer==1,"cancel leaves saved axis active");
    auto journal=fs::path(folder)/"wheel.omsi";
    rig.run.save(journal);
    check(SDL_DetachVirtualJoystick(id),"detach wheel");
    pump();
    check(rig.ui.paused && rig.input.controls(tick).steer==0,"disconnect pauses and releases inputs");
    Options restore;
    restore.root=options.root;
    restore.resume=journal;
    prepare_resume(restore);
    Journey replay(restore);
    check(replay.sim.frame==rig.sim.frame && replay.sim.state().parking_brake,
          "hardware input replayed without physical controller");
    std::cout<<"Live calibration, controls save, device selection, remap, unplug and replay passed\n";
}
} // namespace openbus::test
