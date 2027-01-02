#pragma once

#include "session.hpp"

namespace openbus::app {

struct FleetRecord {
    fs::path bus;
    std::string group,number,registration,paint;
    int first{},last{};
    std::string hof;
    bool active(std::chrono::year_month_day date) const;
};

std::vector<FleetRecord> read_fleet(const Content& content,const fs::path& file);

// A small cache of the visual metadata for local scheduled services. Each
// vehicle moves on the timetable driver's transform, with a cached, isolated display-script snapshot.
class Fleet {
public:
    struct Unit {
        std::shared_ptr<const assets::Model> model;
        const assets::Livery* paint=nullptr;
        std::unordered_map<std::string,Text> signs;
        Numbers variables;
        std::vector<std::shared_ptr<const Image>> scripts;
        std::string run;
        float wheel=0;
        bool substitute=false;
        mutable std::optional<render::Color> map_color;
        std::optional<passengers::Seat> driver;
        // Replacing a trip also replaces its sign images, materials and pose.
        assets::InstanceLayout pose;
        std::vector<render::Draw> parts;
        std::map<fs::path,std::shared_ptr<const Image>> images;
    };
    explicit Fleet(Session&);
    std::shared_ptr<const assets::Model> remote_model(const RemoteBus&);
    // Resolve once when a remote vehicle appears or changes. The caller
    // supplies a trusted local match and retains the result until departure.
    // A null result leaves only the marker.
    std::shared_ptr<const assets::Model> remote_model(
        std::string_view player_id, std::shared_ptr<const assets::Model> local_match = {});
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
    bool roster_loaded=false;
    void load_roster();
    std::optional<std::vector<fs::path>> remote_candidates;
    std::optional<std::map<std::string,fs::path>> local_models;
    std::vector<FleetRecord> records;
    std::map<fs::path,Type> types;
    std::map<std::uint32_t,Unit> units;
    std::map<fs::path, std::optional<Program>> programs;
    std::map<fs::path, Depot> depots;
    std::map<std::string, fs::path> shared_hofs;
    VehicleHost font_host;
    fs::path find_hof(const fs::path&, std::string);
    void set_destination(Unit&, const ScheduledBus&, const std::string& hof);
    const Type& load(const fs::path&);
    Unit choose(const ScheduledBus&);
};

} // namespace openbus::app
