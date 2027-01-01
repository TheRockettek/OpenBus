#pragma once

#include "passenger.hpp"

namespace openbus::passengers::detail {

class Platform {
    struct Walker {
        Rider rider;
        Point3 goal,departure;
        bool crossing=true;
    };
    struct Slot {
        Point3 position;
        bool sampled=false;
    };
    static constexpr std::size_t limit=32;
    std::array<Slot,limit> slots{};
    std::array<float,2> elapsed{10,10};
    std::function<std::optional<float>(float,float)> ground;
    std::vector<Rider> line;
    WaitingLayout layout;
    std::size_t available(std::uint64_t id) const;
    std::vector<Walker> departing;
    Point3 anchor{},forward{},side{},gate{},curb{};
    std::size_t target=0;
    std::uint64_t first_id=0;
    unsigned leaving=0;
    float sign=1;
    bool active=false,serving=false,receiving=false;
    float floor(Point3 position) const;
    Point3 goal(std::size_t index,std::uint64_t id,bool lead=false);
public:
    std::vector<Rider> view;
    explicit Platform(const Layout&);
    void set_ground(std::function<std::optional<float>(float,float)> sample);
    void reset();
    void plan(unsigned waiting,Point3 platform,float heading,unsigned alighting,const WaitingLayout&);
    void vehicle(const vehicle::Bus* bus);
    void reconcile(std::uint64_t& next_id,bool buyer);
    void advance(float dt);
    void publish(vehicle::Bus&,const Layout&,const std::vector<std::size_t>& door_numbers) const;
    void finish();
    bool entrance_ready() const;
    std::uint64_t first(std::uint64_t fallback) const;
    std::optional<Rider> take();
    void alight(const Rider&,const Mat4&);
};

} // namespace openbus::passengers::detail
