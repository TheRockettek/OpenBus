#include "service.hpp"
#include "content.hpp"
#include "data_reader.hpp"
#include "tour_clock.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace openbus {
namespace {
namespace fs = std::filesystem;
using Id = std::uint32_t;

using data::Reader;
using data::sibling;

std::string trimmed(std::string_view value) {
  const auto begin = value.find_first_not_of(" \t\r");
  if (begin == value.npos)
    return {};
  return std::string(
      value.substr(begin, value.find_last_not_of(" \t\r") - begin + 1));
}

std::string filename_key(std::string_view name) {
  if (name.empty() || name == "." || name == ".." ||
      name.find_first_of("/\\:") != name.npos || name.find('\0') != name.npos)
    throw std::runtime_error("expected a timetable basename");
  return key(name);
}

using Date = TimetableData::Date;
std::uint32_t unsigned_field(std::string_view value, const fs::path &path) {
  std::uint32_t n = 0;
  const auto token = trimmed(value);
  const auto [end, ec] =
      std::from_chars(token.data(), token.data() + token.size(), n);
  if (ec != std::errc{} || end != token.data() + token.size())
    throw std::runtime_error(path.string() + ": invalid Chrono field");
  return n;
}

// TChrono.CheckScenario (005a6bec) includes the start and end days and
// ignores scenarios with no date bounds. Keep layer order deterministic
// even on filesystems with a different directory iteration order.
struct Layer {
  std::optional<Date> start, end;
  ChronoLayer settings;

  explicit Layer(const fs::path &path) {
    settings.folder = path.parent_path();
    std::istringstream input(read_text(path));
    std::string line;
    std::uint32_t names = 0;
    while (std::getline(input, line)) {
      if (!line.starts_with('[')) {
        if (names) {
          auto name = trimmed(line);
          if (!name.empty()) {
            filename_key(name);
            settings.disabled_lines.push_back(name);
            --names;
          }
        }
        continue;
      }
      // Some shipped lists declare more lines than the file contains.
      // Stop at EOF or the next command, preserving listed names only.
      names = 0;
      const auto tag = key(trimmed(line));
      if (tag == "[ticketpack]" || tag == "[moneysystem]") {
        if (!std::getline(input, line))
          throw std::runtime_error(path.string() + ": missing Chrono field");
        (tag == "[ticketpack]" ? settings.ticket_pack : settings.money_system) =
            trimmed(line);
        continue;
      }
      if (tag != "[startdate]" && tag != "[enddate]" &&
          tag != "[deactivate_lines]")
        continue;
      if (!std::getline(input, line))
        throw std::runtime_error(path.string() + ": missing Chrono field");
      auto n = unsigned_field(line, path);
      if (tag == "[deactivate_lines]")
        names = n;
      else {
        if (n < 10101 || n > 99991231)
          throw std::runtime_error(path.string() + ": invalid Chrono date");
        const Date date{std::chrono::year{static_cast<int>(n / 10000)},
                        std::chrono::month{n / 100 % 100},
                        std::chrono::day{n % 100}};
        if (!date.ok())
          throw std::runtime_error(path.string() + ": invalid Chrono date");
        (tag == "[startdate]" ? start : end) = date;
      }
    }
    if (start && end && *start > *end)
      throw std::runtime_error(path.string() + ": reversed Chrono dates");
  }

