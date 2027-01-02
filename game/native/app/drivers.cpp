#include "drivers.hpp"
#include "driver_cards.hpp"
#include "journey.hpp"
#include "menu_context.hpp"
#include "platform/platform.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>

namespace openbus::app {
MenuContext::MenuContext(const Session &s)
    : content(s.content), options(s.options), report(s.report),
      date(s.state().date), preview(&s) {}
MenuContext::MenuContext(Session &s)
    : MenuContext(static_cast<const Session &>(s)) {
  session = &s;
  editable = &s.options;
  editable_report = &s.report;
}
MenuContext::MenuContext(const Content &c, Options &o, DrivingReport &r)
    : content(c), options(o), report(r), date(o.date), editable(&o),
      editable_report(&r) {}
Options &MenuContext::edit_options() const {
  if (!editable)
    throw std::logic_error("menu context is read-only");
  return *editable;
}
void MenuContext::message(std::string value) const {
  if (session)
    session->message(std::move(value));
}
void MenuContext::identify(const Options &choice) const {
  if (session) {
    editable_report->identify(*session, choice);
    return;
  }
  auto &options = edit_options();
  editable_report->preview(content, choice);
  options.driver = choice.driver;
  options.card = choice.card;
  options.logbook = choice.logbook;
}
void MenuContext::rename_card(std::shared_ptr<const DriverCard> card) const {
  auto &options = edit_options();
  editable_report->display_name = card->name;
  options.card = std::move(card);
}

namespace {
struct DriverData {
  std::optional<driver::Original> original;
  driver::Book book;
};
driver::Book read_book(const fs::path &file) {
  if (file.empty() || !fs::exists(file))
    return {};
  if (!fs::is_regular_file(file))
    throw std::invalid_argument("expected a regular logbook file");
  if (!fs::file_size(file))
    return {};
  return driver::Book::read(file);
}
void match(driver::Book &book, const std::string &profile) {
  if (book.profile.empty())
    book.profile = profile;
  else if (book.profile != profile)
    throw std::invalid_argument("the logbook belongs to a different driver");
}
DriverData load_driver(const Content &content, const Options &options) {
  DriverData result;
  auto &book = result.book;
  book = read_book(options.logbook);
  auto profile = options.driver;
  if (profile.empty())
    profile = book.profile;
  const auto &checkpoint = options.checkpoint;
  if (profile.empty() && checkpoint)
    profile = checkpoint->profile;
  if (profile.empty())
    profile = "Local driver";
  driver::validate_name(profile);
  if (key(platform::utf8(platform::path(profile).extension())) == ".odr" &&
      !options.driver.empty()) {
    result.original = driver::Original::load(content, platform::path(profile));
    profile = platform::utf8(result.original->file.filename());
  }
  match(book, profile);
  if (checkpoint && !checkpoint->profile.empty() &&
      profile != checkpoint->profile)
    throw std::invalid_argument(
        "the saved journey belongs to a different driver");
  return result;
}

} // namespace

bool inspect_driver(const Content &content, const Options &o) {
  if (o.list_drivers) {
    for (const auto &file : driver::profiles(content))
      std::cout << platform::utf8(file) << '\n';
    return true;
  }
  if (!o.inspect_driver)
    return false;
  if (!o.logbook.empty() && !fs::exists(o.logbook) &&
      (!o.card || o.card->logbook(content) != o.logbook))
    throw std::invalid_argument("no native logbook at the requested location");
  const auto [original, book] = load_driver(content, o);
  std::cout << "profile=" << std::quoted(book.profile)
            << " imported=" << original.has_value() << '\n';
  if (original) {
    const auto &p = *original;
    std::cout << "name=" << std::quoted(p.name) << " marker=" << p.gender
              << " birthday=" << date_string(p.birthday)
              << " hired=" << date_string(p.hired) << '\n'
              << "original_stops=" << p.stops << " original_early=" << p.early
              << " original_late=" << p.late
              << " original_hectometres=" << p.hectometres
              << " original_crashes=" << p.crashes
              << " hit_and_run=" << p.hit_and_run << " severe=" << p.severe
              << " pedestrians=" << p.pedestrians << '\n'
              << "original_tickets=" << p.tickets
              << " original_cash=" << std::setprecision(12) << p.cash
              << " original_passengers=" << p.passengers
              << " comfort=" << p.comfort << " ticket_count=" << p.ticket_count
              << " ticket_points=" << p.ticket_points << " style=" << p.style
              << '\n';
    for (const auto &[bus, hm] : p.vehicles)
      std::cout << "original_bus=" << std::quoted(bus) << " hectometres=" << hm
                << '\n';
  }
  const auto t = book.total();
  std::cout << std::fixed << std::setprecision(3)
            << "native_journeys=" << book.entries.size()
            << " native_completed=" << t.completed
            << " native_metres=" << t.metres
            << " native_peak_kmh=" << t.peak_kmh << " native_ticks=" << t.ticks
            << " moving_ticks=" << t.moving
            << " automatic_ticks=" << t.automatic << " native_stops=" << t.stops
            << " native_early=" << t.early << " native_late=" << t.late
            << " native_waypoints=" << t.waypoints
            << " native_boarded=" << t.boarded << " native_sold=" << t.sold
            << '\n'
            << "native_impacts=" << t.impacts << " native_signals=" << t.signals
            << " native_red=" << t.red << " overspeed_events=" << t.overspeed
            << " overspeed_s=" << t.overspeed_seconds
            << " hard_braking=" << t.braking << " hard_turns=" << t.turns
            << " moving_open=" << t.unsafe_doors << '\n';
  for (const auto &[currency, amount] : t.cash)
    std::cout << "currency=" << std::quoted(currency.first)
              << " decimals=" << currency.second << " revenue_minor=" << amount
              << '\n';
  for (const auto &[map, m] : t.maps)
    std::cout << "map=" << std::quoted(map) << " metres=" << m << '\n';
  for (const auto &[bus, m] : t.buses)
    std::cout << "bus=" << std::quoted(bus) << " metres=" << m << '\n';
  for (const auto &d : book.entries)
    std::cout << "journey=" << d.id << " date=" << d.date
              << " line=" << std::quoted(d.line)
              << " number=" << std::quoted(d.number)
              << " map=" << std::quoted(d.map) << " bus=" << std::quoted(d.bus)
              << " ticks=" << d.ticks << " metres=" << d.metres
              << " calls=" << d.stops << " completed=" << d.complete << '\n';
  return true;
}

void DrivingReport::preview(const Content &content, const Options &options) {
  auto data = load_driver(content, options);
  original = std::move(data.original);
  profile = data.book.profile;
  display_name = options.card ? options.card->name
                 : original   ? original->name
                              : profile;
  previous = data.book.total();
  previous_count = data.book.entries.size();
}

void DrivingReport::start(const Session &s) {
  const auto &o = s.options;
  auto data = load_driver(s.content, o);
  original = std::move(data.original);
  profile = data.book.profile;
  display_name = o.card ? o.card->name : original ? original->name : profile;
  if (o.checkpoint)
    drive.id = o.checkpoint->drive_id;
  if (!o.logbook.empty() && drive.id.empty())
    drive.id = driver::new_id();
  std::erase_if(data.book.entries,
                [&](const auto &d) { return d.id == drive.id; });
  previous = data.book.total();
  previous_count = data.book.entries.size();
  drive.date = date_string(s.state().date);
  drive.map =
      s.selection.map.lexically_relative(s.content.root()).generic_string();
  drive.bus = s.selection.vehicle.bus.lexically_relative(s.content.root())
                  .generic_string();
  drive.number = o.number;
  const auto &schedule = s.bus->host().schedule;
  drive.line = schedule ? to_utf8(schedule->line) : s.state().line;
  if (s.desk) {
    const auto &currency = s.desk->currency();
    drive.currency = currency.name;
    drive.decimals = static_cast<unsigned>(currency.decimals);
  }
}

void DrivingReport::identify(Session &s, const Options &choice) {
  // The browser may explicitly claim an unrecorded practice drive.
  // An existing recorded identity must survive future commits unchanged.
  auto data = load_driver(s.content, choice);
  if (!drive.id.empty() && profile != data.book.profile)
    throw std::invalid_argument(
        "choose a new service to change the recorded driver");
  if (!choice.logbook.empty()) {
    verify_output(s.content, choice.logbook);
    const auto book = fs::weakly_canonical(fs::absolute(choice.logbook));
    for (const auto &path : {s.options.save, s.options.trace, s.options.capture,
                             s.options.scene_report, s.options.export_settings,
                             s.options.export_weather, s.options.resume,
                             s.options.drive, s.options.project_file})
      if (!path.empty() && fs::weakly_canonical(fs::absolute(path)) == book)
        throw std::invalid_argument(
            "this logbook is already being used for a different file");
  }
  auto id = drive.id;
  if (!choice.logbook.empty() && id.empty())
    id = driver::new_id();
  std::erase_if(data.book.entries, [&](const auto &d) { return d.id == id; });
  auto totals = data.book.total();
  auto display = choice.card     ? choice.card->name
                 : data.original ? data.original->name
                                 : data.book.profile;
  s.options.driver = choice.driver;
  s.options.card = choice.card;
  s.options.logbook = choice.logbook;
  drive.id = std::move(id);
  profile = std::move(data.book.profile);
  display_name = std::move(display);
  original = std::move(data.original);
  previous = std::move(totals);
  previous_count = data.book.entries.size();
}

void DrivingReport::refresh(const Session &s) {
  if (s.options.logbook.empty())
    return;
  auto book = read_book(s.options.logbook);
  match(book, profile);
  std::erase_if(book.entries, [&](const auto &d) { return d.id == drive.id; });
  previous = book.total();
  previous_count = book.entries.size();
}

void DrivingReport::update(const Session &s) {
  drive.metres = s.state().distance;
  drive.impacts = s.impacts;
  drive.resets = s.resets;
  drive.boarded = carry.boarded + s.route.boarded;
  drive.alighted = carry.alighted + s.route.alighted;
  drive.complete = s.completed_itinerary();
  const auto &road = s.route.road();
  drive.signals = carry.signals + road.signals_passed;
  drive.red = carry.red + road.red_entries;
  drive.overspeed = carry.overspeed + road.overspeed_events;
  drive.overspeed_seconds = carry.overspeed_seconds + road.overspeed_seconds;
  if (s.desk) {
    const auto &stats = s.desk->stats();
    drive.sold = carry.sold + stats.sold;
    drive.mistakes = carry.mistakes + stats.mistakes;
    drive.revenue = carry.revenue + stats.revenue;
  }
}

void DrivingReport::reset(const Session &s, bool new_trip) {
  update(s);
  if (!new_trip)
    ++drive.resets;
  drive.complete = false;
  carry.boarded += s.route.boarded;
  carry.alighted += s.route.alighted;
  const auto &road = s.route.road();
  carry.signals += road.signals_passed;
  carry.red += road.red_entries;
  carry.overspeed += road.overspeed_events;
  carry.overspeed_seconds += road.overspeed_seconds;
  carry.sold = drive.sold;
  carry.mistakes = drive.mistakes;
  carry.revenue = drive.revenue;
  last_boarded = last_alighted = 0;
  motion = {};
}

void DrivingReport::step(const Session &s, bool automatic, unsigned served,
                         std::size_t index, float delay) {
  const auto &v = s.state();
  motion.step(drive, v.speed, v.acceleration, v.curvature,
              std::max(v.door_front, v.door_rear), automatic);
  update(s);
  const auto &schedule = s.bus->host().schedule;
  if (s.route.served_count == served || !schedule ||
      index >= schedule->stops.size())
    return;
  const auto &stop = schedule->stops[index];
  auto name = to_utf8(stop.name);
  for (auto &c : name)
    if (c == '\t' || c == '\r' || c == '\n')
      c = ' ';
  const auto status = driver::classify(delay, s.route.waypoint(index));
  visits.push_back({std::move(name), index, s.resets,
                    s.route.boarded - last_boarded,
                    s.route.alighted - last_alighted, s.route.onboard,
                    v.elapsed, stop.departure, v.time, delay, status});
  if (status == driver::Punctuality::Pass)
    ++drive.waypoints;
  else {
    ++drive.stops;
    drive.early += status == driver::Punctuality::Early;
    drive.late += status == driver::Punctuality::Late;
  }
  last_boarded = s.route.boarded;
  last_alighted = s.route.alighted;
}

void DrivingReport::print() const {
  const auto &d = drive;
  std::cout << "calls=" << d.stops << " early_calls=" << d.early
            << " late_calls=" << d.late << " passed_points=" << d.waypoints
            << " moving_ticks=" << d.moving
            << " automatic_ticks=" << d.automatic
            << " hard_braking=" << d.braking << " hard_turns=" << d.turns
            << " moving_open=" << d.unsafe_doors << '\n';
  std::cout << "visit\trun\tindex\tscheduled\tready\tdelay_"
               "s\tstatus\tin\tout\tload\telapsed_s\tstop\n";
  for (const auto &v : visits)
    std::cout << "call\t" << v.run + 1 << '\t' << v.index << '\t'
              << service_time(v.scheduled) << '\t' << service_time(v.ready)
              << '\t' << std::lround(v.delay) << '\t' << driver::label(v.status)
              << '\t' << v.boarded << '\t' << v.alighted << '\t' << v.onboard
              << '\t' << v.elapsed << '\t' << v.stop << '\n';
}

void DrivingReport::commit(const Session &s) const {
  const auto &file = s.options.logbook;
  if (file.empty() || !drive.ticks || !drive.stops)
    return;
  FolderLock lock(file);
  verify_output(s.content, file);
  auto book = read_book(file);
  match(book, profile);
  if (book.update(drive))
    write_user_file(s.content, file, book.encode(), driver::Book::header);
  std::cout << "logbook_entries=" << book.entries.size()
            << " logbook_journey=" << drive.id << '\n';
}
} // namespace openbus::app
