#include "data.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <random>
#include <stdexcept>

namespace openbus::ticketing {
namespace {
using vehicle::Bus;

bool pulse(Bus &bus, const std::string &name) {
  if (!bus.trigger(name))
    return false;
  bus.trigger(name + "_off");
  return true;
}

void sound(Bus &bus, std::string_view name) {
  bus.machine().notify("sound", name);
}

bool printing(const Bus &bus) { return bus.terminal().printing; }

// Identify single-coin buttons by their callback argument. Labels in the
// original panel can reflect an older currency or a multi-coin combination.
std::string changer(const Program &program, std::size_t slot) {
  std::string result;
  for (const auto &[name, block] : program.blocks) {
    if (!name.starts_with("trigger:cashdesk_changer_") ||
        name.ends_with("_off"))
      continue;
    const auto &code = block.instructions;
    int calls = 0;
    bool found = false;
    for (std::size_t i = 0; i < code.size(); ++i) {
      if (code[i].kind != Instruction::Kind::Callback ||
          code[i].name != "givechangecoin")
        continue;
      ++calls;
      if (i && code[i - 1].kind == Instruction::Kind::Number &&
          code[i - 1].number == static_cast<float>(slot))
        found = true;
    }
    if (found && calls == 1 && (result.empty() || name < result))
      result = name;
  }
  return result;
}
} // namespace

struct Desk::Impl {
  Currency currency;
  detail::Pack pack;
  detail::Till till;
  unsigned seed;
  std::mt19937 rng;
  std::mt19937 speech_rng, comfort_rng;
  Stats stats;
  std::optional<std::uint64_t> ordinal;
  std::optional<Sale> current;
  Mode mode = Mode::Easy;
  bool validator = true, sales_point = true;
  bool automatic = false, wrong_change = false;

  Impl(const Content &game, const std::filesystem::path &money,
       const std::filesystem::path &tickets, unsigned seed_value)
      : currency(detail::read_currency(game, money)),
        pack(detail::read_pack(game, tickets, currency.decimals)),
        till(currency, pack), seed(seed_value), rng(seed),
        speech_rng(seed ^ 0x46e96b13u), comfort_rng(seed ^ 0x29a1d7b3u) {}

  double draw() {
    return static_cast<double>(rng()) / (1.0 + std::mt19937::max());
  }

  bool talk(float probability) {
    return static_cast<double>(speech_rng()) / (1.0 + std::mt19937::max()) <
           probability;
  }

  void say(Bus &bus, std::string_view cue) const {
    const auto actor = *ordinal + 1;
    bus.machine().notify("voice", std::to_string(actor ? actor : *ordinal) +
                                      " " + std::string(cue));
  }

  std::string_view complaint(const Bus &bus, float hour) {
    // THumanBeingInst.Calculate at 0062c0a0..0062c274 tests light,
    // cabin conditions and delay before choosing the ordinary greeting.
    // Keep these draws independent of fares and payment selection.
    const auto random = [&] {
      return static_cast<double>(comfort_rng()) / (1.0 + std::mt19937::max());
    };
    const auto integer = [&](int n) {
      return static_cast<float>(static_cast<int>(random() * n));
    };
    const auto complains = [&] { return random() < pack.complain; };
    const auto &vm = bus.machine();
    const auto &vars = vm.locals;
    const auto indoor = vars.find("ai_interiorlight");
    if (indoor != vars.end() && indoor->second < .5f) {
      // Approximate available daylight when the host supplies no
      // continuous brightness. SunAlt, if supplied, is in degrees.
      const auto sun = vm.system.find("sunalt");
      const auto brightness = sun == vm.system.end()
                                  ? .5f * std::min(hour - 5, 19 - hour)
                                  : (sun->second + 6) / 18;
      if (brightness < .2 + .3 * random() && complains())
        return "toodark";
    }
    const auto cabin = vars.find("cabinair_temp");
    const auto air = vm.system.find("weather_temperature");
    if (cabin != vars.end() && air != vm.system.end()) {
      const auto inside = cabin->second, outside = air->second;
      const bool hot =
          (inside > 25 + integer(10) && inside > outside + 3 + integer(5)) ||
          (inside < 25 && inside > .5f * outside + 20 + integer(10));
      if (hot && complains()) {
        const auto humidity = vars.find("cabinair_relhum");
        return humidity != vars.end() && humidity->second > .9 + .1 * random()
                   ? "toowet"
                   : "toohot";
      }
      const bool cold =
          (inside < 8 + integer(10) && inside < outside + 5 + integer(5)) ||
          inside < outside - 10 - integer(10);
      if (cold && complains())
        return "toocold";
    }
    const auto &host = bus.host();
    if (host.schedule && host.next_stop < host.schedule->stops.size() &&
        host.delay_seconds > 300 && complains())
      return "toolate";
    return {};
  }

