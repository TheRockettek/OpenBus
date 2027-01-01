#include "situation.hpp"

#include "data_reader.hpp"
#include "depot.hpp"
#include "omsi.hpp"
#include "service.hpp"

#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>

namespace openbus::situation {
namespace {
namespace fs = std::filesystem;

std::string trim(std::string_view text) {
  const auto begin = text.find_first_not_of(" \t\r\n");
  if (begin == text.npos)
    return {};
  return std::string(
      text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1));
}

bool regular(const fs::path &file) {
  std::error_code ec;
  return !file.empty() && fs::is_regular_file(file, ec);
}

// Never open a file of a different type by following a symlink or by
// accepting an unexpected extension in a supplied situation record.
fs::path resolve(const Content &content, const fs::path &file,
                 std::string_view extension, const fs::path &fallback = {}) {
  auto path = content.find(file);
  if (path.empty() && !fallback.empty() && file == file.filename() &&
      file.string().find('\\') == std::string::npos)
    path = content.find(fallback, file);
  if (!regular(path) || key(path.extension().string()) != extension)
    throw std::runtime_error("missing or invalid " + std::string(extension) +
                             " file " + file.string());
  return path;
}

struct Reader {
  fs::path path;
  std::istringstream input;
  std::size_t number = 0;

  explicit Reader(const fs::path &file) try
      : path(file), input(read_text(path)) {
  } catch (const std::invalid_argument &e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }

  [[noreturn]] void fail(std::string_view reason) const {
    throw std::runtime_error(path.string() + ":" + std::to_string(number) +
                             ": " + std::string(reason));
  }

  bool next(std::string &line) {
    if (!std::getline(input, line))
      return false;
    ++number;
    if (line.ends_with('\r'))
      line.pop_back();
    if (line.find('\0') != line.npos)
      fail("unexpected NUL in text");
    return true;
  }

  std::string read() {
    std::string value;
    if (!next(value))
      fail("truncated record");
    return value;
  }

  std::string field() {
    const auto text = trim(read());
    if (text.starts_with('[') && text.ends_with(']'))
      fail("missing field before next command");
    return text;
  }

  template <class T> T scalar() {
    auto token = field();
    if (token.starts_with('+'))
      token.erase(0, 1);
    T value{};
    const auto [end, ec] =
        std::from_chars(token.data(), token.data() + token.size(), value);
    if (ec != std::errc{} || end != token.data() + token.size() ||
        !std::isfinite(value))
      fail("invalid numeric field");
    return value;
  }

  int integer() { return scalar<int>(); }
  int bounded(int low, int high) {
    const int n = integer();
    if (n < low || n > high)
      fail("integer field out of range");
    return n;
  }
  float real() { return scalar<float>(); }
  Point3 point() { return {real(), real(), real()}; }

  Point3 optional_point() {
    const auto first = input.peek();
    if (first == std::char_traits<char>::eof() || first == '[' ||
        first == '\n' || first == '\r')
      return {};
    return point();
  }

  std::string description() {
    std::string result, line;
    while (next(line)) {
      if (key(trim(line)) == "[end]")
        return result;
      if (!result.empty())
        result += '\n';
      result += line;
    }
    fail("unterminated description");
  }
};

void localized(const Content &content, const fs::path &file,
               std::string_view language, std::string &name,
               std::string &description) {
  if (language.empty())
    return;
  if (language.size() != 3 ||
      !std::all_of(language.begin(), language.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
      }))
    throw std::invalid_argument("expected a three-letter language code");
  const auto sidecar =
      content.find(file.parent_path(),
                   file.stem().string() + "_" + std::string(language) + ".dsc");
  if (!regular(sidecar) || sidecar.parent_path() != file.parent_path() ||
      key(sidecar.extension().string()) != ".dsc")
    return;
  Reader r(sidecar);
  std::string line, local_name = name, local_description = description;
  while (r.next(line)) {
    const auto tag = key(trim(line));
    if (tag == "[name]")
      local_name = trim(r.read());
    else if (tag == "[description]")
      local_description = r.description();
  }
  name = std::move(local_name);
  description = std::move(local_description);
}

