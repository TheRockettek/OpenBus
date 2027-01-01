#pragma once

#include "content.hpp"
#include "vehicle/vehicle.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace openbus::ticketing {

// Original options.cfg [ticketselling] ordinals. Easy enables individual
// ticket_give and change_give shortcuts. Full assistance is independent.
enum class Mode { None=0, Easy=1, Advanced=2 };

// Amounts throughout this interface are integer minor currency units.
struct Piece {
    int value = 0;
    bool bill = false;
    std::filesystem::path mesh;  // canonical local file, empty when missing
    std::size_t slot = 0;        // combined file index used by GiveChangeCoin
};
struct Currency {
    std::string name;
    int decimals = 2;
    std::vector<Piece> coins, bills;  // original order used by GiveChangeCoin
};
struct Fare {
    std::string name, english, display; // UTF-8
    int price = 0, max_stops = 0, min_age = 0, max_age = 0;
    bool day_ticket = false;
    float weight = 1;
};
struct Sale {
    std::size_t ticket = 0;
    int price = 0, paid = 0, returned = 0;
    bool issued = false;
    std::vector<Piece> tender, change;
    int due() const { return paid-price-returned; } // remaining change
};
struct Stats {
    std::uint64_t sold = 0, stamped = 0, passes = 0, mistakes = 0;
    std::int64_t revenue = 0;
};

class Desk {
public:
    Desk(const Content&, const std::filesystem::path& money_cfg,
         const std::filesystem::path& ticket_pack, unsigned seed = 1);
    ~Desk();
    Desk(Desk&&) noexcept;
    Desk& operator=(Desk&&) noexcept;
    Desk(const Desk&) = delete;
    Desk& operator=(const Desk&) = delete;

    const Currency& currency() const;
    const std::vector<Fare>& tickets() const;
    const Sale* sale() const;
    const Stats& stats() const;
    std::string format(std::int64_t amount) const;
    Mode mode() const;
    bool mode(Mode value);     // rejects mode changes during a pending purchase
    void stations(bool validator,bool sale); // applies to future boarding decisions
    bool automatic() const;
    void automatic(bool enabled);

    // Call before committing a boarding. Retries with the same ordinal
    // consume one transaction. Do not increment boarded until this is true.
    bool admit(vehicle::Bus&, std::uint64_t boarded);
    void update(float dt, vehicle::Bus&);
    void event(std::string_view kind, std::string_view name);
    bool issue(vehicle::Bus&, std::size_t ticket);
    bool coin(vehicle::Bus&, std::size_t coin_index);
    bool give_ticket(vehicle::Bus&);
    bool give_change(vehicle::Bus&);
    bool complete(vehicle::Bus&);
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openbus::ticketing
