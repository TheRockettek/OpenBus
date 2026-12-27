#pragma once

#include "session.hpp"

namespace openbus::app {

struct FleetRecord {
    fs::path bus;
    std::string group,number,registration,paint;
    int first{},last{};
    bool active(std::chrono::year_month_day date) const;
};

std::vector<FleetRecord> read_fleet(const Content& content,const fs::path& file);

// A small cache of the visual metadata for local scheduled services. Each
// vehicle moves on the timetable driver's transform, with no player VM.
class Fleet {
public:
    struct Unit {
        std::shared_ptr<const assets::Model> model;
        const assets::Livery* paint=nullptr;
        std::unordered_map<std::string,Text> signs;
        Numbers variables;
        std::string run;
        float wheel=0;
        bool substitute=false;
        mutable std::optional<render::Color> map_color;
        std::optional<passengers::Seat> driver;
    };
    explicit Fleet(Session&);
    Unit& update(const ScheduledBus&,float dt,bool night);
    fs::path source(std::uint32_t id) const {
        const auto unit=units.find(id);
        if(unit==units.end() || !unit->second.model) return {};
        return unit->second.model->info().source;
    }
    const Unit* unit(std::uint32_t id) const {
        const auto found=units.find(id);
        return found==units.end()?nullptr:&found->second;
    }
    // A copy of the visible identity, without retaining a unit across a tick.
    std::optional<FleetRecord> assignment(std::uint32_t id) const;
    void retain(std::span<const ScheduledBus>);
private:
    struct Type {
        std::shared_ptr<const assets::Model> model;
        bool loaded=false;
        std::optional<passengers::Seat> driver;
    };
    Session& sim;
    std::vector<FleetRecord> records;
    std::map<fs::path,Type> types;
    std::map<std::uint32_t,Unit> units;
    const Type& load(const fs::path&);
    Unit choose(const ScheduledBus&);
};

} // namespace openbus::app