void read_clock(Reader &r, Situation &out) {
  using namespace std::chrono;
  const year y{r.bounded(1, 9999)};
  const int ordinal = r.bounded(1, y.is_leap() ? 366 : 365);
  out.date = year_month_day{sys_days(y / January / 1) + days(ordinal - 1)};
  const int hour = r.bounded(0, 23), minute = r.bounded(0, 59);
  const double seconds = r.scalar<double>();
  if (seconds < 0 || seconds >= 60)
    r.fail("seconds outside [0,60)");
  out.time = std::min(static_cast<float>(hour * 3600 + minute * 60 + seconds),
                      std::nextafter(86400.f, 0.f));
}

Vehicle read_vehicle(Reader &r, const Content &content) {
  Vehicle v;
  v.bus_reference = r.field();
  const auto path = content.find(v.bus_reference);
  if (regular(path) && key(path.extension().string()) == ".bus")
    v.bus = path;
  v.position = r.point();
  for (auto &item : v.rotation)
    item = r.real();
  double norm = 0;
  for (auto q : v.rotation)
    norm += double(q) * q;
  if (norm < 1e-12)
    r.fail("invalid vehicle quaternion");
  for (auto &q : v.rotation)
    q = static_cast<float>(q / std::sqrt(norm));
  v.velocity = r.point();
  v.tile_x = r.integer();
  v.tile_z = r.integer();
  v.odometer = r.scalar<double>();
  if (v.odometer >= 0 && v.odometer <= 1e12)
    v.instruments.odometer_km = v.odometer;
  v.hof = trim(r.read());
  return v;
}

// The length on disk is Delphi High(array), including -1 for an empty
// array. Names and values can be blank or resemble OSN commands. Keep a
// small display allowlist. Never replay variable pairs into a script VM.
void read_variables(Reader &r, Vehicle *vehicle, bool strings) {
  // Require complete, mutually consistent sets. Some add-ons reuse one
  // variable name for a different control. Never infer a stopped or
  // unprogrammed vehicle solely from a missing field.
  CabInstruments::Glass glass{-1, -1, -1};
  bool stopped = false, engine_off = false, brake = false, switched = false,
       powered = false;
  bool park_position = false, lamps = false, blank_line = false,
       blank_route = false, no_route = false;
  std::optional<float> fuel;
  const int last = r.bounded(-1, 1'000'000);
  for (int i = 0; i <= last; ++i) {
    const auto name = r.read(), value = r.read();
    if (!vehicle)
      continue;
    const auto field = key(trim(name));
    if (!strings) {
      const auto text = trim(value);
      double code = 0;
      const auto [end, ec] =
          std::from_chars(text.data(), text.data() + text.size(), code);
      if (ec != std::errc{} || end != text.data() + text.size() ||
          !std::isfinite(code))
        continue;
      if (field == "ibis_terminuscode" && code >= 0 && code <= 999999 &&
          std::abs(code - std::round(code)) <= .01)
        vehicle->terminus_code = static_cast<int>(std::round(code));
      else if (field == "ibis_liniekurs")
        blank_line = code == 0;
      else if (field == "ibis_route")
        blank_route = code == 0;
      // Saved integers can have small text conversion residuals,
      // e.g. -0.99999998430675 for the route-index sentinel.
      else if (field == "ibis_routeindex")
        no_route = std::abs(code + 1) < 1e-5;
      else if (field == "cp_schluessel_rot")
        park_position = std::abs(code - .5) < .001;
      else if (field == "lights_stand")
        lamps = code > .1 && code <= 1;
      else if (field == "engine_n")
        stopped = code == 0;
      else if (field == "engine_on")
        engine_off = code == 0;
      else if (field == "bremse_feststell")
        brake = std::abs(code - 1) < 1e-5;
      else if (field == "elec_busbar_main_sw")
        switched = std::abs(code - 1) < 1e-5;
      else if (field == "elec_busbar_main")
        powered = code > .4 && code <= 1;
      else if (field == "engine_tank_content" && code > 0 && code <= 10000)
        fuel = static_cast<float>(code);
      else if (code >= 0 && code <= 1) {
        if (field == "rain_window_front_wetness")
          glass.front = static_cast<float>(code);
        else if (field == "rain_window_norm_wetness")
          glass.normal = static_cast<float>(code);
        else if (field == "rain_window_wiped_wetness")
          glass.wiped = static_cast<float>(code);
      }
    } else if (value.size() > 1024)
      continue;
    else if (field == "number")
      vehicle->number = trim(value);
    else if (field == "ident" && !trim(value).empty())
      vehicle->plate = trim(value);
    else if (field == "kennzeichen" && vehicle->plate.empty())
      vehicle->plate = trim(value);
    else if (field == "matrix_nr")
      vehicle->matrix_nr = value;
    else if (field == "matrix_terminus")
      vehicle->matrix_terminus = value;
    else if (field == "matrix_terminusl1")
      vehicle->matrix_terminus_l1 = value;
    else if (field == "matrix_terminusl2")
      vehicle->matrix_terminus_l2 = value;
  }
  if (!vehicle || strings)
    return;
  auto &instruments = vehicle->instruments;
  if (glass.front >= 0 && glass.normal >= 0 && glass.wiped >= 0)
    instruments.rain = glass;
  instruments.parking_lights = park_position && lamps;
  if (blank_line && blank_route && no_route &&
      vehicle->terminus_code.value_or(0) > 0)
    instruments.ibis_target_only = vehicle->terminus_code;
  const auto velocity = vehicle->velocity;
  instruments.battery_only = stopped && engine_off && brake && switched &&
                             powered && dot(velocity, velocity) < .01f;
  if (instruments.battery_only && fuel && *fuel > 0)
    instruments.fuel_litres = fuel;
}