  bool active(Date date) const {
    return (start || end) && (!start || *start <= date) &&
           (!end || date <= *end);
  }
};

fs::path adjacent(const fs::path &path, const std::string &name,
                  const std::shared_ptr<const TimetableData> &timetable) {
  if (timetable)
    return timetable->file(name);
  filename_key(name);
  auto file = sibling(path, name);
  if (fs::canonical(file).filename() != file.filename())
    throw std::runtime_error("unexpected timetable file alias");
  return file;
}

// TTimeTableMan.LoadLine (0072bc3c). A tour entry references a trip basename,
// a zero-based profile and a departure time. A line may have several tours.
fs::path select_entry(const fs::path &path, ScheduleSelection &selection) {
  Reader in(path);
  TourClock clock;
  std::string tag;
  std::size_t tours = 0, entry = 0;
  while (in.tag(tag)) {
    if (tag == "[newtour]") {
      ++tours;
      entry = 0;
    } else if (tag == "[addtrip]" && tours && tours - 1 == selection.tour) {
      const auto name = in.text();
      const auto profile = in.integer();
      const float departure = clock.next(in.seconds());
      if (entry++ != selection.trip)
        continue;
      selection.profile = profile;
      if (!selection.start_seconds)
        selection.start_seconds = departure;
      return adjacent(path, name + ".ttp", selection.timetable);
    }
  }
  in.fail("tour or trip index out of range");
}

struct StationList {
  std::map<Id, Text> names;
  std::map<std::pair<Id, Id>, float> lengths;

  void add_stops(const fs::path &file) {
    std::string tag;
    Reader stops(file);
    while (stops.tag(tag)) {
      if (tag != "[busstop]")
        continue;
      const auto name = from_utf8(stops.text());
      stops.text(); // map tile number
      names.try_emplace(stops.integer(), name);
    }
  }
  void add_links(const fs::path &file) {
    std::string tag;
    Reader links(file);
    while (links.tag(tag)) {
      if (tag != "[stnlink]")
        continue;
      const auto length = links.number();
      const auto from = links.integer(), to = links.integer();
      // First occurrence wins. All readers visit active layers in
      // reverse precedence order, then the base configuration.
      lengths.try_emplace(std::pair{from, to}, length);
    }
  }
};

} // namespace

float Schedule::Timing::time(bool later) const {
  if (arrival && departure)
    return later ? std::max(*arrival, *departure)
                 : std::min(*arrival, *departure);
  return arrival ? *arrival : departure.value();
}

// RefreshProfile (00734374) looks backwards and forwards for manually timed
// stops. Matched distances use the midpoint as in LinearInterpolate (007f0aa0).
void Schedule::apply_profile(std::span<const Timing> times, float distance,
                             float duration, float start) {
  if (times.size() != stops.size())
    throw std::invalid_argument("profile row count differs from stop count");
  struct Anchor {
    float position, time;
  };
  std::vector<Anchor> next(times.size());
  Anchor right{distance, duration};
  for (std::size_t i = times.size(); i-- > 0;) {
    if (times[i].fixed())
      right = {stops[i].distance, times[i].time(false)};
    next[i] = right;
  }
  Anchor left{0, 0};
  for (std::size_t i = 0; i < times.size(); ++i) {
    const auto &t = times[i];
    auto &stop = stops[i];
    if (t.fixed())
      left = {stop.distance, t.time(true)};
    right = next[i];
    const double dx = static_cast<double>(right.position) - left.position;
    const double dy = static_cast<double>(right.time) - left.time;
    const float time = static_cast<float>(
        dx == 0
            ? (left.time + right.time) * 0.5
            : left.time + (static_cast<double>(stop.distance) - left.position) *
                              (dy / dx));
    stop.arrival =
        start + t.arrival.value_or(std::min(time, t.departure.value_or(time)));
    stop.departure =
        start + t.departure.value_or(std::max(time, t.arrival.value_or(time)));
    stop.stopping = t.stopping;
  }
}
std::vector<ChronoLayer> active_chrono(const fs::path &map_directory,
                                       Date date) {
  if (!date.ok())
    throw std::invalid_argument("invalid Chrono date");
  const Content content(map_directory);
  const auto chrono = content.find("Chrono");
  if (chrono.empty() || !fs::is_directory(chrono))
    return {};
  if (chrono.parent_path() != content.root() ||
      key(chrono.filename().string()) != "chrono")
    throw std::runtime_error("unexpected Chrono directory alias " +
                             chrono.string());
  std::vector<ChronoLayer> layers;
  for (const auto &entry : fs::directory_iterator(chrono)) {
    if (entry.is_symlink() || !entry.is_directory())
      continue;
    const auto cfg = content.find(entry.path(), "Chrono.cfg");
    if (cfg.empty() || !fs::is_regular_file(cfg))
      continue;
    if (cfg.parent_path() != entry.path() ||
        key(cfg.filename().string()) != "chrono.cfg")
      throw std::runtime_error("unexpected Chrono file alias " + cfg.string());
    Layer layer(cfg);
    if (layer.active(date))
      layers.push_back(std::move(layer.settings));
  }
  std::sort(layers.begin(), layers.end(),
            [](const ChronoLayer &a, const ChronoLayer &b) {
              return a.folder < b.folder;
            });
  return layers;
}

