#pragma once

#include "audio.hpp"

namespace openbus::audio::detail {

inline constexpr std::size_t ambient_limit=16;

// Environmental playback accepts local effects through static graph
// references. Music, playlists and dynamic scenery paths stay unbound.
bool excluded_sound(std::string_view name);

struct Replacement {
    std::filesystem::path graph_owner,controller;
};

// Only after an installed scenery object fails to resolve its [sound].
Replacement alternate_scenery(const Content&,const std::filesystem::path& root,
                              const std::filesystem::path& object);

struct AmbientState {
    Machine vm;
    std::uint64_t id=0;
    std::uint16_t profile=0;
    double last_time=0,script_time=0;
    float last_clock=0;
    int last_signal=-1;
    bool active=false,failed=false;

    bool matches(const Emitter& object) const;
    bool continuous(const Machine& host,double now) const;
    void assign(const Emitter& object);
    bool run(const Emitter& object,const Program* program,const Machine& host,double now,
             unsigned interval,std::uint64_t& calls,
             std::function<void(std::string_view,std::string_view)> receiver);
};

} // namespace openbus::audio::detail
