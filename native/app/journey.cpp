#include "journey.hpp"
#include "editor/project.hpp"
#include "metar.hpp"
#include "platform/metar.hpp"
#include "preferences.hpp"
#include "save_slots.hpp"
#include "user_files.hpp"

#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>

namespace openbus::app {
namespace {
constexpr std::string_view legacy = "OMSI_NATIVE_JOURNEY 1";
constexpr std::string_view v2 = "OMSI_NATIVE_JOURNEY 2";
constexpr std::string_view v3 = "OMSI_NATIVE_JOURNEY 3";
constexpr std::string_view v4 = "OMSI_NATIVE_JOURNEY 4";
constexpr std::string_view v5 = "OMSI_NATIVE_JOURNEY 5";
constexpr std::string_view v6 = "OMSI_NATIVE_JOURNEY 6";
constexpr std::string_view v7 = "OMSI_NATIVE_JOURNEY 7";
constexpr std::string_view v8 = "OMSI_NATIVE_JOURNEY 8";
constexpr std::string_view version = "OMSI_NATIVE_JOURNEY 9";
constexpr std::string_view script_version = "OMSI_NATIVE_JOURNEY 10";
constexpr std::string_view rate_version = "OMSI_NATIVE_JOURNEY 11";
constexpr std::string_view traffic_version = "OMSI_NATIVE_JOURNEY 12";
constexpr std::string_view spawn_version = "OMSI_NATIVE_JOURNEY 13";
constexpr std::string_view light_version = "OMSI_NATIVE_JOURNEY 15";
constexpr std::string_view assist_version = "OMSI_NATIVE_JOURNEY 14";
bool supported(std::string_view header) {
  return header == light_version || header == assist_version ||
         header == spawn_version || header == traffic_version ||
         header == rate_version || header == script_version ||
         header == version || header == v8 || header == v7 || header == v6 ||
         header == v5 || header == v4 || header == v3 || header == v2 ||
         header == legacy;
}
constexpr int max_ticks = 20000000;
constexpr std::size_t max_entries = 1000000, max_size = 128 * 1024 * 1024;

template <class... Values> std::string fields(const Values &...values) {
  std::ostringstream text;
  text << std::setprecision(std::numeric_limits<double>::max_digits10);
  std::size_t i = 0;
  ((text << (i++ ? " " : "") << values), ...);
  return text.str();
}

void require(bool ok, const char *error = "invalid native save") {
  if (!ok)
    throw std::runtime_error(error);
}
template <class... Values>
void parse(const std::string &line, Values &&...values) {
  std::istringstream input(line);
  require(static_cast<bool>((input >> ... >> values)));
  input >> std::ws;
  require(input.eof());
}
std::string record(std::istream &input) {
  std::string line;
  require(static_cast<bool>(std::getline(input, line)),
          "truncated native save");
  require(line.size() < 65536 && line.find('\0') == line.npos);
  if (line.ends_with('\r'))
    line.pop_back();
  return line;
}

bool same(vehicle::Controls a, vehicle::Controls b) {
  return a.throttle == b.throttle && a.brake == b.brake && a.steer == b.steer &&
         a.clutch == b.clutch;
}

std::string local_file(const Content &content, const fs::path &file) {
  return file.empty() ? ""
                      : content.require(file)
                            .lexically_relative(content.root())
                            .generic_string();
}

bool within(float v, float lo, float hi) { return v >= lo && v <= hi; }
} // namespace

fs::path quick_file(const Content &content, bool create_directory) {
  return user_folder(content, false, create_directory) / "quick.omsi";
}

SavePreview preview_journey(const fs::path &path) {
  require(fs::is_regular_file(path) && !fs::is_symlink(path),
          "expected a regular save file");
  SavePreview info;
  info.modified = fs::last_write_time(path);
  info.bytes = fs::file_size(path);
  require(info.bytes > 0 && info.bytes <= max_size, "invalid file size");
  std::ifstream file(path, std::ios::binary);
  auto line = [&] {
    std::array<char, 65538> buffer;
    require(bool(file.getline(buffer.data(),
                              static_cast<std::streamsize>(buffer.size()))),
            "missing preview record");
    require(file.gcount() > 0 && file.gcount() <= 65537);
    std::string value(buffer.data(),
                      static_cast<std::size_t>(file.gcount() - 1));
    if (value.ends_with('\r'))
      value.pop_back();
    require(value.find('\0') == value.npos);
    return value;
  };
  const auto header = line();
  require(supported(header), "unsupported journal version");
  info.version = header == light_version     ? 15
                 : header == assist_version  ? 14
                 : header == spawn_version   ? 13
                 : header == traffic_version ? 12
                 : header == rate_version    ? 11
                 : header == script_version  ? 10
                                             : header.back() - '0';
  parse(line(), info.ticks, info.automatic);
  require(info.ticks >= 0 && info.ticks <= max_ticks);
  std::string input_date, season, parent, dep, tickets, livery, schedule;
  parse(line(), input_date, season);
  parse(line(), std::quoted(info.map), std::quoted(info.bus),
        std::quoted(parent), std::quoted(info.number));
  parse(line(), std::quoted(schedule), std::quoted(dep), std::quoted(tickets),
        std::quoted(livery));
  std::size_t spawn{}, profile{};
  float departure = 0;
  parse(line(), spawn, info.tour, info.trip, profile, departure);
  require(!info.map.empty() && !info.bus.empty() && info.tour <= 100000 &&
          info.trip <= 100000);
  info.map = fs::path(info.map).filename().string();
  info.bus = fs::path(info.bus).filename().string();

  // All supported versions end in a single observation record. Seek from
  // the end so even a long recorded journey costs a bounded amount to list.
  const auto size =
      static_cast<std::size_t>(std::min<std::uintmax_t>(info.bytes, 65538));
  std::string tail(size, '\0');
  file.seekg(-static_cast<std::streamoff>(size), std::ios::end);
  require(bool(file.read(tail.data(), static_cast<std::streamsize>(size))));
  if (tail.ends_with('\n'))
    tail.pop_back();
  if (tail.ends_with('\r'))
    tail.pop_back();
  const auto start = tail.rfind('\n');
  require(start != tail.npos && tail.size() - start <= 65536,
          "missing journey summary");
  std::istringstream summary(tail.substr(start + 1));
  int ticks = 0;
  double skip = 0;
  require(bool(summary >> ticks) && ticks == info.ticks);
  for (int i = 1; i <= 13; ++i) {
    double value{};
    require(bool(summary >> value) && std::isfinite(value));
    if (i == 8)
      info.distance = value;
    if (i == 13)
      info.seconds = value;
  }
  require(bool(summary >> info.date) && info.seconds >= 0 &&
          info.seconds <= 86400 && info.distance >= 0);
  const std::array<std::string_view, 2> date{"--date", info.date};
  (void)Options::parse(date);
  for (int i = 15; i <= 20; ++i)
    require(bool(summary >> skip));
  require(bool(summary >> info.served >> info.onboard) && info.served >= 0 &&
          info.onboard >= 0);
  for (int i = 23; i <= (info.version >= 3 ? 38 : 34); ++i)
    require(bool(summary >> skip));
  if (info.version >= 3)
    require(bool(summary >> std::quoted(info.line) >>
                 std::quoted(info.destination)));
  for (const auto *s : {&info.map, &info.bus, &info.number, &info.date,
                        &info.line, &info.destination}) {
    require(s->size() < 8192 &&
            std::none_of(s->begin(), s->end(),
                         [](unsigned char c) { return c < 32 || c == 127; }));
    (void)from_utf8(*s);
  }
  info.valid = true;
  return info;
}

void prepare_resume(Options &o) {
  require(!o.resume.empty() && fs::is_regular_file(o.resume),
          "no native journey at the requested location");
  require(fs::file_size(o.resume) <= max_size,
          "native save exceeds size limit");
  auto state = std::make_shared<Checkpoint>();
  state->force_auto = o.autodrive;
  std::ifstream file(o.resume);
  const auto header = record(file);
  require(supported(header), "unrecognized native save version");
  state->format = header == light_version     ? 15
                  : header == assist_version  ? 14
                  : header == spawn_version   ? 13
                  : header == traffic_version ? 12
                  : header == rate_version    ? 11
                  : header == script_version  ? 10
                  : header == version         ? 9
                  : header == v8              ? 8
                  : header == v7              ? 7
                  : header == v6              ? 6
                  : header == v5              ? 5
                  : header == v4              ? 4
                  : header == v3              ? 3
                  : header == v2              ? 2
                                              : 1;
  parse(record(file), state->ticks, state->automatic);
  require(state->ticks >= 0 && state->ticks <= max_ticks);
  std::string date, season;
  parse(record(file), date, season);
  const std::array<std::string_view, 4> args{"--date", date, "--season",
                                             season};
  const auto validated = Options::parse(args);
  o.date = validated.date;
  o.season = validated.season;
  parse(record(file), std::quoted(o.map), std::quoted(o.bus),
        std::quoted(o.parent), std::quoted(o.number));
  parse(record(file), std::quoted(o.schedule), std::quoted(o.hof),
        std::quoted(o.tickets), std::quoted(o.livery));
  require(!o.map.empty() && !o.bus.empty());
  for (const auto *name :
       {&o.map, &o.bus, &o.parent, &o.schedule, &o.hof, &o.tickets})
    require(!fs::path(*name).is_absolute(),
            "absolute content path in native save");
  std::size_t spawn = 0;
  float departure = 0;
  parse(record(file), spawn, o.selection.tour, o.selection.trip,
        o.selection.profile, departure);
  require(spawn <= 100000 && o.selection.tour <= 100000 &&
          o.selection.trip <= 100000 && o.selection.profile <= 100000 &&
          (departure == -1 || within(departure, 0, 86400)));
  o.spawn = spawn;
  if (departure >= 0)
    o.selection.start_seconds = departure;
  else
    o.selection.start_seconds.reset();
  parse(record(file), o.time, o.temperature, o.cloud, o.rain, o.range,
        o.parking);
  require(within(o.time, 0, 86400) && within(o.temperature, -60, 65) &&
          within(o.cloud, 0, 1) && within(o.rain, 0, 1) &&
          within(o.range, 80, 1200) && within(o.parking, 0, 1));
  o.trains = 0;
  o.traffic_interval = 1;
  o.player_script_hz = 50;
  o.adaptive_traffic = false;
  o.seamless_traffic = false;
  o.auto_indicators = o.auto_heating = o.auto_interior_lights = o.auto_doors =
      false;
  o.auto_lights = state->format >= 15;
  if (state->format >= 14)
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains, o.traffic_interval, o.player_script_hz,
          o.adaptive_traffic, o.seamless_traffic, o.auto_indicators,
          o.auto_heating, o.auto_interior_lights, o.auto_doors);
  else if (state->format >= 13)
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains, o.traffic_interval, o.player_script_hz,
          o.adaptive_traffic, o.seamless_traffic);
  else if (state->format >= 12)
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains, o.traffic_interval, o.player_script_hz,
          o.adaptive_traffic);
  else if (state->format >= 11)
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains, o.traffic_interval, o.player_script_hz);
  else if (state->format >= 10) {
    unsigned interval = 0;
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains, o.traffic_interval, interval);
    require(interval == 1 || interval == 2);
    o.player_script_hz = 50 / interval;
  } else if (state->format >= 9)
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains, o.traffic_interval);
  else if (state->format >= 5)
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales, o.trains);
  else
    parse(record(file), o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
          o.manual_sales);
  require(o.cars <= 500 && o.walkers <= 500 && o.buses <= 100 &&
          o.trains <= 16 && o.traffic_interval >= 1 &&
          o.traffic_interval <= 2 &&
          (o.player_script_hz == 25 || o.player_script_hz == 50 ||
           o.player_script_hz == 60));
  o.situation.clear();
  o.weather_file.clear();
  o.user_weather.clear();
  o.wind_speed.reset();
  o.wind_from.reset();
  o.pose.reset();
  o.duty.reset();
  o.estimate_load = false;
  o.expected_load.reset();
  o.stop.reset();
  o.climate = {};
  o.plate.clear();
  o.strict_scripts = o.collisions = false;
  o.selection.timetable.reset();
  o.selection.service_date.reset();
  o.standins = true;
  o.sign = {};
  if (state->format >= 2) {
    bool saved = false;
    int next = -1;
    parse(record(file), o.strict_scripts, o.collisions, saved, next,
          std::quoted(o.plate));
    require(next >= -1 && next <= 100000);
    if (next >= 0)
      o.stop = static_cast<std::size_t>(next);
    if (saved) {
      auto &p = o.pose.emplace();
      auto &q = p.rotation;
      parse(record(file), p.tile_x, p.tile_z, p.position.x, p.position.y,
            p.position.z, q[0], q[1], q[2], q[3]);
      require(std::isfinite(length(p.position)) &&
              within(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3],
                     .999f, 1.001f));
      o.spawn.reset();
    }
    auto &c = o.climate;
    parse(record(file), c.visibility, c.lightness, c.wind_x, c.wind_z,
          c.wetness, c.snow, c.snowy_road, c.precipitation);
    require(within(c.visibility, 0, 100000) && within(c.lightness, 0, 2) &&
            within(c.wind_x, -80, 80) && within(c.wind_z, -80, 80) &&
            within(c.wetness, 0, 1) && c.precipitation >= 0 &&
            c.precipitation <= 255);
  }
  if (state->format >= 3) {
    bool chrono = false;
    int code = -1;
    auto &d = o.sign;
    parse(record(file), chrono, o.standins, code, std::quoted(d.line),
          std::quoted(d.matrix_number), std::quoted(d.matrix),
          std::quoted(d.first), std::quoted(d.second));
    if (chrono)
      o.selection.service_date = o.date;
    require(code >= -1 && code <= 999999 && d.line.size() <= 64);
    if (code >= 0)
      d.code = code;
  }
  o.manual = false;
  o.trip_count = 1;
  if (state->format >= 4) {
    std::istringstream extra(record(file));
    require(static_cast<bool>(extra >> o.manual));
    extra >> std::ws;
    if (!extra.eof()) {
      require(static_cast<bool>(extra >> o.trip_count) && o.trip_count >= 1 &&
              o.trip_count <= 256);
      extra >> std::ws;
      require(extra.eof());
    }
  }
  o.hold_for_time = false;
  if (state->format >= 6) {
    float dewpoint = 0;
    parse(record(file), dewpoint, o.hold_for_time, std::quoted(state->drive_id),
          std::quoted(state->profile));
    if (dewpoint != -999) {
      require(within(dewpoint, -100, 65), "invalid dew point in native save");
      o.climate.dewpoint = dewpoint;
    }
    if (!state->drive_id.empty()) {
      require(driver::valid_id(state->drive_id),
              "invalid logbook journey identifier");
      driver::validate_name(state->profile);
    } else
      require(state->profile.empty());
  }
  o.explicit_time = o.explicit_trip = true;
  o.match_trip = false;
  auto read_list = [&](std::vector<Command> &out, int last) {
    std::size_t count = 0;
    parse(record(file), count);
    require(count <= max_entries, "too many events in native save");
    for (std::size_t i = 0; i < count; ++i) {
      auto &event = out.emplace_back();
      parse(record(file), event.frame, event.name,
            std::quoted(event.parameter));
      require(event.frame >= 0 && event.frame <= last &&
              (!i || event.frame >= out[i - 1].frame));
    }
  };
  read_list(state->commands, std::numeric_limits<int>::max());
  read_list(state->history, state->ticks);
  require(state->commands.empty() ||
              (!state->force_auto && !state->automatic && !o.autodrive),
          "a scripted drive cannot switch to automatic mode");
  state->expected = record(file);
  o.fuel.reset();
  o.workshop.reset();
  o.wear_lifespan = 3;
  if (state->format >= 7 && state->expected.starts_with("@wear ")) {
    parse(state->expected.substr(6), o.wear_lifespan);
    require(o.wear_lifespan >= 0 && o.wear_lifespan <= 4,
            "invalid wear setting");
    state->expected = record(file);
  }
  if (state->format >= 7 && state->expected.starts_with("@fuel ")) {
    float fuel = 0;
    parse(state->expected.substr(6), fuel);
    require(within(fuel, 0, 1), "invalid initial fuel level");
    o.fuel = fuel;
    state->expected = record(file);
  }
  o.ticket_mode = 1;
  o.passenger_factor = 100;
  o.map_demand = state->format >= 8;
  if (state->format >= 7 && state->expected.starts_with("@demand ")) {
    if (state->format >= 8)
      parse(state->expected.substr(8), o.ticket_mode, o.passenger_factor,
            o.map_demand);
    else
      parse(state->expected.substr(8), o.ticket_mode, o.passenger_factor);
    require(o.ticket_mode >= 0 && o.ticket_mode <= 2 &&
                o.passenger_factor >= 0 && o.passenger_factor <= 500,
            "invalid ticket mode or passenger factor");
    state->expected = record(file);
  }
  if (state->format >= 6 && state->expected.starts_with("@sky ")) {
    auto &p = o.climate;
    parse(state->expected.substr(5), p.pressure, p.cloud_height,
          p.ground_moisture, p.ground_coverage, std::quoted(p.cloud_type));
    Atmosphere::current(o).validate();
    state->expected = record(file);
  }
  o.course.reset();
  o.tutorial = 0;
  o.lesson.reset();
  o.reading_lesson = false;
  if (state->format >= 6 && state->expected.starts_with("@lesson ")) {
    unsigned page = 0;
    parse(state->expected.substr(8), o.tutorial, page, o.language,
          o.reading_lesson);
    o.lesson = page;
    if (o.menu || o.terminal || o.input_setup || !o.ui ||
        o.sheet != Sheet::None)
      o.reading_lesson = false;
    prepare_course(Content(o.root.empty() ? discover_game() : o.root), o);
    state->expected = record(file);
  }
  if (state->format >= 8 && state->expected.starts_with("@duty ")) {
    require(o.pose && o.stop && !o.cold && !o.selection.start_seconds,
            "incomplete duty in native journey");
    std::string duty;
    parse(state->expected.substr(6), std::quoted(duty));
    o.duty = DutyState::parse(duty);
    state->expected = record(file);
  }
  if (state->format >= 8 && state->expected.starts_with("@load ")) {
    require(o.duty.has_value(), "estimated load without a scheduled duty");
    unsigned initial = 0;
    parse(state->expected.substr(6), initial);
    require(initial <= 100000, "invalid initial passenger count");
    o.estimate_load = true;
    o.expected_load = initial;
    state->expected = record(file);
  }
  o.timetable_revision.clear();
  if (state->format >= 7 && state->expected.starts_with("@timetable ")) {
    require(!o.timetable_project.empty(),
            "this journey needs the matching --timetable-project FILE");
    parse(state->expected.substr(11), o.timetable_revision);
    require(o.timetable_revision.size() == 16 &&
                o.timetable_revision.find_first_not_of("0123456789abcdef") ==
                    std::string::npos,
            "invalid timetable project fingerprint");
    require(!fs::path(o.schedule).has_parent_path(),
            "project schedule must be a single filename");
    state->expected = record(file);
  } else
    require(o.timetable_project.empty(),
            "this journey was recorded without a timetable project");
  auto &panel = o.instruments;
  panel = {};
  if (state->format >= 8 && state->expected.starts_with("@instruments ")) {
    double km = -1;
    CabInstruments::Glass glass{};
    float litres = -1;
    int target = -1;
    parse(state->expected.substr(13), km, glass.front, glass.normal,
          glass.wiped, panel.parking_lights, panel.battery_only, litres,
          target);
    if (km != -1)
      panel.odometer_km = km;
    if (glass.front != -1 || glass.normal != -1 || glass.wiped != -1)
      panel.rain = glass;
    if (litres != -1)
      panel.fuel_litres = litres;
    if (target != -1)
      panel.ibis_target_only = target;
    require(panel.valid() &&
                (!panel.fuel_litres || (panel.battery_only && !o.fuel)) &&
                (!panel.battery_only || (!o.cold && !o.autodrive)),
            "invalid saved cab instruments");
    state->expected = record(file);
  } else
    panel.odometer_km = 0; // legacy journeys published trip distance only
  if (state->format >= 6 && state->expected.starts_with("@project ")) {
    require(!o.project_file.empty(),
            "this journey needs the matching --project FILE");
    const Content content(o.root.empty() ? discover_game() : o.root);
    load_project(content, o, false);
    // Compare with a user-selected project and never follow a path
    // supplied by the journal. The payload is only comparison data.
    const auto bytes = o.project->serialize();
    std::size_t length = 0;
    parse(state->expected.substr(9), length);
    require(length == bytes.size(), "edit project length differs from journey");
    std::string saved(length, '\0');
    file.read(saved.data(), static_cast<std::streamsize>(length));
    require(file && bytes == saved, "edit project differs from journey");
    state->expected = record(file);
  } else {
    require(o.project_file.empty(),
            "this journey was recorded without an edit project");
    o.project.reset();
  }
  require(file.peek() == EOF, "trailing data in native save");
  o.checkpoint = state;
}

