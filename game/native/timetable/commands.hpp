#pragma once
#include "project.hpp"

namespace openbus::timetable {

Date parse_date(std::string_view yyyy_mm_dd);
float parse_time(std::string_view seconds_or_clock);
unsigned parse_days(std::string_view mask_or_names);
std::string clock_label(float seconds);
std::string_view command_help();

// A script is transactional. It can leave an incomplete draft to edit.
// Validation is mandatory before publishing a project or TTData directory.
void apply(Project&,std::string_view commands);

} // namespace openbus::timetable