fs::path find_hof(const Content &content, const Vehicle &vehicle) {
  const auto folder = vehicle.bus.parent_path();
  const auto name = key(vehicle.hof);
  std::vector<fs::path> declared, unnamed;
  for (const auto &entry : fs::directory_iterator(folder)) {
    if (key(entry.path().extension().string()) != ".hof" || entry.is_symlink())
      continue;
    const auto file = content.find(entry.path());
    if (file.parent_path() != folder || !regular(file))
      continue;
    std::string value;
    try {
      data::Reader reader(file);
      std::string tag;
      while (reader.tag(tag)) {
        if (tag != "[name]")
          continue;
        const auto row = reader.text();
        value = key(trim(row.substr(0, row.find('\t'))));
        break;
      }
    } catch (const std::runtime_error &) {
      continue;
    } catch (const std::invalid_argument &) {
      continue;
    }
    if (value == name)
      declared.push_back(file);
    else if (value.empty() && key(file.stem().string()) == name)
      unnamed.push_back(file);
  }
  const auto &candidates = declared.empty() ? unnamed : declared;
  if (candidates.empty())
    throw std::runtime_error("missing HOF " + vehicle.hof);
  if (candidates.size() > 1)
    throw std::runtime_error("ambiguous HOF " + vehicle.hof);
  // Reject stale or malformed depot bodies before handing them to the host.
  Depot::load(candidates.front());
  return candidates.front();
}

float cloud_cover(std::string_view name) {
  const auto type = key(trim(name));
  if (type.empty() || type == "-1")
    return 0;
  if (type.starts_with("overcast"))
    return 1;
  if (type == "cumulus 1")
    return .28f;
  if (type == "cumulus 2")
    return .52f;
  if (type == "cumulus 3")
    return .78f;
  return .5f;
}

} // namespace

float cloud_amount(std::string_view name) { return cloud_cover(name); }

void resolve_timetable(const Content &content, Situation &situation,
                       std::chrono::year_month_day service_date) {
  if (!service_date.ok())
    throw std::invalid_argument("invalid situation service date");
  constexpr std::string_view prefix = "saved timetable ";
  std::erase_if(situation.warnings,
                [&](const auto &item) { return item.starts_with(prefix); });
  if (!situation.vehicle || !situation.vehicle->timetable)
    return;
  auto &tt = *situation.vehicle->timetable;
  tt.file.clear();
  tt.tour_index = tt.stops = 0;
  try {
    if (situation.map.empty())
      throw std::runtime_error("missing map");
    if (tt.line.empty() || tt.tour.empty() || tt.entry < 0)
      throw std::runtime_error("invalid saved selection");
    auto data = std::make_shared<TimetableData>(
        TimetableData::load(content.require(situation.map), service_date));
    const auto file = data->file(tt.line + ".ttl");
    data::Reader reader(file);
    std::string tag;
    std::size_t tours = 0;
    std::optional<std::size_t> match;
    while (reader.tag(tag)) {
      if (tag != "[newtour]")
        continue;
      if (key(trim(reader.text())) == key(tt.tour)) {
        if (match)
          reader.fail("ambiguous tour");
        match = tours;
      }
      ++tours;
    }
    if (!match)
      throw std::runtime_error("missing tour");
    ScheduleSelection selection;
    selection.timetable = std::move(data);
    selection.tour = *match;
    selection.trip = static_cast<std::size_t>(tt.entry);
    const auto service = Schedule::load(file, selection);
    if (service.stops.empty())
      throw std::runtime_error("no scheduled stops");
    tt.file = file;
    tt.tour_index = *match;
    tt.stops = service.stops.size();
    if (tt.next_stop < 0 || static_cast<std::size_t>(tt.next_stop) >= tt.stops)
      situation.warnings.emplace_back(std::string(prefix) +
                                      "stop index outside selected trip");
  } catch (const std::runtime_error &e) {
    situation.warnings.emplace_back(std::string(prefix) + tt.line + " / " +
                                    tt.tour + ", " + e.what());
  } catch (const std::invalid_argument &e) {
    situation.warnings.emplace_back(std::string(prefix) + tt.line + " / " +
                                    tt.tour + ", " + e.what());
  }
}