Journey::Journey(Options options, Progress progress)
    : initial(options),
      sim(std::move(options),
          progress ? Progress([&](std::string_view phase, float fraction) {
            progress(phase, fraction * (initial.checkpoint ? .55f : .88f));
          })
                   : Progress{}),
      automatic(initial.autodrive) {
  const bool fresh = !initial.checkpoint;
  if (initial.checkpoint) {
    if (progress)
      progress("Restoring saved journey", .55f);
    restore(*initial.checkpoint,
            progress ? Progress([&](std::string_view phase, float fraction) {
              progress(phase, .55f + .33f * fraction);
            })
                     : Progress{});
    sim.options.checkpoint.reset();
    initial.checkpoint.reset();
  }
  sim.recording = !sim.options.headless || !sim.options.save.empty();
  // Save the weather observation as a tick-zero event. Replay stays offline.
  if (fresh && initial.auto_metar && initial.situation.empty() &&
      initial.weather_file.empty() && initial.user_weather.empty()) {
    const std::string code = stations()[nearest_station(sim)].code;
    if (progress)
      progress("Fetching NOAA weather for " + code, .89f);
    try {
      const auto text = platform::metar_report(code);
      sim.conditions(
          decode_metar(code, text, std::chrono::system_clock::now()));
      sim.message("METAR   " + code);
    } catch (const std::exception &e) {
      sim.message(code + "   " + e.what());
      sim.landscape.warn(code + "   " + e.what());
    }
  }
  // Use the existing tick-zero action journal, so a restored journey
  // replays exactly the same authored light switch operation.
  if (fresh && !initial.cold && initial.situation.empty() && !initial.duty &&
      !initial.demo && initial.drive.empty() &&
      (initial.auto_start_bus ||
       (!initial.headless && !initial.frames && !initial.benchmark.samples &&
        !initial.benchmark.sweep_seconds)) &&
      sim.bus->program().blocks.contains("trigger:cp_fahrerlicht_toggle")) {
    const auto &locals = sim.bus->machine().locals;
    const auto light = locals.find("cp_fahrerlicht_sw");
    if (light == locals.end() || light->second == 0)
      sim.action(vehicle::Action::ToggleCabLight);
  }
  sim.start_trace();
}

