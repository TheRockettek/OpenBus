#include "setup.hpp"
#include "canvas.hpp"
#include "daytime.hpp"
#include "editor/project.hpp"
#include "platform/platform.hpp"
#include "preferences.hpp"
#include "situation/situation.hpp"
#include "timetable/project.hpp"
#include "tutorial/course.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::app {
namespace {
using Index = std::size_t;
constexpr Index row_count = 12;
constexpr float width = 798, height = 616;
constexpr float first = 98, step = 440.f / row_count;
constexpr std::array pages{"Service", "Conditions", "Situations", "Tutorials"};
constexpr std::array<float, 4> columns{30, 159, 329, 485};
constexpr float course_top = 152, course_height = 66;
constexpr std::array condition_names{
    "Year",         "Month",          "Day",          "Historical changes",
    "Weather",      "Temperature",    "Engine",       "Solid objects",
    "Ticket sales", "Moving traffic", "Transmission", "Apply to service"};
constexpr std::array modes{"Off", "Light", "Normal", "Busy"};
constexpr float situation_top = 121, situation_height = 37;
constexpr Index situation_rows = 8;
constexpr std::array labels{"Map",          "Vehicle family",
                            "Vehicle",      "Paint scheme",
                            "Line",         "Tour",
                            "Trip count",   "First trip",
                            "Entry point",  "Simulation time",
                            "Route driver", "Start service"};

Index cycle(Index i, int delta, Index count) {
  if (!count)
    return 0;
  const auto n = static_cast<int>(count);
  return static_cast<Index>((static_cast<int>(i) + delta % n + n) % n);
}
template <class List>
Index find_name(const List &values, std::string_view value) {
  auto name = key(value);
  auto it = std::find_if(values.begin(), values.end(),
                         [&](const auto &s) { return key(s) == name; });
  return it == values.end() ? 0 : static_cast<Index>(it - values.begin());
}
std::string label(const fs::path &name) {
  auto s = platform::utf8(name.stem());
  std::replace(s.begin(), s.end(), '_', ' ');
  return s;
}
} // namespace

struct Setup::Data {
  Content content;
  assets::Library assets;
  Options settings;
  std::vector<std::string> maps, groups, buses, paints;
  std::unique_ptr<StartScreen> start;
  bool home = false, service_loaded = false, changed_map = false;
  bool has_journey;
  bool scenario_cold;
  std::optional<Daytime> daytime;
  StartScreen::Action intent = StartScreen::Action::None;
  std::map<std::string, std::vector<std::string>> inventory;
  struct VehiclePreview {
    std::vector<std::string> paints;
    std::string error;
    bool substitute{};
  };
  std::map<std::string, VehiclePreview> vehicle_previews;
  std::optional<TerrainMap> terrain;
  std::optional<navigation::Catalog> catalog;
  std::optional<timetable::Descriptor> timetable;
  std::vector<Index> lines;
  Index selected = row_count - 1, map = 0, group = 0, bus = 0, paint = 0,
        line = 0, tour = 0, trip = 0, spawn = 0;
  std::string map_error, bus_error, feedback;
  bool substitute = false;
  SetupPage page = SetupPage::Service;
  Index service_row = row_count - 1, condition_row = 0, preset = 0,
        situation_index = 0;
  bool chronological = false, loaded_situations = false;
  std::optional<Options> initial_climate;
  std::vector<fs::path> presets;
  struct Saved {
    fs::path file;
    std::string name, map, service, vehicle, date, time, weather, error;
    std::optional<Index> vehicle_index;
    std::vector<std::string> vehicles;
    bool multiple_markers = false;
  };
  std::vector<Saved> saves;
  struct Lesson {
    unsigned number = 0;
    std::string title, problem;
    fs::path illustration;
    Index count = 0;
  };
  std::vector<Lesson> lessons;
  std::vector<std::string> languages;
  Index course = 0, language = 0;

  Data(const Content &root, const Options &options, bool journey)
      : content(root), assets(content), settings(options), has_journey(journey),
        scenario_cold(options.specified.contains("--cold")) {
    maps = map_names(content);
    if (maps.empty())
      throw std::runtime_error("no maps with global.cfg found");
    map = find_name(
        maps, platform::utf8(map_folder(content, settings.map).filename()));
    if (!options.start_screen && (options.setup_page == SetupPage::Service ||
                                  options.setup_page == SetupPage::Conditions))
      prepare_service();
    const auto first_page = settings.setup_page;
    if (options.start_screen) {
      start = std::make_unique<StartScreen>(content, maps, map, options);
      home = true;
      settings.start_screen = false;
    }
    settings.cold =
        options.specified.contains("--cold") || !settings.auto_start_bus;
    settings.menu = false;
    settings.sheet = Sheet::None;
    settings.terminal = false;
    settings.input_setup = false;
    settings.setup_page = SetupPage::Service;
    settings.specified.clear();
    settings.drive.clear();
    settings.demo = false;
    settings.reference_view.reset();
    settings.situation_vehicle.reset();
    settings.fuel.reset();
    settings.workshop.reset();
    settings.duty.reset();
    settings.estimate_load = false;
    settings.expected_load.reset();
    settings.wind_speed.reset();
    settings.wind_from.reset();
    settings.export_settings.clear();
    settings.settings_file.clear();
    settings.preset.clear();
    settings.export_weather.clear();
    settings.user_weather.clear();
    settings.tutorial = 0;
    settings.lesson.reset();
    settings.course.reset();
    settings.reading_lesson = false;
    settings.situation.clear();
    settings.pose.reset();
    settings.stop.reset();
    settings.plate.clear();
    settings.sign = {};
    settings.instruments = {};
    settings.checkpoint.reset();
    settings.resume.clear();
    settings.save.clear();
    settings.trace.clear();
    settings.capture.clear();
    settings.scene_report.clear();
    settings.frames = 0;
    settings.hof.clear();
    settings.tickets.clear();
    settings.parent.clear();
    chronological = settings.selection.service_date.has_value();
    initial_climate = settings;
    if (first_page == SetupPage::Daytime && start)
      edit_date();
    else if (first_page != SetupPage::Daytime)
      switch_to(first_page);
  }

