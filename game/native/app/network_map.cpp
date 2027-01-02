#include "depot.hpp"
#include "editor/project.hpp"
#include "multiplayer.hpp"
#include "navigation/catalog.hpp"
#include "report_json.hpp"
#include "route.hpp"
#include "timetable/ai.hpp"
#include "user_files.hpp"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace openbus::app {
namespace {
// Compatibility labels only. Never use these identifiers to open a remote path.
std::string identifier(std::string_view text) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (char c : text) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  std::ostringstream out;
  out << std::hex << hash;
  return out.str();
}
void stroke(std::ostream &out, const std::vector<Point3> &points, Point3 origin,
            bool &comma) {
  if (points.size() < 2)
    return;
  if (comma)
    out << ',';
  comma = true;
  out << '[';
  bool first = true;
  for (auto p : points) {
    p += origin;
    if (!first)
      out << ',';
    first = false;
    out << '[' << p.x << ',' << p.z << ']';
  }
  out << ']';
}
struct Departure {
  const navigation::Trip *trip;
  const navigation::Tour *tour;
  const fs::path *file;
};
using Departures = std::vector<Departure>;

std::string label_key(std::string text) {
  const auto begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos)
    return {};
  return key(text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1));
}

std::string hof_key(std::string name) {
  name = key(name);
  if (name.ends_with(".hof"))
    name.resize(name.size() - 4);
  std::erase_if(name, [](char c) { return c == ' ' || c == '-' || c == '_'; });
  return name;
}

std::vector<Depot> map_depots(const Content &content, const fs::path &folder,
                              const Options &options,
                              const TimetableData &data) {
  if (options.hof == "none")
    return {};
  if (!options.hof.empty())
    return {Depot::load(content.require(platform::path(options.hof)))};
  auto name = hof_key(platform::utf8(folder.filename()));
  std::set<std::string> names{name == "berlinspandau" ? "berlin" : name};
  const auto add = [&](const timetable::AiList &list) {
    for (const auto &group : list.groups)
      if (group.depot && !group.hof.empty())
        names.insert(hof_key(group.hof));
  };
  try {
    if (auto file = content.find(folder, "ailists.cfg"); !file.empty())
      add(timetable::AiList::read(file, false));
  } catch (const std::exception &e) {
    std::cerr << "Skipped depot list: " << e.what() << '\n';
  }
  if (data.ai)
    add(*data.ai);
  const auto vehicles = content.find("Vehicles");
  if (vehicles.empty())
    return {};
  const auto preferred =
      content.find(platform::path(options.bus)).parent_path();
  std::set<std::pair<bool, fs::path>> files;
  for (const auto &entry : fs::directory_iterator(vehicles)) {
    if (!entry.is_directory())
      continue;
    auto dir = content.find(entry.path());
    if (dir.empty())
      continue;
    for (const auto &file : fs::directory_iterator(dir)) {
      const auto &path = file.path();
      if (key(platform::utf8(path.extension())) == ".hof" &&
          names.contains(hof_key(platform::utf8(path.stem()))) &&
          file.is_regular_file())
        files.emplace(dir != preferred, path);
    }
  }
  std::vector<Depot> result;
  for (const auto &[other, path] : files) {
    const auto id = hof_key(platform::utf8(path.stem()));
    if (!names.contains(id))
      continue;
    try {
      auto depot = Depot::load(content.require(path));
      if (!depot.routes.empty()) {
        result.push_back(std::move(depot));
        names.erase(id);
      }
    } catch (const std::exception &e) {
      std::cerr << "Skipped HOF: " << e.what() << '\n';
    }
  }
  return result;
}

