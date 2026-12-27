#pragma once

#include "options.hpp"
#include "situation/situation.hpp"

namespace openbus::app {

// Host-level weather data. Every field has a representation in the
// native journal, even when the host has no screen and no audio device.
struct Atmosphere {
    Climate air;
    float cloud=.39f,rain=0,temperature=18;
    static Atmosphere current(const Options& o) {return {o.climate,o.cloud,o.rain,o.temperature};}
    static Atmosphere preset(const situation::Weather&);
    void apply(Options&) const;
    bool snow() const;
    float visible_range() const;
    float speed() const;
    float bearing() const;
    void wind(float speed_mps,float from_deg);
    std::string encode() const;
    static Atmosphere decode(std::string_view);
    void validate() const;
    bool extended() const;
    void save(const Content&,const fs::path&) const;
    static Atmosphere user_file(const fs::path&);
};

struct CloudLayer {
    std::string name;
    fs::path texture;
    float size=0;
    bool overcast=false;
};
std::vector<CloudLayer> cloud_types(const Content&);
const CloudLayer* cloud_type(std::span<const CloudLayer>,std::string_view);
void apply_weather(const Atmosphere& preset,Options&);
void resolve_wind(Options&);
void describe_weather(const Atmosphere&,const CloudLayer*,std::ostream&);
} // namespace openbus::app
