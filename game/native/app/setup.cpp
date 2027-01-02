#include "setup.hpp"
#include "canvas.hpp"
#include "daytime.hpp"
#include "editor/project.hpp"
#include "map_theme.hpp"
#include "platform/platform.hpp"
#include "preferences.hpp"
#include "route.hpp"
#include "session.hpp"
#include "situation/situation.hpp"
#include "timetable/project.hpp"
#include "tutorial/course.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stop_token>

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

constexpr float service_width = 1120, preview_left = 650, preview_top = 98,
                preview_size = 440;
struct PreviewBounds {
  float west = INFINITY, east = -INFINITY, south = INFINITY, north = -INFINITY;
  void include(Point3 p) {
    west = std::min(west, p.x);
    east = std::max(east, p.x);
    south = std::min(south, p.z);
    north = std::max(north, p.z);
  }
  bool valid() const { return west <= east && south <= north; }
  Point3 center() const { return {(west + east) / 2, 0, (south + north) / 2}; }
  float span() const { return std::max(east - west, north - south); }
};
struct PreviewMap {
  std::map<Index, Region> regions;
  Point3 center{};
  float span = 1;
  bool ready = false;
  std::vector<MapPatch> patches;
  struct Road {
    PreviewBounds bounds;
    const world::Path *path;
    Point3 origin;
  };
  // Paths live in the retained region nodes used for timetable binding.
  std::array<std::vector<Road>, 4> roads;
  std::size_t missing{};
};
PreviewMap prepare_preview(Content content, fs::path folder, TerrainMap map,
                           Options options, std::stop_token stop) {
  PreviewMap result;
  if (map.tiles.empty())
    return result;
  const auto origins = tile_origins(map, 0);
  PreviewBounds bounds;
  for (Index i = 0; i < map.tiles.size(); ++i) {
    if (!map.tiles[i].available())
      continue;
    bounds.include(origins[i]);
    bounds.include(origins[i] +
                   Point3{map.tiles[i].width, 0, map.tiles[i].width});
  }
  if (!bounds.valid())
    return result;
  result.center = bounds.center();
  result.span = std::max(100.f, bounds.span() * 1.12f);
  world::Loader loader(content, folder, map, options.selection.service_date,
                       options.junction_grades);
  for (Index i = 0; i < map.tiles.size(); ++i) {
    if (stop.stop_requested())
      return {};
    if (!map.tiles[i].available())
      continue;
    try {
      auto tile = loader.load(i);
      if (options.project && options.project->map_folder() == folder)
        options.project->apply(tile, map);
      auto &region = result.regions[i];
      region.origin = origins[i];
      region.tile.paths = std::move(tile.paths);
      region.tile.stops = std::move(tile.stops);
      // A missing terrain grid must not discard otherwise usable routes.
      const auto land = map_patches(tile, map, origins[i]);
      result.patches.insert(result.patches.end(), land.begin(), land.end());
    } catch (const std::exception &) {
      ++result.missing;
    }
  }
  for (const auto &[id, region] : result.regions)
    for (const auto &path : region.tile.paths) {
      if (stop.stop_requested())
        return {};
      if (path.kind != 0 || path.points.size() < 2)
        continue;
      PreviewBounds extent;
      for (auto point : path.points)
        extent.include(region.origin + point);
      result.roads[road_tier(path)].push_back({extent, &path, region.origin});
    }
  result.ready = true;
  return result;
}
// Clip route segments to the square viewport before publishing overlay lines.
bool clip_preview(Point3 &a, Point3 &b) {
  const auto d = b - a;
  float lo = 0, hi = 1;
  const auto edge = [&](float p, float q) {
    if (p == 0)
      return q >= 0;
    const float t = q / p;
    if (p < 0)
      lo = std::max(lo, t);
    else
      hi = std::min(hi, t);
    return lo <= hi;
  };
  if (!edge(-d.x, a.x) || !edge(d.x, preview_size - a.x) || !edge(-d.z, a.z) ||
      !edge(d.z, preview_size - a.z))
    return false;
  b = a + d * hi;
  a = a + d * lo;
  return true;
}
} // namespace