  void prepare_service() {
    if (service_loaded)
      return;
    inventory.clear();
    groups.clear();
    for (auto &name : bus_names(content, true))
      inventory[platform::utf8(platform::path(name).parent_path())].push_back(
          name);
    if (inventory.empty())
      throw std::runtime_error("No playable vehicle definitions found");
    const auto vehicles = content.require("Vehicles");
    const auto requested = platform::path(settings.bus);
    auto current = content.find(requested);
    if (current.empty())
      current = content.find(vehicles, requested);
    current = current.lexically_relative(vehicles);
    for (auto &[category, list] : inventory)
      groups.push_back(category);
    group = find_name(groups, platform::utf8(current.parent_path()));
    buses = inventory.at(groups[group]);
    bus = find_name(buses, platform::utf8(current));
    select_bus();
    for (Index i = 0; i < paints.size(); ++i)
      if (key(paints[i]) == key(settings.livery))
        paint = i + 1;
    if (!settings.timetable_project.empty())
      timetable = timetable::descriptor(content, settings.timetable_project);
    const auto time = settings.time;
    select_map(!changed_map);
    if (changed_map && start && start->manual_time())
      settings.time = time;
    service_loaded = true;
  }

  const navigation::Line *service() const {
    return line && catalog && line <= lines.size()
               ? &catalog->lines.at(lines[line - 1])
               : nullptr;
  }
  const navigation::Tour *day() const {
    const auto *s = service();
    return s && tour < s->tours.size() ? &s->tours[tour] : nullptr;
  }
  const navigation::Trip *run() const {
    const auto *item = day();
    return item && trip < item->trips.size() ? &item->trips[trip] : nullptr;
  }
  void select_bus() {
    paints.clear();
    paint = 0;
    bus_error.clear();
    substitute = false;
    auto [entry, fresh] = vehicle_previews.try_emplace(buses.at(bus));
    auto &preview = entry->second;
    if (fresh) {
      try {
        auto model = assets.model(bus_file(content, entry->first));
        // Read paint metadata without loading exterior mesh geometry. Actual
        // geometry validation belongs to journey preparation.
        preview.substitute = model->info().mesh_count == 0;
        for (const auto &item : model->liveries())
          preview.paints.push_back(item.name);
      } catch (const std::exception &e) {
        preview.error = e.what();
      }
    }
    paints = preview.paints;
    substitute = preview.substitute;
    bus_error = preview.error;
    if (substitute && !settings.standins)
      bus_error = "This vehicle has no exterior meshes";
  }
  bool platform() const {
    return terrain && run() && run()->platform_start.has_value();
  }
  Index remaining() const {
    const auto *list = day();
    return list && trip < list->trips.size()
               ? std::min<Index>(256, list->trips.size() - trip)
               : 1;
  }
  void match(bool clock = true) {
    settings.trip_count =
        std::min(settings.trip_count, static_cast<unsigned>(remaining()));
    if (terrain && spawn >= terrain->spawns.size())
      spawn = 0;
    if (auto *info = run()) {
      if (platform())
        spawn = terrain->spawns.size();
      else if (info->spawn && terrain && *info->spawn < terrain->spawns.size())
        spawn = *info->spawn;
      if (clock) {
        settings.time = std::fmod(info->departure, 86400.f);
        if (settings.time < 0)
          settings.time += 86400;
      }
    }
  }
  void first_service() {
    trip = 0;
    if (auto *item = day()) {
      const auto it = std::find_if(item->trips.begin(), item->trips.end(),
                                   [](const auto &t) { return t.drivable; });
      if (it != item->trips.end())
        trip = static_cast<Index>(it - item->trips.begin());
      else {
        const auto fallback = std::find_if(
            item->trips.begin(), item->trips.end(),
            [](const auto &t) { return t.platform_start.has_value(); });
        if (fallback != item->trips.end())
          trip = static_cast<Index>(fallback - item->trips.begin());
      }
    }
  }
  bool uses_timetable(const fs::path &folder, const Options &o) const {
    return timetable &&
           key(timetable->map) == key(platform::utf8(folder.filename())) &&
           timetable->date == o.selection.service_date;
  }
  void select_map(bool initial = false) {
    terrain.reset();
    catalog.reset();
    lines.clear();
    map_error.clear();
    line = tour = trip = spawn = 0;
    try {
      auto folder = map_folder(content, maps.at(map));
      terrain = TerrainMap::load(folder);
      if (settings.project && settings.project->map_folder() == folder)
        settings.project->apply(*terrain, folder);
      if (terrain->spawns.empty())
        throw std::runtime_error("No available entry points");
      if (!content.find(folder, "TTData").empty()) {
        try {
          catalog.emplace(content, folder, settings.selection.service_date,
                          uses_timetable(folder, settings)
                              ? settings.timetable_project
                              : fs::path{});
        } catch (const std::exception &e) {
          feedback = e.what();
        }
      }
      if (catalog) {
        auto selected_name =
            initial ? platform::utf8(platform::path(settings.schedule).stem())
                    : std::string{};
        if (selected_name.empty() && key(maps[map]) == "grundorf")
          selected_name = "76";
        if (selected_name.empty() && key(maps[map]) == "berlin-spandau")
          selected_name = catalog->find("5 & 5N") ? "5 & 5N" : "130 & N30";
        for (Index i = 0; i < catalog->lines.size(); ++i) {
          const auto &item = catalog->lines[i];
          if (item.tours.empty() ||
              (!item.user_allowed && key(item.name) != key(selected_name)))
            continue;
          lines.push_back(i);
          if (key(item.name) == key(selected_name))
            line = lines.size();
        }
      }
      if (initial) {
        if (auto *item = service();
            item && settings.selection.tour < item->tours.size())
          tour = settings.selection.tour;
        if (auto *item = day();
            item && settings.selection.trip < item->trips.size())
          trip = settings.selection.trip;
        match(false);
        if (settings.spawn && *settings.spawn < terrain->spawns.size())
          spawn = *settings.spawn;
      } else {
        first_service();
        match();
      }
    } catch (const std::exception &e) {
      map_error = e.what();
    }
  }