Weather load_weather(const Content &content, const fs::path &file,
                     std::string_view language) {
  Weather result;
  result.source = resolve(content, file, ".owt", "Weather");
  Reader r(result.source);
  std::string line;
  bool recognized = false;
  while (r.next(line)) {
    if (!line.starts_with('['))
      continue;
    const auto tag = key(trim(line));
    if (tag == "[name]")
      result.name = trim(r.read());
    else if (tag == "[description]")
      result.description = r.description();
    else if (tag == "[fog]") {
      result.visibility = r.real();
      if (result.visibility <= 0)
        result.visibility = 100000;
      result.lightness = r.real();
    } else if (tag == "[wind]") {
      result.wind_direction = r.real();
      result.wind_speed = r.real();
    } else if (tag == "[temp]") {
      result.temperature = r.real();
      result.dewpoint = r.real();
    } else if (tag == "[press]")
      result.pressure = r.real();
    else if (tag == "[clouds]") {
      result.cloud_type = r.field();
      result.cloud_height = r.real();
    } else if (tag == "[precip]") {
      result.precipitation = r.bounded(0, 255);
      result.rate = r.bounded(0, 255);
      result.precipitation_vector = r.optional_point();
    } else if (tag == "[groundwet]") {
      result.ground_moisture = r.real();
      result.ground_coverage = r.real();
      result.ground_wetness = r.real();
    } else if (tag == "[snow]")
      result.snow = true;
    else if (tag == "[snowonroad]")
      result.snow_on_road = true;
    else
      continue;
    recognized = true;
  }
  if (!recognized)
    r.fail("no weather records");
  result.cloud = cloud_cover(result.cloud_type);
  result.effective_visibility = result.visibility;
  if (result.rate && (result.precipitation == 1 || result.precipitation == 2)) {
    result.rain = static_cast<float>(result.rate) / 255;
    const float cap = result.precipitation == 2 ? 20000.f : 100000.f;
    result.effective_visibility =
        std::min(result.visibility, cap / static_cast<float>(result.rate));
  }
  localized(content, result.source, language, result.name, result.description);
  return result;
}

