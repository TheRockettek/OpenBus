#pragma once

#include "options.hpp"

namespace openbus::app {

struct SavePreview {
    std::string name,map,bus,number,line,destination,date;
    int version=0,ticks=0,served=0,onboard=0;
    std::size_t tour=0,trip=0;
    bool automatic=false,valid=false;
    double distance=0,seconds=0;
    std::uintmax_t bytes=0;
    fs::file_time_type modified{};
};

// Read metadata only. A preview does not certify that replay will succeed.
SavePreview preview_journey(const fs::path& path);
void validate_slot(std::string_view name,bool partial=false);
fs::path slot_path(const Content&,std::string_view name,bool create);
std::vector<SavePreview> saved_journeys(const Content&);
bool resolve_slots(Options&);

} // namespace openbus::app
