#include "input/profile.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace openbus::input;
namespace {
void check(bool b,std::string_view name) {
    if(!b) throw std::runtime_error(std::string(name));
}
void invalid(std::string_view line) {
    try {Profile::parse(std::string(magic)+"\ndevice wheel 0\n"+std::string(line));}
    catch(const std::invalid_argument&) {return;}
    throw std::runtime_error("unexpected valid binding "+std::string(line));
}
void test() {
    auto p=Profile::parse(R"(OMSI_NATIVE_CONTROLS 1
# Three USB controllers
device 123456789abcdef0123456789abcdef0 1
axis steer 0 16000 -2000 -28000 0.1 2
button 0 horn
button 1 front
hat 0 up next
hat 0 left trigger:button
device wheel 0
axis throttle 0 30000 -25000 0.02 1
axis brake 1 0 -32000 0 1
axis clutch 2 -29000 31000 0 1
device any 2
button 8 gearR
key "Left Shift" clutch
key H none
)");
    check(p.devices.size()==3 && p.devices[0].buttons.size()==4 && p.keys.size()==2,"decoded controls");
    check(p.devices[0].buttons[3].hat_mask==8 && p.keys[0].scancode=="Left Shift","hat and quoted key");
    const auto& steering=p.devices[0].axes[0];
    check(steering.convert(20000)==-1 && steering.convert(-31734)==1,"inverted asymmetric steering and clamp");
    check(steering.convert(-2000)==0 && steering.convert(-4450)==0 && steering.convert(-4700)>0,"steering dead zone");
    check(std::abs(steering.convert(7900)+.25f)<.0001f,"steering power curve");
    const auto& pedals=p.devices[1].axes;
    check(pedals[0].convert(32767)==0 && pedals[0].convert(30000)==0 && pedals[0].convert(-30000)==1,
          "inverted pedal");
    check(pedals[1].convert(32000)==0 && pedals[1].convert(-16000)==.5f,"split pedal");
    check(pedals[2].convert(1000)==.5f,"clutch travel");
    auto restored=Profile::parse(p.encode());
    check(restored.encode()==p.encode() && restored.devices[0].axes[0].convert(7900)==steering.convert(7900),
          "lossless profile conversion");
    check(Profile::parse(Profile::defaults().encode()).devices[0].axes.size()==1,"only default steering");
    check(Profile::parse("OMSI_NATIVE_CONTROLS 1\r\nkey F front # override\r\n").keys.size()==1,"CRLF comments");
    const auto installed=parse_omsi_keyboard(R"(
[game]
[entry]
throttle
72
1
[entry]
IBIS_8
72
4
[entry]
kw_standlicht_toggle
38
2
[entry]
view_set_driver
59
0
[entry]
cp_custom_switch
38
0
[entry]
kw_s_3
4
0
[entry]
automatic_R
56
0
[entry]
bus_duplicate
38
0
[entry]
debug_window
1
2
)");
    check(installed.keys.size()==7 && installed.skipped.size()==2 &&
          installed.keys[0].scancode=="Keypad 8" && installed.keys[0].action=="throttle" &&
          installed.keys[0].modifiers==0 && installed.keys[1].modifiers==2 &&
          installed.keys[2].modifiers==1 && installed.keys[3].scancode=="F1" &&
          installed.keys[4].action=="trigger:cp_custom_switch" &&
          installed.keys[5].action=="select-gear3" && installed.keys[6].action=="auto-reverse",
          "OMSI physical keys, modifiers, script events and conflict reporting");
    Profile imported;
    imported.keys=installed.keys;
    check(Profile::parse(imported.encode()).encode()==imported.encode(),
          "OMSI key chords survive native profile save");
    bool malformed=false;
    try { (void)parse_omsi_keyboard("[game]\n[entry]\nthrottle\n72\n"); }
    catch(const std::invalid_argument&) { malformed=true; }
    check(malformed,"truncated OMSI keyboard entry is rejected");
    Values v;
    v.hold("steer-left");v.hold("brake");
    v.merge(Axis::Steering,-.8f);v.merge(Axis::Steering,.4f);
    v.merge(Axis::Throttle,.2f);v.merge(Axis::Throttle,.7f);
    v.merge(Axis::Brake,.15f);v.merge(Axis::Clutch,.4f);
    check(v.brake==1 && v.left && !v.right && v.throttle==.7f && v.steering==-.8f && v.clutch==.4f,"merged axes");
    for(auto bad:{"axis steer 0 0 500 20000 0 1","axis steer 0 -30000 0 -5000 0 1",
                  "axis steer 0 -32769 0 31000 0 1","axis throttle 0 0 32768 0 1",
                  "axis brake -1 0 32767 0 1","axis brake 1 0 32767 nan 1","axis brake 1 0 32767 .02 inf",
                  "axis throttle 0 0 32767 .9 1","axis brake 0 0 -32768 0 0","device any -1",
                  "button 0 unknown","button 1 horn\nbutton 1 front","hat 0 w throttle","button 0 trigger:",
                  "device wheel 0","device 78 1","button 1 shift-down junk","hat 0 down trigger:bad/word",
                  "axis throttle 0 32767 -32768 0 1\naxis throttle 1 0 32767 0 1","key F front\nkey F rear"})
        invalid(bad);
}
}
int main() try {
    test();
    std::cout<<"Control calibration, mapping and persistence passed\n";
} catch(const std::exception& ex) {std::cerr<<ex.what()<<'\n';return 1;}
