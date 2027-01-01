#pragma once

#include "data_reader.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <set>
#include <vector>

namespace openbus::navigation {

// Bits 0..6 represent Monday to Sunday. Bit 7 is for public holidays.
// Bits 8 and 9 enable normal school weeks and school holidays respectively.
inline bool runs_on(int mask,std::chrono::sys_days date,bool holiday,bool school_break) {
    const unsigned weekday=std::chrono::weekday(date).iso_encoding()-1;
    const unsigned bit=holiday ? 7u : weekday;
    const auto days=static_cast<unsigned>(mask);
    const auto term=school_break ? 512u : 256u;
    return (days&(1u<<bit)) && (!(days&768u) || (days&term));
}

// Independent of the scheduler so rendering a map with no active AI
// vehicles can still use the same public and school holiday rules.
class Calendar {
    using Day=std::chrono::sys_days;
    std::set<Day> holidays;
    std::vector<std::pair<Day,Day>> breaks;

    static Day date_field(data::Reader& file) {
        using namespace std::chrono;
        const auto n=file.integer();
        year_month_day ymd{year{static_cast<int>(n/10000)},month{n/100%100},day{n%100}};
        if(n>99991231 || !ymd.ok()) file.fail("invalid school or public holiday");
        return Day(ymd);
    }
public:
    // An empty path selects a map without a holiday file. Replace the
    // current data only after the whole file has been read successfully.
    void load(const std::filesystem::path& path) {
        Calendar next;
        if(!path.empty()) {
            data::Reader in(path);
            std::string tag;
            while(in.tag(tag)) {
                if(tag=="[holiday]") next.holidays.insert(date_field(in));
                else if(tag=="[holidays]") {
                    const auto from=date_field(in),to=date_field(in);
                    if(to>=from) next.breaks.emplace_back(from,to);
                }
            }
        }
        *this=std::move(next);
    }
    bool holiday(Day day) const { return holidays.contains(day); }
    bool vacation(Day day) const {
        return std::any_of(breaks.begin(),breaks.end(),[&](const auto& range) {
            return range.first<=day && day<=range.second;
        });
    }
    bool valid(int mask,Day day) const { return runs_on(mask,day,holiday(day),vacation(day)); }
};

struct ServiceTime {
    int day{}; // signed days relative to the selected world date
    double elapsed{}; // signed seconds relative to the scheduled departure
};

// Pick the most recent occurrence whose approach window has opened. Both
// timetable endpoints are seconds on the *service day* and may exceed 24h.
inline std::optional<ServiceTime> service_time(double clock,double departure,double arrival,
                                               double lead=12,double tail=15) {
    if (!std::isfinite(clock+departure+arrival+lead+tail) || arrival<departure || lead<0 || tail<0)
        return {};
    const double day=std::floor((clock-departure+lead)/86400.);
    if(std::abs(day)>1000000) return {};
    const double elapsed=clock-(departure+day*86400.);
    if (elapsed>arrival-departure+tail) return {};
    return ServiceTime{static_cast<int>(day),elapsed};
}
} // namespace openbus::navigation
