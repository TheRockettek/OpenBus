#include "input/devices.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace openbus::input;
namespace {
void check(bool b,std::string_view what) {
    if(!b) throw std::runtime_error(std::string(what)+": "+SDL_GetError());
}
void test() {
    SDL_VirtualJoystickDesc wheel{};
    SDL_INIT_INTERFACE(&wheel);
    wheel.type=SDL_JOYSTICK_TYPE_WHEEL;
    wheel.naxes=4;
    wheel.nbuttons=14;
    wheel.nhats=1;
    wheel.name="Native test steering assembly";
    auto id=SDL_AttachVirtualJoystick(&wheel);
    check(id!=0,"virtual wheel");
    auto second=SDL_AttachVirtualJoystick(&wheel);
    check(second!=0 && second!=id,"second wheel");
    Devices devices(Profile{});
    std::size_t first=0;
    while(first<devices.ports().size() && devices.ports()[first].id!=id) ++first;
    check(first<devices.ports().size(),"device discovered");
    const auto& p=devices.ports().at(first);
    check(p.wheel && p.guid.size()==32 && p.axes==4 && p.buttons==14 && p.hats==1,"wheel identification");
    const auto target=p.guid+" "+std::to_string(p.ordinal);
    auto profile=Profile::parse(std::string(magic)+"\ndevice "+target+R"(
axis steer 0 -32768 0 32767 .01 1
axis throttle 1 32767 -32768 0 1
axis brake 2 32767 -32768 0 1
axis clutch 3 32767 -32768 0 1
button 0 horn
button 2 brake
button 8 gear1
button 9 gear2
hat 0 up next
hat 0 left left
key B request
)");
    devices.configure(profile);
    check(devices.claimed(id) && !devices.claimed(second) && devices.mapping(first),"selector and ordinal");
    auto* joy=p.joystick.get();
    for(int i=1;i<=3;++i) check(SDL_SetJoystickVirtualAxis(joy,i,32767),"initialize released pedal");
    check(SDL_SetJoystickVirtualAxis(joy,0,-32768),"initialize steering");
    SDL_UpdateJoysticks();
    const auto rest=devices.values(false);
    check(rest.brake==0 && rest.throttle==0 && rest.clutch==0 && rest.steering==-1,"idle values");
    check(SDL_SetJoystickVirtualAxis(joy,0,32767) && SDL_SetJoystickVirtualAxis(joy,1,0)
          && SDL_SetJoystickVirtualAxis(joy,2,30000) && SDL_SetJoystickVirtualAxis(joy,3,-32768),"pedal values");
    check(SDL_SetJoystickVirtualButton(joy,2,true),"digital foot brake");
    SDL_UpdateJoysticks();
    auto live=devices.values();
    check(live.steering==1 && live.brake==1 && live.clutch==1 && std::abs(live.throttle-.5f)<.001f,"live values");
    std::vector<std::string> events;
    auto signal=[&](std::string_view action,bool down) {events.push_back(std::string(action)+(down?"+":"-"));};
    auto dispatch=[&] {
        SDL_UpdateJoysticks();
        SDL_Event e;
        while(SDL_PollEvent(&e)) devices.handle(e,signal);
    };
    dispatch();
    check(SDL_SetJoystickVirtualButton(joy,0,true) && SDL_SetJoystickVirtualButton(joy,8,true) &&
          SDL_SetJoystickVirtualHat(joy,0,SDL_HAT_LEFTUP),"pressed wheel switches");
    dispatch();
    auto has=[&](const std::string& s){return std::ranges::find(events,s)!=events.end();};
    check(has("horn+") && has("gear1+") && has("next+") && has("left+"),"wheel and diagonal hat edges");
    check(SDL_SetJoystickVirtualButton(joy,8,false) && SDL_SetJoystickVirtualButton(joy,9,true) &&
          SDL_SetJoystickVirtualHat(joy,0,SDL_HAT_LEFT),"shift and rotate hat");
    dispatch();
    check(has("next-") && !has("left-") && has("gear1-") && has("gear2+"),"independent switch edges");
    SDL_Event key{};
    key.type=SDL_EVENT_KEY_DOWN;key.key.scancode=SDL_SCANCODE_B;key.key.down=true;
    check(devices.handle(key,signal) && has("request+"),"keyboard override");
    devices.release(signal);
    check(has("request-") && has("horn-") && has("gear2-") && has("left-"),"release on focus loss");
    profile.keys.push_back({"Escape","horn"});
    bool failed=false;
    try {devices.configure(profile);} catch(const std::invalid_argument&){failed=true;}
    check(failed && devices.claimed(id) && devices.assigned(SDL_SCANCODE_B),"reserved key leaves live profile intact");
    check(SDL_DetachVirtualJoystick(second) && SDL_DetachVirtualJoystick(id),"detach wheels");
    devices.scan();
    check(!devices.claimed(id) && !devices.warnings().empty() && devices.values().steering==0,"unplugged");
    auto replacement=SDL_AttachVirtualJoystick(&wheel);
    check(replacement!=0,"wheel reconnected");
    devices.scan();
    check(devices.claimed(replacement),"recover by stable identity");
    check(SDL_DetachVirtualJoystick(replacement),"release virtual wheel");
}
}
int main() try {
    check(SDL_Init(SDL_INIT_GAMEPAD),"initialize gamepad");
    struct Quit {~Quit(){SDL_Quit();}} quit;
    test();
    std::cout<<"SDL virtual wheel, pedals, hat, shifter, keyboard and reconnect passed\n";
} catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
