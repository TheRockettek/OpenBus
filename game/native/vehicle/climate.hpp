#pragma once

#include "vehicle.hpp"

namespace openbus::vehicle::detail {

class ClimateController {
    const Program& program;
    Machine& vm;
    const State& state;
    float wind_x=0, wind_z=0, amount=0;
    float outside_ratio=.5f;
    std::optional<float> dewpoint;
    bool owns_ratio=true, owns_precipitation=true;
    int washer_ticks=0;
    enum class Wipers { None, Switches, Sequenced, Rotary, Step, Signed, Positive, Chicago, Hamburg, Stalk, C2 };
    Wipers wipers=Wipers::None;
    const char* washer=nullptr;
    const char* stop=nullptr;
    bool coupled_interval=false, rotary_wiper=false;
    struct Dial {
        const char* button=nullptr;
        std::string field,base;
        bool horizontal=false;
        float units=0;
    };
    Dial fan,temperature,defrost;
    bool panel=false,fan_switch=false,mmc=false;
    bool chicago=false,screen=false,clayton=false,front_vent=false;
    const char* heater=nullptr;
    const char* heater_control=nullptr;
    const char* aircon=nullptr;
    const char* aircon_control=nullptr;
    std::vector<std::pair<std::string,int>> held;

    float read(const char* key) const;
    bool writes(const char* trigger,const char* field) const;
    void atmosphere();
    void exposure();
    void identify();
    void identify_wipers();
    int mode() const;
    bool wipe(int value);
    bool send(const std::string& button);
    bool pulse(const std::string& button,int ticks=0);
    Dial dial(const char* trigger,const char* field) const;
    bool turn(const Dial&,float adjustment);
    bool drag(const char* button,float x,float y);
    int vent_selector() const;
    bool ventilate(int direction);
public:
    ClimateController(const Program&,Machine&,const State&);
    void weather(float temperature,float rain,int condition);
    void humidity(float fraction);
    void dew(float temperature);
    void wind(float x,float z);
    void before_frame();
    void after_frame(int ticks=1);
    Climate snapshot() const;
    bool command(std::string_view logical);
};
} // namespace openbus::vehicle::detail