  void greet(Bus &bus) {
    const auto hour = bus.state().time / 3600;
    const bool greeting = talk(pack.chatter);
    if (const auto cue = complaint(bus, hour); !cue.empty())
      say(bus, cue);
    else if (greeting)
      say(bus, hour < 10    ? "goodmorning"
               : hour >= 18 ? "goodevening"
                            : "hello");
  }

  void reject_ticket(Bus &bus) {
    ++stats.mistakes;
    say(bus, talk(pack.complain) ? "badticket" : "pardonticket");
  }

  std::optional<std::size_t> choose(float time) {
    // The route host does not expose exact rider ages or destinations.
    // Draw a synthetic age independently of the vehicle script RNG.
    const auto age = 6 + static_cast<int>(draw() * 75);
    const auto fraction = time < 32400 ? time / 32400 : (86400 - time) / 54000;
    std::vector<double> weights;
    double total = 0;
    for (const auto &fare : pack.fares) {
      const bool eligible = age >= fare.min_age && age <= fare.max_age;
      const double value =
          eligible ? fare.weight * (fare.day_ticket ? fraction : 1.0f) : 0;
      weights.push_back(value);
      total += value;
    }
    double point = draw() * total;
    for (std::size_t i = 0; i < weights.size(); ++i) {
      if (point < weights[i])
        return i;
      point -= weights[i];
    }
    return std::nullopt;
  }

  void begin(Bus &bus, std::uint64_t boarded) {
    ordinal = boarded;
    auto roll = draw();
    if (validator && roll < pack.stamp) {
      ++stats.stamped;
      greet(bus);
      sound(bus, "ev_stamper");
      return;
    }
    // GetNewTicketType (005ce590) subtracts the stamp probability
    // only when a validator exists. Level zero still permits stamping.
    if (validator)
      roll -= pack.stamp;
    if (mode != Mode::None && sales_point && roll < pack.buy) {
      if (const auto selected = choose(bus.state().time)) {
        const auto &options = till.offers[*selected];
        const auto index = static_cast<std::size_t>(
            draw() * static_cast<double>(options.size()));
        auto &sale = current.emplace();
        sale.ticket = *selected;
        sale.price = pack.fares[*selected].price;
        sale.tender = options.at(index);
        for (const auto &piece : sale.tender)
          sale.paid += piece.value;
        say(bus, "ticket_" + std::to_string(sale.ticket + 1));
        if (sale.paid)
          sound(bus, "ev_ticketsale_givemoney");
        return;
      }
    }
    ++stats.passes;
    greet(bus);
  }

  // Collect a printer result once. A wrong raw cockpit selection leaves
  // the current purchase open and restores the empty printer slot.
  void collect(Bus &bus) {
    if (!current)
      return;
    auto &sale = *current;
    if (wrong_change) {
      wrong_change = false;
      say(bus, talk(pack.complain) ? "toomuch" : "badchange");
    }
    auto &vars = bus.machine().locals;
    const auto given = vars.at("giventicket");
    if (given >= 0) {
      if (given == static_cast<float>(sale.ticket)) {
        sale.issued = true;
      } else
        reject_ticket(bus);
      if (!bus.trigger("terminal_take"))
        sound(bus, "ev_ticketsale_giveticket");
      vars["giventicket"] = -1;
    }
    if (!sale.issued || sale.due() != 0)
      return;
    if (sale.paid)
      sound(bus, "ev_ticketsale_takemoney");
    sound(bus, "ev_ticketsale_taketicket");
    if (talk(pack.chatter))
      say(bus, "thanks");
    ++stats.sold;
    stats.revenue += sale.price;
    current.reset();
  }

