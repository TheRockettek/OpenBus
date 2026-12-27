#pragma once

#include "vehicle.hpp"

#include <array>

namespace openbus::vehicle::detail {

// Decodes cab button names against the compiled controls. All editing,
// validation, display formatting and printer timing remain script-owned.
class TerminalController {
    const Program& program;
    Machine& vm;
    VehicleHost& host;
    State& state;
    std::array<std::string,12> fare_keys{};
    std::uint16_t fare_mask=0;
    std::vector<std::string> releases;
    bool ibis=false, efad=false, printer=false;
    bool ticketer=false, afr4=false, atron=false, wayfarer=false;
    bool vix=false, ycv=false;
    int efad_confirmation=-1;
    int number(const char*,int fallback=0) const;
    std::string display(const char*) const;
    void adopt_ibis(int previous_mode);

public:
    TerminalController(const Program&,Machine&,VehicleHost&,State&);

    Terminal snapshot() const;
    void warm_start(const Config&,const std::function<void()>& tick);
    std::string button(std::string_view logical);
    int mode() const;
    bool linked_controls() const;
    void pressed(const std::string& button,int previous_mode,bool logical);
    void after_frame();
};
} // namespace openbus::vehicle::detail