  void scan_courses(int offset = 0) {
    const auto available = tutorial::available(content);
    if (languages.empty()) {
      for (auto n : available)
        for (const auto &code : tutorial::languages(content, n))
          if (std::find(languages.begin(), languages.end(), code) ==
              languages.end())
            languages.push_back(code);
      std::sort(languages.begin(), languages.end());
      language = find_name(languages, settings.language);
    }
    if (languages.empty())
      return;
    language = cycle(language, offset, languages.size());
    lessons.clear();
    for (auto n : available) {
      auto &item = lessons.emplace_back();
      item.number = n;
      try {
        auto data = tutorial::Course::load(content, n, languages[language]);
        item.title = std::move(data.introduction.title);
        item.illustration = std::move(data.introduction.illustration);
        item.count = data.pages.size();
      } catch (const std::exception &ex) {
        item.title = "Tutorial " + std::to_string(n);
        item.problem = ex.what();
      }
    }
    if (course >= lessons.size())
      course = 0;
  }
  void describe_vehicle(Saved &saved, const situation::Situation &s) {
    saved.vehicle = "Default vehicle";
    saved.service = "Free drive";
    saved.error = s.warnings.empty() ? "" : s.warnings.front();
    if (!s.vehicle)
      return;
    const auto &v = *s.vehicle;
    saved.vehicle = v.bus.empty() ? "D92 substitute" : label(v.bus);
    if (v.timetable && !v.timetable->file.empty())
      saved.service = v.timetable->line + "   " + v.timetable->tour;
    else if (!v.matrix_nr.empty())
      saved.service += "   " + v.matrix_nr;
    if (saved.multiple_markers && saved.error.empty())
      saved.error =
          "Several player markers. Use [ and ] to choose the vehicle.";
  }
  void preview_vehicle(Saved &saved) {
    const auto s = situation::load(content, saved.file, settings.language,
                                   {saved.vehicle_index, false});
    describe_vehicle(saved, s);
  }
  void scan_situations() {
    if (loaded_situations)
      return;
    loaded_situations = true;
    for (const auto &file : situation::list(content)) {
      auto &saved = saves.emplace_back();
      saved.file = file;
      try {
        auto s = situation::load(content, file, settings.language, {{}, true});
        for (const auto &v : s.vehicles) {
          if (v.player_marked) {
            if (saved.vehicle_index)
              saved.multiple_markers = true;
            else
              saved.vehicle_index = saved.vehicles.size();
          }
          auto name =
              v.bus.empty() ? std::string("D92 substitute") : label(v.bus);
          if (!v.number.empty())
            name += "   " + v.number;
          if (v.coupled_with)
            name += "   •   coupled";
          if (v.player_marked)
            name += "   •   player";
          saved.vehicles.push_back(std::move(name));
        }
        saved.name = s.name.empty() ? label(file) : s.name;
        saved.map =
            s.map.empty() ? s.map_reference : platform::utf8(s.map.filename());
        saved.date = date_string(s.date);
        saved.time = clock_string(s.time);
        saved.weather = s.weather ? s.weather->name : "Default weather";
        if (saved.vehicle_index)
          preview_vehicle(saved);
        else
          describe_vehicle(saved, s);
      } catch (const std::exception &ex) {
        saved.name = label(file);
        saved.error = ex.what();
      }
    }
  }
  Index first_situation() const {
    if (saves.size() <= situation_rows || situation_index < situation_rows / 2)
      return 0;
    return std::min(situation_index - situation_rows / 2,
                    saves.size() - situation_rows);
  }
  void refresh_date() {
    const std::optional date =
        chronological ? std::optional{settings.date} : std::nullopt;
    if (settings.selection.service_date != date) {
      settings.selection.service_date = date;
      if (!service_loaded)
        return;
      const auto prior = service() ? service()->name : "";
      const auto old_tour = tour, old_trip = trip;
      const auto old_spawn = spawn;
      select_map();
      if (prior.empty()) {
        line = tour = trip = 0;
        settings.trip_count = 1;
        spawn = old_spawn;
      } else if (catalog) {
        for (Index i = 0; i < lines.size(); ++i)
          if (catalog->lines[lines[i]].name == prior) {
            line = i + 1;
            tour = trip = 0;
            if (old_tour < service()->tours.size())
              tour = old_tour;
            if (day() && old_trip < day()->trips.size())
              trip = old_trip;
            match();
            break;
          }
      }
    }
  }
  void edit_date() {
    const auto [date, time] = start->displayed_time(settings);
    const auto folder = map_folder(content, maps.at(start->map()));
    daytime.emplace(date, time, content.find(folder, "Holidays.txt"));
  }
  void finish_date(Daytime::Result result) {
    if (result == Daytime::Result::Continue)
      return;
    if (result == Daytime::Result::Apply) {
      start->apply_date();
      settings.date = daytime->date();
      refresh_date();
      settings.time = daytime->time();
    }
    daytime.reset();
  }
  void enter_page(SetupPage target) {
    if (target == SetupPage::Service || target == SetupPage::Conditions)
      prepare_service();
    home = false;
    switch_to(target);
  }
  void switch_to(SetupPage target) {
    if (!home &&
        (target == SetupPage::Service || target == SetupPage::Conditions))
      prepare_service();
    if (page == target)
      return;
    feedback.clear();
    if (page == SetupPage::Service)
      service_row = selected;
    if (page == SetupPage::Conditions) {
      condition_row = selected;
      refresh_date();
    }
    page = target;
    selected = page == SetupPage::Service ? service_row : condition_row;
    try {
      if (page == SetupPage::Situations)
        scan_situations();
      if (page == SetupPage::Tutorials && lessons.empty())
        scan_courses();
      if (page == SetupPage::Conditions && presets.empty())
        presets = weather_files(content);
    } catch (const std::exception &e) {
      feedback = e.what();
    }
  }
  void change_date(int offset) {
    using namespace std::chrono;
    auto d = settings.date;
    if (selected == 0) {
      const auto year_value = std::clamp(int(d.year()) + offset, 1, 9999);
      d = year{year_value} / d.month() / d.day();
    } else if (selected == 1) {
      d += months{offset};
    } else {
      d = year_month_day{sys_days{d} + days{offset}};
    }
    if (int(d.year()) < 1 || int(d.year()) > 9999)
      return;
    if (!d.ok())
      d = d.year() / d.month() / last;
    settings.date = d;
  }
  Index traffic_level() const {
    if (!settings.cars && !settings.walkers && !settings.buses &&
        !settings.trains)
      return 0;
    if (settings.cars <= 8)
      return 1;
    if (settings.cars > 16)
      return 3;
    return 2;
  }
  void condition(int offset) {
    switch (selected) {
    case 0:
    case 1:
    case 2:
      change_date(offset);
      break;
    case 3:
      chronological = !chronological;
      break;
    case 4: {
      const auto index = cycle(preset, offset, presets.size() + 1);
      auto next = settings;
      if (!index) {
        const auto &original = *initial_climate;
        next.climate = original.climate;
        next.temperature = original.temperature;
        next.weather_file = original.weather_file;
        next.cloud = original.cloud;
        next.rain = original.rain;
        next.season = original.season;
      } else {
        next.weather_file = presets[index - 1];
        next.season = "auto";
        try {
          import_or_list(content, next);
        } catch (const std::exception &e) {
          feedback = e.what();
          break;
        }
      }
      settings = std::move(next);
      preset = index;
      break;
    }
    case 5:
      settings.temperature = std::clamp(
          settings.temperature + static_cast<float>(offset), -60.f, 65.f);
      settings.climate.precipitation = 0;
      break;
    case 6:
      settings.cold = !settings.cold;
      break;
    case 7:
      settings.collisions = !settings.collisions;
      break;
    case 8:
      settings.manual_sales = !settings.manual_sales;
      break;
    case 10:
      settings.manual = !settings.manual;
      break;
    case 9: {
      const auto new_level = cycle(traffic_level(), offset, modes.size());
      settings.cars = std::array{0u, 8u, 16u, 40u}[new_level];
      settings.buses = std::array{0u, 4u, 8u, 14u}[new_level];
      settings.trains = std::array{0u, 2u, 4u, 8u}[new_level];
      settings.walkers = std::array{0u, 12u, 24u, 60u}[new_level];
      break;
    }
    default:
      break;
    }
  }
  std::array<std::string, row_count> condition_values() const {
    const auto date = date_string(settings.date);
    auto weather =
        preset ? label(presets[preset - 1]) : std::string("Current conditions");
    weather += "   •   " + std::to_string(std::lround(settings.rain * 100)) +
               "% precipitation";
    const auto traffic = std::string(modes[traffic_level()]) + "    " +
                         std::to_string(settings.cars) + " cars   " +
                         std::to_string(settings.buses) + " buses   " +
                         std::to_string(settings.trains) + " trains   " +
                         std::to_string(settings.walkers) + " people";
    return {date.substr(0, 4),
            date.substr(5, 2),
            date.substr(8, 2),
            chronological ? "By date   •   Chrono active"
                          : "Base map and timetable",
            weather,
            std::to_string(std::lround(settings.temperature)) + " °C",
            settings.cold ? "Cold start" : "Service ready",
            settings.collisions ? "Contacts enabled" : "Contacts disabled",
            settings.manual_sales ? "Manual" : "Automatic",
            traffic,
            settings.manual ? "Manual gearbox   •   Requires compatible vehicle"
                            : "Vehicle default",
            "Enter"};
  }
  void match_project(Options &result) const {
    if (timetable && uses_timetable(map_folder(content, result.map), result)) {
      result.timetable_revision = timetable->revision;
      result.timetable_project = settings.timetable_project;
    } else {
      result.timetable_revision.clear();
      result.timetable_project.clear();
    }
    if (result.project &&
        result.project->map_folder() != map_folder(content, result.map)) {
      result.project.reset();
      result.project_file.clear();
    }
  }
  std::optional<Options> load_situation(bool own_time = false) {
    const bool learning = page == SetupPage::Tutorials;
    if (learning ? lessons.empty() : saves.empty())
      return {};
    auto result = settings;
    // A saved situation restores its authored startup state.
    result.cold = scenario_cold;
    const Options defaults;
    result.selection = {};
    result.specified.clear();
    if (learning) {
      if (!lessons[course].problem.empty())
        return {};
      result.tutorial = lessons[course].number;
      result.language = languages.at(language);
      result.situation = tutorial::scenario(result.tutorial);
      result.situation_vehicle = 0;
      result.reading_lesson = true;
      result.ui = true;
    } else {
      result.situation = saves.at(situation_index).file;
      result.situation_vehicle = saves.at(situation_index).vehicle_index;
    }
    result.weather_file.clear();
    result.manual = false;
    result.trip_count = 1;
    result.bus = defaults.bus;
    result.number = defaults.number;
    result.season = defaults.season;
    result.livery.clear();
    result.schedule.clear();
    result.spawn.reset();
    // Imported situations select their own map and date. Decide whether
    // the editor project fits only after those are known.
    result.timetable_project.clear();
    result.timetable_revision.clear();
    result.climate = {};
    result.temperature = defaults.temperature;
    result.cloud = defaults.cloud;
    result.rain = defaults.rain;
    result.match_trip = result.explicit_time = result.explicit_trip =
        result.autodrive = false;
    result.selection.service_date = result.date;
    if (own_time) {
      result.specified.emplace("--date");
      result.explicit_time = true;
    }
    try {
      if (!import_or_list(content, result)) {
        match_project(result);
        if (!result.timetable_project.empty())
          result.schedule =
              platform::utf8(platform::path(result.schedule).filename());
        return result;
      }
    } catch (const std::exception &e) {
      feedback = e.what();
    }
    return {};
  }