struct Setup::Data {
  Content content;
  assets::Library assets;
  Options settings;
  std::vector<std::string> maps, groups, buses, paints;
  Index matching_families = 0;
  std::optional<Index> ranked_map;
  std::unique_ptr<StartScreen> start;
  bool home = false, service_loaded = false, changed_map = false;
  bool has_journey;
  bool preserve_initial_clock;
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
  std::stop_source preview_stop;
  mutable std::future<PreviewMap> preview_job;
  mutable PreviewMap preview;
  mutable Route preview_route;
  struct Transition {
    Clock::time_point start;
    Point3 from, to;
    float from_span, to_span;
    Route previous;
  };
  mutable std::optional<Transition> transition;
  float advance(Clock::time_point now) const {
    if (!transition)
      return 1;
    const auto &t = *transition;
    const float u = std::clamp(
        std::chrono::duration<float>(now - t.start).count() / .36f, 0.f, 1.f);
    const float eased = u * u * (3 - 2 * u);
    preview_center = t.from + (t.to - t.from) * eased;
    preview_span = std::lerp(t.from_span, t.to_span, eased);
    if (u == 1) {
      preview_center = t.to;
      transition.reset();
    }
    return eased;
  }
  mutable std::optional<std::array<Index, 4>> preview_selection;
  mutable Point3 preview_center{};
  mutable float preview_span = 1;
  mutable std::string preview_error;
  std::vector<std::pair<Point3, std::string>> preview_buses;
  std::string preview_bus_map;
  bool dragging = false;
  Point3 pointer{};
  float panel_width() const {
    return page == SetupPage::Service ? service_width : width;
  }
  Point3 local(float x, float y, int w, int h) const {
    const auto scale = Canvas::factor(w, h);
    return {(x - static_cast<float>(w) / 2) / scale + panel_width() / 2 -
                preview_left,
            0,
            (y - static_cast<float>(h) / 2) / scale + height / 2 - preview_top};
  }
  bool on_preview(Point3 p) const {
    return !home && !daytime && page == SetupPage::Service && p.x >= 0 &&
           p.z >= 0 && p.x < preview_size && p.z < preview_size;
  }
  void constrain_preview() const {
    const float limit = std::max(0.f, (preview.span - preview_span) / 2);
    preview_center.x = std::clamp(preview_center.x, preview.center.x - limit,
                                  preview.center.x + limit);
    preview_center.z = std::clamp(preview_center.z, preview.center.z - limit,
                                  preview.center.z + limit);
  }
  void update_preview(Clock::time_point now) const {
    if (preview_job.valid()) {
      if (preview_job.wait_for(std::chrono::seconds(0)) !=
          std::future_status::ready)
        return;
      try {
        preview = preview_job.get();
      } catch (const std::exception &e) {
        preview_error = e.what();
      }
    }
    if (!preview.ready)
      return;
    const std::array<Index, 4> selection{line, tour, trip, settings.trip_count};
    if (preview_selection == selection)
      return;
    if (preview_selection) {
      advance(now);
      transition.emplace(Transition{
          now, preview_center, {}, preview_span, 0, std::move(preview_route)});
    }
    preview_selection = selection;
    preview_route = {};
    preview_error.clear();
    preview_center = preview.center;
    preview_span = preview.span;
    if (run() && catalog)
      fit_route();
    if (transition) {
      transition->to = preview_center;
      transition->to_span = preview_span;
    }
  }
  void fit_route() const {
    try {
      const auto file = service()->file;
      // The line entry supplies its own profile, including for joined trips.
      ScheduleSelection chosen{tour,
                               trip,
                               0,
                               {},
                               settings.selection.service_date,
                               catalog->timetable};
      auto schedule = preview_route.join(content, file, chosen,
                                         settings.trip_count, settings.date);
      if (!schedule)
        schedule = std::make_shared<Schedule>(Schedule::load(file, chosen));
      preview_route.prepare(*schedule, file);
      preview_route.bind(preview.regions, *schedule);
      PreviewBounds bounds;
      for (Index i = 0; i < preview_route.lines.size(); ++i)
        if (preview_route.active_line(i))
          for (auto p : preview_route.lines[i])
            bounds.include(p);
      for (Index i = 0; i < preview_route.stands.size(); ++i)
        if (preview_route.active_stop(i) && preview_route.stands[i].located)
          bounds.include(preview_route.stands[i].position);
      if (bounds.valid()) {
        preview_center = bounds.center();
        preview_span =
            std::min(preview.span, std::max(60.f, bounds.span() * 1.18f));
        constrain_preview();
      }
      const bool missing_path =
          preview_route.paths_found <
          std::accumulate(
              preview_route.legs.begin(), preview_route.legs.end(), Index{},
              [](Index count, const auto &leg) { return count + leg.size(); });
      if (missing_path ||
          std::ranges::any_of(
              preview_route.guides,
              [](const Guide &guide) { return guide.largest_gap > 3; }) ||
          std::ranges::any_of(
              preview_route.stands,
              [](const Stand &stand) { return !stand.located; }) ||
          (preview_route.lines.size() < 2 ||
           std::ranges::any_of(
               std::span(preview_route.lines).subspan(1),
               [](const auto &segment) { return segment.size() < 2; })))
        preview_error = "Some route geometry is unavailable";
    } catch (const std::exception &e) {
      preview_error = e.what();
    }
  }
  void draw_preview(Canvas &c, Clock::time_point now, float x, float y) const {
    update_preview(now);
    const float progress = advance(now);
    const auto &palette = map_palettes[settings.map_theme];
    x += preview_left;
    y += preview_top;
    c.box(x, y, preview_size, preview_size,
          preview.ready ? render::rgb(palette.ground) : theme::well);
    if (!preview.ready) {
      c.text(x + 16, y + 18, 16,
             preview_job.valid() ? "Preparing map..."
                                 : "Map preview unavailable",
             theme::muted, preview_size - 32);
      if (!preview_error.empty())
        c.text(x + 16, y + 44, 13, preview_error, theme::warning,
               preview_size - 32);
      return;
    }
    const auto project = [&](Point3 p) {
      return Point3{
          preview_size * (.5f + (p.x - preview_center.x) / preview_span), 0,
          preview_size * (.5f - (p.z - preview_center.z) / preview_span)};
    };
    const auto inside = [](Point3 p, float pad) {
      return p.x >= pad && p.z >= pad && p.x <= preview_size - pad &&
             p.z <= preview_size - pad;
    };
    for (const auto &patch : preview.patches) {
      const auto a = project(patch.lo), b = project(patch.hi);
      const float left = std::max(0.f, a.x), top = std::max(0.f, b.z);
      const float right = std::min(preview_size, b.x),
                  bottom = std::min(preview_size, a.z);
      if (right > left && bottom > top)
        c.box(x + left, y + top, right - left, bottom - top,
              render::rgb(patch.water ? palette.water : palette.park));
    }
    const auto stroke = [&](Point3 a, Point3 b, render::Color color,
                            float thickness) {
      if (clip_preview(a, b))
        c.line(x + a.x, y + a.z, x + b.x, y + b.z, color, thickness);
    };
    const float radius = preview_span * .5f;
    for (Index tier = 0; tier < preview.roads.size(); ++tier) {
      const float weight =
          std::clamp(6.f * preview_size / preview_span, 1.3f, 9.f) +
          .45f * static_cast<float>(tier);
      for (const auto &road : preview.roads[tier]) {
        const auto &bounds = road.bounds;
        if (bounds.east < preview_center.x - radius ||
            bounds.west > preview_center.x + radius ||
            bounds.north < preview_center.z - radius ||
            bounds.south > preview_center.z + radius)
          continue;
        const auto &points = road.path->points;
        auto a = project(road.origin + points.front());
        for (Index i = 1; i < points.size(); ++i) {
          const auto b = project(road.origin + points[i]);
          // Skip subpixel samples at overview scale, retaining each path end.
          if (i + 1 < points.size() && std::abs(b.x - a.x) < .75f &&
              std::abs(b.z - a.z) < .75f)
            continue;
          stroke(a, b, render::rgb(palette.roads[tier]), weight);
          a = b;
        }
      }
    }
    const auto guide = [&](const Route &route, float opacity) {
      if (opacity <= 0)
        return;
      for (Index leg = 0; leg < route.lines.size(); ++leg) {
        if (!route.active_line(leg))
          continue;
        const auto &segment = route.lines[leg];
        for (Index i = 1; i < segment.size(); ++i)
          stroke(project(segment[i - 1]), project(segment[i]),
                 render::rgb(palette.route, opacity), 3.5f);
      }
    };
    if (transition)
      guide(transition->previous, 1 - progress);
    guide(preview_route, progress);
    if (key(preview_bus_map) == key(maps[map]))
      for (const auto &[position, line] : preview_buses) {
        const auto p = project(position);
        if (!inside(p, 12))
          continue;
        c.box(x + p.x - 11, y + p.z - 8, 22, 16, render::rgb(0x7047a8), 4);
        c.text(x + p.x - 10, y + p.z - 6, 10, line, render::rgb(0xffffff), 20,
               render::Overlay::Align::Center);
      }
    const auto &stands = preview_route.stands;
    std::string hovered;
    Index first_call = 0, last_call = stands.size();
    if (!preview_route.services.empty())
      last_call = std::min(last_call, preview_route.services.front().last + 1);
    while (first_call < last_call && preview_route.waypoint(first_call))
      ++first_call;
    while (last_call > first_call && preview_route.waypoint(last_call - 1))
      --last_call;
    Index call = 0;
    for (Index i = 0; i < last_call; ++i) {
      if (preview_route.waypoint(i))
        continue;
      ++call;
      if (!stands[i].located)
        continue;
      auto p = project(stands[i].position);
      const bool start = i == first_call, end = i + 1 == last_call;
      if (last_call > first_call + 1 && stands[first_call].located &&
          stands[last_call - 1].located &&
          std::hypot(stands[first_call].position.x -
                         stands[last_call - 1].position.x,
                     stands[first_call].position.z -
                         stands[last_call - 1].position.z) *
                  preview_size / preview_span <
              20) {
        if (start)
          p.x -= 9;
        if (end)
          p.x += 9;
      }
      if (!inside(p, 10))
        continue;
      const auto color = start ? render::rgb(0x17844a, progress)
                         : end ? render::rgb(0xc23d39, progress)
                               : render::rgb(palette.stop, progress);
      c.box(x + p.x - 9, y + p.z - 9, 18, 18, render::rgb(0xffffff, progress),
            9);
      c.box(x + p.x - 7, y + p.z - 7, 14, 14, color, 7);
      c.text(x + p.x - 7, y + p.z - 6, 10,
             start ? "S"
             : end ? "E"
                   : std::to_string(call),
             render::rgb(0xffffff, progress), 14,
             render::Overlay::Align::Center);
      if (std::hypot(p.x - pointer.x, p.z - pointer.z) < 12)
        hovered += (hovered.empty() ? "" : " / ") + stands[i].stop.name;
    }
    if (key(preview_bus_map) == key(maps[map]) && !preview_buses.empty()) {
      c.box(x + preview_size - 120, y + 8, 112, 25, theme::surface, 4);
      c.box(x + preview_size - 114, y + 15, 11, 11, render::rgb(0x7047a8), 3);
      c.text(x + preview_size - 98, y + 13, 12, "Scheduled buses", theme::text,
             90);
    }
    c.box(x + 8, y + preview_size - 30, preview_size - 16, 22, theme::surface,
          3);
    c.text(x + 15, y + preview_size - 27, 13,
           hovered.empty() ? "Drag to pan  |  Scroll to zoom" : hovered,
           theme::text, preview_size - 30);
    if (run()) {
      const auto origin = first_call < last_call && stands[first_call].located
                              ? stands[first_call].stop.name
                              : run()->origin;
      c.text(x, y + preview_size + 9, 13, "START  " + origin,
             render::rgb(0x71dba0), preview_size);
      const auto destination =
          last_call > first_call && stands[last_call - 1].located
              ? stands[last_call - 1].stop.name
              : run()->destination;
      c.text(x, y + preview_size + 26, 13, "END      " + destination,
             render::rgb(0xff8c83), preview_size);
    } else
      c.text(x, y + preview_size + 9, 13,
             "Whole map  |  Select a line to preview its route", theme::muted,
             preview_size);
    if (!preview_error.empty() || preview.missing)
      c.text(x, y + preview_size + 43, 12,
             preview_error.empty() ? "Some map tiles could not be loaded"
                                   : preview_error,
             theme::warning, preview_size);
  }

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
        preserve_initial_clock(!journey && options.explicit_time),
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
    settings.authored_train_lengths = false;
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

