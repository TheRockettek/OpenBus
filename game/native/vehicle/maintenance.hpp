#pragma once

#include "vehicle.hpp"

namespace openbus::vehicle::detail {

// Keep the installed script in charge of consumption, pump rate, faults,
// billable repair duration and any resets. A UI query cannot run a
// trigger on the live VM or advance its pseudo-random sequence.
class MaintenanceController {
    const Program& program;
    Machine& vm;
    const State& state;
    const Spec& spec;
    std::function<bool(const Mat4&,Point3,Point3)> depot;
    float callout=10;
    float capacity=0;
    bool pump=false,refuelling=false,repair=false,quote=false;
    bool account=false;
    bool washing=false,wash_script=false;
    float starting_level=0,starting_use=0,previous_level=0,previous_use=0;
    double level_carry=0,use_carry=0;
    std::vector<std::string> bulbs,quote_vars;
    std::vector<std::string> repair_vars,frame_inputs;
    bool on_depot() const;
    bool stationary() const;
    void surface_dirt();
    float estimate() const;
    float value(const std::string& name) const;
public:
    MaintenanceController(const Program&,Machine&,const State&,const Spec&,const Config&);
    Maintenance snapshot() const;
    bool set_fraction(float);
    bool command(MaintenanceAction);
    bool fault(std::string_view component);
    bool wash(bool active);
    void before_frame();
    void after_frame();
};

} // namespace openbus::vehicle::detail
