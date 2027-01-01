#include "data_reader.hpp"
#include "files.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>

namespace openbus::timetable {
namespace {
using Index = std::size_t;
using data::Reader;
using detail::Files;

void require(bool condition, std::string message) {
  if (!condition)
    throw std::invalid_argument(std::move(message));
}

void field(std::string_view value, std::string_view label,
           bool required = true) {
  const bool bad =
      value.size() > 1024 || (!value.empty() && value.front() == '[') ||
      std::any_of(value.begin(), value.end(),
                  [](unsigned char c) { return c < 32 || c == 127; });
  require(!bad && (!required || value.find_first_not_of(' ') != value.npos),
          "invalid " + std::string(label));
  (void)from_utf8(value);
}

void basename(std::string_view text) {
  field(text, "timetable basename");
  require(text.size() <= 216 && text.front() != '.' && text.back() != '.' &&
              text.front() != ' ' && text.back() != ' ' &&
              text.find_first_of("/\\:*?\"<>|") == text.npos,
          "expected a timetable basename, got " + std::string(text));
}

template <class Items> auto find(Items &items, std::string_view name) {
  const auto wanted = key(name);
  return std::find_if(items.begin(), items.end(), [&](const auto &item) {
    return key(item.name) == wanted;
  });
}

Trip read_trip(const fs::path &file) {
  Trip result;
  result.name = file.stem().string();
  Reader in(file);
  std::string tag;
  bool header = false;
  std::set<std::pair<Index, std::string>> fields;
  while (in.tag(tag)) {
    if (tag == "[trip]") {
      if (header)
        in.fail("duplicate trip");
      result.track = in.text();
      result.destination = in.text();
      result.line = in.text();
      header = true;
    } else if (!header)
      in.fail("missing trip header");
    else if (tag == "[station]" || tag == "[station_typ2]") {
      if (!result.profiles.empty() || result.stops.size() >= 4096)
        in.fail("unexpected station");
      const bool legacy = tag == "[station]";
      if (legacy == result.track.empty())
        in.fail("station format differs from trip track");
      auto &stop = result.stops.emplace_back();
      stop.id = in.integer();
      if (legacy) {
        stop.entry = in.integer();
        stop.name = in.text();
        stop.tile = in.integer();
        stop.lateral = in.number();
        stop.distance = in.number();
        stop.along = in.number();
      }
    } else if (tag == "[profile]") {
      if (result.profiles.size() >= 256)
        in.fail("too many time profiles");
      result.profiles.push_back({in.text(), in.seconds(), {}});
      fields.clear();
    } else if (!result.profiles.empty() && (tag == "[profile_man_arr_time]" ||
                                            tag == "[profile_man_dep_time]" ||
                                            tag == "[profile_otherstopping]")) {
      const auto stop = in.integer();
      if (stop >= result.stops.size() || !fields.emplace(stop, tag).second)
        in.fail("invalid or repeated profile field");
      auto &timing = result.profiles.back().overrides[stop];
      if (tag == "[profile_man_arr_time]")
        timing.arrival = in.seconds();
      else if (tag == "[profile_man_dep_time]")
        timing.departure = in.seconds();
      else
        timing.stopping = in.integer();
    } else
      in.fail("unsupported trip command " + tag);
  }
  if (!header)
    in.fail("missing trip header");
  return result;
}

Line read_line(const fs::path &file) {
  Line result;
  result.name = file.stem().string();
  result.player = false;
  Reader in(file);
  std::string tag;
  bool priority = false;
  while (in.tag(tag)) {
    if (tag == "[userallowed]" && !result.player)
      result.player = true;
    else if (tag == "[priority]" && !priority) {
      result.priority = in.integer();
      priority = true;
    } else if (tag == "[newtour]") {
      if (result.tours.size() >= 4096)
        in.fail("too many tours");
      result.tours.push_back({in.text(), in.text(), in.integer(), {}});
    } else if (tag == "[addtrip]" && !result.tours.empty()) {
      auto &entries = result.tours.back().trips;
      if (entries.size() >= 10000)
        in.fail("too many tour trips");
      entries.push_back({in.text(), in.integer(), in.seconds()});
    } else
      in.fail("unsupported line command " + tag);
  }
  return result;
}

std::string minutes(float seconds) {
  // Match the reader's single-precision minute field and retain enough
  // decimal digits for an exact round trip of the chosen minute value.
  std::ostringstream text;
  text << std::setprecision(std::numeric_limits<float>::max_digits10)
       << seconds / 60.f;
  return text.str();
}

std::string encode(const Trip &trip) {
  std::ostringstream out;
  out << std::setprecision(std::numeric_limits<float>::max_digits10);
  out << "[trip]\n"
      << trip.track << '\n'
      << trip.destination << '\n'
      << trip.line << '\n';
  for (const auto &stop : trip.stops) {
    if (trip.track.empty())
      out << "\n[station_typ2]\n" << stop.id << '\n';
    else
      out << "\n[station]\n"
          << stop.id << '\n'
          << stop.entry << '\n'
          << stop.name << '\n'
          << stop.tile << '\n'
          << stop.lateral << '\n'
          << stop.distance << '\n'
          << stop.along << '\n';
  }
  for (const auto &profile : trip.profiles) {
    out << "\n[profile]\n"
        << profile.name << '\n'
        << minutes(profile.duration) << '\n';
    for (const auto &[index, timing] : profile.overrides) {
      if (timing.arrival)
        out << "[profile_man_arr_time]\n"
            << index << '\n'
            << minutes(*timing.arrival) << '\n';
      if (timing.departure)
        out << "[profile_man_dep_time]\n"
            << index << '\n'
            << minutes(*timing.departure) << '\n';
      if (timing.stopping)
        out << "[profile_otherstopping]\n"
            << index << '\n'
            << timing.stopping << '\n';
    }
  }
  return out.str();
}

std::string encode(const Line &line) {
  std::ostringstream out;
  if (line.player)
    out << "[userallowed]\n";
  out << "[priority]\n" << line.priority << '\n';
  for (const auto &tour : line.tours) {
    out << "\n[newtour]\n"
        << tour.name << '\n'
        << tour.group << '\n'
        << tour.days << '\n';
    for (const auto &dep : tour.trips)
      out << "[addtrip]\n"
          << dep.trip << '\n'
          << dep.profile << '\n'
          << minutes(dep.start) << '\n';
  }
  return out.str();
}

void valid(const Project &project) {
  for (const auto &issue : project.validate())
    if (issue.error)
      throw std::invalid_argument(issue.source + " – " + issue.message);
}

Files definitions(const Project &project) {
  valid(project);
  Files files;
  for (const auto &item : project.trips)
    files.emplace(item.name + ".ttp", encode(item));
  for (const auto &item : project.lines)
    files.emplace(item.name + ".ttl", encode(item));
  for (const auto &item : project.tracks)
    files.emplace(item.name + ".ttr", item.encode());
  if (!project.ai.groups.empty())
    files.emplace("ailists.cfg", project.ai.encode());
  return files;
}

} // namespace

Project::Project(Content c, View data, std::optional<Date> day)
    : content(std::move(c)), installed(std::move(data)), date(day) {}

Project Project::create(const Content &content, const fs::path &map,
                        std::optional<Date> date) {
  auto folder = detail::folder(content, map);
  (void)content.require(folder, "global.cfg");
  return Project(content, view(content, folder, date, {}), date);
}

Project Project::open(const Content &content, const fs::path &file) {
  const auto meta = descriptor(content, file);
  auto result = create(content, fs::path("Maps") / meta.map, meta.date);
  result.read_overlay(detail::verify_files(content, file, meta));
  return result;
}

void Project::read_overlay(std::span<const fs::path> files) {
  for (const auto &path : files) {
    if (key(path.filename().string()) == "ailists.cfg")
      ai = AiList::read(path);
    else if (key(path.extension().string()) == ".ttr")
      tracks.push_back(Track::read(path));
    else if (key(path.extension().string()) == ".ttp")
      trips.push_back(read_trip(path));
    else
      lines.push_back(read_line(path));
  }
}

AiList Project::installed_groups() const {
  auto groups =
      AiList::read(content.find(installed->map_folder, "ailists.cfg"), false);
  if (date)
    for (const auto &layer : active_chrono(installed->map_folder, *date))
      groups.overlay(
          AiList::read(content.find(layer.folder, "ailists_#upd.cfg"), false));
  return groups;
}

AiGroup &Project::import_group(std::string_view source, std::string_view name) {
  auto groups = installed_groups();
  auto item = std::move(groups.group(source));
  if (!name.empty())
    item.name = name;
  require(!ai.find(item.name), "duplicate AI group " + item.name);
  return ai.groups.emplace_back(std::move(item));
}

Trip &Project::import_trip(std::string_view source, std::string_view name) {
  basename(source);
  auto item = read_trip(installed->file(std::string(source) + ".ttp"));
  if (!name.empty())
    item.name = name;
  basename(item.name);
  require(find(trips, item.name) == trips.end(), "duplicate trip " + item.name);
  return trips.emplace_back(std::move(item));
}

Line &Project::import_line(std::string_view source, std::string_view name) {
  basename(source);
  auto item = read_line(installed->file(std::string(source) + ".ttl"));
  if (!name.empty())
    item.name = name;
  basename(item.name);
  require(find(lines, item.name) == lines.end(), "duplicate line " + item.name);
  return lines.emplace_back(std::move(item));
}

Line &Project::line(std::string_view name) {
  const auto it = find(lines, name);
  if (it == lines.end())
    throw std::invalid_argument("unknown project line " + std::string(name));
  return *it;
}

Trip &Project::trip(std::string_view name) {
  const auto it = find(trips, name);
  if (it == trips.end())
    throw std::invalid_argument("unknown project trip " + std::string(name));
  return *it;
}

// Use only directed timetable links. A road intersection can join a
// physically different platform with the same displayed name.
std::vector<Suggestion> Project::next(Id from) const {
  const auto &links = installed->link_lengths();
  const auto &names = installed->station_names();
  require(names.contains(from), "unknown station " + std::to_string(from));
  std::vector<Suggestion> result;
  for (auto it = links.lower_bound({from, 0});
       it != links.end() && it->first.first == from; ++it) {
    const auto target = it->first.second;
    if (target != from && names.contains(target) && it->second > 0 &&
        std::isfinite(it->second))
      result.push_back({target, to_utf8(names.at(target)), it->second});
  }
  std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
    return a.distance == b.distance ? a.id < b.id : a.distance < b.distance;
  });
  return result;
}

