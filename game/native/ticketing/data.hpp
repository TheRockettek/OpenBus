#pragma once

#include "ticketing.hpp"

namespace openbus::ticketing::detail {

struct Pack {
    float stamp = 0, buy = 0, chatter = 0, complain = 0;
    std::vector<Fare> fares;
};

Currency read_currency(const Content&, const std::filesystem::path&);
Pack read_pack(const Content&, const std::filesystem::path&, int decimals);

// The shortest combination for a given integer amount. A separate table
// for the driver's till excludes paper notes from possible change.
class Combinations {
public:
    Combinations(std::vector<Piece> allowed, int limit);
    int count(int amount) const;
    const Piece& last(int amount) const;
    std::vector<Piece> payment(int amount) const;
    static constexpr int impossible = 1'000'000;
private:
    struct Entry { int count = impossible; std::size_t last = 0; };
    std::vector<Piece> pieces;
    std::vector<Entry> table;
};

struct Till {
    Combinations change;
    std::vector<std::vector<std::vector<Piece>>> offers; // per ticket, then per payment
    Till(const Currency&, const Pack&);
};

} // namespace openbus::ticketing::detail
