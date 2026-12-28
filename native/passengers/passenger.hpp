#pragma once

#include "content.hpp"
#include "demand.hpp"
#include "waiting.hpp"
#include "vehicle/vehicle.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace openbus::passengers {

inline constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

// [AIPassFactor] applies to prospective boardings, before capacity limits.
// Map density and the arrival-time factor multiply demand before rounding.
unsigned demand(unsigned base,int percent=100,float map_factor=1,float short_time=1);

class Density {
public:
    static Density load(const Content&,const std::filesystem::path& map_or_global);
    float at(float seconds) const; // local wall time, wraps at midnight
    std::size_t size() const {return points.size();}
private:
    Curve points;
};

struct Seat {
    Point3 position{};         // cushion for seats, floor for standing positions
    float height = 0;          // cushion height above the floor
    float heading = 0;         // local radians, positive toward +X
    std::size_t point = none;  // nearest interior walking node
    std::size_t script_index = none; // original order, including drivers
    std::array<int,4> lights{-1,-1,-1,-1};
    bool trailer = false;
    std::size_t section = 0;
    bool seated() const { return height > 0; }
    Mat4 transform() const;
};

struct Door {
    std::size_t point = none;
    bool ticket_sale = true;
};

struct Link {
    std::size_t from = none, to = none;
    bool one_way = false;
    float room_height = 2, distance = 0;
    int step_sound = -1;
};

struct ServicePoint {
    Point3 position{};
    std::size_t point = none;
    float spread_x = 0, spread_z = 0;
    std::string attachment;
};

struct Layout {
    std::vector<Seat> seats, drivers;
    std::vector<Door> entries, exits;
    std::vector<Point3> points;
    std::vector<Link> links;
    std::vector<std::vector<std::string>> step_sounds;
    std::optional<ServicePoint> validator, ticket_sale, money, change;
    std::optional<std::size_t> next_vehicle, previous_vehicle;
    // A combined layout keeps each section's local coordinates. Indices
    // for seats, path points and links remain unique across all sections.
    std::size_t trailer_point = none, gangway = none;
    Point3 trailer_offset{}; // straight, level alignment for offline walking
    std::vector<std::size_t> point_sections, gangways;
    std::vector<Point3> section_offsets;
    std::size_t section(std::size_t point) const {
        return point < point_sections.size() ? point_sections[point] : 0;
    }
    bool in_trailer(std::size_t point) const { return point != none && point >= trailer_point; }
    // Door number per path point, from the front of the straight vehicle.
    // Nodes that are neither entries nor exits get zero.
    std::vector<std::size_t> door_map() const;
    static Layout load(const Content&, const std::filesystem::path& bus);
    static Layout linked(const Content&, const std::filesystem::path& bus);
};

struct Rider {
    std::uint64_t id = 0;
    Point3 position{};         // local foot or cushion position
    float heading = 0, cycle = 0;  // radians, gait phase in [0,1)
    bool walking = false, seated = false, alighting = false;
    bool trailer = false;       // true in every linked section
    bool buying = false;        // pending sale, no passenger position reserved yet
    std::size_t seat = none, link = none;
    std::size_t section = 0;    // head 0, trailers()[section-1] otherwise
    std::size_t waiting_place = none; // map position, separate from the vehicle seat index
    float waiting_height = 0;
    Mat4 transform() const;
};

class Cabin {
public:
    Cabin(const Content&, const std::filesystem::path& bus);
    ~Cabin();
    Cabin(Cabin&&) noexcept;
    Cabin& operator=(Cabin&&) noexcept;
    Cabin(const Cabin&) = delete;
    Cabin& operator=(const Cabin&) = delete;

    const Layout& layout() const;
    const std::vector<Rider>& riders() const;
    // People waiting beside the stop or walking away, in world coordinates.
    const std::vector<Rider>& outside() const;
    // True while an accepted passenger still needs an open doorway.
    bool crossing_doors() const;
    bool exit_available(const vehicle::Bus&) const;
    // Start one entrance approach and return true when that rider reaches
    // the validator or fare position. The route commits admission afterward.
    bool prepare_boarding(const vehicle::Bus&);
    bool rear_crossing() const;
    unsigned onboard() const;
    unsigned capacity() const;

    void reset(unsigned onboard, std::uint64_t total_boarded = 0, std::uint64_t total_alighted = 0);
    // Fresh service handover. Seat existing riders immediately with a stable
    // distribution, synchronize the vehicle and begin both counters at zero.
    void restore(unsigned onboard, vehicle::Bus&, unsigned seed);
    void set_ground(std::function<std::optional<float>(float,float)> sample);
    // Call before buyer() and update(). Heading is the forward travel
    // direction at this stand, in radians, in the same frame as platform.
    void queue(unsigned waiting,Point3 platform,float heading,unsigned leaving=0,
               const WaitingLayout& layout={});
    void buyer(bool waiting); // call before update, passing Desk::sale() != nullptr
    void update(float dt, unsigned target, float front, float rear);
    void update(float dt, unsigned target, vehicle::Bus&);
    void update(float dt, unsigned target, vehicle::Bus&, std::uint64_t total_boarded,
                std::uint64_t total_alighted);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openbus::passengers