// Record input changes at tick boundaries before applying the selected driver.
// Replay reconstructs the same controls and fixed-step simulation history.
void Journey::step(bool use_driver, vehicle::Controls manual) {
  if (use_driver != automatic) {
    automatic = use_driver;
    driver.reset();
    sim.remember("automatic", automatic ? "1" : "0");
  }
  if (!automatic && !same(previous, manual)) {
    if (sim.recording)
      sim.remember("axes", fields(manual.throttle, manual.brake, manual.steer,
                                  manual.clutch));
    previous = manual;
  }
  sim.step(automatic ? driver.update(sim, tick) : manual, automatic);
}

void Journey::playback(const Command &e) {
  if (e.name == "axes") {
    parse(e.parameter, previous.throttle, previous.brake, previous.steer,
          previous.clutch);
    require(within(previous.throttle, 0, 1) && within(previous.brake, 0, 1) &&
            within(previous.steer, -1, 1) && within(previous.clutch, 0, 1));
  } else if (e.name == "automatic") {
    parse(e.parameter, automatic);
    driver.reset();
  } else if (e.name == "sign") {
    const auto sep = e.parameter.find(' ');
    require(sep != e.parameter.npos);
    int code = 0;
    parse(e.parameter.substr(0, sep), code);
    require(sim.sign(e.parameter.substr(sep + 1), code),
            "unavailable destination in native save");
  } else if (e.name == "fare-complete") {
    sim.fare(Session::FareAction::Complete);
  } else if (e.name == "fare-coin" || e.name == "fare-issue" ||
             e.name == "fare-auto") {
    std::size_t index{};
    parse(e.parameter, index);
    if (e.name == "fare-coin")
      sim.fare(Session::FareAction::Coin, index);
    else if (e.name == "fare-issue")
      sim.fare(Session::FareAction::Issue, index);
    else
      sim.fare(Session::FareAction::Automatic, index);
  } else if (e.name == "reset") {
    std::size_t index = 0;
    parse(e.parameter, index);
    sim.reset(index);
  } else if (e.name == "time") {
    float time = 0;
    parse(e.parameter, time);
    require(within(time, -86400, 172800));
    sim.time(time);
  } else if (e.name == "atmosphere") {
    sim.conditions(Atmosphere::decode(e.parameter));
  } else if (e.name == "calendar") {
    std::string date;
    float seconds = 0;
    parse(e.parameter, date, seconds);
    const std::array<std::string_view, 2> args{"--date", date};
    sim.calendar(Options::parse(args).date, seconds);
  } else if (e.name == "weather") {
    float cloud = 0, rain = 0, temp = 0;
    parse(e.parameter, cloud, rain, temp);
    require(within(cloud, 0, 1) && within(rain, 0, 1) && within(temp, -60, 65));
    sim.weather(cloud, rain, temp);
  } else
    sim.execute(e);
}

