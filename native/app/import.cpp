#include "options.hpp"
#include "platform/platform.hpp"

#include "navigation/catalog.hpp"
#include "situation/situation.hpp"
#include "tutorial/course.hpp"

#include "atmosphere.hpp"
#include <algorithm>
#include <iostream>

namespace openbus::app {
namespace {
std::string relative(const Content &c, const fs::path &file) {
  return file.empty() ? "" : platform::utf8(file.lexically_relative(c.root()));
}

void select_tour(const Content &c, const situation::Situation &scenario,
                 Options &o) {
  if (!o.schedule.empty())
    return;
  if (!scenario.vehicle || !scenario.vehicle->timetable) {
    if (!o.match_trip)
      o.schedule = "none";
    return;
  }
  const auto &tt = *scenario.vehicle->timetable;
  o.schedule = "none";
  if (o.timetable_project.empty() && o.selection.service_date &&
      !o.explicit_trip && !o.specified.contains("--tour")) {
    if (tt.file.empty())
      return;
    o.schedule = relative(c, tt.file);
    o.selection.tour = tt.tour_index;
    o.selection.trip = static_cast<std::size_t>(tt.entry);
    if (tt.next_stop >= 0 &&
        static_cast<std::size_t>(tt.next_stop) < tt.stops && !o.spawn &&
        !o.match_trip)
      o.stop = static_cast<std::size_t>(tt.next_stop);
    return;
  }
  try {
    navigation::Catalog catalog(c, scenario.map, o.selection.service_date,
                                o.timetable_project);
    const auto id = catalog.find(tt.line);
    if (!id)
      throw std::runtime_error("line absent from map");
    auto &line = catalog.lines.at(*id);
    for (std::size_t i = 0; i < line.tours.size(); ++i) {
      auto &tour = line.tours[i];
      if (key(tour.name) != key(tt.tour))
        continue;
      const auto index = o.explicit_trip ? o.selection.trip
                                         : static_cast<std::size_t>(tt.entry);
      const auto chosen = o.specified.contains("--tour") ? o.selection.tour : i;
      const auto &trip = catalog.at(*id, chosen, index);
      if (!trip.available)
        throw std::runtime_error("entry unavailable");
      o.schedule = o.timetable_project.empty()
                       ? relative(c, line.file)
                       : platform::utf8(line.file.filename());
      o.selection.tour = chosen;
      o.selection.trip = index;
      if (!o.explicit_trip && !o.specified.contains("--tour") &&
          tt.next_stop >= 0 &&
          static_cast<std::size_t>(tt.next_stop) < trip.stops && !o.spawn &&
          !o.match_trip)
        o.stop = static_cast<std::size_t>(tt.next_stop);
      return;
    }
    throw std::runtime_error("tour absent from line");
  } catch (const std::exception &error) {
    std::cerr << "Situation timetable " << tt.line << " / " << tt.tour << ": "
              << error.what() << ". Importing in free drive.\n";
  }
}

void apply(const Content &c, situation::Situation s, Options &o) {
  o.instruments = {};
  if (!o.specified.contains("--date"))
    o.date = s.date;
  if (o.selection.service_date) {
    o.selection.service_date = o.date;
    if (o.date != s.date)
      situation::resolve_timetable(c, s, o.date);
  }
  for (const auto &w : s.warnings)
    std::cerr << "Situation: " << w << '\n';
  if (s.map.empty())
    throw std::invalid_argument("missing situation map: " + s.map_reference);
  o.map = relative(c, s.map);
  if (!o.explicit_time && !o.match_trip)
    o.time = s.time;
  if (s.weather && o.weather_file.empty() && o.user_weather.empty())
    apply_weather(Atmosphere::preset(*s.weather), o);
  select_tour(c, s, o);
  if (s.vehicle) {
    const auto &v = *s.vehicle;
    if (!o.specified.contains("--bus") && v.bus.empty()) {
      if (!o.standins)
        throw std::runtime_error("missing situation bus, specify --bus FILE");
      std::cerr << "Situation vehicle unavailable, using " << o.bus
                << ". Override with --bus FILE.\n";
    } else if (!o.specified.contains("--bus")) {
      o.bus = relative(c, v.bus);
      if (!o.specified.contains("--number")) {
        if (!v.number.empty())
          o.number = v.number;
        o.plate = v.plate;
        auto &panel = o.instruments;
        panel.odometer_km = v.instruments.odometer_km;
        const bool saved_start =
            !o.spawn && !o.workshop && !o.match_trip && !o.tutorial &&
            !o.specified.contains("--place") &&
            !o.specified.contains("--date") && !o.explicit_time;
        if (saved_start && o.weather_file.empty() && o.user_weather.empty() &&
            !o.specified.contains("--rain"))
          panel.rain = v.instruments.rain;
        // Automated and commanded drives still use their normal service-ready
        // startup. Imported controls belong to this exact vehicle and duty.
        if (saved_start && !o.cold && !o.autodrive && !o.demo &&
            o.drive.empty() && !o.specified.contains("--schedule") &&
            !o.specified.contains("--tour") && !o.explicit_trip &&
            !o.specified.contains("--hof") && !o.sign.code &&
            o.sign.line.empty()) {
          panel.parking_lights = v.instruments.parking_lights;
          panel.battery_only = v.instruments.battery_only;
          if (!o.fuel)
            panel.fuel_litres = v.instruments.fuel_litres;
          panel.ibis_target_only = v.instruments.ibis_target_only;
        }
      }
      if (o.hof.empty() && !v.hof_file.empty())
        o.hof = relative(c, v.hof_file);
      if (o.schedule == "none" && !o.sign.code && o.sign.line.empty() &&
          !o.specified.contains("--hof")) {
        auto &sign = o.sign;
        sign.matrix_number = v.matrix_nr;
        if (auto start = v.matrix_nr.find_first_not_of(" \t");
            start != v.matrix_nr.npos)
          sign.line = v.matrix_nr.substr(
              start, v.matrix_nr.find_last_not_of(" \t") - start + 1);
        if (v.terminus_code && *v.terminus_code > 0)
          sign.code = v.terminus_code;
        sign.matrix = v.matrix_terminus;
        sign.first = v.matrix_terminus_l1;
        sign.second = v.matrix_terminus_l2;
      }
    }
    if (!o.spawn && !o.match_trip && !o.workshop &&
        !o.specified.contains("--place"))
      o.pose = SavedPose{v.tile_x, v.tile_z, v.position, v.rotation};
  }
  std::cout << "Situation " << s.name << " | " << date_string(o.date) << " "
            << clock_string(o.time)
            << (o.specified.contains("--place") ? " | custom start"
                : o.workshop                    ? " | workshop"
                : o.pose                        ? " | saved position"
                                                : " | map entry")
            << '\n';
}

void list_situations(const Content &c, const std::string &language) {
  std::cout << "file\tname\tdate\ttime\tmap\tvehicle\tline\ttour\ttrip\n";
  for (const auto &path : situation::list(c)) {
    try {
      const auto s = situation::load(c, path, language);
      std::cout << relative(c, path) << '\t' << s.name << '\t'
                << date_string(s.date) << '\t' << clock_string(s.time) << '\t'
                << platform::utf8(s.map.filename()) << '\t';
      if (s.vehicle)
        std::cout << platform::utf8(s.vehicle->bus.filename());
      if (s.vehicle && s.vehicle->timetable) {
        const auto &t = *s.vehicle->timetable;
        std::cout << '\t' << t.line << '\t' << t.tour << '\t' << t.entry;
      } else
        std::cout << "\t\t\t";
      std::cout << '\n';
    } catch (const std::exception &ex) {
      std::cerr << relative(c, path) << ": " << ex.what() << '\n';
    }
  }
}
void list_weather(const Content &c, const std::string &language) {
  const auto paths = weather_files(c);
  std::cout << "file\tname\tC\tvisibility_m\tcloud\train\tsnow\n";
  for (const auto &path : paths)
    try {
      auto w = situation::load_weather(c, path, language);
      std::cout << platform::utf8(path.filename()) << '\t' << w.name << '\t'
                << w.temperature << '\t' << w.effective_visibility << '\t'
                << w.cloud << '\t' << w.rain << '\t'
                << (w.snow || w.snow_on_road || w.precipitation == 2) << '\n';
    } catch (const std::exception &ex) {
      std::cerr << relative(c, path) << ": " << ex.what() << '\n';
    }
}
} // namespace
std::vector<fs::path> weather_files(const Content &content) {
  std::vector<fs::path> paths;
  const auto folder = content.find("Weather");
  if (folder.empty())
    return paths;
  for (const auto &item : fs::directory_iterator(folder)) {
    if (key(platform::utf8(item.path().extension())) != ".owt")
      continue;
    const auto path = content.find(item.path());
    if (!path.empty() && fs::is_regular_file(path))
      paths.push_back(path);
  }
  std::sort(paths.begin(), paths.end());
  return paths;
}

void prepare_course(const Content &c, Options &o) {
  auto course = std::make_shared<tutorial::Course>(
      tutorial::Course::load(c, o.tutorial, o.language));
  if (o.lesson)
    course->index(*o.lesson);
  else
    o.lesson = course->pages.front().id;
  o.course = std::move(course);
}

bool import_or_list(const Content &content, Options &options) {
  if (options.list_clouds) {
    std::cout << "cloud\tperiod_m\tmode\ttexture\n";
    for (const auto &layer : cloud_types(content))
      std::cout << layer.name << '\t' << layer.size << '\t'
                << (layer.overcast ? "ovc" : "sct") << '\t'
                << relative(content, layer.texture) << '\n';
    return true;
  }
  if (options.specified.contains("--cloud-type") &&
      options.climate.cloud_type != "-1" &&
      !cloud_type(cloud_types(content), options.climate.cloud_type))
    throw std::invalid_argument("unknown cloud type, see --list-clouds");
  if (options.list_situations)
    list_situations(content, options.language);
  if (options.list_weather)
    list_weather(content, options.language);
  if (options.list_tutorials) {
    std::cout
        << "course\tlessons\tillustrations\tlanguages\tsituation\ttitle\n";
    for (const auto n : tutorial::available(content))
      try {
        const auto course =
            tutorial::Course::load(content, n, options.language);
        const auto count = std::count_if(
            course.pages.begin(), course.pages.end(),
            [](const auto &page) { return !page.illustration.empty(); });
        std::cout << n << '\t' << course.pages.size() << '\t' << count << '\t';
        bool first = true;
        for (const auto &code : tutorial::languages(content, n)) {
          std::cout << (first ? "" : ",") << code;
          first = false;
        }
        std::cout << '\t' << relative(content, course.situation) << '\t'
                  << course.introduction.title << '\n';
      } catch (const std::exception &ex) {
        std::cerr << "Tutorial " << n << ": " << ex.what() << '\n';
      }
  }
  if (options.list_situations || options.list_weather || options.list_tutorials)
    return true;
  if (options.tutorial) {
    prepare_course(content, options);
    if (options.list_lessons) {
      std::cout << "page\tlanguage\tparagraphs\tillustration\ttitle\n";
      for (const auto &page : options.course->pages)
        std::cout << page.id << '\t'
                  << (page.english_fallback ? "ENG" : options.language) << '\t'
                  << page.paragraphs.size() << '\t'
                  << relative(content, page.illustration) << '\t' << page.title
                  << '\n';
      return true;
    }
    if (!options.list_situation_vehicles)
      std::cout << "tutorial=" << options.tutorial
                << " lesson=" << *options.lesson
                << " language=" << options.language << '\n';
  }
  if (!options.situation.empty()) {
    auto saved = situation::load(
        content, options.situation, options.language,
        {options.situation_vehicle, options.list_situation_vehicles});
    if (options.list_situation_vehicles) {
      std::cout << "index\tmarked\tcoupled_to\tinstalled\ttile_x\ttile_"
                   "z\tnumber\tvehicle\n";
      for (std::size_t i = 0; i < saved.vehicles.size(); ++i) {
        const auto &v = saved.vehicles[i];
        std::cout << i << '\t' << v.player_marked << '\t'
                  << v.coupled_with.value_or(-1) << '\t' << !v.bus.empty()
                  << '\t' << v.tile_x << '\t' << v.tile_z << '\t' << v.number
                  << '\t' << v.bus_reference << '\n';
      }
      return true;
    }
    apply(content, std::move(saved), options);
  }
  if (!options.weather_file.empty())
    apply_weather(Atmosphere::preset(situation::load_weather(
                      content, options.weather_file, options.language)),
                  options);
  if (!options.user_weather.empty())
    apply_weather(Atmosphere::user_file(options.user_weather), options);
  resolve_wind(options);
  if (options.inspect_weather) {
    const auto weather = Atmosphere::current(options);
    const auto catalog = cloud_types(content);
    describe_weather(weather, cloud_type(catalog, weather.air.cloud_type),
                     std::cout);
    if (!options.export_weather.empty())
      weather.save(content, options.export_weather);
    return true;
  }
  return false;
}
} // namespace openbus::app