struct TimetableData::Index {
  std::map<std::string, fs::path> files;
  mutable std::once_flag initialized;
  mutable std::unique_ptr<StationList> stations;

  const StationList &lookup(const TimetableData &timetable) const {
    // A catalogue may contain hundreds of trip/profile combinations.
    // Parse the stop and link files only once for that calendar view.
    std::call_once(initialized, [&] {
      auto result = std::make_unique<StationList>();
      for (const auto &path : timetable.stop_lists)
        result->add_stops(path);
      for (const auto &path : timetable.link_lists)
        result->add_links(path);
      stations = std::move(result);
    });
    return *stations;
  }
};

TimetableData TimetableData::load(const fs::path &map_directory,
                                  std::optional<Date> date) {
  return build(map_directory, date, {});
}

TimetableData TimetableData::build(const fs::path &map,
                                   std::optional<Date> date,
                                   const fs::path &selected_layer) {
  if (date && !date->ok())
    throw std::invalid_argument("invalid timetable date");
  const Content content(map);
  TimetableData result;
  result.map_folder = content.root();
  auto index = std::make_shared<Index>();
  const auto child = [&](const fs::path &owner, const std::string &name) {
    const auto path = content.find(owner, platform::path(name));
    if (path.empty())
      return fs::path{};
    if (path.parent_path() != owner ||
        key(platform::utf8(path.filename())) != key(name))
      throw std::runtime_error("unexpected timetable directory or file alias " +
                               path.string());
    return path;
  };
  const auto add = [&](const fs::path &owner) {
    const auto folder = child(owner, "TTData");
    if (folder.empty() || !fs::is_directory(folder))
      return;
    result.folders.push_back(folder);
    std::set<std::string> seen;
    for (const auto &entry : fs::directory_iterator(folder)) {
      const auto name = key(platform::utf8(entry.path().filename()));
      const bool stops = name == "busstops.cfg", links = name == "stnlinks.cfg";
      if (!stops && !links && !name.ends_with(".ttl") &&
          !name.ends_with(".ttp") && !name.ends_with(".ttr"))
        continue;
      if (entry.is_symlink() || !entry.is_regular_file())
        continue;
      filename_key(name);
      if (!seen.emplace(name).second)
        throw std::runtime_error("ambiguous timetable filename " + name);
      if (stops)
        result.stop_lists.push_back(entry.path());
      else if (links)
        result.link_lists.push_back(entry.path());
      else
        index->files[name] = entry.path();
    }
  };
  add(content.root());
  if (date) {
    for (const auto &layer : active_chrono(content.root(), *date)) {
      for (const auto &name : layer.disabled_lines)
        index->files.erase(key(name) + ".ttl");
      add(layer.folder);
    }
  } else if (!selected_layer.empty()) {
    // An explicitly named Chrono file has no implicit date. Only its
    // own dependencies and the base folder can be inferred safely.
    add(selected_layer);
  }
  for (const auto &[name, path] : index->files)
    if (name.ends_with(".ttl"))
      result.lines.push_back(path);
  std::reverse(result.folders.begin(), result.folders.end());
  std::reverse(result.stop_lists.begin(), result.stop_lists.end());
  std::reverse(result.link_lists.begin(), result.link_lists.end());
  result.index = std::move(index);
  return result;
}

fs::path TimetableData::file(std::string_view basename) const {
  const auto name = filename_key(basename);
  if (index) {
    const auto item = index->files.find(name);
    if (item != index->files.end())
      return item->second;
  }
  throw std::runtime_error("missing or inactive timetable file " +
                           std::string(basename));
}