  bool issue(Bus &bus, std::size_t ticket, bool assisted) {
    if (!current || current->issued || printing(bus))
      return false;
    if (ticket != current->ticket) {
      reject_ticket(bus);
      return false;
    }
    const auto panel = bus.terminal();
    if (panel.printer) {
      const auto &vars = bus.machine().locals;
      const bool ready = !panel.efad || (vars.contains("efad_verkaufsbereit") &&
                                         vars.at("efad_verkaufsbereit") > .5f);
      // A powered printer can still be on the wrong menu. On a
      // readable selector, avoid confirming a stale different fare.
      const bool dedicated = panel.efad || panel.afr4 || panel.ticketer ||
                             panel.atron || panel.wayfarer;
      const bool readable =
          dedicated || vars.contains("ticketprinter_ticket_preselection") ||
          vars.contains("almex_ticketprinting");
      const auto requested = static_cast<int>(ticket);
      const bool selection =
          ready && ((dedicated && panel.fare == requested) ||
                    (bus.trigger("terminal_fare_" + std::to_string(ticket)) &&
                     (!readable || bus.terminal().fare == requested)));
      if (selection && bus.trigger("terminal_print") && printing(bus))
        return true;
      if (!assisted)
        return false;
    }
    // Simple tear-off ticket blocks and assisted operation with an
    // unpowered printer use the host's direct handover path.
    current->issued = true;
    sound(bus, "ev_ticketsale_giveticket");
    return true;
  }

  bool allowed(const Piece &piece) const {
    if (!current || piece.value > current->due())
      return false;
    const int remainder = current->due() - piece.value;
    const int rest = till.change.count(remainder);
    return rest <= 63 - static_cast<int>(current->change.size());
  }

  void accept(const Piece &piece) {
    if (!current)
      return;
    if (!allowed(piece)) {
      ++stats.mistakes;
      wrong_change = true;
      return;
    }
    current->returned += piece.value;
    current->change.push_back(piece);
  }

  bool coin(Bus &bus, const Piece &piece) {
    if (!current)
      return false;
    if (!allowed(piece)) {
      ++stats.mistakes;
      wrong_change = true;
      return false;
    }
    const auto before = current->returned;
    const auto button = changer(bus.program(), piece.slot);
    if (!button.empty())
      pulse(bus, button);
    // The VM callback is synchronous when an event sink is attached.
    // Supplying a coin programmatically also works without an event sink.
    if (current->returned == before)
      accept(piece);
    if (button.empty())
      sound(bus, "ev_ticketsale_givechange");
    return current->returned > before;
  }

  bool change(Bus &bus) {
    while (current->due() > 0) {
      const auto &piece = till.change.last(current->due());
      if (!coin(bus, piece))
        return false;
    }
    collect(bus);
    return true;
  }