  void move(int offset) {
    if (page == SetupPage::Tutorials) {
      course = cycle(course, offset, lessons.size());
      feedback.clear();
    } else if (page == SetupPage::Situations) {
      feedback.clear();
      situation_index = cycle(situation_index, offset, saves.size());
    } else
      selected = cycle(selected, offset, row_count);
  }
  void change(int offset) {
    feedback.clear();
    if (page == SetupPage::Tutorials) {
      try {
        scan_courses(offset);
      } catch (const std::exception &ex) {
        feedback = ex.what();
      }
      return;
    }
    if (page == SetupPage::Situations) {
      move(offset * int(situation_rows));
      return;
    }
    if (page == SetupPage::Conditions) {
      condition(offset);
      return;
    }
    switch (selected) {
    case 0:
      map = cycle(map, offset, maps.size());
      select_map();
      break;
    case 1:
      group = cycle(group, offset, groups.size());
      buses = inventory.at(groups[group]);
      bus = 0;
      select_bus();
      break;
    case 2:
      bus = cycle(bus, offset, buses.size());
      select_bus();
      break;
    case 3:
      paint = cycle(paint, offset, paints.size() + 1);
      break;
    case 4:
      line = cycle(line, offset, lines.size() + 1);
      tour = 0;
      first_service();
      match();
      break;
    case 5:
      if (auto *item = service())
        tour = cycle(tour, offset, item->tours.size());
      first_service();
      match();
      break;
    case 6:
      settings.trip_count = static_cast<unsigned>(
          cycle(settings.trip_count - 1, offset, remaining()) + 1);
      break;
    case 7:
      if (auto *item = day())
        trip = cycle(trip, offset, item->trips.size());
      match();
      break;
    case 8:
      if (terrain)
        spawn =
            cycle(spawn, offset, terrain->spawns.size() + Index(platform()));
      break;
    case 9:
      settings.time = std::fmod(settings.time + 86400.f +
                                    900.f * static_cast<float>(offset),
                                86400.f);
      break;
    case 10:
      settings.autodrive = !settings.autodrive;
      break;
    default:
      break;
    }
  }

