#include "records.hpp"
#include "data_reader.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <random>
#include <set>

namespace openbus::driver {
namespace {
namespace fs = std::filesystem;
using namespace std::chrono;
constexpr std::string_view magic = "OMSI_NATIVE_LOGBOOK 1";
constexpr std::size_t max_entries = 50000, max_bytes = 32 * 1024 * 1024;

void require(bool value, const char *message = "invalid native logbook") {
  if (!value)
    throw std::runtime_error(message);
}

void text(std::string_view value, std::size_t max_size) {
  require(value.size() <= max_size &&
              std::none_of(value.begin(), value.end(),
                           [](unsigned char c) { return c < 32 || c == 127; }),
          "invalid driver record text");
  (void)from_utf8(value);
}
year_month_day parse_day(data::Reader &r) {
  const auto token = r.word();
  unsigned v = 0;
  auto [end, error] =
      std::from_chars(token.data(), token.data() + token.size(), v);
  if (token.size() != 8 || end != token.data() + token.size() ||
      error != std::errc{})
    r.fail("expected YYYYMMDD");
  const auto result =
      year{static_cast<int>(v / 10000)} / month{v / 100 % 100} / day{v % 100};
  if (!result.ok())
    r.fail("invalid driver date");
  return result;
}
double real(data::Reader &r) {
  auto token = r.word();
  std::replace(token.begin(), token.end(), ',', '.');
  double value = 0;
  const auto [end, err] =
      std::from_chars(token.data(), token.data() + token.size(), value);
  if (err != std::errc{} || end != token.data() + token.size() ||
      !std::isfinite(value))
    r.fail("invalid decimal");
  return value;
}
void check(const Drive &d) {
  require(valid_id(d.id), "invalid logbook journey identifier");
  for (const auto *s :
       {&d.date, &d.map, &d.bus, &d.number, &d.line, &d.currency})
    text(*s, 1024);
  require(!d.bus.empty() && !d.map.empty() && d.date.size() == 10 &&
          d.date[4] == '-' && d.date[7] == '-');
  auto digits = [&](std::size_t pos, std::size_t length) {
    unsigned value = 0;
    const auto *begin = d.date.data() + pos;
    const auto [end, ec] = std::from_chars(begin, begin + length, value);
    require(ec == std::errc{} && end == begin + length, "invalid journey date");
    return value;
  };
  require((year{static_cast<int>(digits(0, 4))} / month{digits(5, 2)} /
           day{digits(8, 2)})
              .ok(),
          "invalid journey date");
  require(d.decimals <= 6 && d.ticks > 0 && d.ticks <= 1000000000 &&
          d.automatic <= d.ticks && d.moving <= d.ticks);
  for (auto n : {d.resets, d.stops, d.early, d.late, d.waypoints, d.boarded,
                 d.alighted, d.sold, d.mistakes, d.impacts, d.signals, d.red,
                 d.overspeed, d.braking, d.turns, d.unsafe_doors})
    require(n <= 1000000000);
  require(d.red <= d.signals && d.early + d.late <= d.stops &&
          d.revenue >= -1000000000000LL && d.revenue <= 1000000000000LL &&
          d.metres >= 0 && d.metres < 1e11 && d.peak_kmh >= 0 &&
          d.peak_kmh < 1e6 && d.overspeed_seconds >= 0 &&
          d.overspeed_seconds < 1e8);
}
void finish(std::istream &in) {
  require(!in.fail());
  in >> std::ws;
  require(in.eof());
}
} // namespace
void validate_name(std::string_view value) {
  text(value, 256);
  require(value.find_first_not_of(' ') != value.npos, "empty driver name");
}
std::vector<fs::path> profiles(const Content &c) {
  std::vector<fs::path> result;
  const auto dir = c.find("Drivers");
  if (dir.empty())
    return result;
  for (const auto &item : fs::directory_iterator(dir)) {
    auto p = c.find(item.path());
    if (!p.empty() && p.parent_path() == dir &&
        key(p.extension().string()) == ".odr" && fs::is_regular_file(p))
      result.push_back(p.filename());
  }
  std::sort(result.begin(), result.end());
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

Original Original::load(const Content &c, const fs::path &name) {
  require(name == name.filename() && key(name.extension().string()) == ".odr" &&
              name.string().find('\\') == std::string::npos,
          "expected an ODR filename from --list-drivers");
  const auto dir = c.require("Drivers");
  Original p;
  p.file = c.require(dir, name);
  require(p.file.parent_path() == dir && fs::is_regular_file(p.file),
          "invalid driver file");
  data::Reader r(p.file);
  std::string tag;
  std::set<std::string> seen;
  while (r.tag(tag)) {
    if (tag == "[perbusinfo]") {
      auto bus = r.text();
      text(bus, 1024);
      if (bus.empty() || p.vehicles.size() >= 65535)
        r.fail("invalid driver bus entry");
      p.vehicles[bus] += r.integer();
      continue;
    }
    if (tag != "[ident]" && tag != "[busstops]" && tag != "[hektom]" &&
        tag != "[crashs]" && tag != "[tickets]" && tag != "[rating]")
      continue;
    if (!seen.insert(tag).second)
      r.fail("duplicate driver record " + tag);
    if (tag == "[ident]") {
      p.name = r.text();
      validate_name(p.name);
      p.gender = r.word();
      if (p.gender != "M" && p.gender != "F")
        r.fail("invalid driver marker");
      p.birthday = parse_day(r);
      p.hired = parse_day(r);
    } else if (tag == "[busstops]") {
      p.stops = r.integer();
      p.late = r.integer();
      p.early = r.integer();
    } else if (tag == "[hektom]")
      p.hectometres = r.integer();
    else if (tag == "[crashs]") {
      p.crashes = r.integer();
      p.hit_and_run = r.integer();
      p.severe = r.integer();
      p.pedestrians = r.integer();
    } else if (tag == "[tickets]") {
      p.tickets = r.integer();
      p.cash = real(r);
    } else if (tag == "[rating]") {
      p.passengers = r.integer();
      p.comfort = r.integer();
      p.ticket_count = r.integer();
      p.ticket_points = r.integer();
      p.style = real(r);
    }
  }
  if (!seen.contains("[ident]"))
    r.fail("missing driver identity");
  return p;
}

bool valid_id(std::string_view id) {
  return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos;
}
std::string new_id() {
  // Independent local identifier. The simulation random streams must
  // have identical states with recording enabled and disabled.
  std::random_device random;
  std::ostringstream id;
  id << std::hex << std::setfill('0');
  for (unsigned i = 0; i < 4; ++i)
    id << std::setw(8) << static_cast<std::uint32_t>(random());
  return id.str();
}
bool Book::header(std::string_view value) { return value == magic; }
Book Book::read(const fs::path &file) {
  require(fs::is_regular_file(file) && fs::file_size(file) <= max_bytes,
          "invalid logbook or size limit exceeded");
  std::ifstream in(file);
  std::string line;
  require(std::getline(in, line) && header(line),
          "unrecognized logbook header");
  require(static_cast<bool>(std::getline(in, line)));
  std::istringstream info(line);
  Book book;
  std::size_t count{};
  info >> std::quoted(book.profile) >> count;
  finish(info);
  validate_name(book.profile);
  require(count <= max_entries, "logbook entry limit exceeded");
  std::set<std::string> seen;
  while (book.entries.size() < count) {
    require(std::getline(in, line) && line.size() <= 16384,
            "missing or overlong logbook row");
    std::istringstream row(line);
    auto &d = book.entries.emplace_back();
    row >> d.id >> d.date >> std::quoted(d.map) >> std::quoted(d.bus) >>
        std::quoted(d.number) >> std::quoted(d.line) >>
        std::quoted(d.currency) >> d.decimals >> d.ticks >> d.automatic >>
        d.moving >> d.resets >> d.stops >> d.early >> d.late >> d.waypoints >>
        d.boarded >> d.alighted >> d.sold >> d.mistakes >> d.revenue >>
        d.impacts >> d.signals >> d.red >> d.overspeed >> d.braking >>
        d.turns >> d.unsafe_doors >> d.metres >> d.peak_kmh >>
        d.overspeed_seconds >> d.complete;
    finish(row);
    check(d);
    require(seen.insert(d.id).second, "duplicate logbook journey");
  }
  require(in.peek() == EOF && !in.bad(), "trailing logbook data");
  return book;
}

void Motion::step(Drive &d, float speed, float acceleration, float curvature,
                  float door, bool automatic) {
  const auto magnitude = std::abs(speed);
  ++d.ticks;
  d.moving += magnitude > .3f;
  d.automatic += automatic;
  d.peak_kmh = std::max(d.peak_kmh, 3.6 * magnitude);
  auto event = [](bool &engaged, bool start, bool end, std::uint64_t &count) {
    if (!engaged && start) {
      ++count;
      engaged = true;
    } else if (engaged && end)
      engaged = false;
  };
  const auto deceleration = speed >= 0 ? -acceleration : acceleration;
  const auto lateral = std::abs(curvature) * speed * speed;
  event(braking, magnitude > .75f && deceleration > 3.0f,
        magnitude < .3f || deceleration < 2.f, d.braking);
  event(turning, lateral > 2.5f, lateral < 1.6f, d.turns);
  event(open, magnitude > .5f && door > .15f, magnitude < .25f || door < .08f,
        d.unsafe_doors);
}

Punctuality classify(float delay, bool waypoint) {
  if (waypoint)
    return Punctuality::Pass;
  if (delay < -60.f)
    return Punctuality::Early;
  if (delay > 180.f)
    return Punctuality::Late;
  return Punctuality::OnTime;
}
std::string_view label(Punctuality status) {
  switch (status) {
  case Punctuality::Early:
    return "Early";
  case Punctuality::Late:
    return "Late";
  case Punctuality::Pass:
    return "Pass";
  case Punctuality::OnTime:
    return "On time";
  }
  return "";
}

std::string Book::encode() const {
  validate_name(profile);
  require(entries.size() <= max_entries, "logbook entry limit exceeded");
  std::ostringstream out;
  out << magic << '\n'
      << std::quoted(profile) << ' ' << entries.size() << '\n'
      << std::setprecision(17);
  std::set<std::string> seen;
  for (const auto &d : entries) {
    check(d);
    require(seen.insert(d.id).second, "duplicate logbook journey");
    out << d.id << ' ' << d.date << ' ' << std::quoted(d.map) << ' '
        << std::quoted(d.bus) << ' ' << std::quoted(d.number) << ' '
        << std::quoted(d.line) << ' ' << std::quoted(d.currency) << ' '
        << d.decimals << ' ' << d.ticks << ' ' << d.automatic << ' ' << d.moving
        << ' ' << d.resets << ' ' << d.stops << ' ' << d.early << ' ' << d.late
        << ' ' << d.waypoints << ' ' << d.boarded << ' ' << d.alighted << ' '
        << d.sold << ' ' << d.mistakes << ' ' << d.revenue << ' ' << d.impacts
        << ' ' << d.signals << ' ' << d.red << ' ' << d.overspeed << ' '
        << d.braking << ' ' << d.turns << ' ' << d.unsafe_doors << ' '
        << d.metres << ' ' << d.peak_kmh << ' ' << d.overspeed_seconds << ' '
        << d.complete << '\n';
    require(out && out.view().size() <= max_bytes,
            "logbook size limit exceeded");
  }
  return out.str();
}

bool Book::update(const Drive &entry) {
  check(entry);
  for (auto &old : entries) {
    if (old.id != entry.id)
      continue;
    require(old.map == entry.map && old.bus == entry.bus &&
                old.date == entry.date && old.line == entry.line &&
                old.number == entry.number && old.currency == entry.currency &&
                old.decimals == entry.decimals,
            "journey identity conflicts with the logbook");
    // Replaying an earlier checkpoint to inspect the same duty cannot
    // discard a longer run. A divergent branch needs a separate book.
    if (old == entry || old.ticks > entry.ticks)
      return false;
    require(old.ticks < entry.ticks && old.automatic <= entry.automatic &&
                old.moving <= entry.moving && old.resets <= entry.resets &&
                old.stops <= entry.stops && old.waypoints <= entry.waypoints &&
                old.early <= entry.early && old.late <= entry.late &&
                old.boarded <= entry.boarded &&
                old.alighted <= entry.alighted && old.sold <= entry.sold &&
                old.mistakes <= entry.mistakes &&
                old.impacts <= entry.impacts && old.signals <= entry.signals &&
                old.red <= entry.red && old.overspeed <= entry.overspeed &&
                old.braking <= entry.braking && old.turns <= entry.turns &&
                old.unsafe_doors <= entry.unsafe_doors &&
                old.metres <= entry.metres && old.peak_kmh <= entry.peak_kmh &&
                old.overspeed_seconds <= entry.overspeed_seconds,
            "conflicting journey results, use a separate logbook");
    old = entry;
    return true;
  }
  require(entries.size() < max_entries, "logbook entry limit exceeded");
  entries.push_back(entry);
  return true;
}

Totals Book::total() const {
  Totals sum;
  for (const auto &d : entries) {
    sum.completed += d.complete;
    sum.ticks += d.ticks;
    sum.moving += d.moving;
    sum.automatic += d.automatic;
    sum.stops += d.stops;
    sum.early += d.early;
    sum.late += d.late;
    sum.waypoints += d.waypoints;
    sum.boarded += d.boarded;
    sum.sold += d.sold;
    sum.impacts += d.impacts;
    sum.signals += d.signals;
    sum.red += d.red;
    sum.overspeed += d.overspeed;
    sum.braking += d.braking;
    sum.turns += d.turns;
    sum.unsafe_doors += d.unsafe_doors;
    sum.metres += d.metres;
    sum.peak_kmh = std::max(sum.peak_kmh, d.peak_kmh);
    sum.overspeed_seconds += d.overspeed_seconds;
    sum.maps[d.map] += d.metres;
    sum.buses[d.bus] += d.metres;
    if (!d.currency.empty())
      sum.cash[{d.currency, d.decimals}] += d.revenue;
  }
  return sum;
}
} // namespace openbus::driver