std::vector<fs::path>
TimetableData::definitions(std::string_view extension) const {
  const auto suffix = key(extension);
  if (!index || (suffix != ".ttp" && suffix != ".ttl" && suffix != ".ttr"))
    throw std::invalid_argument(
        "expected active timetable extension .ttp, .ttl or .ttr");
  std::vector<fs::path> result;
  for (const auto &[name, path] : index->files)
    if (name.ends_with(suffix))
      result.push_back(path);
  return result;
}

const TimetableData::StopNames &TimetableData::station_names() const {
  if (!index)
    throw std::logic_error("empty timetable view");
  return index->lookup(*this).names;
}

const TimetableData::LinkLengths &TimetableData::link_lengths() const {
  if (!index)
    throw std::logic_error("empty timetable view");
  return index->lookup(*this).lengths;
}

TimetableData TimetableData::overlay(std::span<const fs::path> files,
                                     std::string identity) const {
  if (!index || files.empty() || identity.empty())
    throw std::invalid_argument("empty timetable project");
  auto result = *this;
  result.project_id = std::move(identity);
  result.folders.insert(result.folders.begin(), files.front().parent_path());
  auto combined = std::make_shared<Index>();
  combined->files = index->files;
  std::set<std::string> seen;
  for (const auto &path : files) {
    const auto name = filename_key(platform::utf8(path.filename()));
    if ((!name.ends_with(".ttp") && !name.ends_with(".ttl") &&
         !name.ends_with(".ttr") && name != "ailists.cfg") ||
        path.parent_path() != result.folders.front() ||
        !seen.emplace(name).second || fs::is_symlink(path) ||
        !fs::is_regular_file(path) || fs::canonical(path) != path)
      throw std::invalid_argument("unexpected timetable overlay file " +
                                  path.string());
    if (name != "ailists.cfg")
      combined->files[name] = path;
  }
  result.lines.clear();
  for (const auto &[name, path] : combined->files)
    if (name.ends_with(".ttl"))
      result.lines.push_back(path);
  result.index = std::move(combined);
  return result;
}

float LegacyTrack::read_paths(const fs::path &file) {
  Reader entries(file);
  std::vector<Path> parsed;
  std::string tag;
  float length = 0;
  while (entries.tag(tag)) {
    if (tag != "[track_entry]")
      continue;
    if (parsed.size() >= 100000)
      entries.fail("excessive track length");
    const auto object = entries.integer();
    const auto slot = entries.integer<int>();
    const auto tile = entries.integer();
    entries.text(); // historical path ordinal within the tile
    const auto run = entries.number();
    parsed.push_back({object, slot, tile, run});
    length += run;
    if (!std::isfinite(length))
      entries.fail("invalid track distance");
  }
  paths = std::move(parsed);
  return length;
}