std::vector<Id> Project::connect(Id from, Id to) const {
  require(from != to, "automatic route needs distinct endpoints");
  const auto &names = installed->station_names();
  require(names.contains(from) && names.contains(to), "unknown route endpoint");
  const auto &links = installed->link_lengths();
  using Edge = std::pair<double, Id>;
  std::priority_queue<Edge, std::vector<Edge>, std::greater<>> queue;
  std::map<Id, double> best{{from, 0}};
  std::map<Id, Id> previous;
  queue.emplace(0, from);
  while (!queue.empty()) {
    auto [distance, here] = queue.top();
    queue.pop();
    if (distance != best[here])
      continue;
    if (here == to)
      break;
    for (auto it = links.lower_bound({here, 0});
         it != links.end() && it->first.first == here; ++it) {
      const auto target = it->first.second;
      if (!names.contains(target) || !(it->second > 0) ||
          !std::isfinite(it->second))
        continue;
      const auto candidate = distance + it->second;
      if (best.contains(target) && candidate >= best[target])
        continue;
      best[target] = candidate;
      previous[target] = here;
      queue.emplace(candidate, target);
    }
  }
  require(previous.contains(to),
          "no directed station links join the selected endpoints");
  std::vector<Id> result{to};
  while (result.back() != from)
    result.push_back(previous.at(result.back()));
  std::reverse(result.begin(), result.end());
  return result;
}