void write_ibis(std::ostream &out, const std::vector<Depot> &depots,
                const navigation::Trip &trip, const Schedule &schedule) {
  std::set<std::array<int, 3>> codes;
  int best = 0;
  std::vector<Text> calls;
  for (const auto &stop : schedule.stops)
    if (stop.stopping != 2)
      calls.push_back(stop.name);
  const auto line = label_key(trip.line), target = label_key(trip.destination);
  for (const auto &depot : depots) {
    for (const auto &entry : depot.routes) {
      if (entry.code < 0 || entry.terminus_code < 0 || line.empty())
        continue;
      const int encoded = entry.code / 100;
      const bool legacy = std::to_string(encoded) == line;
      const auto authored = label_key(to_utf8(entry.line));
      const bool qualified = target.starts_with(line + " ");
      if (authored != line && !legacy &&
          std::to_string(encoded / 100) != line && !qualified)
        continue;
      const auto matches = [&](const Terminus &term) {
        if (term.code != entry.terminus_code || target.empty())
          return false;
        const auto label = label_key(to_utf8(term.name));
        return label == target || label == line + " " + target ||
               line + " " + label == target;
      };
      const bool destination = std::ranges::any_of(depot.termini, matches);
      // Some HOFs use a placeholder line and embed the real line in the
      // terminus.
      if (authored != line && !legacy &&
          std::to_string(encoded / 100) != line &&
          !(destination && (authored.empty() || authored == "xxx")))
        continue;
      const bool endpoints = !entry.stops.empty() && !calls.empty() &&
                             entry.stops.front() == calls.front() &&
                             entry.stops.back() == calls.back();
      const int score = endpoints && entry.stops == calls ? 3
                        : endpoints                       ? 2
                        : destination                     ? 1
                                                          : 0;
      if (!score || score < best)
        continue;
      if (score > best) {
        codes.clear();
        best = score;
      }
      codes.insert({legacy && encoded <= 999 ? encoded * 100 : encoded,
                    entry.code % 100, entry.terminus_code});
    }
  }
  out << ",\"ibis\":[";
  bool comma = false;
  for (auto [number, route, destination] : codes) {
    if (comma)
      out << ',';
    comma = true;
    out << "{\"line\":" << number << ",\"route\":" << route
        << ",\"destination\":" << destination << '}';
  }
  out << ']';
}