Situation load(const Content &content, const fs::path &file,
               std::string_view language, Selection selection) {
  Situation result;
  result.source = resolve(content, file, ".osn", "Situations");
  Reader r(result.source);
  std::string line;
  Vehicle *current = nullptr;
  bool clock = false, map = false;
  while (r.next(line)) {
    if (!line.starts_with('['))
      continue;
    const auto tag = key(trim(line));
    if (tag == "[name]")
      result.name = trim(r.read());
    else if (tag == "[description]")
      result.description = r.description();
    else if (tag == "[map]") {
      if (map)
        r.fail("duplicate map");
      map = true;
      result.map_reference = r.field();
      if (result.map_reference.empty())
        r.fail("empty map reference");
      const auto global = content.find(result.map_reference);
      if (regular(global) && key(global.filename().string()) == "global.cfg")
        result.map = global.parent_path();
      else {
        result.warnings.push_back("missing map " + result.map_reference);
        // Some shipped laststn files still name a development folder.
        // Restrict relocation to their own map's canonical directory.
        const auto owner = result.source.parent_path();
        if (key(result.source.filename().string()) == "laststn.osn" &&
            owner.parent_path() == content.find("maps")) {
          const auto own_map = content.find(owner, "global.cfg");
          if (regular(own_map) && own_map.parent_path() == owner) {
            result.map = owner;
            result.warnings.back() +=
                ", using containing map " + owner.filename().string();
          }
        }
      }
    } else if (tag == "[time]") {
      if (clock)
        r.fail("duplicate time");
      clock = true;
      read_clock(r, result);
    } else if (tag == "[centerkachel]") {
      result.tile_x = r.integer();
      result.tile_z = r.integer();
    } else if (tag == "[mapcam]") {
      result.map_camera = r.point();
      for (int i = 0; i < 3; ++i)
        r.real();
    } else if (tag == "[egopos]") {
      for (int i = 0; i < 5; ++i)
        r.real();
    } else if (tag == "[tt_active]")
      result.timetable_active = true;
    else if (tag == "[actuweather]")
      result.live_weather = true;
    else if (tag == "[vehicle]") {
      if (result.vehicles.size() >= 65536)
        r.fail("too many vehicle records");
      result.vehicles.push_back(read_vehicle(r, content));
      current = &result.vehicles.back();
    } else if (tag == "[ismyvehicle]") {
      if (!current || current->player_marked)
        r.fail("unexpected player vehicle marker");
      current->player_marked = true;
    } else if (tag == "[coupledwith]") {
      if (!current)
        r.fail("coupled section without vehicle");
      current->coupled_with = r.integer();
    } else if (tag == "[vars]" || tag == "[stringvars]")
      read_variables(r, current, tag == "[stringvars]");
    else if (tag == "[settimetable]") {
      if (!current)
        r.fail("timetable without vehicle");
      current->timetable =
          Timetable{r.field(),   r.field(),         r.integer(),
                    r.integer(), r.bounded(0, 255), r.integer()};
    } else if (tag == "[myvehicle]")
      result.vehicle_id = r.integer();
    else if (tag == "[view]")
      result.view = r.integer();
  }
  if (!map || !clock)
    r.fail("missing required map or time");
  if (selection.ordinal) {
    if (*selection.ordinal >= result.vehicles.size())
      r.fail("saved vehicle ordinal out of range");
    result.selected = selection.ordinal;
  } else if (!selection.inventory) {
    for (std::size_t i = 0; i < result.vehicles.size(); ++i) {
      if (!result.vehicles[i].player_marked)
        continue;
      if (result.selected)
        r.fail("ambiguous player vehicle, choose --situation-vehicle N");
      result.selected = i;
    }
  }
  if (result.selected)
    result.vehicle = result.vehicles.at(*result.selected);
  if (result.vehicle && result.vehicle->bus.empty())
    result.warnings.push_back("missing vehicle " +
                              result.vehicle->bus_reference);
  else if (result.vehicle && !result.vehicle->hof.empty()) {
    try {
      result.vehicle->hof_file = find_hof(content, *result.vehicle);
    } catch (const std::runtime_error &e) {
      result.warnings.emplace_back(e.what());
    } catch (const std::invalid_argument &e) {
      result.warnings.emplace_back(e.what());
    }
  }
  resolve_timetable(content, result, result.date);
  try {
    localized(content, result.source, language, result.name,
              result.description);
  } catch (const std::runtime_error &e) {
    result.warnings.emplace_back(e.what());
  }
  const auto weather = result.source.string() + ".owt";
  if (content.find(weather).empty())
    result.warnings.push_back("missing companion weather file");
  else {
    try {
      result.weather = load_weather(content, weather, language);
    } catch (const std::runtime_error &e) {
      result.warnings.emplace_back(e.what());
    } catch (const std::invalid_argument &e) {
      result.warnings.emplace_back(e.what());
    }
  }
  return result;
}

std::vector<fs::path> list(const Content &content) {
  std::vector<fs::path> files;
  for (const auto *dir : {"Situations", "maps"}) {
    const auto folder = content.find(dir);
    if (folder.empty())
      continue;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec);
         !ec && it != fs::directory_iterator{}; it.increment(ec)) {
      auto candidate = it->path();
      if (std::string_view(dir) == "maps")
        candidate /= "laststn.osn";
      if (key(candidate.extension().string()) != ".osn")
        continue;
      const auto resolved = content.find(candidate);
      if (regular(resolved) && key(resolved.extension().string()) == ".osn")
        files.push_back(resolved);
    }
  }
  std::sort(files.begin(), files.end());
  files.erase(std::unique(files.begin(), files.end()), files.end());
  return files;
}

} // namespace openbus::situation
