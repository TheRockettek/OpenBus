#include "editor/project.hpp"
#include "multiplayer.hpp"
#include "navigation/catalog.hpp"
#include "report_json.hpp"
#include "route.hpp"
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
  std::set<std::pair<std::string, std::string>> seen;
  std::size_t count = 0;
  if (!options.timetable_project.empty() ||
      !content.find(folder, "TTData").empty()) {
    navigation::Catalog catalog(content, folder, options.selection.service_date,
                                options.timetable_project);
    for (const auto &line : catalog.lines)
      for (std::size_t t = 0; t < line.tours.size(); ++t)
        for (std::size_t i = 0; i < line.tours[t].trips.size(); ++i) {
          const auto &trip = line.tours[t].trips[i];
          if (!trip.available || !seen.emplace(trip.line, trip.name).second)
            continue;
          try {
            ScheduleSelection chosen{
                t, i, 0, {}, options.selection.service_date, catalog.timetable};
            const auto schedule = Schedule::load(line.file, chosen);
            Route route;
            unsigned gaps = 0;
            route.prepare(schedule, line.file, &gaps);
            route.bind(regions, schedule);
            if (gaps) {
              skipped += gaps;
              std::cerr << "Skipped " << gaps << " invalid station links in "
                        << trip.name << '\n';
            }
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
            out << ",\"paths\":[";
            comma = false;
            for (const auto &path : route.lines)
              stroke(out, path, {}, comma);
            out << "],\"stops\":[";
            comma = false;
            for (const auto &stand : route.stands)
              if (stand.located) {
                if (comma)
                  out << ',';
                comma = true;
                out << "{\"x\":" << stand.position.x
                    << ",\"z\":" << stand.position.z << ",\"name\":";
                json_string(out, stand.stop.name);
                out << '}';
              }
            out << "]}";
          } catch (const std::exception &e) {
            ++skipped;
            std::cerr << "Skipped route " << trip.name << ": " << e.what()
                      << '\n';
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