  ~Data() { preview_stop.request_stop(); }

  void rank_families() {
    if (ranked_map == map || inventory.empty())
      return;
    const auto previous = groups.empty() ? std::string{} : groups[group];
    const auto vehicles = content.require("Vehicles");
    const auto folder = platform::path(maps[map]);
    groups.clear();
    std::vector<std::string> other;
    // All variants in a family launch from the same HOF directory.
    for (const auto &[name, variants] : inventory) {
      try {
        const auto directory = content.find(vehicles, platform::path(name));
        if (!directory.empty() &&
            !local_hof(content, directory, folder).empty()) {
          groups.push_back(name);
          continue;
        }
      } catch (const std::exception &) {
        // An unreadable family must not block selection of another bus.
      }
      other.push_back(name);
    }
    matching_families = groups.size();
    groups.insert(groups.end(), other.begin(), other.end());
    group = find_name(groups, previous);
    ranked_map = map;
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
    rank_families();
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
    rank_families();
    preview_stop.request_stop();
    preview_job = {};
    preview_stop = std::stop_source{};
    preview = {};
    preview_selection.reset();
    transition.reset();
    preview_route = {};
    preview_error.clear();
    dragging = false;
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
      try {
        preview_job =
            std::async(std::launch::async, prepare_preview, content, folder,
                       *terrain, settings, preview_stop.get_token());
      } catch (const std::system_error &e) {
        preview_error = e.what();
      }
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
          if (item.tours.empty() || !item.user_allowed)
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
        match(!preserve_initial_clock);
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
        saved.date = display_date(s.date);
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
      preserve_initial_clock = true;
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
    dragging = false;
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
      settings.ticket_mode = (settings.ticket_mode + offset % 3 + 3) % 3;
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
            std::array{"Off", "Easy", "Advanced"}.at(
                static_cast<Index>(settings.ticket_mode)),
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

  struct Choices {
    Index current, count;
  };
  Choices choices(Index row) const {
    switch (row) {
    case 0:
      return {map, maps.size()};
    case 1:
      return {group, groups.size()};
    case 2:
      return {bus, buses.size()};
    case 3:
      return {paint, paints.size() + 1};
    case 4:
      return {line, lines.size() + 1};
    case 5:
      return {tour, service() ? service()->tours.size() : 0};
    case 6:
      return {settings.trip_count - 1, run() ? remaining() : 0};
    case 7:
      return {trip, day() ? day()->trips.size() : 0};
    case 8:
      return {spawn, terrain ? terrain->spawns.size() + Index(platform()) : 0};
    case 9:
      return {static_cast<Index>(settings.time / 900) % 96, 96};
    case 10:
      return {Index(settings.autodrive), 2};
    default:
      return {};
    }
  }
  std::string option(Index row, Index i) const {
    const auto number = std::to_string(i) + "    ";
    switch (row) {
    case 0:
      return i == map && terrain && !terrain->friendly_name.empty()
                 ? terrain->friendly_name
                 : maps.at(i);
    case 1: {
      auto name = groups.at(i);
      std::replace(name.begin(), name.end(), '_', ' ');
      return name;
    }
    case 2:
      return label(platform::path(buses.at(i)));
    case 3:
      return i ? paints.at(i - 1) : "Standard";
    case 4:
      return i ? catalog->lines.at(lines.at(i - 1)).name : "Free drive";
    case 5:
      return number + service()->tours.at(i).name;
    case 6:
      return i ? std::to_string(i + 1) + "    Through trip " +
                     std::to_string(trip + i)
               : "1    Single trip";
    case 7:
      return number + day()->trips.at(i).description;
    case 8:
      return i < terrain->spawns.size() ? number + terrain->spawns.at(i).name
                                        : "At first stop    " + run()->origin;
    case 9:
      return clock_string(
          static_cast<float>(i) * 900 + std::fmod(settings.time, 900.f), false);
    case 10:
      return i ? "Automatic" : "Manual";
    default:
      return "Enter";
    }
  }
  bool starred(Index row, Index i) const {
    return (row == 1 && i < matching_families) ||
           (row == 2 && group < matching_families);
  }

  static constexpr float list_left = 220, list_width = 400, item_height = 30;
  struct Dropdown {
    Index cursor, first_visible, visible, count;
    float top;
    std::optional<Index> hit(Point3 p) const {
      const auto x = p.x + preview_left - list_left,
                 y = p.z + preview_top - top;
      if (x < 0 || x >= list_width || y < 0 ||
          y >= item_height * static_cast<float>(visible))
        return {};
      return first_visible + static_cast<Index>(y / item_height);
    }
    void move(int offset) {
      cursor = static_cast<Index>(std::clamp(static_cast<int>(cursor) + offset,
                                             0, static_cast<int>(count) - 1));
      if (cursor < first_visible)
        first_visible = cursor;
      if (cursor >= first_visible + visible)
        first_visible = cursor + 1 - visible;
    }
  };
  std::optional<Dropdown> dropdown;
  void open_list() {
    const auto [current, count] = choices(selected);
    if (!count)
      return;
    const Index visible = std::min<Index>(7, count);
    const auto top = first + step * static_cast<float>(selected);
    dropdown = Dropdown{
        current,
        std::min(current > visible / 2 ? current - visible / 2 : 0,
                 count - visible),
        visible, count,
        selected < 6 ? top + step
                     : top - item_height * static_cast<float>(visible) - 3};
    dragging = false;
  }
  void choose(Index i) {
    dropdown.reset();
    const auto current = choices(selected).current;
    if (i != current)
      change(static_cast<int>(i) - static_cast<int>(current));
  }

  void move(int offset) {
    if (dropdown) {
      dropdown->move(offset);
      return;
    }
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
    if (dropdown) {
      dropdown->move(offset);
      return;
    }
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
        action == A::Settings || action == A::MapEditor || action == A::Quit) {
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
    if (dropdown) {
      choose(dropdown->cursor);
      return {};
    }
    if (selected + 1 != row_count) {
      if (page == SetupPage::Service)
        open_list();
      else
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
  if (data->dropdown) {
    auto &list = *data->dropdown;
    list.first_visible = static_cast<Index>(
        std::clamp(static_cast<int>(list.first_visible) + offset, 0,
                   static_cast<int>(list.count - list.visible)));
    list.move(offset);
  } else if (home() && !data->daytime)
    data->start->scroll(offset, data->feedback);
  else
    move(offset);
}
bool Setup::audit_pending() const {
  return home() && data->start->audit_pending();
}
bool Setup::preview_animating() const {
  return !home() && data->page == SetupPage::Service && !data->daytime &&
         data->transition.has_value();
}
bool Setup::preview_pending() const {
  return !home() && data->page == SetupPage::Service &&
         (data->preview_job.valid() || preview_animating());
}
void Setup::scheduled_buses(const Session &sim) {
  if (sim.landscape.origins.empty())
    return;
  data->preview_bus_map =
      platform::utf8(map_folder(sim.content, sim.options.map).filename());
  const auto offset = sim.landscape.origins.front();
  for (const auto &bus : sim.scheduled.buses())
    data->preview_buses.emplace_back(bus.transform.point({}) - offset,
                                     bus.line);
}
void Setup::release_map() { data->dragging = false; }
void Setup::zoom(float amount, float x, float y, int w, int h) {
  auto &d = *data;
  if (home()) {
    d.start->hover(x, y, w, h);
    if (amount != 0)
      wheel(amount > 0 ? -1 : 1);
    return;
  }
  const auto p = d.local(x, y, w, h);
  if (d.dropdown || !d.on_preview(p)) {
    if (amount != 0)
      wheel(amount > 0 ? -1 : 1);
    return;
  }
  if (!d.preview.ready)
    return;
  d.transition.reset();
  const float before = d.preview_span;
  d.preview_span = std::clamp(before * std::pow(.8f, amount),
                              std::min(35.f, d.preview.span), d.preview.span);
  const float delta = before - d.preview_span;
  d.preview_center.x += (p.x / preview_size - .5f) * delta;
  d.preview_center.z -= (p.z / preview_size - .5f) * delta;
  d.constrain_preview();
}
void Setup::hover(float x, float y, int w, int h) {
  auto &d = *data;
  const auto p = d.local(x, y, w, h);
  if (d.dropdown) {
    if (auto hit = d.dropdown->hit(p))
      d.dropdown->cursor = *hit;
    return;
  }
  if (d.dragging) {
    const float scale = d.preview_span / preview_size;
    d.preview_center.x -= (p.x - d.pointer.x) * scale;
    d.preview_center.z += (p.z - d.pointer.z) * scale;
    d.constrain_preview();
  }
  d.pointer = p;
  if (home() && !data->daytime)
    data->start->hover(x, y, w, h);
}
bool Setup::leave_page() {
  if (data->dropdown) {
    data->dropdown.reset();
    return true;
  }
  data->dragging = false;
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
const std::string &Setup::selected_map() const {
  return data->maps.at(home() ? data->start->map() : data->map);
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
  data->settings.controls = options.controls;
}
void Setup::page(int offset) {
  if (data->dropdown) {
    data->dropdown->move(offset * static_cast<int>(data->dropdown->visible));
    return;
  }
  if (data->daytime)
    return;
  if (home()) {
    if (data->start->audit_open()) {
      data->start->change(offset);
      return;
    }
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
  const auto p = data->local(x, y, w, h);
  if (data->dropdown) {
    if (auto hit = data->dropdown->hit(p))
      data->choose(*hit);
    else
      data->dropdown.reset();
    return false;
  }
  if (data->on_preview(p)) {
    data->pointer = p;
    data->transition.reset();
    data->dragging = data->preview.ready;
    return false;
  }
  const float scale = Canvas::factor(w, h);
  const float panel_width = data->panel_width();
  const float local_x =
      (x - static_cast<float>(w) / 2) / scale + panel_width / 2;
  const float local_y =
      (y - static_cast<float>(h) / 2) / scale + height / 2 - first;
  if (local_x < 16 ||
      local_x >
          (data->page == SetupPage::Service ? preview_left - 20 : width - 16))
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
  if (data->page == SetupPage::Service)
    data->open_list();
  else
    change(local_x < 257 ? -1 : 1);
  return false;
}

void Setup::draw(render::Frame &f, Clock::time_point now) const {
  const auto &d = *data;
  if (d.home) {
    d.start->draw(f, d.settings, d.feedback);
    if (d.daytime)
      d.daytime->draw(f);
    return;
  }
  Canvas c(f);
  const float panel_width = d.panel_width();
  const float x = (c.w - panel_width) * .5f, y = (c.h - height) * .5f;
  c.window(x, y, panel_width, height);
  c.text(x + 30, y + 19, 13, "OpenBus    /    Journey setup", theme::accent);
  c.text(x + panel_width - 245, y + 20, 13,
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
  c.text(x + panel_width - 187, y + 52, 15, "Pg Up / Down", theme::muted, 155);
  c.line(x + 29, y + 86, x + panel_width - 29, y + 86, theme::control);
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
  std::array<std::string, row_count> values;
  // Keep stars visible even with fonts that lack the glyph.
  const auto star = [&](float cx, float cy) {
    const Point3 centre{cx * c.scale, 0, cy * c.scale};
    const auto vertex = [&](int i) {
      const float angle = static_cast<float>(i) * .62831853f;
      const float radius = (i % 2 ? 3.8f : 8.5f) * c.scale;
      return centre +
             Point3{std::sin(angle) * radius, 0, -std::cos(angle) * radius};
    };
    for (int i = 0; i < 10; ++i)
      c.out.triangle(centre, vertex(i), vertex(i + 1), theme::warning);
  };
  const auto left_edge = x + Data::list_left;
  const auto draw_option = [&](Index row, Index i, float top, bool highlight) {
    if (d.starred(row, i))
      star(left_edge + 15, top + 15);
    c.text(left_edge + 31, top + 6, 16, d.option(row, i),
           highlight ? theme::accent : theme::text, Data::list_width - 63);
  };
  if (conditions)
    values = d.condition_values();
  else
    d.draw_preview(c, now, x, y);
  const float controls = conditions ? width : preview_left - 12;
  for (Index i = 0; i < row_count; ++i) {
    const auto top = y + first + step * static_cast<float>(i);
    const bool focus = d.selected == i, go = i + 1 == row_count;
    const auto color = focus ? theme::surface : theme::text;
    if (focus || go)
      c.box(x + 17, top, controls - 34, step - 3,
            focus ? theme::accent : theme::control);
    c.text(x + 32, top + 7, 16, conditions ? condition_names[i] : labels[i],
           focus ? theme::surface : (go ? theme::accent : theme::muted), 182);
    if (!conditions && !go) {
      const auto [index, count] = d.choices(i);
      c.box(left_edge, top + 1, Data::list_width, step - 5,
            focus ? theme::active : theme::control, 4);
      if (!count) {
        c.text(left_edge + 14, top + 7, 16, "—", theme::disabled);
        continue;
      }
      draw_option(i, index, top + 1, false);
      const auto right = left_edge + Data::list_width - 18;
      const float dy = focus && d.dropdown ? -2.f : 2.f;
      for (float side : {-5.f, 5.f})
        c.line(right + side, top + 16 - dy, right, top + 16 + dy, theme::accent,
               2);
      continue;
    }
    if (!go && focus) {
      c.text(x + 224, top + 3, 22, "‹", theme::surface);
      c.text(x + controls - 45, top + 3, 22, "›", theme::surface);
    }
    c.text(x + 255, top + 7, 16, conditions ? values[i] : "Enter", color,
           controls - 300);
  }
  const bool vehicle_row = !conditions && (d.selected == 1 || d.selected == 2);
  if (d.dropdown) {
    const auto &list = *d.dropdown;
    const float top = y + list.top;
    const float size = Data::item_height * static_cast<float>(list.visible);
    c.box(left_edge - 2, top - 2, Data::list_width + 4, size + 4, theme::line,
          4);
    c.box(left_edge, top, Data::list_width, size, theme::well);
    for (Index j = 0; j < list.visible; ++j) {
      const Index i = list.first_visible + j;
      const float row = top + static_cast<float>(j) * Data::item_height;
      if (i == list.cursor)
        c.box(left_edge, row, Data::list_width, Data::item_height,
              theme::hover);
      if (i == d.choices(d.selected).current)
        c.box(left_edge, row, 3, Data::item_height, theme::accent);
      draw_option(d.selected, i, row, i == list.cursor);
    }
    if (list.visible < list.count) {
      const auto thumb =
          std::max(12.f, size * static_cast<float>(list.visible) /
                             static_cast<float>(list.count));
      const auto offset = (size - thumb) *
                          static_cast<float>(list.first_visible) /
                          static_cast<float>(list.count - list.visible);
      c.box(left_edge + Data::list_width - 6, top + offset, 4, thumb,
            theme::muted, 2);
    }
    c.text(x + 31, y + 548, 14,
           std::to_string(list.cursor + 1) + " of " +
               std::to_string(list.count),
           theme::accent);
    if (vehicle_row) {
      star(x + 152, y + 556);
      c.text(x + 168, y + 548, 14, "Matching HOF in this vehicle folder",
             theme::text);
    }
    c.text(x + 31, y + 578, 14,
           "Wheel / arrows   Browse      PgUp / PgDn   Page      Enter   "
           "Choose      Esc   Cancel",
           theme::muted, controls - 60);
    return;
  }
  const auto note = conditions ? d.feedback : d.status();
  if (!note.empty())
    c.text(x + 31, y + 548, 14, note, theme::warning, controls - 65);
  else if (conditions)
    c.text(x + 31, y + 548, 14,
           "Changes apply to the new service. Historical changes can replace "
           "available lines.",
           theme::muted, 730);
  else
    c.text(x + 31, y + 548, 14,
           "Choose a trip to set its departure time and nearest available "
           "entry point.",
           theme::muted, controls - 65);
  c.text(x + 31, y + 578, 14,
         "↑ ↓   Select      ← →   Change      Enter   Open / apply      F10   "
         "Close",
         theme::muted, controls - 65);
}
} // namespace openbus::app