std::optional<Schedule>
write_times(std::ostream &out, const std::shared_ptr<const TimetableData> &view,
            const Departures &runs) {
  // Relative stop times are shared across all departures on the same profile.
  std::map<std::size_t, Schedule> profiles;
  for (const auto &run : runs) {
    if (profiles.contains(run.trip->profile))
      continue;
    ScheduleSelection selection;
    selection.profile = run.trip->profile;
    selection.timetable = view;
    profiles.emplace(
        selection.profile,
        Schedule::load(view->file(run.trip->name + ".ttp"), selection));
  }
  std::erase_if(profiles, [](const auto &item) {
    return std::ranges::count_if(item.second.stops, [](const auto &stop) {
             return stop.stopping != 2;
           }) < 2;
  });
  if (profiles.empty())
    return {};
  out << ",\"profiles\":{";
  bool comma = false;
  for (const auto &[id, schedule] : profiles) {
    if (comma)
      out << ',';
    comma = true;
    out << '"' << id << "\":{\"name\":";
    json_string(out, to_utf8(schedule.profile));
    out << ",\"calls\":[";
    bool first = true;
    for (const auto &stop : schedule.stops) {
      if (stop.stopping == 2)
        continue;
      if (!first)
        out << ',';
      first = false;
      out << "{\"name\":";
      json_string(out, to_utf8(stop.name));
      out << ",\"arrival\":" << std::lround(stop.arrival)
          << ",\"departure\":" << std::lround(stop.departure) << '}';
    }
    out << "]}";
  }
  out << "},\"departures\":[";
  comma = false;
  for (const auto &run : runs) {
    if (!profiles.contains(run.trip->profile))
      continue;
    if (comma)
      out << ',';
    comma = true;
    out << "{\"time\":" << std::lround(run.trip->departure)
        << ",\"days\":" << run.tour->days
        << ",\"profile\":" << run.trip->profile << ",\"tour\":";
    json_string(out, run.tour->name);
    out << '}';
  }
  out << ']';
  return std::move(profiles.begin()->second);
}
} // namespace
std::string model_id(const fs::path &file, const Content &content) {
  return identifier(
      key(platform::utf8(file.lexically_relative(content.root()))));
}
std::string network_map_id(const TerrainMap &map, std::string_view name,
                           std::string_view revision) {
  std::ostringstream label;
  label.imbue(std::locale::classic());
  label << key(name) << '\n' << revision << '\n' << map.world_coordinates;
  for (const auto &t : map.tiles)
    label << '/' << t.x << ',' << t.z << ',' << std::setprecision(9) << t.width;
  return identifier(label.str());
}
void export_network_map(const Content &content, const Options &options) {
  const auto folder = map_folder(content, options.map);
  auto map = TerrainMap::load(folder);
  if (options.project)
    options.project->apply(map, folder);
  if (map.tiles.empty())
    throw std::runtime_error("Empty map");
  const auto name = platform::utf8(folder.filename());
  const auto id = network_map_id(map, name, options.map_revision);
  const auto origins = tile_origins(map, 0);
  world::Loader loader(content, folder, map, options.selection.service_date,
                       options.junction_grades);
  std::map<std::size_t, Region> regions;
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "{\"format\":\"openbus-vectors-1\",\n\"mapId\":\"" << id
      << "\",\"name\":";
  json_string(out, name);
  out << ",\"roads\":[" << std::fixed << std::setprecision(1);
  bool comma = false;
  unsigned skipped = 0;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    if (!map.tiles[i].available() ||
        std::ranges::find(map.duplicates, i) != map.duplicates.end())
      continue;
    try {
      // Editor projects need the complete original placement list.
      auto tile = options.project ? loader.load(i) : loader.vector_tile(i);
      if (options.project)
        options.project->apply(tile, map);
      auto &region = regions[i];
      region.origin = origins[i];
      region.tile.paths = std::move(tile.paths);
      region.tile.stops = std::move(tile.stops);
      for (const auto &path : region.tile.paths)
        if (path.kind == 0)
          stroke(out, path.points, region.origin, comma);
    } catch (const std::exception &e) {
      ++skipped;
      std::cerr << "Skipped tile " << i << ": " << e.what() << '\n';
    }
  }
  out << "],\"routes\":[";
  std::map<std::pair<std::string, std::string>, Departures> variants;
  std::size_t count = 0;
  if (!options.timetable_project.empty() ||
      !content.find(folder, "TTData").empty()) {
    navigation::Catalog catalog(content, folder, options.selection.service_date,
                                options.timetable_project);
    const auto depots =
        map_depots(content, folder, options, *catalog.timetable);
    for (const auto &line : catalog.lines) {
      if (!line.user_allowed)
        continue;
      for (const auto &tour : line.tours)
        for (const auto &trip : tour.trips)
          if (trip.available && trip.stops >= 2)
            variants[{trip.line, trip.name}].push_back(
                {&trip, &tour, &line.file});
    }
    for (auto &[variant, runs] : variants) {
      const auto &trip = *runs.front().trip;
      const auto &file = *runs.front().file;
      std::stable_sort(runs.begin(), runs.end(),
                       [](const auto &a, const auto &b) {
                         return a.trip->departure < b.trip->departure;
                       });
      try {
        std::ostringstream metadata;
        metadata.imbue(std::locale::classic());
        const auto schedule = write_times(metadata, catalog.timetable, runs);
        if (!schedule)
          continue;
        Route route;
        unsigned gaps = 0;
        route.prepare(*schedule, file, &gaps);
        route.bind(regions, *schedule);
        std::vector<const Stand *> stops;
        for (std::size_t i = 0; i < route.stands.size(); ++i)
          if (route.stands[i].located && !route.waypoint(i))
            stops.push_back(&route.stands[i]);
        if (stops.size() < 2)
          continue;
        if (gaps) {
          skipped += gaps;
          std::cerr << "Skipped " << gaps << " invalid station links in "
                    << trip.name << '\n';
        }
        write_ibis(metadata, depots, trip, *schedule);
        if (count++)
          out << ',';
        out << "{\"line\":";
        json_string(out, trip.line);
        out << ",\"name\":";
        json_string(out, trip.name);
        out << ",\"from\":";
        json_string(out, trip.origin);
        out << ",\"to\":";
        json_string(out, trip.destination);
        out << metadata.str() << ",\"paths\":[";
        comma = false;
        for (const auto &path : route.lines)
          stroke(out, path, {}, comma);
        out << "],\"stops\":[";
        comma = false;
        for (const auto *stand : stops) {
          if (comma)
            out << ',';
          comma = true;
          out << "{\"x\":" << stand->position.x
              << ",\"z\":" << stand->position.z << ",\"name\":";
          json_string(out, stand->stop.name);
          out << '}';
        }
        out << "]}";
      } catch (const std::exception &e) {
        ++skipped;
        std::cerr << "Skipped route " << trip.name << ": " << e.what() << '\n';
      }
    }
  }
  out << "]}\n";
  write_user_file(content, options.export_map, out.str(),
                  [](std::string_view header) {
                    return header == "{\"format\":\"openbus-vectors-1\",";
                  });
  std::cout << "map_id=" << id << " routes=" << count << " skipped=" << skipped
            << '\n';
}
} // namespace openbus::app