Schedule Project::schedule(const Departure &departure) const {
  basename(departure.trip);
  require(std::isfinite(departure.start) && departure.start >= 0 &&
              departure.start <= 172800,
          "departure outside 00:00..48:00");
  const auto trip = find(trips, departure.trip);
  if (trip == trips.end()) {
    ScheduleSelection selected;
    selected.timetable = installed;
    selected.start_seconds = departure.start;
    selected.profile = departure.profile;
    return Schedule::load(installed->file(departure.trip + ".ttp"), selected);
  }
  require(departure.profile < trip->profiles.size(),
          "unknown profile " + std::to_string(departure.profile));
  const auto &profile = trip->profiles[departure.profile];
  Schedule result{from_utf8(trip->line),
                  from_utf8(trip->destination),
                  from_utf8(profile.name),
                  {},
                  installed,
                  {}};
  float distance = 0;
  if (!trip->track.empty()) {
    auto &track = result.tracks.emplace_back();
    if (const auto *route = find_track(trip->track))
      distance = route->apply(track);
    else
      distance = track.read_paths(installed->file(trip->track + ".ttr"));
    require(distance > 0, "empty or reversed legacy track");
    for (const auto &stop : trip->stops) {
      require(stop.entry < track.paths.size() &&
                  (track.stations.empty() ||
                   stop.entry >= track.stations.back().entry),
              "invalid legacy track entry");
      require(stop.distance >= 0 && std::isfinite(stop.distance) &&
                  std::isfinite(stop.along) && std::isfinite(stop.lateral),
              "invalid legacy station offset");
      track.stations.push_back(
          {stop.entry, stop.tile, stop.lateral, stop.along});
      result.stops.push_back(
          {from_utf8(stop.name), stop.distance, 0, 0, 0, stop.id});
    }
  } else {
    const auto &names = installed->station_names();
    const auto &links = installed->link_lengths();
    for (const auto &stop : trip->stops) {
      require(names.contains(stop.id),
              "unknown station " + std::to_string(stop.id));
      if (!result.stops.empty()) {
        const auto from = result.stops.back().object_id;
        auto edge = links.find({from, stop.id});
        require(edge != links.end() && edge->second > 0 &&
                    std::isfinite(edge->second),
                "missing directed station link " + std::to_string(from) +
                    " → " + std::to_string(stop.id));
        distance += edge->second;
        require(std::isfinite(distance), "invalid link distance");
      }
      result.stops.push_back({names.at(stop.id), distance, 0, 0, 0, stop.id});
    }
  }
  std::vector<Schedule::Timing> timing(trip->stops.size());
  for (const auto &[i, t] : profile.overrides) {
    require(i < timing.size(), "profile override outside stop list");
    timing[i] = t;
  }
  result.apply_profile(timing, distance, profile.duration, departure.start);
  return result;
}

