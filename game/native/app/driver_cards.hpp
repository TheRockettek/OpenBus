#pragma once

#include "options.hpp"
#include "driver/records.hpp"

namespace openbus::app {

// The slot identity and logbook stay stable across display name changes.
// The portrait is raw private RGBA data. No external path is stored.
struct DriverCard {
    std::string id,name,marker,birthday,hired;
    std::shared_ptr<const Image> portrait;
    std::uint64_t revision=0;
    // Browser rows may omit 64 KiB of portrait data. They must be reopened
    // before the full record can be selected or replaced.
    bool portrait_pending=false,archived=false;
    std::string identity() const {return "card-"+id;}
    static DriverCard create(std::string name,std::chrono::year_month_day hired);
    static DriverCard find(const Content&,std::string_view name_or_id);
    static std::vector<DriverCard> list(const Content&);
    static DriverCard load(const fs::path&,bool with_portrait=true);
    void validate() const;
    void image(const fs::path&);
    void save(const Content&);
    fs::path logbook(const Content&) const;
    void select(const Content&,Options&) const;
};

void remember_driver(const Content&,const Options&);
bool resolve_cards(Options&);

} // namespace openbus::app