  std::string status() const {
    if (!feedback.empty())
      return feedback;
    if (!map_error.empty())
      return map_error;
    if (!bus_error.empty())
      return bus_error;
    auto *item = run();
    if (line && (!item || !item->available))
      return "No available timetable for this selection";
    if (!item && settings.autodrive)
      return "Select a timetable or switch to manual driving";
    if (substitute)
      return "Exterior unavailable   •   Using a native substitute";
    if (platform() && spawn == terrain->spawns.size())
      return "Starting on the lane at the first stop";
    if (item && !item->drivable)
      return "Check the entry point for this service";
    if (item && item->spawn && *item->spawn != spawn)
      return "Custom start   •   Suggested entry " +
             std::to_string(*item->spawn);
    return {};
  }
  std::optional<Options> begin() {
    using A = StartScreen::Action;
    feedback.clear();
    const auto action = start->activate();
    if (action == A::None)
      return {};
    if (action == A::Drivers || action == A::NewDriver ||
        action == A::Settings || action == A::Quit) {
      intent = action;
      return {};
    }
    if (action == A::Conditions) {
      edit_date();
      return {};
    }
    if (start->map() != map) {
      const float time = settings.time;
      map = start->map();
      changed_map = true;
      settings.map = maps.at(map);
      if (service_loaded)
        select_map();
      if (start->manual_time())
        settings.time = time;
    }
    if (action == A::Open) {
      try {
        scan_situations();
        const auto file = start->situation();
        const auto it =
            std::find_if(saves.begin(), saves.end(),
                         [&](const auto &item) { return item.file == file; });
        if (it == saves.end()) {
          feedback = "Saved situation is unavailable.";
          return {};
        }
        situation_index = static_cast<Index>(it - saves.begin());
        if (it->multiple_markers) {
          home = false;
          switch_to(SetupPage::Situations);
          return {};
        }
        return load_situation(start->manual_time());
      } catch (const std::exception &ex) {
        feedback = ex.what();
        return {};
      }
    }
    enter_page(action == A::Scenarios ? SetupPage::Situations
               : action == A::Lessons ? SetupPage::Tutorials
                                      : SetupPage::Service);
    return {};
  }

