#pragma once

#include <optional>

namespace openbus {

// Typed inputs for the installed dashboard. Never hand the VM a list of
// variable names or executable commands from a saved situation.
struct CabInstruments {
    struct Glass { float front,normal,wiped; };
    std::optional<double> odometer_km;
    std::optional<Glass> rain;
    bool parking_lights=false;
    bool battery_only=false;
    std::optional<float> fuel_litres;
    std::optional<int> ibis_target_only;

    bool valid() const {
        auto unit=[](float value){return value>=0 && value<=1;};
        return (!odometer_km || (*odometer_km>=0 && *odometer_km<=1e12)) &&
               (!rain || (unit(rain->front) && unit(rain->normal) && unit(rain->wiped))) &&
               (!fuel_litres || (*fuel_litres>0 && *fuel_litres<=10000)) &&
               (!ibis_target_only || (*ibis_target_only>0 && *ibis_target_only<=999999));
    }
};

} // namespace openbus