std::string Journey::summary(int format) const {
  const auto &s = sim.state();
  const auto totals = sim.desk ? sim.desk->stats() : ticketing::Stats{};
  auto result =
      fields(sim.frame, s.position.x, s.position.y, s.position.z, s.heading,
             s.pitch, s.roll, s.speed, s.distance, s.rpm, s.steer, s.throttle,
             s.brake, s.time, date_string(s.date), static_cast<int>(s.gear),
             s.engine_on, s.parking_brake, s.door_front, s.door_rear,
             s.next_stop, sim.route.served_count, sim.route.onboard,
             sim.route.boarded, sim.route.alighted, sim.missing_surface_ticks,
             sim.resets, sim.bus->machine().executed, totals.sold,
             totals.stamped, totals.passes, totals.mistakes, totals.revenue,
             sim.scheduled.buses().size(), sim.peak_services);
  if (format >= 3)
    result += " " + fields(sim.contact_ticks, sim.impacts, sim.peak_speed,
                           sim.bus->machine().seed, std::quoted(s.line),
                           std::quoted(s.destination));
  if (format >= 3 && sim.bus->trailers().size() > 1)
    for (const auto &t : sim.bus->trailers())
      result +=
          " " + fields(t.position.x, t.position.y, t.position.z, t.heading,
                       t.pitch, t.roll, t.joint_yaw, t.joint_pitch);
  if (format >= 4) {
    result +=
        " " + fields(s.manual, s.manual_gear, s.transmission_gear, s.clutch);
    if (!sim.route.services.empty())
      result += " " + fields(sim.route.service, sim.route.layover);
  }
  if (format >= 5)
    result += " " + fields(sim.scheduled.trains().size());
  if (format >= 6) {
    const auto a = sim.bus->climate();
    const auto &d = sim.report.drive;
    result +=
        " | " +
        fields(a.cabin_temperature, a.relative_humidity, a.absolute_humidity,
               a.outside_relative_humidity, a.precipitation_rate, a.heater_on,
               a.fan_setting, a.temperature_setting, a.defrost_on, a.aircon_on,
               a.wiper_mode, a.wiper_position, a.washing, a.stop_brake_on,
               a.stop_brake_active, d.automatic, d.moving, d.stops, d.waypoints,
               d.early, d.late, d.boarded, d.alighted, d.sold, d.revenue,
               d.impacts, d.signals, d.red, d.overspeed, d.overspeed_seconds,
               d.braking, d.turns, d.unsafe_doors, sim.route.layover);
    for (std::size_t i = 1; i <= 5; ++i)
      result += " " + fields(sim.bus->door_opening(i));
  }
  if (format >= 7) {
    const auto m = sim.bus->maintenance();
    result +=
        " | " + fields(m.fuel, m.capacity, m.litres, m.litres_used,
                       m.refuelling, m.on_depot, m.engine_fault,
                       m.transmission_fault, m.electrical_fault, m.door_fault,
                       m.failed_lamps, m.battery, m.battery_fraction,
                       m.flat_battery, m.repair_minutes, m.washing, m.dirt,
                       m.dirt_wiped, m.dirt_rate);
    result += " " + Atmosphere::current(sim.options).encode();
  }
  return result;
}

