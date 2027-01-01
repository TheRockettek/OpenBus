#pragma once

#include <array>
#include <string_view>

namespace openbus::vehicle {
// Dynamic interior passenger information speakers in the installed
// scripts. Exterior route calls, special messages and beeps have
// independent triggers and must never inherit the next stop's clip.
inline constexpr std::array<std::string_view,4> stop_speakers{
    "ev_ibis_ansagen","ev_efad_ansage","msid_announcement","nextstop_announcement"
};
} // namespace openbus::vehicle
