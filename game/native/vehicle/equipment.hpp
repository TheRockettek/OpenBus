#pragma once
#include "vehicle.hpp"

namespace openbus::vehicle::detail {

// Model variants use a mixture of latching switches, momentary
// rocker switches and stepped levers. Never write the script outputs
// here. The VM and suspension solver publish the actual result.
class EquipmentController {
    const Program& program;
    Machine& vm;
    const State& state;
    const char* lower=nullptr;
    const char* raise=nullptr;
    const char* request=nullptr;
    int pressed_value=1;
    int hold_ticks=0;
    std::string release;
    int remaining=0;
    enum class Retarder { None, Direct, Rocker, Lever, Electric, LeverJp };
    Retarder retarder=Retarder::None;
    const char* lever=nullptr;
    int stages=0;
    int ranges=0;
    bool selectable=false;
    bool sliding=false, dragging=false;
    bool auxiliary=false, aux_pressed=false, own_stop=false;
    int aux_return=0;

    bool uses(const char* button,const char* name, Instruction::Kind kind) const;
    float read(const char* name) const;
    bool send(const std::string& name);
    bool start_auxiliary();
    void end_auxiliary();
    bool requested() const;
    int position() const;
    bool kneel(bool down);
    bool retard(int direction);
    bool range(int selected);

public:
    EquipmentController(const Program&,Machine&,const State&,ScriptPolicy);
    Equipment snapshot() const;
    bool uses_auxiliary() const {return auxiliary;}
    bool command(std::string_view name);
    void after_frame(int ticks=1);
};
} // namespace openbus::vehicle::detail
