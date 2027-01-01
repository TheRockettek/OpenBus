#pragma once

#include "content.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace openbus::driver {

// ODR counters retain the source units. A profile is never written back.
struct Original {
    std::filesystem::path file;
    std::string name,gender;
    std::chrono::year_month_day birthday{},hired{};
    std::uint32_t stops{},late{},early{},hectometres{};
    std::uint32_t crashes{},hit_and_run{},severe{},pedestrians{};
    std::uint32_t tickets{},passengers{},comfort{},ticket_count{},ticket_points{};
    double cash{},style{};
    std::map<std::string,std::uint64_t> vehicles;
    static Original load(const Content&,const std::filesystem::path& filename);
};
std::vector<std::filesystem::path> profiles(const Content&);

// Monotonic counters for one native journey, including any entry resets.
// The summary stores travel in metres and money in integer minor units.
struct Drive {
    std::string id,date,map,bus,number,line,currency;
    unsigned decimals=2;
    std::uint64_t ticks{},automatic{},moving{},resets{};
    std::uint64_t stops{},early{},late{},waypoints{},boarded{},alighted{},sold{},mistakes{};
    std::int64_t revenue{};
    std::uint64_t impacts{},signals{},red{},overspeed{},braking{},turns{},unsafe_doors{};
    double metres{},peak_kmh{},overspeed_seconds{};
    bool complete=false;
    bool operator==(const Drive&) const = default;
};

// Hysteresis groups sustained motion into discrete comfort events.
class Motion {
    bool braking=false,turning=false,open=false;
public:
    void step(Drive&,float speed,float acceleration,float curvature,float door,bool automatic);
};

enum class Punctuality { OnTime, Early, Late, Pass };
Punctuality classify(float delay,bool waypoint);
std::string_view label(Punctuality);

struct Totals {
    std::uint64_t completed{},ticks{},moving{},automatic{},stops{},early{},late{},waypoints{},boarded{},sold{};
    std::uint64_t impacts{},signals{},red{},overspeed{},braking{},turns{},unsafe_doors{};
    double metres{},peak_kmh{},overspeed_seconds{};
    std::map<std::string,double> buses,maps;
    std::map<std::pair<std::string,unsigned>,std::int64_t> cash;
};

struct Book {
    // The source key is a single ODR filename or a user-selected display
    // name. No original dates, portraits or original statistics are copied.
    std::string profile;
    std::vector<Drive> entries;
    static Book read(const std::filesystem::path&);
    static bool header(std::string_view);
    std::string encode() const;
    bool update(const Drive& entry);
    Totals total() const;
};
bool valid_id(std::string_view value);
std::string new_id();
void validate_name(std::string_view value);

} // namespace openbus::driver