void Journey::restore(const Checkpoint &state, const Progress &progress) {
  sim.commands = state.commands;
  sim.history = state.history;
  std::size_t i = 0;
  for (;;) {
    while (i < sim.history.size() && sim.history[i].frame == sim.frame)
      playback(sim.history[i++]);
    if (sim.frame == state.ticks)
      break;
    if (progress && sim.frame % 500 == 0)
      progress("Restoring native journey",
               static_cast<float>(sim.frame) / static_cast<float>(state.ticks));
    step(automatic, previous);
  }
  require(summary(state.format) == state.expected &&
              automatic == state.automatic,
          "native journey diverged during restore, check the content and "
          "runtime version");
  if (state.force_auto && !automatic) {
    automatic = true;
    sim.history.push_back({sim.frame, "automatic", "1"});
  }
  std::cout << "Restored native journey at tick " << sim.frame << '\n';
}

void Journey::save(const fs::path &path) const {
  require(!path.empty(), "missing native save path");
  require(!sim.overflow && sim.frame <= max_ticks,
          "native save exceeds recording limit");
  const auto &o = initial;
  const auto &v = sim.selection.vehicle;
  auto relative = [&](const fs::path &p) { return local_file(sim.content, p); };
  auto optional = [&](const fs::path &p) {
    return p.empty() ? std::string("none") : relative(p);
  };
  auto quote = [](const std::string &s) {
    require(s.size() < 8192 && s.find_first_of("\r\n") == s.npos,
            "invalid text in journey");
    return std::quoted(s);
  };
  const auto schedule = o.timetable_project.empty() || v.schedule.empty()
                            ? optional(v.schedule)
                            : v.schedule.filename().string();
  std::ostringstream out;
  const bool assists = o.auto_lights || o.auto_indicators || o.auto_heating ||
                       o.auto_interior_lights || o.auto_doors;
  out << (o.auto_lights              ? light_version
          : assists                  ? assist_version
          : o.seamless_traffic       ? spawn_version
          : o.adaptive_traffic       ? traffic_version
          : o.player_script_hz == 60 ? rate_version
          : o.player_script_hz == 25 ? script_version
                                     : version)
      << '\n'
      << fields(sim.frame, automatic) << '\n'
      << fields(date_string(o.date), o.season) << '\n'
      << fields(quote(relative(sim.selection.map)), quote(relative(v.bus)),
                quote(relative(v.parent)), quote(o.number))
      << '\n'
      << fields(quote(schedule), quote(optional(v.depot)),
                quote(optional(v.tickets)), quote(o.livery))
      << '\n'
      << fields(o.spawn.value_or(0), o.selection.tour, o.selection.trip,
                o.selection.profile, o.selection.start_seconds.value_or(-1))
      << '\n'
      << fields(o.time, o.temperature, o.cloud, o.rain, o.range, o.parking)
      << '\n'
      << fields(o.seed, o.cars, o.walkers, o.buses, o.cold, o.autodrive,
                o.manual_sales, o.trains, o.traffic_interval);
  if (assists)
    out << ' ' << o.player_script_hz << ' ' << o.adaptive_traffic << ' '
        << o.seamless_traffic << ' ' << o.auto_indicators << ' '
        << o.auto_heating << ' ' << o.auto_interior_lights << ' '
        << o.auto_doors;
  else if (o.seamless_traffic)
    out << ' ' << o.player_script_hz << ' ' << o.adaptive_traffic << ' '
        << o.seamless_traffic;
  else if (o.adaptive_traffic)
    out << ' ' << o.player_script_hz << ' ' << o.adaptive_traffic;
  else if (o.player_script_hz == 60)
    out << ' ' << o.player_script_hz;
  else if (o.player_script_hz == 25)
    out << " 2";
  out << '\n';
  out << fields(o.strict_scripts, o.collisions, o.pose.has_value(),
                o.stop ? static_cast<int>(*o.stop) : -1, quote(o.plate))
      << '\n';
  if (o.pose) {
    const auto &p = *o.pose;
    const auto &q = p.rotation;
    out << fields(p.tile_x, p.tile_z, p.position.x, p.position.y, p.position.z,
                  q[0], q[1], q[2], q[3])
        << '\n';
  }
  const auto &c = o.climate;
  out << fields(c.visibility, c.lightness, c.wind_x, c.wind_z, c.wetness,
                c.snow, c.snowy_road, c.precipitation)
      << '\n';
  const auto &d = o.sign;
  out << fields(o.selection.service_date.has_value(), o.standins,
                d.code.value_or(-1), quote(d.line), quote(d.matrix_number),
                quote(d.matrix), quote(d.first), quote(d.second))
      << '\n';
  out << (o.trip_count == 1 ? fields(o.manual) : fields(o.manual, o.trip_count))
      << '\n';
  const auto &log = sim.report;
  out << fields(c.dewpoint.value_or(-999.f), o.hold_for_time,
                quote(log.drive.id), quote(log.saved_profile()))
      << '\n';
  for (const auto *list : {&sim.commands, &sim.history}) {
    out << list->size() << '\n';
    for (const auto &e : *list)
      out << e.frame << ' ' << e.name << ' ' << quote(e.parameter) << '\n';
  }
  if (o.wear_lifespan != 3)
    out << "@wear " << o.wear_lifespan << '\n';
  if (o.fuel)
    out << "@fuel " << fields(*o.fuel) << '\n';
  if (o.ticket_mode != 1 || o.passenger_factor != 100 || !o.map_demand)
    out << "@demand " << fields(o.ticket_mode, o.passenger_factor, o.map_demand)
        << '\n';
  if (Atmosphere::current(o).extended())
    out << "@sky "
        << fields(c.pressure, c.cloud_height, c.ground_moisture,
                  c.ground_coverage, quote(c.cloud_type))
        << '\n';
  const auto &active = sim.options;
  if (active.course && active.lesson)
    out << "@lesson "
        << fields(active.tutorial, *active.lesson, active.language,
                  active.reading_lesson)
        << '\n';
  if (o.duty)
    out << "@duty " << quote(o.duty->serialize()) << '\n';
  if (o.estimate_load)
    out << "@load " << sim.initial_load << '\n';
  if (!o.timetable_project.empty()) {
    require(v.selection.timetable && !v.selection.timetable->project_id.empty(),
            "missing timetable selection");
    out << "@timetable " << v.selection.timetable->project_id << '\n';
  }
  const auto &panel = o.instruments;
  const auto glass = panel.rain.value_or(CabInstruments::Glass{-1, -1, -1});
  out << "@instruments "
      << fields(panel.odometer_km.value_or(-1), glass.front, glass.normal,
                glass.wiped, panel.parking_lights, panel.battery_only,
                panel.fuel_litres.value_or(-1),
                panel.ibis_target_only.value_or(-1))
      << '\n';
  if (o.project) {
    const auto bytes = o.project->serialize();
    out << "@project " << bytes.size() << '\n' << bytes;
  }
  out << summary() << '\n';
  require(out.view().size() <= max_size,
          "journey exceeds the native save size limit");
  write_user_file(sim.content, path, out.view(), supported);
  std::cout << "Saved native journey " << path << " at tick " << sim.frame
            << '\n';
}
void Journey::finish() const {
  sim.finish();
  if (!sim.options.export_settings.empty())
    Preferences::current(sim.options)
        .save(sim.content, sim.options.export_settings);
  if (!sim.options.export_weather.empty())
    Atmosphere::current(sim.options)
        .save(sim.content, sim.options.export_weather);
  if (!sim.options.save.empty())
    save(sim.options.save);
  sim.report.commit(sim);
}
} // namespace openbus::app