  std::optional<Options> accept() {
    if (daytime) {
      finish_date(daytime->enter());
      return {};
    }
    if (home)
      return begin();
    if (page == SetupPage::Situations || page == SetupPage::Tutorials)
      return load_situation();
    if (selected + 1 != row_count) {
      change(1);
      return {};
    }
    if (page == SetupPage::Conditions) {
      switch_to(SetupPage::Service);
      return {};
    }
    if (!map_error.empty() || !bus_error.empty())
      return {};
    const auto *chosen = run();
    if ((line && (!chosen || !chosen->available)) ||
        (!chosen && settings.autodrive))
      return {};
    auto result = settings;
    result.map = maps.at(map);
    result.bus = buses.at(bus);
    result.livery = paint ? paints.at(paint - 1) : "";
    result.schedule = service() ? platform::utf8(service()->file) : "none";
    result.selection = {tour, trip, 0, {}, settings.selection.service_date};
    if (platform() && spawn == terrain->spawns.size()) {
      result.spawn.reset();
      result.pose = chosen->platform_start;
    } else
      result.spawn = spawn;
    result.explicit_trip = result.explicit_time = true;
    result.match_trip = false;
    match_project(result);
    if (!result.timetable_project.empty())
      result.schedule =
          platform::utf8(platform::path(result.schedule).filename());
    return result;
  }
};

Setup::Setup(const Content &root, const Options &o, bool has_journey)
    : data(std::make_unique<Data>(root, o, has_journey)) {}
Setup::~Setup() = default;
void Setup::move(int offset) {
  if (data->daytime)
    data->daytime->change(-offset);
  else if (data->home)
    data->start->move(offset);
  else
    data->move(offset);
}
void Setup::tab(int offset) {
  if (data->daytime)
    data->daytime->move(offset);
  else if (home())
    data->start->tab(offset);
  else
    move(offset);
}
void Setup::digit(int value) {
  if (data->daytime)
    data->daytime->digit(value);
}
bool Setup::home() const { return data->home; }
void Setup::wheel(int offset) {
  if (home() && !data->daytime)
    data->start->scroll(offset);
  else
    move(offset);
}
void Setup::hover(float x, float y, int w, int h) {
  if (home() && !data->daytime)
    data->start->hover(x, y, w, h);
}
bool Setup::leave_page() {
  if (data->daytime) {
    data->daytime.reset();
    return true;
  }
  if (home())
    return data->start->back();
  if (!data->start)
    return false;
  data->home = true;
  data->switch_to(SetupPage::Service);
  return true;
}
StartScreen::Action Setup::requested() {
  return std::exchange(data->intent, StartScreen::Action::None);
}
void Setup::driver(const Options &options) {
  data->settings.driver = options.driver;
  data->settings.card = options.card;
  data->settings.logbook = options.logbook;
  if (data->start)
    data->start->set_driver(options);
}
void Setup::preferences(const Options &options) {
  const auto values = Preferences::current(options);
  for (auto page : {Page::Display, Page::Sound, Page::Simulation})
    values.copy_page(data->settings, page);
  data->settings.cold = !options.auto_start_bus;
}
void Setup::page(int offset) {
  if (data->daytime)
    return;
  if (home()) {
    data->enter_page(offset > 0 ? SetupPage::Service : SetupPage::Tutorials);
    return;
  }
  data->switch_to(static_cast<SetupPage>(
      cycle(static_cast<Index>(data->page), offset, pages.size())));
}
void Setup::vehicle(int offset) {
  if (data->page != SetupPage::Situations || data->saves.empty())
    return;
  auto &entry = data->saves.at(data->situation_index);
  if (entry.vehicles.empty())
    return;
  const auto n = entry.vehicles.size();
  const auto next = cycle(entry.vehicle_index.value_or(n), offset,
                          n + (entry.multiple_markers ? 0 : 1));
  const auto old = entry.vehicle_index;
  if (next == n)
    entry.vehicle_index.reset();
  else
    entry.vehicle_index = next;
  try {
    data->preview_vehicle(entry);
    data->feedback.clear();
  } catch (const std::exception &ex) {
    entry.vehicle_index = old;
    data->feedback = ex.what();
  }
}
void Setup::change(int offset) {
  if (data->daytime)
    data->daytime->move(offset);
  else if (home())
    data->start->change(offset);
  else
    data->change(offset);
}
void Setup::error(std::string message) { data->feedback = std::move(message); }
std::optional<Options> Setup::accept() { return data->accept(); }