Schedule Schedule::load(const std::filesystem::path &file,
                        ScheduleSelection selection) {
  auto trip = file;
  const auto ext = key(file.extension().string());
  if (ext != ".ttl" && ext != ".ttp")
    throw std::invalid_argument(
        "select a .ttp trip or a .ttl line with tour and trip indices");
  if (!selection.timetable) {
    const auto folder = fs::canonical(file).parent_path();
    if (key(folder.filename().string()) == "ttdata") {
      const auto owner = folder.parent_path(), parent = owner.parent_path();
      const bool chrono = key(parent.filename().string()) == "chrono";
      if (chrono || selection.service_date) {
        auto view = TimetableData::build(chrono ? parent.parent_path() : owner,
                                         selection.service_date,
                                         chrono ? owner : fs::path{});
        selection.timetable = std::make_shared<TimetableData>(std::move(view));
      }
    }
  }
  if (selection.timetable && selection.timetable->file(platform::utf8(
                                 file.filename())) != fs::canonical(file))
    throw std::runtime_error("inactive timetable file " + file.string());
  if (ext == ".ttl") {
    if (selection.profile)
      throw std::invalid_argument("a line entry already sets the time profile");
    trip = select_entry(file, selection);
  } else if (selection.tour || selection.trip) {
    throw std::invalid_argument(
        "select a .ttp trip or a .ttl line with tour and trip indices");
  }
  Reader in(trip);
  Schedule result;
  result.timetable = selection.timetable;
  std::vector<Timing> times;
  std::optional<StationList> local;
  const StationList *lookup = nullptr;
  std::optional<Id> previous;
  std::string track, tag;
  bool header = false, selected = false;
  std::size_t profiles = 0;
  float length = 0, duration = 0;
  while (in.tag(tag)) {
    if (tag == "[trip]") {
      track = in.text();
      result.target = from_utf8(in.text());
      result.line = from_utf8(in.text());
      header = true;
    } else if (tag == "[station_typ2]") {
      if (profiles)
        in.fail("station after profiles");
      if (!result.tracks.empty())
        in.fail("mixed station formats");
      if (!lookup) {
        if (result.timetable)
          lookup = &result.timetable->index->lookup(*result.timetable);
        else {
          local.emplace();
          local->add_stops(adjacent(trip, "Busstops.cfg", {}));
          local->add_links(adjacent(trip, "StnLinks.cfg", {}));
          lookup = &*local;
        }
      }
      const auto id = in.integer();
      if (!lookup->names.contains(id))
        in.fail("unresolved station " + std::to_string(id));
      if (previous) {
        const auto item = lookup->lengths.find({*previous, id});
        if (item == lookup->lengths.end())
          in.fail("missing station link to " + std::to_string(id));
        length += item->second;
      }
      result.stops.push_back({lookup->names.at(id), length, 0, 0, 0, id});
      previous = id;
    } else if (tag == "[station]") {
      if (profiles)
        in.fail("station after profiles");
      if (lookup)
        in.fail("mixed station formats");
      // TTimeTableMan.LoadTrip (0072954d). The timetable distance
      // and offset within the named track entry are separate fields.
      // Several installations retain old cumulative distances after
      // a path edit. Only dist_relpath locates the stand on its lane.
      if (result.tracks.empty())
        result.tracks.emplace_back();
      const auto id = in.integer(), entry = in.integer();
      const auto name = from_utf8(in.text());
      const auto tile = in.integer();
      const float lateral = in.number(), distance = in.number(),
                  along = in.number();
      result.stops.push_back({name, distance, 0, 0, 0, id});
      result.tracks.front().stations.push_back({entry, tile, lateral, along});
    } else if (tag == "[profile]") {
      if (selected)
        break;
      if (profiles++ == selection.profile) {
        selected = true;
        result.profile = from_utf8(in.text());
        duration = in.seconds();
        times.resize(result.stops.size());
      }
    } else if (selected && (tag == "[profile_man_arr_time]" ||
                            tag == "[profile_man_dep_time]" ||
                            tag == "[profile_otherstopping]")) {
      const auto i = in.integer();
      if (i >= times.size())
        in.fail("timed stop outside trip");
      if (tag == "[profile_man_arr_time]")
        times[i].arrival = in.seconds();
      else if (tag == "[profile_man_dep_time]")
        times[i].departure = in.seconds();
      else
        times[i].stopping = in.integer();
    }
  }
  if (!header || !selected)
    in.fail("missing trip or time profile");
  if (!track.empty() && !lookup && !result.stops.empty()) {
    length = result.tracks.front().read_paths(
        adjacent(trip, track + ".ttr", selection.timetable));
  }
  result.apply_profile(times, length, duration,
                       selection.start_seconds.value_or(0));
  return result;
}

std::vector<Ticket> load_tickets(const std::filesystem::path &file) {
  Reader in(file);
  std::vector<Ticket> result;
  std::string tag;
  bool header = false;
  while (in.tag(tag)) {
    if (tag == "[ticketpack]")
      header = true;
    if (tag != "[ticket]" && tag != "[ticket_2]")
      continue;
    // TTicket.value and name_display are at +0x18 and +0x08.
    for (int i = 0; i < 5; ++i)
      in.text();
    const auto price = in.number();
    result.push_back({from_utf8(in.text()), price});
  }
  if (!header)
    in.fail("missing ticket pack header");
  return result;
}
} // namespace openbus
