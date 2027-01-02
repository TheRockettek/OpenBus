#pragma once

#include "options.hpp"
#include "driver/records.hpp"

namespace openbus::app {
class Session;
bool inspect_driver(const Content&,const Options&);

struct Visit {
    std::string stop;
    std::size_t index{};
    unsigned run{},boarded{},alighted{},onboard{};
    double elapsed{};
    float scheduled{},ready{},delay{};
    driver::Punctuality status{};
};

// Statistics reconstructed from live simulation events and replay alike.
// Only an explicit external logbook path enables persistent recording.
class DrivingReport {
    struct Counters {
        unsigned boarded{},alighted{},signals{},red{},overspeed{};
        double overspeed_seconds{};
        std::uint64_t sold{},mistakes{};
        std::int64_t revenue{};
    } carry;
    unsigned last_boarded=0,last_alighted=0;
    driver::Motion motion;
    std::string profile;
    void update(const Session&);
public:
    driver::Drive drive;
    std::vector<Visit> visits;
    std::string display_name;
    std::optional<driver::Original> original;
    driver::Totals previous;
    std::size_t previous_count{};
    void preview(const Content&,const Options&);
    void start(const Session&);
    void refresh(const Session&);
    void identify(Session&,const Options& choice);
    void reset(const Session&,bool new_trip=false);
    void step(const Session&,bool automatic,unsigned served,std::size_t index,float delay);
    void print() const;
    void commit(const Session&) const;
    std::string saved_profile() const {return drive.id.empty()?std::string{}:profile;}
};
} // namespace openbus::app