bool Setup::click(float x, float y, int w, int h) {
  if (data->daytime) {
    data->finish_date(data->daytime->click(x, y, w, h));
    return false;
  }
  if (home())
    return data->start->click(x, y, w, h);
  const float scale = Canvas::factor(w, h);
  const float local_x = (x - static_cast<float>(w) / 2) / scale + width / 2;
  const float local_y =
      (y - static_cast<float>(h) / 2) / scale + height / 2 - first;
  if (local_x < 16 || local_x > width - 16)
    return false;
  const float padded_y = local_y + first;
  if (padded_y > 32 && padded_y < 84 && local_x < 620) {
    for (Index i = columns.size(); i > 0; --i)
      if (local_x >= columns[i - 1] - 10) {
        data->switch_to(static_cast<SetupPage>(i - 1));
        break;
      }
    return false;
  }
  if (data->page == SetupPage::Tutorials) {
    if (padded_y >= 100 && padded_y <= 140)
      change(local_x < 216 ? -1 : 1);
    if (padded_y >= course_top && padded_y < course_top + 4 * course_height &&
        local_x < 426) {
      const auto index =
          static_cast<Index>((padded_y - course_top) / course_height);
      if (index < data->lessons.size()) {
        data->course = index;
        data->feedback.clear();
      }
    }
    return padded_y >= 485 && padded_y < 540 && !data->lessons.empty();
  }
  if (data->page == SetupPage::Situations) {
    if (padded_y >= 450 && padded_y < 484)
      vehicle(local_x < 385 ? -1 : 1);
    const auto y0 = padded_y - situation_top;
    if (y0 >= 0 && y0 < situation_height * situation_rows) {
      const auto item =
          data->first_situation() + static_cast<Index>(y0 / situation_height);
      if (item < data->saves.size()) {
        data->situation_index = item;
        data->feedback.clear();
      }
    }
    return padded_y >= 485 && padded_y < 540 && !data->saves.empty();
  }
  if (local_y < 0 || local_y >= row_count * step)
    return false;
  data->selected = std::min(row_count - 1, static_cast<Index>(local_y / step));
  if (data->selected + 1 == row_count)
    return true;
  change(local_x < 257 ? -1 : 1);
  return false;
}