std::vector<Issue> Project::validate() const {
  std::vector<Issue> issues;
  const auto issue = [&](bool error, const std::string &where,
                         std::string why) {
    if (issues.size() < 1024)
      issues.push_back({error, where, std::move(why)});
    else if (error && !issues.back().error)
      issues.back() = {true, "project", "additional validation errors"};
  };
  const auto check = [&](const std::string &where, auto task) {
    try {
      task();
    } catch (const std::exception &error) {
      issue(true, where, error.what());
    }
  };
  const auto count =
      trips.size() + lines.size() + tracks.size() + !ai.groups.empty();
  if (!count)
    issue(true, "project", "no authored definition");
  if (count > 4096) {
    issue(true, "project", "more than 4,096 definitions");
    return issues;
  }
  check("ailists.cfg", [&] {
    for (const auto &warning : ai.validate(content))
      issue(false, "ailists.cfg", warning);
  });
  std::set<std::string> routes, replaced;
  std::map<std::string, fs::path> active;
  if (!tracks.empty())
    for (const auto &file : installed->definitions(".ttr"))
      active.emplace(key(file.stem().string()), file);
  for (const auto &track : tracks)
    check(track.name + ".ttr", [&] {
      basename(track.name);
      const auto name = key(track.name);
      require(routes.insert(name).second, "duplicate track basename");
      check_track(track);
      if (active.contains(name) &&
          track.encode() != Track::read(active.at(name)).encode())
        replaced.insert(name);
    });
  std::set<std::string> changed, edited;
  struct Bounds {
    Id first{}, last{};
    float begin{}, end{};
  };
  std::map<std::pair<std::string, Index>, Bounds> cache;
  const auto inspect = [&](const std::string &name, Index index) {
    const auto item = std::pair{key(name), index};
    if (auto it = cache.find(item); it != cache.end())
      return it->second;
    const auto result = schedule({name, index, 0});
    require(!result.stops.empty(), "trip has no stops");
    float previous = 0;
    for (Index i = 0; i < result.stops.size(); ++i) {
      const auto &row = result.stops[i];
      require(std::isfinite(row.arrival) && std::isfinite(row.departure) &&
                  row.arrival + .02f >= previous &&
                  row.departure + .02f >= row.arrival,
              "time moves backwards at row " + std::to_string(i));
      previous = row.departure;
    }
    const auto &first = result.stops.front();
    const auto &last = result.stops.back();
    const Bounds bounds{first.object_id, last.object_id, first.departure,
                        last.departure};
    cache.emplace(item, bounds);
    return bounds;
  };

  for (const auto &trip : trips) {
    const auto where = trip.name + ".ttp";
    check(where, [&] {
      basename(trip.name);
      require(changed.insert(key(trip.name)).second, "duplicate trip basename");
      field(trip.destination, "destination", false);
      field(trip.line, "line label", false);
      if (!trip.track.empty()) {
        basename(trip.track);
        if (const auto *route = find_track(trip.track))
          check_stations(*route, trip);
      }
      require(trip.stops.size() >= (trip.track.empty() ? 2u : 1u) &&
                  trip.stops.size() <= 4096,
              "a linked trip needs 2..4,096 stops, a legacy trip needs at "
              "least one");
      require(!trip.profiles.empty() && trip.profiles.size() <= 256,
              "expected 1..256 profiles");
      for (const auto &stop : trip.stops) {
        require(stop.id != 0, "zero station ID");
        if (trip.track.empty()) {
          require(stop.name.empty() && stop.entry == 0 && stop.tile == 0 &&
                      stop.lateral == 0 && stop.distance == 0 &&
                      stop.along == 0,
                  "unexpected legacy fields on a linked trip");
        } else {
          field(stop.name, "legacy station name", false);
          require(stop.tile <= std::numeric_limits<Id>::max(),
                  "invalid legacy map tile");
        }
      }
      std::set<std::string> names;
      for (Index i = 0; i < trip.profiles.size(); ++i) {
        check(where + " profile " + std::to_string(i), [&] {
          const auto &profile = trip.profiles[i];
          field(profile.name, "profile name");
          if (!names.insert(key(profile.name)).second)
            issue(false, where, "repeated profile label " + profile.name);
          require(profile.duration > 0 && profile.duration <= 86400,
                  "duration outside (0, 86,400] s");
          for (const auto &[row, t] : profile.overrides) {
            require(row < trip.stops.size(), "timing row outside trip");
            require(t.stopping <= 3,
                    "unknown stopping rule at row " + std::to_string(row));
            if (t.arrival)
              require(*t.arrival >= 0 && *t.arrival <= profile.duration + .02f,
                      "arrival outside profile at row " + std::to_string(row));
            if (t.departure)
              require(
                  *t.departure >= 0 && *t.departure <= profile.duration + .02f,
                  "departure outside profile at row " + std::to_string(row));
            require(t.stopping != 2 || !t.arrival || !t.departure ||
                        std::abs(*t.departure - *t.arrival) < .02f,
                    "a pass point cannot have dwell at row " +
                        std::to_string(row));
          }
          (void)inspect(trip.name, i);
        });
      }
    });
  }

  for (const auto &line : lines) {
    const auto file = line.name + ".ttl";
    check(file, [&] {
      basename(line.name);
      require(edited.insert(key(line.name)).second, "duplicate line basename");
      require(line.priority <= 4, "line priority outside 0..4");
      require(!line.tours.empty() && line.tours.size() <= 4096,
              "expected 1..4,096 tours");
      std::set<std::string> names;
      for (Index i = 0; i < line.tours.size(); ++i) {
        const auto &tour = line.tours[i];
        const auto where = file + " tour " + std::to_string(i);
        check(where, [&] {
          field(tour.name, "tour name");
          field(tour.group, "vehicle group");
          require(names.insert(key(tour.name)).second, "duplicate tour name");
          require((tour.days & 255) && tour.days <= 1023,
                  "select at least one weekday or holiday");
          require(!tour.trips.empty() && tour.trips.size() <= 10000,
                  "expected 1..10,000 departures");
          std::optional<Bounds> last;
          float rollover = 0;
          for (Index j = 0; j < tour.trips.size(); ++j) {
            const auto &dep = tour.trips[j];
            const auto here = where + " trip " + std::to_string(j);
            check(here, [&] {
              basename(dep.trip);
              require(dep.start >= 0 && dep.start <= 172800,
                      "departure outside 00:00..48:00");
              auto bounds = inspect(dep.trip, dep.profile);
              if (dep.start >= 86400)
                rollover = 0;
              if (last &&
                  dep.start + bounds.begin + rollover < last->begin - 43200)
                rollover += 86400;
              bounds.begin += dep.start + rollover;
              bounds.end += dep.start + rollover;
              require(
                  bounds.begin <= 172800,
                  "unwrapped departure is more than two days from midnight");
              if (last) {
                require(bounds.begin + .05f >= last->end,
                        "departure overlaps the previous trip");
                if (bounds.first != last->last)
                  issue(false, here,
                        "different terminal IDs " + std::to_string(last->last) +
                            " and " + std::to_string(bounds.first) +
                            ", separate player runs required");
              }
              last = bounds;
            });
          }
        });
      }
    });
  }

  // A changed trip can be shared by unchanged lines. Do not publish
  // edits that remove a profile used by another installed timetable.
  if (!changed.empty())
    for (const auto &file : installed->lines) {
      if (edited.contains(key(file.stem().string())))
        continue;
      try {
        Reader in(file);
        std::string tag;
        while (in.tag(tag)) {
          if (tag != "[addtrip]")
            continue;
          const auto name = in.text();
          if (!changed.contains(key(name)))
            continue;
          const auto index = in.integer();
          const auto item = find(trips, name);
          if (item != trips.end() && index >= item->profiles.size())
            issue(true, file.filename().string(),
                  "installed departure needs " + name + " profile " +
                      std::to_string(index));
        }
      } catch (const std::exception &e) {
        issue(false, file.filename().string(),
              "cannot check inherited references, " + std::string(e.what()));
      }
    }
  // A referenced legacy trip stores row offsets in its track's coordinate
  // system. A different track must also update those occurrences.
  if (!replaced.empty())
    for (const auto &file : installed->definitions(".ttp")) {
      if (changed.contains(key(file.stem().string())))
        continue;
      check(file.filename().string(), [&] {
        Reader in(file);
        for (std::string tag; in.tag(tag);)
          if (tag == "[trip]") {
            const auto track = in.text();
            require(!replaced.contains(key(track)),
                    "still references changed track " + track +
                        ", import and reassign this trip or give the track a "
                        "new name");
            break;
          }
      });
    }
  return issues;
}

void Project::save(const fs::path &manifest) const {
  detail::write_project(content, manifest,
                        {installed->map_folder.filename().string(), date, {}},
                        definitions(*this));
}

void Project::export_data(const fs::path &folder) const {
  detail::write_data(content, folder, definitions(*this));
}

void Project::save_diagram(const Diagram &diagram, const fs::path &file) const {
  detail::write_file(content, file, diagram.svg());
}

} // namespace openbus::timetable
