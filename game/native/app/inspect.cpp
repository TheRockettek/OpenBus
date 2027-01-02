#include "assets/depot_sites.hpp"
#include "atmosphere.hpp"
#include "data_reader.hpp"
#include "drivers.hpp"
#include "editor/project.hpp"
#include "landscape.hpp"
#include "preferences.hpp"
#include "render/sky.hpp"
#include "scheduled_traffic.hpp"
#include "setup.hpp"

#include <iomanip>
#include <limits>
#include <numbers>

#include <algorithm>
#include <iostream>

namespace openbus::app {
namespace {

std::vector<fs::path> children(const Content &content, const fs::path &folder,
                               bool directories) {
  std::vector<fs::path> list;
  std::error_code ec;
  for (fs::directory_iterator it(folder, ec);
       !ec && it != fs::directory_iterator{}; it.increment(ec)) {
    const auto path = content.find(it->path());
    if (path.empty())
      continue;
    if (directories ? fs::is_directory(path, ec)
                    : fs::is_regular_file(path, ec))
      list.push_back(path);
  }
  std::sort(list.begin(), list.end());
  list.erase(std::unique(list.begin(), list.end()), list.end());
  return list;
}

bool prepare_placement(const fs::path &folder, Options &o) {
  const bool list = o.specified.contains("--list-tiles");
  if (!list && !o.specified.contains("--place"))
    return false;
  auto map = TerrainMap::load(folder);
  if (o.project)
    o.project->apply(map, folder);
  if (list) {
    std::cout << "index\ttile_x\ttile_z\twidth_m\tterrain\tfile\n";
    for (std::size_t i = 0; i < map.tiles.size(); ++i) {
      const auto &t = map.tiles[i];
      std::cout << i << '\t' << t.x << '\t' << t.z << '\t'
                << std::setprecision(9) << t.width << '\t' << t.available()
                << '\t' << t.filename << '\n';
    }
    return true;
  }
  auto &p = o.pose.value();
  const auto i = map.find(p.tile_x, p.tile_z);
  const auto width = map.tiles.at(i).width;
  if (p.position.x >= width || p.position.z >= width)
    throw std::invalid_argument("--place coordinates must be smaller than the "
                                "tile width, see --list-tiles");
  p.position.y = map.sample(i, p.position.x, p.position.z).elevation;
  return false;
}

bool duties(const Content &content, Options &o) {
  std::vector<std::string> warnings;
  const auto candidates = find_duties(content, o, &warnings);
  if (o.verbose)
    for (const auto &warning : warnings)
      std::cerr << "Duty search: " << warning << '\n';
  if (o.list_duties) {
    std::cout << "id\tfile\ttour\ttrip\tline\tdestination\tservice_"
                 "day\tstop\tnext_stop\tkmh\tboarding\tgroup\n";
    for (const auto &d : candidates) {
      std::cout << d.id << '\t' << d.file << '\t' << d.tour << '\t' << d.trip
                << '\t' << d.line << '\t' << d.destination << '\t'
                << date_string(d.service_day) << '\t' << d.stop << '\t'
                << d.next_stop << '\t' << std::fixed << std::setprecision(2)
                << 3.6f * d.speed << '\t' << d.boarding << '\t' << d.group
                << '\n';
    }
    return true;
  }
  const auto id = o.take_duty_id ? *o.take_duty_id : *o.duty_stops;
  const auto it = std::find_if(candidates.begin(), candidates.end(),
                               [&](const Duty &d) { return d.id == id; });
  if (it == candidates.end())
    throw std::invalid_argument("duty is unavailable at this time, check "
                                "--list-duties for this map and date");
  if (o.duty_stops) {
    std::cout << "index\tobject\tarrival\tdeparture\trelief\tstop\n";
    for (auto n = it->stop; n < it->platforms.size(); ++n) {
      const auto &p = it->platforms[n];
      std::cout << n << '\t' << p.id << '\t' << service_time(p.arrival) << '\t'
                << service_time(p.departure) << '\t' << !p.waypoint << '\t'
                << p.name << '\n';
    }
    return true;
  }
  take_duty(content, o, *it, o.relief_stop);
  o.take_duty_id.reset();
  o.relief_stop.reset();
  return false;
}

bool workshops(const Content &c, const fs::path &folder, Options &o) {
  // Use exactly the same loader as the active map (including layers
  // and sidecar edits) with an independent terrain cache and no bus.
  Options scan = o;
  scan.pose.reset();
  scan.spawn.reset();
  scan.headless = true;
  scan.inspect_frame = false;
  Selection selection;
  selection.map = folder;
  assets::Library library(c);
  Landscape terrain(c, selection, scan, library);
  if (o.list_workshops)
    std::cout << "id\tkind\ttile_x\ttile_z\tx_m\tz_m\theading_"
                 "deg\tapproximate\tspawn\tfile\n";
  bool found = false;
  for (std::size_t i = 0; i < terrain.map.tiles.size(); ++i) {
    const auto &tile = terrain.map.tiles[i];
    std::vector<DepotSite> sites;
    try {
      sites = terrain.service_sites(i);
    } catch (const std::exception &e) {
      if (o.verbose)
        std::cerr << "Tile " << i << ": " << e.what() << '\n';
      continue;
    }
    for (const auto &site : sites) {
      if (o.workshop && site.id != *o.workshop)
        continue;
      const auto p = site.world.point(site.centre);
      const auto local = p - terrain.origins[i];
      const auto v = site.world.vector(
          site.petrolstation && site.size.x > site.size.z ? Point3{1, 0, 0}
                                                          : Point3{0, 0, 1});
      const auto heading = std::atan2(v.x, v.z);
      // Prefer an authored yard entry inside the service volume to
      // avoid starting in the middle of a depot building.
      std::optional<std::size_t> entry;
      float nearest = std::numeric_limits<float>::max();
      for (std::size_t k = 0; k < terrain.map.spawns.size(); ++k) {
        if (terrain.map.spawns[k].tile != i)
          continue;
        const auto pos = terrain.spawn(k).position;
        const float d = length(p - pos);
        if (d < nearest && assets::boxes_overlap(
                               Mat4::translation(pos), {.2f, 2, .2f}, {0, 1, 0},
                               site.world, site.size, site.centre)) {
          entry = k;
          nearest = d;
        }
      }
      if (o.list_workshops) {
        std::cout << site.id << '\t' << (site.petrolstation ? "fuel" : "depot")
                  << '\t' << tile.x << '\t' << tile.z << '\t' << local.x << '\t'
                  << local.z << '\t'
                  << heading * 180 / std::numbers::pi_v<float> << '\t'
                  << site.approximate << '\t'
                  << (entry ? std::to_string(*entry) : "-") << '\t'
                  << site.file.lexically_relative(c.root()).generic_string()
                  << '\n';
        continue;
      }
      if (found)
        throw std::runtime_error("multiple service sites share this ID");
      found = true;
      if (entry) {
        o.spawn = entry;
        o.pose.reset();
      } else {
        o.spawn.reset();
        const float y = terrain.map.sample(i, local.x, local.z).elevation;
        o.pose =
            SavedPose{tile.x,
                      tile.z,
                      {local.x, y, local.z},
                      {0, std::sin(heading * .5f), 0, std::cos(heading * .5f)}};
      }
      if (o.schedule.empty())
        o.schedule = "none";
      if (site.approximate)
        std::cerr << "Workshop " << site.id
                  << " uses estimated service bounds.\n";
    }
  }
  if (o.workshop && !found)
    throw std::runtime_error("unknown service site ID, see --list-workshops");
  return o.list_workshops;
}

void inspect_sky(const Content &content, const fs::path &folder,
                 const Options &opts) {
  const auto sky = render::Sky::load(content, folder);
  const auto layers = cloud_types(content);
  const auto *layer = cloud_type(layers, opts.climate.cloud_type);
  std::shared_ptr<const Image> sheet;
  if (layer && !layer->overcast && !layer->texture.empty()) {
    try {
      sheet = assets::Library(content).image(layer->texture);
    } catch (const std::exception &error) {
      std::cerr << "Sky: " << error.what() << '\n';
    }
  }
  for (const auto &warning : sky.warnings)
    std::cerr << "Sky: " << warning << '\n';
  auto sample = [&](float t) {
    auto e = sky.sample(opts.date, t, opts.cloud, opts.rain);
    e.snow = Atmosphere::current(opts).snow();
    if (layer) {
      e.overcast_texture = layer->overcast;
      e.cloud_texture = layer->texture;
      e.cloud_height = opts.climate.cloud_height;
      e.cloud_period = layer->size;
      e.wind = {opts.climate.wind_x, 0, opts.climate.wind_z};
    }
    e.haze(Atmosphere::current(opts).visible_range(), opts.climate.lightness,
           sheet.get());
    return e;
  };
  auto elevation = [](Point3 p) {
    return std::asin(std::clamp(p.y, -1.f, 1.f)) * 180.f /
           std::numbers::pi_v<float>;
  };
  auto compass = [](Point3 p) {
    const auto angle = std::atan2(p.x, p.z) * 180.f / std::numbers::pi_v<float>;
    return angle < 0 ? angle + 360 : angle;
  };
  const auto e = sample(opts.time);
  std::cout << std::setprecision(8) << "date=" << date_string(opts.date)
            << " local_time=" << clock_string(opts.time)
            << " latitude=" << sky.site.latitude
            << " longitude=" << sky.site.longitude
            << " timezone_hours=" << sky.site.utc_hours
            << " dst_hours=" << e.daylight_hours
            << " dst_intervals=" << sky.site.shifts.size()
            << " stars=" << (sky.stars ? sky.stars->size() : 0)
            << " sky_warnings=" << sky.warnings.size() << '\n'
            << "sun_altitude_deg=" << e.sun_altitude
            << " sun_azimuth_deg=" << compass(e.sun)
            << " moon_altitude_deg=" << elevation(e.moon)
            << " moon_azimuth_deg=" << compass(e.moon) << " moon_lit_fraction="
            << std::clamp(.5f - .5f * dot(e.sun, e.moon), 0.f, 1.f) << '\n'
            << "twilight_low_deg=" << sky.dawn
            << " twilight_high_deg=" << sky.daylight
            << " panorama=" << e.sky_base.filename()
            << " overlay=" << e.sky_overlay.filename()
            << " blend=" << e.sky_blend << " fog_density=" << e.fog_density
            << '\n';
  auto vector = [](std::string_view label, Point3 p) {
    std::cout << label << '=' << p.x << ',' << p.y << ',' << p.z << '\n';
  };
  vector("sun_vector", e.sun);
  vector("moon_vector", e.moon);
  vector("direct_rgb", e.light);
  vector("overhead_rgb", e.overhead);
  vector("ambient_rgb", e.ambient);
  std::cout << "local\tdst_hours\tsun_altitude\tsun_azimuth\tmoon_"
               "altitude\tmoon_azimuth\tstarlight\n"
            << std::fixed << std::setprecision(4);
  for (int hour = 0; hour < 24; ++hour) {
    const auto row = sample(static_cast<float>(hour) * 3600);
    std::cout << clock_string(row.seconds, false) << '\t' << row.daylight_hours
              << '\t' << row.sun_altitude << '\t' << compass(row.sun) << '\t'
              << elevation(row.moon) << '\t' << compass(row.moon) << '\t'
              << row.starlight << '\n';
  }
}

void list_lines(const navigation::Catalog &catalog, std::string_view schedule) {
  if (schedule.empty())
    std::cout << "line\tplayer\ttours\tdepartures\tavailable\tmatched starts\n";
  else
    std::cout << "tour\ttrip\tspawn\tstart offset (m)\tstops\tservice\n";
  bool found = false;
  for (auto &line : catalog.lines) {
    const bool selected =
        key(line.name) == key(fs::path(schedule).stem().string()) ||
        key(line.name) == key(schedule);
    if (!schedule.empty() && !selected)
      continue;
    found = true;
    std::size_t departures = 0, available = 0, matched = 0;
    for (std::size_t t = 0; t < line.tours.size(); ++t) {
      const auto &tour = line.tours[t];
      for (std::size_t i = 0; i < tour.trips.size(); ++i) {
        const auto &trip = tour.trips[i];
        ++departures;
        if (trip.available)
          ++available;
        if (trip.drivable)
          ++matched;
        if (!selected)
          continue;
        std::cout << t << '\t' << i << '\t';
        if (trip.spawn)
          std::cout << *trip.spawn << '\t' << trip.spawn_distance;
        else
          std::cout << "-\t-";
        std::cout << '\t' << trip.stops << '\t' << trip.description;
        if (!trip.available)
          std::cout << " [unavailable]";
        else if (!trip.drivable)
          std::cout << " [check start]";
        std::cout << '\n';
      }
    }
    if (!selected)
      std::cout << line.name << '\t' << (line.user_allowed ? "yes" : "no")
                << '\t' << line.tours.size() << '\t' << departures << '\t'
                << available << '\t' << matched << '\n';
  }
  if (!found && !schedule.empty())
    throw std::runtime_error("line absent from timetable catalogue");
}
} // namespace

std::vector<std::string> map_names(const Content &content) {
  std::vector<std::string> list;
  for (auto &folder : children(content, content.require("maps"), true))
    if (!content.find(folder, "global.cfg").empty())
      list.push_back(platform::utf8(folder.filename()));
  return list;
}

std::vector<std::string> bus_names(const Content &content, bool drivers_only) {
  std::vector<std::string> list;
  const auto vehicles = content.require("Vehicles");
  const auto ai_name = [](std::string_view name) {
    while (!name.empty()) {
      const auto end = name.find_first_of(" _-.()[]/\\\t");
      const auto token = name.substr(0, end);
      if (token == "ai" || token == "ki")
        return true;
      if (end == name.npos)
        break;
      name.remove_prefix(end + 1);
    }
    return false;
  };
  for (auto &folder : children(content, vehicles, true)) {
    if (drivers_only && ai_name(key(platform::utf8(folder.filename()))))
      continue;
    for (const auto &file : children(content, folder, false)) {
      if (key(file.extension().string()) != ".bus")
        continue;
      const auto stem = key(platform::utf8(file.stem()));
      if (drivers_only && (ai_name(stem) || stem.find("_trail") != stem.npos))
        continue;
      if (drivers_only) {
        // AI and trailer definitions often use ordinary filenames. A
        // playable OMSI bus declares at least one driver camera.
        try {
          data::Reader input(file);
          bool driver_camera = false;
          bool ai_variant = false;
          for (std::string tag; input.tag(tag);) {
            if (tag == "[friendlyname]") {
              const auto make = input.text();
              const auto model = input.text();
              ai_variant = ai_name(key(make)) || ai_name(key(model));
              if (ai_variant)
                break;
            } else if (tag == "[add_camera_driver]")
              driver_camera = true;
          }
          if (!driver_camera || ai_variant)
            continue;
        } catch (const std::exception &) {
          continue;
        }
      }
      list.push_back(platform::utf8(file.lexically_relative(vehicles)));
    }
  }
  return list;
}

bool inspect_or_prepare(Options &options) {
  if (options.help) {
    std::cout << help();
    return true;
  }
  if (options.root.empty())
    options.root = discover_game();
  Content content(options.root);
  if (resolve_preferences(content, options))
    return true;
  if (inspect_driver(content, options))
    return true;
  prepare_timetable(content, options);
  if (import_or_list(content, options))
    return true;
  load_project(content, options,
               !options.specified.contains("--map") &&
                   options.situation.empty() &&
                   options.timetable_project.empty());
  if (options.list_maps || options.list_buses) {
    if (options.list_maps)
      for (const auto &s : map_names(content))
        std::cout << s << '\n';
    if (options.list_buses)
      for (const auto &s : bus_names(content, false))
        std::cout << s << '\n';
    return true;
  }
  if (options.list_destinations || options.list_routes) {
    const auto path = select(content, options).vehicle.depot;
    if (path.empty())
      throw std::runtime_error("no depot, supply --hof FILE");
    const auto depot = Depot::load(path);
    if (options.list_destinations) {
      std::cout << "code\tall_exit\tdestination\n";
      for (const auto &term : depot.termini)
        std::cout << term.code << '\t' << term.all_exit << '\t'
                  << to_utf8(term.name) << '\n';
    }
    if (options.list_routes) {
      std::cout << "code\tline\tsign\tstops\troute\n";
      for (const auto &route : depot.routes)
        std::cout << route.code << '\t' << to_utf8(route.line) << '\t'
                  << route.terminus_code << '\t' << route.stops.size() << '\t'
                  << to_utf8(route.name) << '\n';
    }
    return true;
  }
  if (options.list_liveries) {
    assets::Library library(content);
    auto model = library.model(bus_file(content, options.bus));
    std::cout << model->info().name << " | " << model->liveries().size()
              << " installed liveries\n";
    for (auto &skin : model->liveries())
      std::cout << skin.name << '\t' << skin.group << '\n';
    return true;
  }
  auto folder = map_folder(content, options.map);
  if (options.list_duties || options.take_duty_id || options.duty_stops)
    return duties(content, options);
  if (prepare_placement(folder, options))
    return true;
  if ((options.list_workshops || options.workshop) &&
      workshops(content, folder, options))
    return true;
  if (options.inspect_sky) {
    inspect_sky(content, folder, options);
    return true;
  }
  if (options.list) {
    auto map = TerrainMap::load(folder);
    if (options.project)
      options.project->apply(map, folder);
    std::cout << map.friendly_name << " | " << map.tiles.size() << " tiles\n";
    if (options.project)
      for (const auto &line : map.description)
        std::cout << line << '\n';
    for (std::size_t i = 0; i < map.spawns.size(); ++i) {
      const auto &e = map.spawns[i];
      std::cout << i << '\t' << map.tiles.at(e.tile).filename << '\t' << e.name
                << '\n';
    }
    return true;
  }
  const bool berlin = key(folder.filename().string()) == "berlin-spandau";
  // The first Berlin entry is a depot transfer. The next entry is the
  // first passenger service in the same tour.
  if (berlin && options.schedule.empty() && !options.explicit_trip &&
      !options.selection.tour)
    options.selection.trip = 1;
  const bool default_start =
      berlin && !options.spawn && options.schedule.empty();
  if (options.list_lines || options.match_trip || default_start) {
    navigation::Catalog catalog(content, folder, options.selection.service_date,
                                options.timetable_project);
    if (options.verbose)
      for (auto &msg : catalog.warnings)
        std::cerr << "Timetable: " << msg << '\n';
    if (options.list_lines) {
      list_lines(catalog, options.schedule);
      return true;
    }
    const auto file = select(content, options).vehicle.schedule;
    const auto line = catalog.find(file.stem().string());
    if (!line)
      throw std::invalid_argument(
          "--match-trip requires a .ttl line in the selected timetable");
    const auto &trip =
        catalog.at(*line, options.selection.tour, options.selection.trip);
    if (!options.spawn && !options.pose) {
      if (options.match_trip && trip.platform_start) {
        options.pose = trip.platform_start;
        if (options.verbose)
          std::cerr << "Starting on the first directed platform lane\n";
      } else if (trip.spawn)
        options.spawn = trip.spawn;
    }
    if (options.match_trip) {
      if (!options.spawn && !options.pose)
        throw std::runtime_error(
            "no matching start, supply an explicit --spawn");
      if (!options.explicit_time) {
        options.time = std::fmod(
            options.selection.start_seconds.value_or(trip.departure), 86400.f);
        if (options.time < 0)
          options.time += 86400;
      }
    }
  }
  return false;
}
} // namespace openbus::app