void Setup::draw(render::Frame &f) const {
  const auto &d = *data;
  if (d.home) {
    d.start->draw(f, d.settings, d.feedback);
    if (d.daytime)
      d.daytime->draw(f);
    return;
  }
  Canvas c(f);
  const float x = (c.w - width) * .5f, y = (c.h - height) * .5f;
  c.window(x, y, width, height);
  c.text(x + 30, y + 19, 13, "OpenBus    /    Journey setup", theme::accent);
  c.text(x + 553, y + 20, 13,
         d.start         ? "Esc   Return to start screen"
         : d.has_journey ? "Esc   Return to current journey"
                         : "Esc   Close menu",
         theme::muted, 216);
  const auto page = static_cast<Index>(d.page);
  const auto &left = columns;
  for (Index i = 0; i < pages.size(); ++i) {
    const bool on = i == page;
    c.text(x + left[i], y + 44, 23, pages[i], on ? theme::accent : theme::muted,
           170);
    if (on)
      c.line(x + left[i], y + 83,
             x + left[i] + std::array{89.f, 127.f, 118.f, 103.f}[i], y + 83,
             theme::accent, 3);
  }
  c.text(x + 611, y + 52, 15, "Pg Up / Down", theme::muted, 155);
  c.line(x + 29, y + 86, x + width - 29, y + 86, theme::control);
  if (d.page == SetupPage::Tutorials) {
    if (d.lessons.empty()) {
      c.text(x + 33, y + 165, 19,
             d.feedback.empty() ? "No local tutorial courses found"
                                : d.feedback,
             theme::text, 732);
      return;
    }
    const auto &selected = d.lessons.at(d.course);
    c.box(x + 22, y + 102, 391, 38, theme::control);
    c.text(x + 38, y + 110, 16,
           "←     Lesson language     " + d.languages[d.language],
           theme::accent, 316);
    c.text(x + 376, y + 110, 16, "→", theme::accent);
    c.text(x + 445, y + 113, 14, "READ AND PRACTISE", theme::muted);
    for (Index i = 0; i < d.lessons.size(); ++i) {
      const auto &lesson = d.lessons[i];
      const float top = y + course_top + static_cast<float>(i) * course_height;
      const auto on = i == d.course;
      c.box(x + 22, top, 391, course_height - 6,
            on ? theme::accent : theme::control);
      c.text(x + 38, top + 9, 18,
             std::to_string(lesson.number) + "     " + lesson.title,
             on ? theme::surface : theme::text, 358);
      c.text(x + 66, top + 34, 13, std::to_string(lesson.count) + " pages",
             on ? theme::surface : theme::muted, 290);
    }
    c.box(x + 438, y + 152, 332, 183, theme::control);
    if (!selected.illustration.empty())
      c.out.picture((x + 438) * c.scale, (y + 152) * c.scale, 332 * c.scale,
                    183 * c.scale, selected.illustration);
    c.text(x + 440, y + 359, 16, "Each page lists its controls.", theme::text,
           323);
    c.text(x + 440, y + 387, 16, "Space   Practise      Shift + F1   Read",
           theme::accent, 323);
    c.text(x + 30, y + 444, 15,
           "Each course starts in its saved bus and location. Use F7 to save "
           "your progress.",
           theme::muted, 731);
    c.box(x + 17, y + 493, width - 34, 44, theme::accent);
    c.text(x + 32, y + 502, 17,
           "Enter    Start course " + std::to_string(selected.number),
           theme::surface, 682);
    const auto &message = d.feedback.empty() ? selected.problem : d.feedback;
    if (!message.empty())
      c.text(x + 31, y + 548, 14, message, theme::warning, 730);
    c.text(
        x + 31, y + 578, 14,
        "↑ ↓   Select      ← →   Language      Enter   Start      F10   Close",
        theme::muted, 730);
    return;
  }
  if (d.page == SetupPage::Situations) {
    c.text(x + 33, y + 94, 13, "SITUATION", theme::muted);
    c.text(x + 414, y + 94, 13, "MAP", theme::muted);
    c.text(x + 603, y + 94, 13, "LOCAL START", theme::muted);
    if (d.saves.empty()) {
      c.text(x + 32, y + 158, 19, "No saved situations found", theme::text);
      if (!d.feedback.empty())
        c.text(x + 32, y + 199, 14, d.feedback, theme::warning, 719);
      return;
    }
    const auto start = d.first_situation();
    for (Index i = start; i < std::min(start + situation_rows, d.saves.size());
         ++i) {
      const auto &saved = d.saves[i];
      const auto r =
          y + situation_top + static_cast<float>(i - start) * situation_height;
      const bool focus = i == d.situation_index;
      if (focus || i % 2)
        c.box(x + 17, r, width - 34, situation_height - 2,
              focus ? theme::accent : theme::control);
      c.text(x + 33, r + 7, 15, saved.name,
             focus ? theme::surface : theme::text, 362);
      c.text(x + 414, r + 7, 15, saved.map,
             focus ? theme::surface : theme::text, 171);
      c.text(x + 603, r + 8, 14, saved.date + "   " + saved.time.substr(0, 5),
             focus ? theme::surface : theme::muted, 168);
    }
    const auto &record = d.saves[d.situation_index];
    c.line(x + 27, y + 425, x + 771, y + 425, theme::control);
    c.text(x + 31, y + 432, 16, record.vehicle + "   •   " + record.service,
           theme::text, 512);
    c.text(x + 546, y + 434, 14, record.weather, theme::muted, 218);
    if (!record.vehicles.empty()) {
      const auto bus = record.vehicle_index
                           ? "#" + std::to_string(*record.vehicle_index) +
                                 "   " +
                                 record.vehicles.at(*record.vehicle_index)
                           : "Saved default";
      c.box(x + 22, y + 455, width - 44, 29, theme::control);
      c.text(x + 32, y + 461, 14, "[   ←       Vehicle    " + bus,
             theme::accent, 664);
      c.text(x + 721, y + 461, 14, "→   ]", theme::accent);
    } else
      c.text(x + 31, y + 462, 13,
             platform::utf8(record.file.lexically_relative(d.content.root())),
             theme::muted, 734);
    c.box(x + 17, y + 493, width - 34, 44, theme::accent);
    c.text(x + 32, y + 502, 17, "Enter    Load situation", theme::surface, 480);
    c.text(x + 655, y + 504, 15,
           std::to_string(d.situation_index + 1) + " / " +
               std::to_string(d.saves.size()),
           theme::surface, 102);
    const auto &message = d.feedback.empty() ? record.error : d.feedback;
    if (message.empty())
      c.text(x + 31, y + 548, 14,
             "Loads the saved position, date, service and weather with a "
             "stationary vehicle.",
             theme::muted, 732);
    else
      c.text(x + 31, y + 548, 14, message, theme::warning, 730);
    c.text(x + 31, y + 578, 14,
           "↑ ↓   Select      ← →   Skip eight      [ ]   Vehicle      Enter   "
           "Load      F10   Close",
           theme::muted, 730);
    return;
  }
  const bool conditions = d.page == SetupPage::Conditions;
  const auto *line = d.service();
  const auto *tour = d.day();
  const auto *trip = d.run();
  std::array<std::string, row_count> values{
      d.terrain ? d.terrain->friendly_name : d.maps.at(d.map),
      label(platform::path(d.groups.at(d.group))),
      label(platform::path(d.buses.at(d.bus))),
      d.paint ? d.paints.at(d.paint - 1) : "Standard",
      line ? line->name : "Free drive",
      tour ? std::to_string(d.tour) + "    " + tour->name : "—",
      trip
          ? (d.settings.trip_count == 1
                 ? "1    Single trip"
                 : std::to_string(d.settings.trip_count) + "    Through trip " +
                       std::to_string(d.trip + d.settings.trip_count - 1))
          : "—",
      trip ? std::to_string(d.trip) + "    " + trip->description : "—",
      d.terrain && d.spawn < d.terrain->spawns.size()
          ? std::to_string(d.spawn) + "    " + d.terrain->spawns[d.spawn].name
          : (d.platform() ? "At first stop    " + trip->origin : "—"),
      clock_string(d.settings.time, false),
      d.settings.autodrive ? "Automatic" : "Manual",
      "Enter"};
  if (conditions)
    values = d.condition_values();
  for (Index i = 0; i < row_count; ++i) {
    const auto top = y + first + step * static_cast<float>(i);
    const bool focus = d.selected == i, go = i + 1 == row_count;
    const auto color = focus ? theme::surface : theme::text;
    if (focus || go)
      c.box(x + 17, top, width - 34, step - 3,
            focus ? theme::accent : theme::control);
    c.text(x + 32, top + 7, 16, conditions ? condition_names[i] : labels[i],
           focus ? theme::surface : (go ? theme::accent : theme::muted), 182);
    if (!go && focus) {
      c.text(x + 224, top + 3, 22, "‹", theme::surface);
      c.text(x + width - 45, top + 3, 22, "›", theme::surface);
    }
    c.text(x + 255, top + 7, 16, values[i], color, 480);
  }
  const auto note = conditions ? d.feedback : d.status();
  if (!note.empty())
    c.text(x + 31, y + 548, 14, note, theme::warning, 733);
  else if (conditions)
    c.text(x + 31, y + 548, 14,
           "Changes apply to the new service. Historical changes can replace "
           "available lines.",
           theme::muted, 730);
  else
    c.text(x + 31, y + 548, 14,
           "Choose a trip to set its departure time and nearest available "
           "entry point.",
           theme::muted, 730);
  c.text(x + 31, y + 578, 14,
         "↑ ↓   Select      ← →   Change      Enter   Apply      F10   Close",
         theme::muted, 730);
}
} // namespace openbus::app