  bool complete(Bus &bus) {
    if (!current || (mode != Mode::Easy && !automatic))
      return false;
    if (!current->issued && !printing(bus))
      issue(bus, current->ticket, true);
    return change(bus);
  }
};

Desk::Desk(const Content &c, const std::filesystem::path &money,
           const std::filesystem::path &tickets, unsigned seed)
    : impl_(std::make_unique<Impl>(c, money, tickets, seed)) {}
Desk::~Desk() = default;
Desk::Desk(Desk &&) noexcept = default;
Desk &Desk::operator=(Desk &&) noexcept = default;
const Currency &Desk::currency() const { return impl_->currency; }
const std::vector<Fare> &Desk::tickets() const { return impl_->pack.fares; }
const Sale *Desk::sale() const {
  return impl_->current ? &*impl_->current : nullptr;
}
const Stats &Desk::stats() const { return impl_->stats; }
Mode Desk::mode() const { return impl_->mode; }
bool Desk::mode(Mode value) {
  if (value == impl_->mode)
    return true;
  if (impl_->current ||
      (value != Mode::None && value != Mode::Easy && value != Mode::Advanced))
    return false;
  impl_->mode = value;
  if (value != Mode::Easy)
    impl_->automatic = false;
  return true;
}
void Desk::stations(bool validator, bool sale) {
  impl_->validator = validator;
  impl_->sales_point = sale;
}
bool Desk::automatic() const { return impl_->automatic; }
void Desk::automatic(bool enabled) {
  impl_->automatic = enabled && impl_->mode != Mode::None;
}

std::string Desk::format(std::int64_t amount) const {
  const auto magnitude = amount < 0 ? 0 - static_cast<std::uint64_t>(amount)
                                    : static_cast<std::uint64_t>(amount);
  auto value = std::to_string(magnitude);
  const auto decimals = static_cast<std::size_t>(currency().decimals);
  if (decimals) {
    if (value.size() <= decimals)
      value.insert(0, decimals + 1 - value.size(), '0');
    value.insert(value.size() - decimals, 1, '.');
  }
  if (amount < 0)
    value.insert(value.begin(), '-');
  return value + " " + currency().name;
}

bool Desk::admit(Bus &bus, std::uint64_t boarded) {
  auto &d = *impl_;
  if (d.ordinal && boarded < *d.ordinal)
    reset();
  if (d.ordinal != boarded) {
    if (d.current)
      return false;
    d.begin(bus, boarded);
  }
  d.collect(bus);
  if (d.current && d.automatic)
    d.complete(bus);
  return !d.current;
}

void Desk::update(float dt, Bus &bus) {
  if (!std::isfinite(dt) || dt < 0 || dt > 3600)
    throw std::invalid_argument("ticket update expects 0 to 3600 seconds");
  auto &d = *impl_;
  if (!d.current)
    return;
  d.collect(bus);
  if (d.automatic && d.current)
    d.complete(bus);
  else if (d.current && d.current->issued && d.mode == Mode::Easy)
    d.change(bus);
}

void Desk::event(std::string_view kind, std::string_view name) {
  if (kind != "change" || !impl_->current || name.empty())
    return;
  std::size_t slot{};
  const auto [p, ec] =
      std::from_chars(name.data(), name.data() + name.size(), slot);
  if (ec != std::errc{} || p != name.data() + name.size())
    return;
  for (const auto &piece : currency().coins)
    if (piece.slot == slot) {
      impl_->accept(piece);
      return;
    }
}

bool Desk::issue(Bus &bus, std::size_t ticket) {
  const auto accepted = impl_->issue(bus, ticket, false);
  impl_->collect(bus);
  return accepted;
}

bool Desk::coin(Bus &bus, std::size_t index) {
  if (index >= currency().coins.size())
    return false;
  const bool given = impl_->coin(bus, currency().coins[index]);
  impl_->collect(bus);
  return given;
}

bool Desk::give_ticket(Bus &bus) {
  auto &d = *impl_;
  if (d.mode != Mode::Easy || !d.current)
    return false;
  d.collect(bus);
  if (!d.current || d.current->issued || printing(bus))
    return false;
  // The original ticket_give shortcut hands over the requested item
  // directly. It need not power, select or start a ticket printer.
  d.current->issued = true;
  sound(bus, "ev_ticketsale_giveticket");
  d.collect(bus);
  return true;
}

bool Desk::give_change(Bus &bus) {
  auto &d = *impl_;
  if (d.mode != Mode::Easy || !d.current || d.current->due() <= 0)
    return false;
  return d.change(bus);
}

bool Desk::complete(Bus &bus) { return impl_->complete(bus); }

void Desk::reset() {
  auto &d = *impl_;
  d.current.reset();
  d.ordinal.reset();
  d.rng.seed(d.seed);
  d.speech_rng.seed(d.seed ^ 0x46e96b13u);
  d.comfort_rng.seed(d.seed ^ 0x29a1d7b3u);
  d.stats = {};
  d.wrong_change = false;
}

} // namespace openbus::ticketing
