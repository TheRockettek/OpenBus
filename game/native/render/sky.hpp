#pragma once

#include "content.hpp"
#include "frame.hpp"

#include <chrono>

namespace openbus::render {

// Local time is the simulation's wall clock. A day number is independent
// of the host OS time zone, daylight-saving rules and system clock.
struct Site {
    using Day=std::chrono::sys_days;
    float latitude=52.50504f,longitude=13.278183f,utc_hours=1;
    struct Shift {
        Day first,last;
        float start,end,hours; // wall clock hours on the transition dates
    };
    std::vector<Shift> shifts;
    float daylight(Day date,float seconds) const;
    static Site read(const std::filesystem::path&);
};

struct Sky {
    using Date=std::chrono::year_month_day;
    using Curve=std::array<Point3,5>;
    Site site;
    float dawn=-18,daylight=10; // altitude at the two twilight boundaries
    Curve primary{},secondary{},diffuse{};
    std::array<std::filesystem::path,3> textures; // day, twilight, night
    std::filesystem::path moon_texture,sun_texture;
    std::shared_ptr<const StarCatalog> stars;
    std::vector<std::string> warnings;
    Sky();
    static Sky load(const Content&,const std::filesystem::path& map);
    float altitude(Date date,float seconds) const;
    Point3 interpolate(const Curve&,float elevation) const;
    Environment sample(Date date,float seconds,float cloud,float rain) const;
};

} // namespace openbus::render
