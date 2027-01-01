#include "data.hpp"
#include "data_reader.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace openbus::ticketing::detail {
namespace {
using data::Reader;
namespace fs = std::filesystem;

int amount(Reader &input, int decimals) {
  // Decimal file values go directly to integer minor units, including
  // currencies with no fractional part. No binary-float rounding of cash.
  auto token = input.word();
  if (token.starts_with('+'))
    token.erase(0, 1);
  const auto separator = token.find_first_of(".,");
  if (separator != std::string::npos)
    token.erase(separator, 1);
  if (token.empty() ||
      token.find_first_not_of("0123456789") != std::string::npos)
    input.fail("invalid monetary amount");
  auto fraction = separator == std::string::npos ? 0 : token.size() - separator;
  const auto expected = static_cast<std::size_t>(decimals);
  while (fraction > expected && token.back() == '0') {
    --fraction;
    token.pop_back();
  }
  if (fraction > expected)
    input.fail("price has too many fractional digits");
  token.append(expected - fraction, '0');
  int n = 0;
  const auto [p, ec] =
      std::from_chars(token.data(), token.data() + token.size(), n);
  if (ec != std::errc{} || p != token.data() + token.size() || n > 200000)
    input.fail("monetary amount outside 0 to 200000 minor units");
  return n;
}

float probability(Reader &input) {
  const auto value = input.number();
  if (value < 0 || value > 1)
    input.fail("expected a probability between 0 and 1");
  return value;
}

int largest(const Currency &currency) {
  int max = 0;
  for (const auto *list : {&currency.coins, &currency.bills})
    for (const auto &piece : *list)
      max = std::max(max, piece.value);
  return max;
}
} // namespace

Currency read_currency(const Content &content, const fs::path &file) {
  const auto path = content.require(file);
  Reader in(path);
  Currency currency;
  std::string tag;
  std::size_t index = 0;
  while (in.tag(tag)) {
    if (tag == "[currency]") {
      if (!currency.name.empty())
        in.fail("duplicate currency header");
      currency.name = in.text();
      currency.decimals = in.integer<int>();
      if (currency.name.empty() || currency.decimals < 0 ||
          currency.decimals > 4)
        in.fail("currency must have a name and 0 to 4 decimals");
    } else if (tag == "[coin]" || tag == "[bill]") {
      if (currency.name.empty())
        in.fail("denomination before [currency]");
      if (index >= 64)
        in.fail("too many denominations");
      const auto mesh = content.find(path.parent_path(), in.text());
      const auto value = amount(in, currency.decimals);
      if (value <= 0)
        in.fail("denomination must be positive");
      const bool bill = tag == "[bill]";
      (bill ? currency.bills : currency.coins)
          .push_back({value, bill, mesh, index++});
    }
  }
  if (currency.name.empty())
    in.fail("missing [currency]");
  return currency;
}

Pack read_pack(const Content &content, const fs::path &file, int decimals) {
  Reader in(content.require(file));
  Pack pack;
  std::string tag;
  bool header = false;
  while (in.tag(tag)) {
    if (tag == "[ticketpack]") {
      if (header)
        in.fail("duplicate ticket pack header");
      header = true;
      pack.stamp = probability(in);
      pack.buy = probability(in);
      pack.chatter = probability(in);
      pack.complain = probability(in);
    } else if (tag == "[ticket]" || tag == "[ticket_2]") {
      if (pack.fares.size() >= 255)
        in.fail("too many fare types");
      auto &fare = pack.fares.emplace_back();
      fare.name = in.text();
      fare.english = in.text();
      fare.max_stops = in.integer<int>();
      fare.min_age = in.integer<int>();
      fare.max_age = in.integer<int>();
      fare.price = amount(in, decimals);
      fare.display = in.text();
      if (tag == "[ticket_2]") {
        fare.day_ticket = in.integer<int>() != 0;
        fare.weight = in.number();
      }
      if (fare.max_stops < 0 || fare.min_age < 0 ||
          fare.max_age < fare.min_age || fare.weight < 0 || fare.weight > 1e6f)
        in.fail("invalid stop limit, age range or weight");
    }
  }
  if (!header)
    in.fail("missing [ticketpack]");
  return pack;
}

Combinations::Combinations(std::vector<Piece> allowed, int limit)
    : pieces(std::move(allowed)), table(static_cast<std::size_t>(limit) + 1) {
  table.front().count = 0;
  for (std::size_t n = 1; n < table.size(); ++n) {
    auto &current = table[n];
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      const auto value = static_cast<std::size_t>(pieces[i].value);
      if (value > n)
        continue;
      const int count = table[n - value].count + 1;
      if (count < current.count)
        current = {count, i};
    }
  }
}

int Combinations::count(int value) const {
  if (value < 0 || static_cast<std::size_t>(value) >= table.size())
    return impossible;
  return table[static_cast<std::size_t>(value)].count;
}

const Piece &Combinations::last(int value) const {
  if (value <= 0 || count(value) == impossible)
    throw std::logic_error("exact payment unavailable");
  return pieces[table[static_cast<std::size_t>(value)].last];
}

std::vector<Piece> Combinations::payment(int value) const {
  std::vector<Piece> result;
  while (value > 0) {
    const auto &piece = last(value);
    result.push_back(piece);
    value -= piece.value;
  }
  return result;
}

Till::Till(const Currency &currency, const Pack &pack)
    : change(currency.coins, largest(currency)) {
  std::vector<Piece> wallet = currency.coins;
  wallet.insert(wallet.end(), currency.bills.begin(), currency.bills.end());
  int highest = 0;
  for (const auto &fare : pack.fares)
    highest = std::max(highest, fare.price);
  const auto largest_piece = largest(currency);
  const Combinations customer(wallet, highest + largest_piece);
  for (const auto &fare : pack.fares) {
    auto &options = offers.emplace_back();
    if (fare.price == 0) {
      options.emplace_back();
      continue;
    }
    // An exact payment, rounded notes and larger coins are distinct
    // customer choices. In every case the driver can make exact change.
    if (customer.count(fare.price) <= 16)
      options.push_back(customer.payment(fare.price));
    for (const auto &piece : wallet) {
      if (piece.value > fare.price &&
          change.count(piece.value - fare.price) <= 32)
        options.push_back({piece});
    }
    // Also cover fares above the largest bill and noncanonical tills.
    for (int extra = 1; extra <= largest_piece; ++extra) {
      const int count = customer.count(fare.price + extra);
      if (count >= 2 && count <= 16 && change.count(extra) <= 32) {
        options.push_back(customer.payment(fare.price + extra));
        break;
      }
    }
    if (options.empty() && pack.buy > 0 && fare.weight > 0)
      throw std::runtime_error("currency cannot settle the fare for " +
                               fare.name);
  }
}

} // namespace openbus::ticketing::detail
