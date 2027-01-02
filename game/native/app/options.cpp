#include "options.hpp"
#include "editor/project.hpp"
#include "platform/platform.hpp"
#include "situation/situation.hpp"
#include "timetable/project.hpp"
#include "tutorial/course.hpp"

#include "data_reader.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numbers>
#include <set>
#include <stdexcept>

namespace openbus::app {
namespace {
template <typename T>
T parse_number(std::string_view name, std::string_view value, T low, T high) {
  T result{};
  auto [end, ec] =
      std::from_chars(value.data(), value.data() + value.size(), result);
  if (ec != std::errc{} || end != value.data() + value.size() ||
      !(result >= low && result <= high))
    throw std::invalid_argument("invalid " + std::string(name) + " value '" +
                                std::string(value) + "'");
  return result;
}
} // namespace
std::chrono::year_month_day parse_date(std::string_view value) {
  using namespace std::chrono;
  if (value.size() != 10 || value[4] != '-' || value[7] != '-')
    throw std::invalid_argument("--date requires YYYY-MM-DD");
  const year_month_day date{
      year{parse_number("year", value.substr(0, 4), 1, 9999)},
      month{parse_number("month", value.substr(5, 2), 1u, 12u)},
      day{parse_number("day", value.substr(8), 1u, 31u)}};
  if (!date.ok())
    throw std::invalid_argument("invalid date '" + std::string(value) + "'");
  return date;
}
namespace {
float parse_clock(std::string_view value) {
  const auto sep = value.find(':');
  if (sep == value.npos)
    throw std::invalid_argument("--time requires HH:MM or HH:MM:SS");
  auto tail = value.substr(sep + 1);
  auto mid = tail.find(':');
  int hour = parse_number("hour", value.substr(0, sep), 0, 23);
  int min = parse_number("minute", tail.substr(0, mid), 0, 59);
  int sec = mid == tail.npos
                ? 0
                : parse_number("second", tail.substr(mid + 1), 0, 59);
  return static_cast<float>(3600 * hour + 60 * min + sec);
}
View parse_view(std::string_view value) {
  if (value == "cab")
    return View::Cab;
  if (value == "exterior")
    return View::Exterior;
  if (value == "passenger")
    return View::Passenger;
  if (value == "map")
    return View::Map;
  if (value == "free")
    return View::Free;
  throw std::invalid_argument("unknown camera '" + std::string(value) + "'");
}
} // namespace

fs::path discover_game() {
  if (const auto path = platform::environment_path("OPENBUS_DIR");
      !path.empty())
    return path;
  auto roots = platform::steam_roots();
  if (!roots.empty()) {
    for (auto &root : std::vector(roots)) {
      std::ifstream file(root / "steamapps/libraryfolders.vdf");
      std::string line;
      while (std::getline(file, line)) {
        const auto tag = line.find("\"path\"");
        if (tag == line.npos)
          continue;
        const auto a = line.find('"', tag + 6);
        if (a == line.npos)
          continue;
        const auto b = line.find('"', a + 1);
        if (b > a + 1 && b != line.npos) {
          auto item = line.substr(a + 1, b - a - 1);
          std::string decoded;
          for (std::size_t i = 0; i < item.size(); ++i) {
            if (item[i] == '\\' && i + 1 < item.size() && item[i + 1] == '\\')
              ++i;
            decoded += item[i];
          }
          roots.emplace_back(platform::path(decoded));
        }
      }
    }
    for (const auto &root : roots) {
      const auto folder = root / "steamapps/common/OMSI 2";
      std::error_code ec;
      if (fs::is_directory(folder / "Vehicles", ec) &&
          fs::is_directory(folder / "maps", ec))
        return folder;
    }
  }
  throw std::runtime_error(
      "no content installation found, set OPENBUS_DIR or use --game-dir DIR");
}

void Options::validate_player_name(std::string_view name) {
  const auto text = from_utf8(name);
  if (name.size() > 48 || name.find_first_not_of(' ') == name.npos ||
      std::ranges::any_of(
          text, [](auto c) { return c < 32 || (c >= 127 && c <= 159); }))
    throw std::invalid_argument(
        "Display name must be 1-48 bytes without control characters.");
}

Options Options::parse(std::span<const std::string_view> args) {
  if (!args.empty() && args.front() == "--benchmark-kowloon") {
    std::vector<std::string_view> scenario{
        "--benchmark-sweep",
        "600",
        "--map",
        "HK West Kowloon",
        "--bus",
        "Vehicles/Dennis_Eniro500/ATE_MKI_voith.bus",
        "--hof",
        "Vehicles/Dennis_Enviro500MMC/HK West Kowloon.hof",
        "--livery",
        "Replay",
        "--schedule",
        "8A.ttl",
        "--tour",
        "1",
        "--trip",
        "14",
        "--spawn",
        "6",
        "--time",
        "13:20",
        "--cars",
        "100",
        "--walkers",
        "100",
        "--buses",
        "50",
        "--passenger-factor",
        "20",
        "--range",
        "500",
        "--camera",
        "cab",
        "--autodrive"};
    scenario.insert(scenario.end(), args.begin() + 1, args.end());
    return parse(scenario);
  }
  Options o;
  bool changes_history = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const auto k = args[i];
    static const std::set<std::string_view> resume_flags{
        "-h",
        "--help",
        "--game-dir",
        "--resume",
        "--save",
        "--save-slot",
        "--load-slot",
        "--trace",
        "--capture",
        "--capture-initial",
        "--render-every-frame",
        "--camera",
        "--look-at",
        "--benchmark",
        "--benchmark-csv",
        "--benchmark-report",
        "--warmup",
        "--benchmark-step",
        "--benchmark-hz",
        "--project",
        "--timetable-project",
        "--save-weather",
        "--max-fps",
        "--max-complexity",
        "--mirror-min-pixels",
        "--mirror-range",
        "--min-object-size",
        "--min-mirror-object-size",
        "--mirror-size",
        "--mirror-interval",
        "--mirror-fps",
        "--dynamic-mirrors",
        "--no-dynamic-mirrors",
        "--stagger-mirrors",
        "--no-stagger-mirrors",
        "--anisotropy",
        "--scenery-lod",
        "--render-scale",
        "--panini",
        "--panini-squeeze",
        "--ui-scale",
        "--map-theme",
        "--speed-units",
        "--camera-transition",
        "--free-camera-speed",
        "--player-driver",
        "--no-player-driver",
        "--supersampling",
        "--no-supersampling",
        "--smaa",
        "--no-smaa",
        "--smaa-threshold",
        "--smaa-steps",
        "--taa",
        "--ao",
        "--ao-radius",
        "--screen-wetness",
        "--reflection-range",
        "--gi",
        "--gi-radius",
        "--auto-exposure",
        "--exposure-speed",
        "--cascades",
        "--no-cascades",
        "--cascade-extent",
        "--hdr",
        "--no-hdr",
        "--exposure",
        "--bloom",
        "--bloom-threshold",
        "--bloom-radius",
        "--surface-wetness",
        "--scattering",
        "--height-fog",
        "--fog-height",
        "--snow-effect",
        "--snow-size",
        "--edge-aa",
        "--no-edge-aa",
        "--fsr1",
        "--no-fsr1",
        "--dlss",
        "--no-dlss",
        "--fsr3",
        "--no-fsr3",
        "--xess",
        "--no-xess",
        "--frame-generation",
        "--no-frame-generation",
        "--dlss-frame-generation",
        "--no-dlss-frame-generation",
        "--motion-vectors",
        "--no-motion-vectors",
        "--log-file",
        "--log-level",
        "--mipmaps",
        "--no-mipmaps",
        "--batch-opaque-scenery",
        "--no-batch-opaque-scenery",
        "--persistent-commands",
        "--no-persistent-commands",
        "--spatial-culling",
        "--no-spatial-culling",
        "--ordered-instances",
        "--no-ordered-instances",
        "--mirror-hierarchy",
        "--no-mirror-hierarchy",
        "--gpu-commands",
        "--no-gpu-commands",
        "--tile-lookahead",
        "--no-tile-lookahead",
        "--terrain-cache",
        "--no-terrain-cache",
        "--traffic-bounds",
        "--no-traffic-bounds",
        "--static-occlusion",
        "--no-static-occlusion",
        "--particle-limit",
        "--sound-doppler",
        "--no-sound-doppler",
        "--traffic-audio",
        "--no-traffic-audio",
        "--scenery-audio",
        "--no-scenery-audio",
        "--ai-script-interval",
        "--scenery-script-interval",
        "--ai-script-near",
        "--scenery-script-near",
        "--shadows",
        "--mirrors",
        "--driver",
        "--driver-card",
        "--logbook",
        "--stop-report",
        "--sheet",
        "--terminal",
        "--controls",
        "--input-setup",
        "--size",
        "--volume",
        "--frames",
        "--headless",
        "--inspect-frame",
        "--hidden",
        "--no-audio",
        "--no-ui",
        "--offline",
        "--driving-aids",
        "--no-driving-aids",
        "--route-markers",
        "--no-route-markers",
        "--baked-minimap",
        "--no-baked-minimap",
        "--vsync",
        "--no-vsync",
        "--no-shadows",
        "--no-mirrors",
        "--fullscreen",
        "--wheel-feedback",
        "--wheel-gain",
        "--wheel-vibration",
        "--hide",
        "--scene-report",
        "--diagnostics",
        "--frame-chart",
        "--coupling",
        "--verbose",
        "--menu",
        "--menu-page",
        "--autodrive",
        "--verify-trip"};
    if (!resume_flags.contains(k))
      changes_history = true;
    o.specified.emplace(k);
    auto next = [&]() {
      if (++i >= args.size())
        throw std::invalid_argument(std::string(k) + " requires a value");
      return args[i];
    };
    auto count = [&](unsigned max = 100000) {
      return parse_number(k, next(), 0u, max);
    };
    auto scalar = [&](float lo = 0, float hi = 1) {
      return parse_number(k, next(), lo, hi);
    };
    if (k == "--help" || k == "-h")
      o.help = true;
    else if (k == "--game-dir")
      o.root = platform::path(next());
    else if (k == "--map")
      o.map = next();
    else if (k == "--multiplayer")
      o.multiplayer = next();
    else if (k == "--online" || k == "--offline")
      o.online = k == "--online";
    else if (k == "--player-name")
      o.player_name = next();
    else if (k == "--map-revision")
      o.map_revision = next();
    else if (k == "--remote-buses" || k == "--no-remote-buses")
      o.remote_buses = k == "--remote-buses";
    else if (k == "--export-map")
      o.export_map = platform::path(next());
    else if (k == "--tutorial")
      o.tutorial = parse_number(k, next(), 1u, 4u);
    else if (k == "--list-tutorials")
      o.list_tutorials = true;
    else if (k == "--list-lessons")
      o.list_lessons = true;
    else if (k == "--language")
      o.language = tutorial::language_code(next());
    else if (k == "--lesson")
      o.lesson = count(1000000);
    else if (k == "--situation")
      o.situation = platform::path(next());
    else if (k == "--weather")
      o.weather_file = next();
    else if (k == "--user-weather")
      o.user_weather = next();
    else if (k == "--save-weather")
      o.export_weather = next();
    else if (k == "--list-clouds")
      o.list_clouds = true;
    else if (k == "--inspect-weather")
      o.inspect_weather = true;
    else if (k == "--project")
      o.project_file = next();
    else if (k == "--timetable-project")
      o.timetable_project = next();
    else if (k == "--list-situation-vehicles")
      o.list_situation_vehicles = true;
    else if (k == "--situation-vehicle")
      o.situation_vehicle = count(65535);
    else if (k == "--list-situations")
      o.list_situations = true;
    else if (k == "--list-drivers")
      o.list_drivers = true;
    else if (k == "--inspect-driver")
      o.inspect_driver = true;
    else if (k == "--hold-for-time")
      o.hold_for_time = true;
    else if (k == "--stop-report")
      o.stop_report = true;
    else if (k == "--list-cards")
      o.cards.list = true;
    else if (k == "--driver-card")
      o.cards.use = next();
    else if (k == "--create-card")
      o.cards.create = next();
    else if (k == "--edit-card")
      o.cards.edit = next();
    else if (k == "--card-name")
      o.cards.name = next();
    else if (k == "--archived") {
      const auto state = next();
      if (state != "yes" && state != "no")
        throw std::invalid_argument("--archived requires yes or no");
      o.cards.archived = state == "yes";
    } else if (k == "--birthday")
      o.cards.birthday = next();
    else if (k == "--gender")
      o.cards.gender = next();
    else if (k == "--portrait")
      o.cards.portrait = next();
    else if (k == "--driver")
      o.driver = next();
    else if (k == "--logbook")
      o.logbook = next();
    else if (k == "--inspect-sky")
      o.inspect_sky = true;
    else if (k == "--list-weather")
      o.list_weather = true;
    else if (k == "--tyre-response")
      o.tyre_response = count(100);
    else if (k == "--suspension-response")
      o.suspension_response = count(100);
    else if (k == "--passenger-balance")
      o.passenger_balance = count(100);
    else if (k == "--junction-grades" || k == "--no-junction-grades")
      o.junction_grades = k == "--junction-grades";
    else if (k == "--auto-clearance" || k == "--no-auto-clearance")
      o.auto_clearance = k == "--auto-clearance";
    else if (k == "--collisions")
      o.collisions = true;
    else if (k == "--strict-scripts")
      o.strict_scripts = true;
    else if (k == "--bus")
      o.bus = next();
    else if (k == "--parent")
      o.parent = next();
    else if (k == "--livery")
      o.livery = next();
    else if (k == "--list-liveries")
      o.list_liveries = true;
    else if (k == "--number")
      o.number = next();
    else if (k == "--list-destinations")
      o.list_destinations = true;
    else if (k == "--list-routes")
      o.list_routes = true;
    else if (k == "--terminal")
      o.terminal = true;
    else if (k == "--controls")
      o.controls = next();
    else if (k == "--check-controls")
      o.check_controls = next();
    else if (k == "--list-inputs")
      o.list_inputs = true;
    else if (k == "--monitor-inputs")
      o.monitor_inputs = true;
    else if (k == "--input-setup")
      o.input_setup = true;
    else if (k == "--wheel-feedback")
      o.wheel_feedback = count(255);
    else if (k == "--wheel-gain")
      o.wheel_gain = scalar();
    else if (k == "--wheel-vibration")
      o.wheel_vibration = scalar();
    else if (k == "--line") {
      o.sign.line = next();
      if (o.sign.line.empty() || o.sign.line.size() > 16 ||
          o.sign.line.find_first_of("\r\n\t") != o.sign.line.npos)
        throw std::invalid_argument("provide a line of 1 to 16 bytes");
    } else if (k == "--destination")
      o.sign.code = parse_number(k, next(), 0, 999999);
    else if (k == "--chrono" || k == "--base-timetable") {
    } // resolved after the date
    else if (k == "--schedule")
      o.schedule = next();
    else if (k == "--hof")
      o.hof = next();
    else if (k == "--tickets")
      o.tickets = next();
    else if (k == "--manual-sales")
      o.manual_sales = true;
    else if (k == "--manual")
      o.manual = true;
    else if (k == "--parking")
      o.parking = scalar();
    else if (k == "--list-saves")
      o.list_saves = true;
    else if (k == "--save-slot")
      o.save_slot = next();
    else if (k == "--load-slot")
      o.load_slot = next();
    else if (k == "--save")
      o.save = next();
    else if (k == "--resume")
      o.resume = next();
    else if (k == "--tour")
      o.selection.tour = count();
    else if (k == "--trip-count")
      o.trip_count = parse_number(k, next(), 1u, 256u);
    else if (k == "--trip") {
      o.selection.trip = count();
      o.explicit_trip = true;
    } else if (k == "--profile")
      o.selection.profile = count();
    else if (k == "--departure")
      o.selection.start_seconds = parse_clock(next());
    else if (k == "--no-map-demand")
      o.map_demand = false;
    else if (k == "--map-demand")
      o.map_demand = true;
    else if (k == "--ticket-mode")
      o.ticket_mode = static_cast<int>(count(2));
    else if (k == "--passenger-factor")
      o.passenger_factor = static_cast<int>(count(500));
    else if (k == "--wear")
      o.wear_lifespan = static_cast<int>(count(4));
    else if (k == "--fuel")
      o.fuel = scalar();
    else if (k == "--list-duties")
      o.list_duties = true;
    else if (k == "--duty-stops")
      o.duty_stops = count(0xffffffffu);
    else if (k == "--take-duty")
      o.take_duty_id = count(0xffffffffu);
    else if (k == "--estimate-load")
      o.estimate_load = true;
    else if (k == "--relief-stop")
      o.relief_stop = count();
    else if (k == "--list-workshops")
      o.list_workshops = true;
    else if (k == "--workshop")
      o.workshop = count(0xffffffffu);
    else if (k == "--spawn")
      o.spawn = count();
    else if (k == "--list-tiles") {
    } // reports the effective terrain in inspect_or_prepare
    else if (k == "--place") {
      auto &place = o.pose.emplace();
      place.tile_x = parse_number(k, next(), -1000000, 1000000);
      place.tile_z = parse_number(k, next(), -1000000, 1000000);
      place.position.x = scalar(0, 100000);
      place.position.z = scalar(0, 100000);
      const auto angle =
          scalar(-360, 360) * (std::numbers::pi_v<float> / 360.f);
      place.rotation = {0, std::sin(angle), 0, std::cos(angle)};
    } else if (k == "--seed")
      o.seed = count(0xffffffffu);
    else if (k == "--cars")
      o.cars = count(500);
    else if (k == "--walkers")
      o.walkers = count(500);
    else if (k == "--buses")
      o.buses = count(100);
    else if (k == "--traffic-interval")
      o.traffic_interval = static_cast<unsigned>(parse_number(k, next(), 1, 2));
    else if (k == "--seamless-traffic" || k == "--no-seamless-traffic")
      o.seamless_traffic = k == "--seamless-traffic";
    else if (k == "--traffic-model") {
      const auto model = next();
      if (model != "vanilla" && model != "adaptive")
        throw std::invalid_argument(
            "--traffic-model expects vanilla or adaptive");
      o.adaptive_traffic = model == "adaptive";
    } else if (k == "--player-script-interval")
      o.player_script_hz = 50 / parse_number(k, next(), 1u, 2u);
    else if (k == "--player-script-hz") {
      o.player_script_hz = parse_number(k, next(), 25u, 60u);
      if (o.player_script_hz != 25 && o.player_script_hz != 50 &&
          o.player_script_hz != 60)
        throw std::invalid_argument("--player-script-hz accepts 25, 50 or 60");
    } else if (k == "--trains")
      o.trains = count(16);
    else if (k == "--date")
      o.date = parse_date(next());
    else if (k == "--season") {
      o.season = next();
      static const std::set<std::string> seasons{"auto",   "summer",  "spring",
                                                 "autumn", "winter",  "snow",
                                                 "dry",    "snowfall"};
      if (!seasons.contains(o.season))
        throw std::invalid_argument("invalid --season '" + o.season + "'");
    } else if (k == "--time") {
      o.time = parse_clock(next());
      o.explicit_time = true;
    } else if (k == "--cloud")
      o.cloud = scalar();
    else if (k == "--rain")
      o.rain = scalar();
    else if (k == "--wind-speed")
      o.wind_speed = scalar(0, 80);
    else if (k == "--wind-from")
      o.wind_from = scalar(0, 360);
    else if (k == "--visibility")
      o.climate.visibility = scalar(5, 100000);
    else if (k == "--lightness")
      o.climate.lightness = scalar(0, 2);
    else if (k == "--pressure")
      o.climate.pressure = scalar(400, 1200);
    else if (k == "--wetness")
      o.climate.wetness = scalar();
    else if (k == "--cloud-height")
      o.climate.cloud_height = scalar(0, 20000);
    else if (k == "--cloud-type")
      o.climate.cloud_type = next();
    else if (k == "--precipitation") {
      const auto type = next();
      if (type == "auto")
        o.climate.precipitation = 0;
      else if (type == "rain")
        o.climate.precipitation = 1;
      else if (type == "snow")
        o.climate.precipitation = 2;
      else
        throw std::invalid_argument(
            "choose --precipitation auto, rain or snow");
    } else if (k == "--snow-cover") {
      const auto mode = next();
      if (mode != "none" && mode != "ground" && mode != "road")
        throw std::invalid_argument("choose --snow-cover none, ground or road");
      o.climate.snow = mode != "none";
      o.climate.snowy_road = mode == "road";
    } else if (k == "--dewpoint")
      o.climate.dewpoint = scalar(-100, 65);
    else if (k == "--temperature")
      o.temperature = scalar(-60, 65);
    else if (k == "--range")
      o.range = scalar(80, 1200);
    else if (k == "--volume")
      o.volume = scalar();
    else if (k == "--max-fps")
      o.max_fps = static_cast<int>(count(500));
    else if (k == "--max-complexity")
      o.max_complexity = parse_number(k, next(), 0, 5);
    else if (k == "--mirror-min-pixels")
      o.mirror_min_pixels = parse_number(k, next(), 0, 8);
    else if (k == "--mirror-range") {
      o.mirror_range = parse_number(k, next(), 0, 1500);
      if (o.mirror_range && o.mirror_range < 50)
        throw std::invalid_argument(
            "--mirror-range expects 0 or 50 to 1500 metres");
    } else if (k == "--min-object-size")
      o.min_object_size = scalar(0, .2f);
    else if (k == "--min-mirror-object-size")
      o.min_mirror_object_size = scalar(0, .2f);
    else if (k == "--mirror-size")
      o.mirror_size = parse_number(k, next(), 64, 1024);
    else if (k == "--mirror-interval")
      o.mirror_interval = parse_number(k, next(), 1, 4);
    else if (k == "--mirror-fps")
      o.mirror_fps = static_cast<int>(count(500));
    else if (k == "--auto-start-bus" || k == "--no-auto-start-bus")
      o.auto_start_bus = k == "--auto-start-bus";
    else if (k == "--auto-indicators" || k == "--no-auto-indicators")
      o.auto_indicators = k == "--auto-indicators";
    else if (k == "--auto-heating" || k == "--no-auto-heating")
      o.auto_heating = k == "--auto-heating";
    else if (k == "--auto-metar" || k == "--no-auto-metar")
      o.auto_metar = k == "--auto-metar";
    else if (k == "--auto-lights" || k == "--no-auto-lights")
      o.auto_lights = k == "--auto-lights";
    else if (k == "--auto-interior-lights" || k == "--no-auto-interior-lights")
      o.auto_interior_lights = k == "--auto-interior-lights";
    else if (k == "--map-theme") {
      const auto theme = key(next());
      if (theme != "light" && theme != "dark" && theme != "oled" &&
          theme != "ui")
        throw std::invalid_argument(
            "map theme must be light, dark, oled or ui");
      o.map_theme = theme == "light"  ? 0
                    : theme == "dark" ? 1
                    : theme == "oled" ? 2
                                      : 3;
    } else if (k == "--speed-units") {
      const auto unit = key(next());
      if (unit != "auto" && unit != "mph" && unit != "km/h" && unit != "kmh")
        throw std::invalid_argument("speed units must be auto, mph or km/h");
      o.speed_units = unit == "auto" ? 0 : unit == "mph" ? 1 : 2;
    } else if (k == "--auto-doors" || k == "--no-auto-doors")
      o.auto_doors = k == "--auto-doors";
    else if (k == "--minimap-3d" || k == "--no-minimap-3d")
      o.minimap_3d = k == "--minimap-3d";
    else if (k == "--minimap-buildings" || k == "--no-minimap-buildings")
      o.minimap_buildings = k == "--minimap-buildings";
    else if (k == "--baked-minimap" || k == "--no-baked-minimap")
      o.baked_minimap = k == "--baked-minimap";
    else if (k == "--dynamic-mirrors" || k == "--no-dynamic-mirrors")
      o.dynamic_mirrors = k == "--dynamic-mirrors";
    else if (k == "--stagger-mirrors" || k == "--no-stagger-mirrors")
      o.stagger_mirrors = k == "--stagger-mirrors";
    else if (k == "--anisotropy")
      o.anisotropy = parse_number(k, next(), 1, 16);
    else if (k == "--scenery-lod")
      o.scenery_lod = parse_number(k, next(), 0, 3);
    else if (k == "--render-scale")
      o.render_scale = parse_number(k, next(), 50, 200);
    else if (k == "--panini")
      o.panini = scalar();
    else if (k == "--panini-squeeze")
      o.panini_squeeze = scalar();
    else if (k == "--ui-scale") {
      const auto value = next();
      o.ui_scale = key(value) == "auto" ? 0 : parse_number(k, value, 50, 150);
    } else if (k == "--player-driver" || k == "--no-player-driver")
      o.player_driver = k == "--player-driver";
    else if (k == "--free-camera-speed")
      o.free_camera_speed = parse_number(k, next(), 1, 50);
    else if (k == "--camera-transition")
      o.camera_transition_ms = parse_number(k, next(), 0, 1000);
    else if (k == "--supersampling" || k == "--no-supersampling")
      o.supersampling = k == "--supersampling";
    else if (k == "--smaa" || k == "--no-smaa")
      o.smaa = k == "--smaa";
    else if (k == "--smaa-threshold")
      o.smaa_threshold = scalar(.05f, .25f);
    else if (k == "--smaa-steps")
      o.smaa_steps = parse_number(k, next(), 4, 32);
    else if (k == "--taa")
      o.taa = scalar(0, .95f);
    else if (k == "--ao")
      o.ao = scalar();
    else if (k == "--ao-radius")
      o.ao_radius = scalar(.25f, 5);
    else if (k == "--screen-wetness")
      o.screen_wetness = scalar();
    else if (k == "--reflection-range")
      o.reflection_range = scalar(4, 40);
    else if (k == "--gi")
      o.gi = scalar();
    else if (k == "--gi-radius")
      o.gi_radius = scalar(.5f, 8);
    else if (k == "--auto-exposure")
      o.auto_exposure = scalar();
    else if (k == "--exposure-speed")
      o.exposure_speed = scalar(.25f, 4);
    else if (k == "--cascades" || k == "--no-cascades")
      o.cascades = k == "--cascades";
    else if (k == "--cascade-extent")
      o.cascade_extent = scalar(8, 48);
    else if (k == "--hdr" || k == "--no-hdr")
      o.hdr = k == "--hdr";
    else if (k == "--exposure")
      o.exposure = scalar(-4, 4);
    else if (k == "--bloom")
      o.bloom = scalar();
    else if (k == "--bloom-threshold")
      o.bloom_threshold = scalar(0, 4);
    else if (k == "--bloom-radius")
      o.bloom_radius = scalar(1, 16);
    else if (k == "--surface-wetness")
      o.wetness = scalar();
    else if (k == "--scattering")
      o.scattering = scalar();
    else if (k == "--height-fog")
      o.height_fog = scalar();
    else if (k == "--fog-height")
      o.fog_height = scalar(5, 100);
    else if (k == "--snow-effect")
      o.snow_effect = scalar();
    else if (k == "--snow-size")
      o.snow_size = scalar(.5f, 2);
    else if (k == "--edge-aa" || k == "--no-edge-aa")
      o.edge_aa = k == "--edge-aa";
    else if (k == "--dlss" || k == "--no-dlss")
      o.temporal_upscaler = k == "--dlss" ? 1 : 0;
    else if (k == "--fsr3" || k == "--no-fsr3")
      o.temporal_upscaler = k == "--fsr3" ? 2 : 0;
    else if (k == "--xess" || k == "--no-xess")
      o.temporal_upscaler = k == "--xess" ? 3 : 0;
    else if (k == "--frame-generation" || k == "--no-frame-generation")
      o.frame_generation = k == "--frame-generation" ? 1 : 0;
    else if (k == "--dlss-frame-generation" ||
             k == "--no-dlss-frame-generation")
      o.frame_generation = k == "--dlss-frame-generation" ? 2 : 0;
    else if (k == "--motion-vectors" || k == "--no-motion-vectors")
      o.motion_vectors = k == "--motion-vectors";
    else if (k == "--fsr1" || k == "--no-fsr1")
      o.fsr1 = k == "--fsr1";
    else if (k == "--mipmaps" || k == "--no-mipmaps")
      o.mipmaps = k == "--mipmaps";
    else if (k == "--batch-opaque-scenery" || k == "--no-batch-opaque-scenery")
      o.batch_opaque_scenery = k == "--batch-opaque-scenery";
    else if (k == "--persistent-commands" || k == "--no-persistent-commands")
      o.persistent_commands = k == "--persistent-commands";
    else if (k == "--spatial-culling" || k == "--no-spatial-culling")
      o.spatial_culling = k == "--spatial-culling";
    else if (k == "--ordered-instances" || k == "--no-ordered-instances")
      o.ordered_instances = k == "--ordered-instances";
    else if (k == "--mirror-hierarchy" || k == "--no-mirror-hierarchy")
      o.mirror_hierarchy = k == "--mirror-hierarchy";
    else if (k == "--gpu-commands" || k == "--no-gpu-commands")
      o.gpu_commands = k == "--gpu-commands";
    else if (k == "--tile-lookahead" || k == "--no-tile-lookahead")
      o.tile_lookahead = k == "--tile-lookahead";
    else if (k == "--terrain-cache" || k == "--no-terrain-cache")
      o.terrain_cache = k == "--terrain-cache";
    else if (k == "--traffic-bounds" || k == "--no-traffic-bounds")
      o.traffic_bounds = k == "--traffic-bounds";
    else if (k == "--static-occlusion" || k == "--no-static-occlusion")
      o.static_occlusion = k == "--static-occlusion";
    else if (k == "--particle-limit")
      o.particle_limit = static_cast<int>(count(2048));
    else if (k == "--sound-doppler" || k == "--no-sound-doppler")
      o.sound_doppler = k == "--sound-doppler";
    else if (k == "--traffic-audio" || k == "--no-traffic-audio")
      o.traffic_audio = k == "--traffic-audio";
    else if (k == "--scenery-audio" || k == "--no-scenery-audio")
      o.scenery_audio = k == "--scenery-audio";
    else if (k == "--ai-script-interval")
      o.ai_script_interval = parse_number(k, next(), 1u, 5u);
    else if (k == "--scenery-script-interval")
      o.scenery_script_interval = parse_number(k, next(), 1u, 5u);
    else if (k == "--ai-script-near")
      o.ai_script_near = scalar(0, 65);
    else if (k == "--scenery-script-near")
      o.scenery_script_near = scalar(0, 360);
    else if (k == "--mirrors")
      o.mirrors = true;
    else if (k == "--shadows")
      o.shadows = true;
    else if (k == "--no-collisions")
      o.collisions = false;
    else if (k == "--preset")
      o.preset = next();
    else if (k == "--settings")
      o.settings_file = next();
    else if (k == "--save-settings")
      o.export_settings = next();
    else if (k == "--list-presets")
      o.list_presets = true;
    else if (k == "--inspect-settings")
      o.inspect_settings = true;
    else if (k == "--camera")
      o.view = parse_view(next());
    else if (k == "--look-at") {
      if (o.reference_view)
        throw std::invalid_argument("choose one reference view");
      auto &camera = o.reference_view.emplace();
      const auto system = next();
      if (system == "bus")
        camera.space = ReferenceView::Space::Bus;
      else if (system == "tile") {
        camera.space = ReferenceView::Space::Tile;
        camera.tile_x = parse_number(k, next(), -1000000, 1000000);
        camera.tile_z = parse_number(k, next(), -1000000, 1000000);
      } else if (system != "world")
        throw std::invalid_argument("--look-at needs bus, world or tile X Z");
      auto vector = [&] {
        return Point3{scalar(-1000000, 1000000), scalar(-1000000, 1000000),
                      scalar(-1000000, 1000000)};
      };
      camera.eye = vector();
      camera.target = vector();
      camera.fov = scalar(5, 130);
      if (length(camera.target - camera.eye) < .001f)
        throw std::invalid_argument(
            "--look-at target must differ from camera position");
      o.view = View::Free;
    } else if (k == "--sheet") {
      const auto sheet = next();
      if (sheet == "pause")
        o.sheet = Sheet::Pause;
      else if (sheet == "actions")
        o.sheet = Sheet::Actions;
      else if (sheet == "labels")
        o.sheet = Sheet::Labels;
      else if (sheet == "timetable")
        o.sheet = Sheet::Timetable;
      else if (sheet == "destination")
        o.sheet = Sheet::Destination;
      else if (sheet == "equipment")
        o.sheet = Sheet::Equipment;
      else if (sheet == "report")
        o.sheet = Sheet::Report;
      else if (sheet == "doors")
        o.sheet = Sheet::Doors;
      else if (sheet == "climate")
        o.sheet = Sheet::Climate;
      else if (sheet == "metar")
        o.sheet = Sheet::Metar;
      else if (sheet == "new-driver")
        o.sheet = Sheet::NewDriver;
      else if (sheet == "weather")
        o.sheet = Sheet::Weather;
      else if (sheet == "settings" || sheet == "settings-general" ||
               sheet == "settings-controls" || sheet == "settings-interface" ||
               sheet == "settings-mirrors" || sheet == "settings-sound" ||
               sheet == "settings-traffic" || sheet == "settings-effects" ||
               sheet == "settings-network" ||
               sheet == "settings-post-effects") {
        o.sheet = Sheet::Settings;
        o.settings_tab =
            sheet == "settings-general"        ? SettingsTab::General
            : sheet == "settings-network"      ? SettingsTab::Network
            : sheet == "settings-controls"     ? SettingsTab::Controls
            : sheet == "settings-interface"    ? SettingsTab::Interface
            : sheet == "settings-mirrors"      ? SettingsTab::Mirrors
            : sheet == "settings-sound"        ? SettingsTab::Sound
            : sheet == "settings-traffic"      ? SettingsTab::Traffic
            : sheet == "settings-effects"      ? SettingsTab::Effects
            : sheet == "settings-post-effects" ? SettingsTab::PostEffects
                                               : SettingsTab::Graphics;
      } else if (sheet == "inspector")
        o.sheet = Sheet::Inspector;
      else if (sheet == "wheels")
        o.sheet = Sheet::Wheels;
      else if (sheet == "duties")
        o.sheet = Sheet::Duties;
      else if (sheet == "drivers")
        o.sheet = Sheet::Drivers;
      else if (sheet == "save")
        o.sheet = Sheet::Save;
      else if (sheet == "load")
        o.sheet = Sheet::Load;
      else if (sheet == "maintenance")
        o.sheet = Sheet::Maintenance;
      else
        throw std::invalid_argument(
            "choose --sheet timetable, destination, report, equipment, doors, "
            "climate, weather, maintenance, settings, settings-general, "
            "settings-controls, settings-interface, settings-mirrors, "
            "settings-sound, settings-traffic, "
            "settings-effects, settings-post-effects, settings-network, save, "
            "load, "
            "drivers, "
            "duties, inspector, wheels, actions, labels or pause");
    } else if (k == "--size") {
      auto size = next();
      const auto x = size.find('x');
      if (x == size.npos)
        throw std::invalid_argument("expected --size WIDTHxHEIGHT");
      o.width = parse_number("width", size.substr(0, x), 480, 7680);
      o.height = parse_number("height", size.substr(x + 1), 270, 4320);
    } else if (k == "--frames") {
      o.frames = parse_number(k, next(), 1, 20000000);
      o.explicit_frames = true;
    } else if (k == "--benchmark-sweep")
      o.benchmark.sweep_seconds = parse_number(k, next(), 5, 3600);
    else if (k == "--benchmark")
      o.benchmark.samples = parse_number(k, next(), 1, 100000);
    else if (k == "--warmup")
      o.benchmark.warmup = parse_number(k, next(), 0, 10000);
    else if (k == "--benchmark-step")
      o.benchmark.steps = parse_number(k, next(), 0, 100);
    else if (k == "--benchmark-hz")
      o.benchmark.display_hz = parse_number(k, next(), 1, 1000);
    else if (k == "--benchmark-csv")
      o.benchmark.csv = platform::path(next());
    else if (k == "--benchmark-report")
      o.benchmark.report = platform::path(next());
    else if (k == "--list-layers")
      o.list_layers = true;
    else if (k == "--hide")
      o.hidden_layers |= render::parse_layers(next());
    else if (k == "--scene-report")
      o.scene_report = platform::path(next());
    else if (k == "--route-audit") {
      o.route_audit = platform::path(next());
      o.headless = true;
    } else if (k == "--capture")
      o.capture = platform::path(next());
    else if (k == "--capture-initial")
      o.capture_initial = true;
    else if (k == "--log-file") {
      o.diagnostic_log = platform::path(next());
      if (o.diagnostic_log.empty())
        throw std::invalid_argument("--log-file requires a nonempty path");
    } else if (k == "--log-level") {
      o.log_level = next();
      if (o.log_level != "DEBUG" && o.log_level != "INFO" &&
          o.log_level != "WARN" && o.log_level != "ERROR")
        throw std::invalid_argument(
            "--log-level expects DEBUG, INFO, WARN or ERROR");
    } else if (k == "--trace")
      o.trace = next();
    else if (k == "--drive")
      o.drive = next();
    else if (k == "--headless")
      o.headless = true;
    else if (k == "--inspect-frame")
      o.inspect_frame = o.headless = true;
    else if (k == "--hidden")
      o.hidden = true;
    else if (k == "--render-every-frame")
      o.render_every_frame = true;
    else if (k == "--demo")
      o.demo = true;
    else if (k == "--mouse-drive")
      o.mouse_drive = true;
    else if (k == "--autodrive")
      o.autodrive = true;
    else if (k == "--verify-trip")
      o.verify_trip = o.autodrive = o.headless = true;
    else if (k == "--vsync" || k == "--no-vsync")
      o.vsync = k == "--vsync";
    else if (k == "--no-audio")
      o.audio = false;
    else if (k == "--no-shadows")
      o.shadows = false;
    else if (k == "--no-mirrors")
      o.mirrors = false;
    else if (k == "--no-ui")
      o.ui = false;
    else if (k == "--driving-aids" || k == "--no-driving-aids")
      o.driving_aids = k == "--driving-aids";
    else if (k == "--hud-editor" || k == "--hud-preview") {
      o.sheet = Sheet::Settings;
      o.settings_tab = SettingsTab::Interface;
      o.hud_editor = true;
      o.hud_preview = k == "--hud-preview";
    } else if (k == "--route-markers" || k == "--no-route-markers")
      o.route_markers = k == "--route-markers";
    else if (k == "--no-standins")
      o.standins = false;
    else if (k == "--no-traffic")
      o.cars = o.walkers = o.buses = o.trains = 0;
    else if (k == "--fullscreen")
      o.fullscreen = true;
    else if (k == "--list")
      o.list = true;
    else if (k == "--list-maps")
      o.list_maps = true;
    else if (k == "--list-buses")
      o.list_buses = true;
    else if (k == "--list-lines")
      o.list_lines = true;
    else if (k == "--match-trip")
      o.match_trip = true;
    else if (k == "--diagnostics")
      o.diagnostics = true;
    else if (k == "--frame-chart")
      o.frame_chart = true;
    else if (k == "--coupling")
      o.coupling = parse_number(k, next(), 1u, 31u);
    else if (k == "--verbose")
      o.verbose = true;
    else if (k == "--menu")
      o.menu = o.start_screen = true;
    else if (k == "--menu-page") {
      auto page = next();
      o.menu = true;
      o.start_screen = page == "start" || page == "daytime";
      if (page == "daytime")
        o.setup_page = SetupPage::Daytime;
      else if (page == "service" || o.start_screen)
        o.setup_page = SetupPage::Service;
      else if (page == "conditions")
        o.setup_page = SetupPage::Conditions;
      else if (page == "situations")
        o.setup_page = SetupPage::Situations;
      else if (page == "tutorials")
        o.setup_page = SetupPage::Tutorials;
      else
        throw std::invalid_argument(
            "choose --menu-page start, daytime, service, conditions, "
            "situations or tutorials");
    } else if (k == "--cold")
      o.cold = true;
    else
      throw std::invalid_argument("unknown option '" + std::string(k) +
                                  "', see --help");
  }
  if (o.help)
    return o;
  if (o.specified.contains("--export-map") &&
      o.export_map.extension() != ".json")
    throw std::invalid_argument("--export-map requires an output .json file");
  if (o.specified.contains("--player-name"))
    validate_player_name(o.player_name);
  if (o.specified.contains("--multiplayer")) {
    const auto &url = o.multiplayer;
    const bool local = url.starts_with("http://127.0.0.1:") ||
                       url.starts_with("http://localhost:");
    const auto host = std::string_view(url).substr(
        local ? 7 : std::min<std::size_t>(8, url.size()));
    if ((!local && !url.starts_with("https://")) || host.empty() ||
        host.front() == ':' ||
        host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTU"
                               "VWXYZ0123456789.-:") != host.npos ||
        host.find(':') != host.rfind(':') || host.ends_with(':'))
      throw std::invalid_argument(
          "--multiplayer expects https://HOST[:PORT] or http://127.0.0.1:PORT");
    if (const auto port = host.find(':'); port != host.npos)
      parse_number("--multiplayer port", host.substr(port + 1), 1u, 65535u);
    if (o.headless || o.frames || o.benchmark.samples ||
        o.benchmark.sweep_seconds || !o.resume.empty() ||
        !o.load_slot.empty() || !o.export_map.empty())
      throw std::invalid_argument(
          "multiplayer requires a fresh interactive desktop journey");
  }
  if ((o.specified.contains("--save-slot") &&
       (o.save_slot.empty() || o.specified.contains("--save"))) ||
      (o.specified.contains("--save") && o.save.empty()))
    throw std::invalid_argument(
        "choose one of --save FILE or --save-slot NAME");
  if ((o.specified.contains("--load-slot") &&
       (o.load_slot.empty() || o.specified.contains("--resume"))) ||
      (o.specified.contains("--resume") && o.resume.empty()))
    throw std::invalid_argument(
        "choose one of --resume FILE or --load-slot NAME");
  const bool resuming = !o.resume.empty() || !o.load_slot.empty();
  if (o.specified.contains("--route-audit")) {
    if (key(platform::utf8(o.route_audit.extension())) != ".json")
      throw std::invalid_argument("--route-audit requires a .json file");
    if (o.benchmark.samples || o.benchmark.sweep_seconds || o.menu ||
        o.sheet != Sheet::None || o.terminal || resuming)
      throw std::invalid_argument(
          "--route-audit requires a fresh headless drive");
    if (o.drive.empty() && !o.demo)
      o.autodrive = true;
  }
  if (o.list_saves && (resuming || !o.save.empty() || !o.save_slot.empty()))
    throw std::invalid_argument("--list-saves is a separate operation");
  if (o.benchmark.sweep_seconds &&
      (o.headless || o.hidden || o.menu || o.explicit_frames ||
       o.benchmark.samples || resuming || o.input_setup ||
       o.sheet != Sheet::None || o.terminal || o.start_screen || !o.autodrive ||
       !o.capture.empty() || !o.scene_report.empty()))
    throw std::invalid_argument(
        "settings sweep requires a visible automatic drive");
  if (o.benchmark.samples) {
    if (o.benchmark.display_hz && o.specified.contains("--benchmark-step"))
      throw std::invalid_argument("choose --benchmark-step or --benchmark-hz");
    if (o.explicit_frames || o.verify_trip || !o.capture.empty() ||
        o.input_setup)
      throw std::invalid_argument("--benchmark is separate from --frames, "
                                  "--verify-trip, --capture and --input-setup");
    if (o.specified.contains("--benchmark-csv") &&
        key(o.benchmark.csv.extension().string()) != ".csv")
      throw std::invalid_argument("--benchmark-csv requires a .csv file");
    if (o.specified.contains("--benchmark-report") &&
        key(o.benchmark.report.extension().string()) != ".svg")
      throw std::invalid_argument("--benchmark-report requires a .svg file");
    o.frames = o.benchmark.samples + o.benchmark.warmup;
    o.explicit_frames = true;
  } else if (o.specified.contains("--warmup") ||
             o.specified.contains("--benchmark-step") ||
             o.specified.contains("--benchmark-hz") ||
             o.specified.contains("--benchmark-csv") ||
             o.specified.contains("--benchmark-report"))
    throw std::invalid_argument("benchmark options require --benchmark N");
  if (o.estimate_load && !o.take_duty_id)
    throw std::invalid_argument("--estimate-load requires --take-duty");
  if (o.relief_stop && !o.take_duty_id)
    throw std::invalid_argument("--relief-stop needs a matching --take-duty");
  if (o.list_duties || o.duty_stops || o.take_duty_id) {
    if (int(o.list_duties) + int(bool(o.duty_stops)) +
            int(bool(o.take_duty_id)) >
        1)
      throw std::invalid_argument(
          "select one of --list-duties, --duty-stops and --take-duty");
    if (o.duty_stops == 0 || o.take_duty_id == 0)
      throw std::invalid_argument("use a positive ID from --list-duties");
    if (o.workshop || o.pose || o.spawn || o.match_trip ||
        !o.situation.empty() || !o.schedule.empty() || o.tutorial ||
        o.selection.start_seconds || o.explicit_trip ||
        o.specified.contains("--tour") || o.specified.contains("--profile") ||
        o.cold || o.sign.code || !o.sign.line.empty())
      throw std::invalid_argument(
          "the duty sets the service, warm start, position, trip and sign");
  }
  if (((o.workshop || o.pose) &&
       (o.match_trip || o.spawn || o.list_workshops)) ||
      (o.pose && o.workshop))
    throw std::invalid_argument(
        "choose one start with --workshop, --place, --spawn or --match-trip");
  if ((o.pose || o.workshop) && o.schedule.empty())
    o.schedule = "none";
  if (o.max_fps && o.max_fps < 5)
    throw std::invalid_argument("--max-fps expects zero or 5 to 500");
  if ((o.mirror_size & (o.mirror_size - 1)) != 0)
    throw std::invalid_argument("--mirror-size expects a power of two");
  if (o.specified.contains("--preset") &&
      (o.preset.empty() || o.specified.contains("--settings")))
    throw std::invalid_argument(
        "choose one settings source, --preset NAME or --settings FILE");
  if (o.specified.contains("--settings") && o.settings_file.empty())
    throw std::invalid_argument("expected a settings file");
  if (o.specified.contains("--save-settings") &&
      key(o.export_settings.extension().string()) != ".omsp")
    throw std::invalid_argument("--save-settings requires a native .omsp file");
  if (o.specified.contains("--cloud-type")) {
    if (o.climate.cloud_type.empty())
      throw std::invalid_argument("expected a cloud type");
    if (o.climate.cloud_type == "none")
      o.climate.cloud_type = "-1";
    if (!o.specified.contains("--cloud"))
      o.cloud = situation::cloud_amount(o.climate.cloud_type);
  }
  if (o.specified.contains("--weather") && o.weather_file.empty())
    throw std::invalid_argument("expected a weather file");
  if (o.specified.contains("--user-weather") &&
      (o.user_weather.empty() || !o.weather_file.empty()))
    throw std::invalid_argument(
        "choose one of --weather FILE and --user-weather FILE");
  if (o.specified.contains("--save-weather") &&
      key(o.export_weather.extension().string()) != ".owt")
    throw std::invalid_argument("--save-weather requires an .owt file");
  if (o.specified.contains("--timetable-project") &&
      key(o.timetable_project.extension().string()) != ".omt")
    throw std::invalid_argument(
        "--timetable-project requires an external .omt manifest");
  if (o.specified.contains("--project") && o.project_file.empty())
    throw std::invalid_argument("expected a project file");
  if (o.tutorial) {
    if (o.specified.contains("--situation"))
      throw std::invalid_argument("a tutorial already selects its situation");
    o.situation = tutorial::scenario(o.tutorial);
    if (!o.situation_vehicle)
      o.situation_vehicle = 0;
    o.reading_lesson = o.ui && !o.menu && !o.terminal && !o.input_setup &&
                       o.sheet == Sheet::None;
  } else if (o.list_lessons || o.lesson)
    throw std::invalid_argument("select --tutorial before choosing a lesson");
  if ((o.situation_vehicle || o.list_situation_vehicles) && o.situation.empty())
    throw std::invalid_argument("select a situation before choosing a vehicle");
  const auto &c = o.cards;
  if ((o.specified.contains("--driver-card") && c.use.empty()) ||
      (o.specified.contains("--create-card") && c.create.empty()) ||
      (o.specified.contains("--edit-card") && c.edit.empty()) ||
      (o.specified.contains("--card-name") && c.name.empty()) ||
      (o.specified.contains("--birthday") && c.birthday.empty()) ||
      (o.specified.contains("--gender") && c.gender.empty()) ||
      (o.specified.contains("--portrait") && c.portrait.empty()))
    throw std::invalid_argument("empty driver card option");
  const bool editing = !c.create.empty() || !c.edit.empty();
  if (int(c.list) + int(!c.create.empty()) + int(!c.edit.empty()) +
          int(!c.use.empty()) + int(!o.driver.empty()) >
      1)
    throw std::invalid_argument("choose one driver or card operation");
  if ((!c.name.empty() || !c.birthday.empty() || !c.gender.empty() ||
       !c.portrait.empty()) &&
      !editing)
    throw std::invalid_argument(
        "card fields require --create-card or --edit-card");
  if ((!c.name.empty() || c.archived) && c.edit.empty())
    throw std::invalid_argument(
        "--card-name and --archived require --edit-card");
  if (!c.edit.empty() && !c.archived && c.name.empty() && c.birthday.empty() &&
      c.gender.empty() && c.portrait.empty())
    throw std::invalid_argument("choose at least one field to edit");
  if ((c.list || editing) &&
      (resuming || o.list_saves || !o.save.empty() || !o.save_slot.empty() ||
       !o.logbook.empty() || o.inspect_driver || o.list_drivers ||
       o.benchmark.samples))
    throw std::invalid_argument(
        "use driver card management separately from a drive or logbook");
  if (o.specified.contains("--driver") && o.driver.empty())
    throw std::invalid_argument("expected a driver name");
  if (o.specified.contains("--logbook") && o.logbook.empty())
    throw std::invalid_argument("expected a logbook path");
  if (o.specified.contains("--chrono") &&
      o.specified.contains("--base-timetable"))
    throw std::invalid_argument("choose one of --chrono and --base-timetable");
  if (o.specified.contains("--chrono") ||
      (!o.situation.empty() && !o.specified.contains("--base-timetable")))
    o.selection.service_date = o.date;
  if (!o.situation.empty() && o.specified.contains("--map"))
    throw std::invalid_argument("a situation already selects its map");
  if (resuming && changes_history)
    throw std::invalid_argument(
        "a saved journey already specifies the simulation and service");
  if (o.specified.contains("--scene-report")) {
    if (key(o.scene_report.extension().string()) != ".json")
      throw std::invalid_argument("--scene-report requires a .json file");
    if (o.benchmark.samples)
      throw std::invalid_argument(
          "capture the scene report outside the benchmark");
    if (o.headless)
      o.inspect_frame = true;
  }
  if (o.hidden_layers.any() && !o.needs_scene())
    throw std::invalid_argument(
        "use --inspect-frame to filter a headless scene");
  if (o.manual_sales && !o.needs_scene())
    throw std::invalid_argument(
        "--manual-sales requires interactive ticket controls");
  if (o.reference_view && o.specified.contains("--camera"))
    throw std::invalid_argument("choose --look-at or --camera");
  if (o.mouse_drive && (o.headless || o.autodrive || o.demo ||
                        !o.drive.empty() || o.view == View::Free))
    throw std::invalid_argument("--mouse-drive requires manual desktop driving "
                                "outside the free camera");
  if (int(o.demo) + int(o.autodrive) + int(!o.drive.empty()) > 1)
    throw std::invalid_argument(
        "choose one of --drive, --demo and --autodrive");
  if (int(o.menu) + int(o.sheet != Sheet::None) + int(o.terminal) +
          int(o.input_setup) >
      1)
    throw std::invalid_argument(
        "choose one of --menu, --sheet, --terminal or --input-setup");
  if (o.input_setup && o.headless)
    throw std::invalid_argument("--input-setup requires the SDL desktop");
  if (!o.wheel_feedback && (o.specified.contains("--wheel-gain") ||
                            o.specified.contains("--wheel-vibration")))
    throw std::invalid_argument(
        "--wheel-gain and --wheel-vibration require --wheel-feedback INDEX");
  if ((o.list_inputs || o.monitor_inputs || !o.check_controls.empty()) &&
      (o.input_setup || resuming || !o.capture.empty()))
    throw std::invalid_argument(
        "input diagnostics are separate from a desktop session");
  if (o.headless && !o.capture.empty())
    throw std::invalid_argument("capture requires graphics, use --hidden");
  if (o.render_every_frame && (!o.hidden || o.headless || o.benchmark.samples))
    throw std::invalid_argument(
        "--render-every-frame requires a non-benchmark --hidden run");
  if (o.capture_initial &&
      (o.capture.empty() || (o.explicit_frames && o.frames != 1)))
    throw std::invalid_argument(
        "--capture-initial requires a single --capture frame");
  if (!o.needs_scene() && (o.menu || o.sheet != Sheet::None || o.terminal))
    throw std::invalid_argument("menus require --inspect-frame or the desktop");
  if (!o.explicit_frames) {
    if (o.headless)
      o.frames =
          o.autodrive ? 360000 : (!resuming ? (o.inspect_frame ? 1 : 600) : 0);
    else if (o.hidden || !o.capture.empty() || !o.scene_report.empty())
      o.frames = 1;
  }
  if (o.benchmark.sweep_seconds || o.benchmark.samples) {
    o.vsync = false;
    o.specified.insert("--vsync");
    o.max_fps = 0;
    o.specified.insert("--max-fps");
  }
  return o;
}

fs::path map_folder(const Content &content, const std::string &map) {
  auto folder = content.find(fs::path("maps") / platform::path(map));
  if (folder.empty())
    folder = content.require(platform::path(map));
  if (fs::is_regular_file(folder))
    folder = folder.parent_path();
  content.require(folder, "global.cfg");
  return folder;
}
fs::path bus_file(const Content &content, const std::string &name) {
  if (auto file = content.find(platform::path(name)); !file.empty())
    return file;
  return content.require(fs::path("Vehicles") / platform::path(name));
}

fs::path local_hof(const Content &content, const fs::path &directory,
                   const fs::path &map_folder) {
  const auto map = key(platform::utf8(map_folder.filename()));
  const auto file = map == "berlin-spandau"
                        ? "Berlin.hof"
                        : platform::utf8(map_folder.filename()) + ".hof";
  if (auto exact = content.find(directory, platform::path(file));
      !exact.empty() && fs::is_regular_file(exact))
    return exact;

  // Accept a separator-insensitive filename only when unambiguous.
  const auto compact = [](std::string name) {
    name = key(name);
    std::erase_if(name,
                  [](char c) { return c == ' ' || c == '_' || c == '-'; });
    return name;
  };
  const auto wanted = compact(map);
  fs::path match;
  for (const auto &entry : fs::directory_iterator(directory)) {
    const auto &candidate = entry.path();
    if (key(platform::utf8(candidate.extension())) != ".hof" ||
        compact(platform::utf8(candidate.stem())) != wanted)
      continue;
    auto path = content.find(candidate);
    if (path.empty() || !fs::is_regular_file(path))
      continue;
    if (!match.empty())
      return {};
    match = path;
  }
  return match;
}

void load_project(const Content &content, Options &o, bool infer_map) {
  if (o.project_file.empty()) {
    o.project.reset();
    return;
  }
  o.project = std::make_shared<editor::Project>(
      editor::Project::load(content, o.project_file));
  if (infer_map)
    o.map = o.project->map_folder().filename().string();
  if (map_folder(content, o.map) != o.project->map_folder())
    throw std::invalid_argument("selected map differs from the edit project");
}

void prepare_timetable(const Content &content, Options &o) {
  if (o.timetable_project.empty())
    return;
  const auto project = timetable::descriptor(content, o.timetable_project);
  if (!o.specified.contains("--map") && o.situation.empty())
    o.map = project.map;
  else if (o.situation.empty() &&
           map_folder(content, o.map) != map_folder(content, project.map))
    throw std::invalid_argument(
        "selected map differs from the timetable project");
  if (!o.specified.contains("--date") && project.date && o.situation.empty())
    o.date = *project.date;
  if (!o.specified.contains("--chrono") &&
      !o.specified.contains("--base-timetable"))
    o.selection.service_date = project.date;
  if (o.selection.service_date)
    o.selection.service_date = o.date;
  if (o.situation.empty() && o.selection.service_date != project.date)
    throw std::invalid_argument(
        "selected date or Chrono mode differs from the timetable project");
  o.timetable_revision = project.revision;
}

Selection select(const Content &content, const Options &o) {
  Selection s;
  s.map = map_folder(content, o.map);
  auto &v = s.vehicle;
  v.bus = bus_file(content, o.bus);
  if (!o.parent.empty())
    v.parent = content.require(o.parent);
  const auto map = key(platform::utf8(s.map.filename()));
  v.number = o.number;
  v.instruments = o.instruments;
  v.script_policy =
      o.strict_scripts ? ScriptPolicy::Strict : ScriptPolicy::Installed;
  v.script_hz = o.player_script_hz;
  v.time = o.time;
  v.date = o.date;
  v.temperature = o.temperature;
  v.auto_start = !o.cold;
  v.manual_transmission = o.manual;
  v.seed = o.seed;
  v.selection = o.selection;
  v.fonts = content.find("Fonts");
  if (o.hof.empty()) {
    v.depot = local_hof(content, v.bus.parent_path(), s.map);
  } else if (o.hof != "none") {
    v.depot = content.find(v.bus.parent_path(), o.hof);
    if (v.depot.empty())
      v.depot = content.require(o.hof);
  }
  if (!o.timetable_project.empty()) {
    v.selection.timetable = timetable::load(
        content, s.map, v.selection.service_date, o.timetable_project);
    if (!o.timetable_revision.empty() &&
        o.timetable_revision != v.selection.timetable->project_id)
      throw std::invalid_argument("timetable project revision has changed");
  }
  if (o.schedule != "none") {
    std::string name = o.schedule;
    if (name.empty() && map == "grundorf")
      name = "76.ttl";
    if (name.empty() && map == "berlin-spandau")
      name = "5 & 5N.ttl";
    if ((v.selection.service_date || !o.timetable_project.empty()) &&
        !name.empty()) {
      auto timetable = v.selection.timetable;
      if (!timetable)
        timetable = std::make_shared<TimetableData>(
            TimetableData::load(s.map, v.selection.service_date));
      if (o.schedule.empty() && map == "berlin-spandau") {
        const auto &lines = timetable->lines;
        if (std::none_of(lines.begin(), lines.end(), [&](const auto &p) {
              return key(p.filename().string()) == key(name);
            }))
          name = "130 & N30.ttl";
      }
      const auto requested = platform::path(name);
      auto path = timetable->file(platform::utf8(requested.filename()));
      if (requested.has_parent_path() &&
          (o.timetable_project.empty()
               ? content.require(requested)
               : fs::weakly_canonical(fs::absolute(requested))) != path)
        throw std::invalid_argument(
            "timetable is not active on the selected date");
      v.schedule = path;
      v.selection.timetable = std::move(timetable);
    } else if (!name.empty()) {
      v.schedule = content.find(s.map / "TTData", platform::path(name));
      if (v.schedule.empty() && !o.schedule.empty())
        v.schedule = content.require(platform::path(name));
    }
  }
  data::Reader data(content.require(s.map, "global.cfg"));
  std::string tag;
  while (data.tag(tag)) {
    if (tag == "[ticketpack]" && o.tickets.empty())
      v.tickets = content.find(data.text());
    if (tag == "[moneysystem]")
      s.money = content.find(data.text());
  }
  if (o.selection.service_date) {
    for (const auto &layer : active_chrono(s.map, *o.selection.service_date)) {
      if (!layer.ticket_pack.empty() && o.tickets.empty())
        v.tickets = content.find(layer.ticket_pack);
      if (!layer.money_system.empty())
        s.money = content.find(layer.money_system);
    }
  }
  if (!o.tickets.empty() && o.tickets != "none")
    v.tickets = content.require(o.tickets);
  return s;
}

std::string display_date(std::chrono::year_month_day date) {
  constexpr std::array months{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  if (!date.ok())
    return date_string(date);
  return std::to_string(unsigned(date.day())) + " " +
         months[unsigned(date.month()) - 1] + " " +
         std::to_string(int(date.year()));
}

std::string date_string(std::chrono::year_month_day date) {
  char buf[20];
  std::snprintf(buf, sizeof buf, "%04d-%02u-%02u", int(date.year()),
                unsigned(date.month()), unsigned(date.day()));
  return buf;
}

std::string service_time(float seconds) {
  // A timetable can extend past midnight. Keep 24:xx and 25:xx on the
  // same service day to distinguish them from a morning departure.
  if (!std::isfinite(seconds) || seconds < 0 || seconds > 999 * 3600.f)
    return "—";
  const int t = static_cast<int>(std::lround(seconds));
  char buf[20];
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", t / 3600, t / 60 % 60,
                t % 60);
  return buf;
}

std::string clock_string(float seconds, bool precise) {
  int time = static_cast<int>(std::fmod(seconds, 86400.0f));
  if (time < 0)
    time += 86400;
  char buf[24]{};
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", time / 3600, time / 60 % 60,
                time % 60);
  return std::string(buf, precise ? 8 : 5);
}

void verify_output(const Content &content, const fs::path &file) {
  if (file.empty())
    return;
  const auto target = fs::weakly_canonical(fs::absolute(file));
  const auto &root = content.root();
  if (platform::within(root, target))
    throw std::runtime_error(
        "output files cannot be placed inside the content tree");
  if (key(target.extension().string()) == ".omt" ||
      std::any_of(target.begin(), target.end(), [](const fs::path &part) {
        return key(part.string()).ends_with(".omt.data");
      }))
    throw std::runtime_error("choose an output outside a timetable project");
  if (fs::is_symlink(file) ||
      (fs::exists(file) &&
       (!fs::is_regular_file(file) || fs::hard_link_count(file) != 1)))
    throw std::runtime_error("choose a regular unlinked output file: " +
                             file.string());
  if (!fs::is_directory(target.parent_path()))
    throw std::runtime_error("output directory does not exist: " +
                             target.parent_path().string());
}

std::string_view help() {
  return R"(OpenBus native host
Usage: omsi-native [options]

Content
  --game-dir DIR             Content root, also OPENBUS_DIR or local Steam libraries
  --map NAME                 Map directory or name (Grundorf)
  --online / --offline       Share fresh interactive drives (default online) or stay offline
  --multiplayer ORIGIN       Override https://minimap.openbus.gg for this launch
  --player-name ALIAS        Public display name (default Driver, 1-48 UTF-8 bytes)
  --remote-buses             Draw nearby online buses in 3D (default)
  --no-remote-buses          Show online buses only on the minimap
  --map-revision NAME        Separate incompatible map versions in multiplayer
  --export-map OUT.json      Write local roads and timetable route vectors and exit
  --project FILE             Apply an external native map project to its installed map
  --timetable-project FILE   Use an external .omt timetable and its map and date
  --list-situation-vehicles  List saved vehicle blocks in a selected situation
  --situation-vehicle N      Use saved vehicle block N (zero-based)
  --list-tutorials           List installed courses, languages and lesson counts
  --tutorial N               Open a tutorial (1 to 4) in its saved situation
  --list-lessons             Print page IDs in the selected tutorial
  --lesson ID                Open the given numeric tutorial page
  --language CODE            Content language, for example ENG, DEU, HUN or POL
  --list-situations          List local saved situations, map and vehicle data
  --situation FILE           Import starting conditions from a local .osn
  --list-drivers             List local read-only .odr driver profiles
  --list-cards               List native driver cards without birthdays
  --create-card NAME         Create a new native driver outside the installation
  --edit-card NAME|ID        Edit a card with --card-name or optional fields
  --card-name NAME           Rename a driver and retain the logbook
  --archived yes|no          Retire or restore a card with --edit-card
  --birthday DATE|none       Card birthday as YYYY-MM-DD (optional)
  --gender M|F|none          Set or clear the optional card marker
  --portrait FILE|none       Import a local card image or clear the portrait
  --driver-card NAME|ID      Drive with a card and a separate native logbook
  --driver NAME              Display name or one .odr filename
  --logbook FILE             Record this duty in an external native driver logbook
  --inspect-driver           Display selected driver and logbook statistics, then exit
  --stop-report              Print completed calls and timing at the end of a drive
  --list-weather             List .owt presets in the Weather directory
  --weather FILE             Choose an installed .owt weather file
  --user-weather FILE        Read an explicitly selected external .owt
  --save-weather FILE        Save an external .owt at exit or during inspection
  --inspect-weather          Report weather and effective visibility, then exit
  --no-map-demand            Ignore the map's time-dependent demand factors
  --ticket-mode N            Ticket sales (0 off, 1 easy, 2 advanced)
  --passenger-factor PCT     Passenger demand in percent (0 to 500)
  --wear N                   Wear lifespan index, 0 to 4, default 3
  --fuel FRACTION            Set initial fuel level, 0 to 1
  --list-tiles               List tile coordinates and widths in metres
  --place TX TZ X Z DEG      Start at a tile-local point and heading, 0 is +Z
  --list-duties              List active public bus trips for --map, --date and --time
  --duty-stops ID            Remaining calls and relief indexes for one duty
  --take-duty ID             Take over that service at the selected civil clock
  --relief-stop N            Use a remaining passenger stop with --take-duty
  --estimate-load            Infer initial passengers from earlier calls on this duty
  --list-workshops           List depot and petrol station object IDs
  --workshop ID              Start at a listed depot or petrol station
  --list-clouds              List local cloud types, texture files and periods
  --cloud-type NAME          Choose a listed cloud type or none
  --cloud-height M           Base of the cloud layer in metres, 0 to 20000
  --wind-speed MPS           Horizontal wind in m/s, 0 to 80
  --wind-from DEG            Meteorological direction, 0 north, 90 east
  --visibility M             Clear-air visibility in metres, 5 to 100000
  --lightness N              Sky and fog light multiplier, 0 to 2
  --pressure HPA             Weather pressure metadata, 400 to 1200
  --wetness N                Road wetness fraction, 0 to 1
  --precipitation TYPE       auto, rain or snow at the selected --rain intensity
  --snow-cover MODE          none, ground or road
  --strict-scripts           Require strict .bus script parsing
  --list                     Print available spawn points and exit
  --list-maps --list-buses   Enumerate local maps or vehicle files
  --list-lines               Timetable summary, add --schedule FILE for trips
  --hold-for-time            Wait for scheduled departures after boarding
  --match-trip               Use the selected trip's clock and closest start
  --spawn N                  Zero-based entry point (0)
  --bus FILE                 .bus relative to root or Vehicles (MAN_SD202/MAN_D92.bus)
  --parent FILE              Main .bus for a trailer configuration
  --list-liveries            List installed paint schemes for the selected bus
  --livery NAME              Select an installed .cti entry
  --number TEXT              Fleet number (3899)
  --list-destinations        List the selected depot's sign codes
  --inspect-sky              Report local light, site, solar and lunar positions and hourly table
  --list-routes              List the selected depot's IBIS route codes and stop counts
  --destination CODE         Set the destination sign using a depot code
  --line TEXT                Set the sign's line, keeping the selected trip
  --chrono                   Apply timetable changes for the selected date
  --base-timetable           Use base data when importing a situation
  --hof FILE                 Depot relative to bus directory or root, or none
  --schedule FILE            Timetable relative to TTData or root, or none
  --tour N --trip N          Zero-based .ttl selection
  --trip-count N             Run 1 to 256 connected trips on the same tour
  --profile N                Zero-based profile for a .ttp file
  --tickets FILE             Ticket pack relative to root, or none
  --manual                   Select a supported manual gearbox and clutch
  --manual-sales             Compatibility flag requiring a fare desk
  --departure HH:MM[:SS]     Override scheduled departure

Presentation
  --camera VIEW              cab, exterior (default), passenger, free, map
  --look-at SPACE X Y Z TX TY TZ FOV
                             Fixed comparison camera, eye and target in metres, vertical degrees
                             SPACE is bus, world, or tile followed by tile X and Z
  --list-saves               Preview the quick save and named journeys
  --save-slot NAME           Write a named journal to the user state directory
  --load-slot NAME           Resume a named journal (quick for the quick save)
  --sheet NAME               Open timetable, destination, report, equipment, doors,
                             climate, weather, metar, new-driver, maintenance, settings (graphics),
                             settings-general, settings-controls, settings-interface,
                             settings-mirrors, settings-sound,
                             settings-traffic, settings-effects, settings-post-effects, settings-network, save,
                             load, drivers, duties, inspector, wheels, actions, labels or pause
  --terminal                 Show the live IBIS or EFAD console and printer
  --list-inputs              Enumerate SDL devices without opening a map
  --monitor-inputs           Print raw axes, buttons and hats for --frames ticks (default 500)
  --controls FILE            Keyboard and raw hardware profile; omsi imports Inputs/keyboard.cfg, none skips profiles
  --check-controls FILE      Print normalized native profile; omsi checks installed keyboard without SDL
  --input-setup              Start in wheel, pedal and button configuration
  --wheel-feedback INDEX     Opt in to the mapped steering wheel at --list-inputs index (0-based)
  --wheel-gain 0..1          Spring and friction gain (0.25), requires --wheel-feedback
  --wheel-vibration 0..1     Script vibration gain (0.15), requires --wheel-feedback
  --menu                     Open the start screen
  --menu-page PAGE           Open start, daytime, service, conditions, situations or tutorials
  --time HH:MM[:SS]          Initial local simulation time (12:00)
  --date YYYY-MM-DD          Local service date (1992-06-01)
  --season NAME              auto, summer, spring, autumn, winter, snow, dry, snowfall
  --dewpoint C               Outside dew point (-100 to 65), capped at ambient
  --temperature C            Ambient Celsius (-60 to 65)
  --cloud N --rain N         Coverage and intensity in [0,1]
  --cars N --walkers N       Traffic targets (100,24), also --no-traffic
  --collisions               Enable manual-driving body contacts with scenery and traffic
  --tyre-response PCT        Load and wet-speed grip response, 0-100 (default 100, Vanilla 0)
  --suspension-response PCT  Spread road input over spring substeps, 0-100 (default 100, Vanilla 0)
  --passenger-balance PCT    Use rider positions for axle loading, 0-100 (default 100, Vanilla 0)
  --junction-grades / --no-junction-grades
                             Fit marked junctions to adjoining roads (default on)
  --auto-clearance / --no-auto-clearance
                             Preview rigid bus front corners in slow AUTO turns (default off)
  --parking N                Fraction of parked vehicle markers used (0.65)
  --buses N                  Scheduled bus target (20, up to 100)
  --traffic-interval N       Road traffic solver interval (1=50 Hz, 2=25 Hz)
  --seamless-traffic / --no-seamless-traffic  Prefer distant, clear car spawns (default on)
  --traffic-model MODE       Civilian cars, vanilla or adaptive (IDM, default)
  --player-script-hz N       Player frame scripts (25, 50 or 60 Hz, default 60)
  --player-script-interval N Legacy player rate (1=50 Hz, 2=25 Hz)
  --trains N                 Scheduled rail target (4, up to 16)
  --size WIDTHxHEIGHT        Window in pixels (1366x768)
  --list-presets             List installed option presets and current settings
  --preset NAME              Import options.cfg ('current') or a listed OOP preset
  --settings FILE            Import .omsp preferences ('saved' uses the local profile; interactive launches load it automatically)
  --save-settings FILE       Export resolved preferences to a native .omsp file
  --inspect-settings         Print effective settings and any import limitations
  --max-fps N                Limit interactive frame rate (0 or 5 to 500)
  --max-complexity N         Maximum scenery detail level (0–4, 5=all)
  --mirror-min-pixels N      Minimum reflected object diameter (0–8 pixels)
  --mirror-range METRES      Limit mirror distance to 50–1500 m (default 500, 0 for full distance)
  --min-object-size R        Minimum object diameter/distance ratio (0 to 0.2)
  --min-mirror-object-size R Minimum reflected object ratio (0 to 0.2)
  --mirror-size N            Maximum mirror resolution in pixels (64, 128, 256, 512 default or 1024)
  --mirror-interval N        Update each mirror every N frames (1-4, default 2)
  --mirror-fps N             Absolute per-mirror FPS cap (0-500, default 60; 0 unlimited)
  --dynamic-mirrors / --no-dynamic-mirrors  Scale to projected glass size (default on)
  --stagger-mirrors / --no-stagger-mirrors  Alternate eligible mirror updates (default on)
  --anisotropy 1..16        Maximum texture anisotropy (default 8)
  --scenery-lod 0..3        Generated scenery LOD quality (default 2, Balanced)
  --render-scale 50..200    World resolution percentage (default 100)
  --panini 0..1             Panini widescreen projection strength (default 0)
  --panini-squeeze 0..1     Vertical framing preservation (default 0.5)
  --supersampling / --no-supersampling  2x supersampling (default off)
  --smaa / --no-smaa          SMAA 1x (default off)
  --smaa-threshold 0.05..0.25 --smaa-steps 4..32
  --taa 0..0.95              Native temporal history weight (default off)
  --ao 0..1 --ao-radius 0.25..5
  --screen-wetness 0..1 --reflection-range 4..40
  --gi 0..1 --gi-radius 0.5..8
  --auto-exposure 0..1 --exposure-speed 0.25..4
  --cascades / --no-cascades  Two cascaded shadow maps (default off)
  --cascade-extent 8..48     Near cascade radius in metres
  --hdr / --no-hdr           Floating-point HDR world with filmic tone mapping (default off)
  --exposure EV              HDR exposure compensation (-4 to 4)
  --bloom 0..1               Highlight diffusion (default 0)
  --bloom-threshold 0..4 --bloom-radius 1..16
  --surface-wetness 0..1     Enhanced weather-driven ground wetness (default 0)
  --scattering 0..1          Atmospheric light scattering (default 0)
  --height-fog 0..1 --fog-height 5..100
  --snow-effect 0..1 --snow-size 0.5..2
  --edge-aa / --no-edge-aa   Spatial edge smoothing (default off)
  --frame-generation / --no-frame-generation
                             AMD FSR 3 frame generation, optional SDK (default off)
  --dlss-frame-generation / --no-dlss-frame-generation
                             NVIDIA DLSS frame generation on compatible hardware
  --xess / --no-xess          Intel XeSS super resolution, optional SDK (default off)
  --fsr3 / --no-fsr3         AMD FSR 3 temporal upscaling, optional SDK (default off)
  --dlss / --no-dlss         NVIDIA DLSS super resolution, optional SDK (default off)
  --motion-vectors / --no-motion-vectors  Visualize temporal pixel motion (default off)
  --fsr1 / --no-fsr1         AMD FSR 1 spatial upscale below 100% (default off)
  --ui-scale auto|50..150    Interface size percentage (default auto)
  --player-driver / --no-player-driver   Show the player driver outside the cab
  --free-camera-speed 1..50   Free camera speed in metres per second (default 9)
  --camera-transition 0..1000 Interior viewpoint transition milliseconds (default 300)
  --mipmaps / --no-mipmaps   Generate and sample texture mipmaps (default on)
  --batch-opaque-scenery / --no-batch-opaque-scenery  Group opaque scenery geometry (default Batched opaque)
  --persistent-commands / --no-persistent-commands  Reuse identical Vulkan argument ranges between frames. (default on)
  --spatial-culling / --no-spatial-culling  Reject groups of static objects outside the main view. (default on)
  --ordered-instances / --no-ordered-instances  Instance adjacent opaque road and scenery parts in source order. (default on)
  --mirror-hierarchy / --no-mirror-hierarchy  Share the map hierarchy across independent mirror views. (default on)
  --gpu-commands / --no-gpu-commands  Generate indexed draws with Vulkan compute on supported hardware. (default on)
  --tile-lookahead / --no-tile-lookahead  Prepare upcoming tiles up to 192 metres ahead. (default on)
  --terrain-cache / --no-terrain-cache  Cache compiled ground vertices on disk for future tile loads. (default on)
  --traffic-bounds / --no-traffic-bounds  Tighten scheduled vehicle searches while retaining exact contact tests. (default on)
  --static-occlusion / --no-static-occlusion  Skip scenery hidden behind opaque faces (default off)
  --particle-limit N         Maximum rendered smoke and spray particles (0 to 2048)
  --no-sound-doppler         Disable moving traffic pitch shifts
  --no-traffic-audio         Mute nearby vehicle engines, brakes and train sounds
  --no-scenery-audio         Disable object sound sources in streamed regions
  --ai-script-interval N     Distant vehicle sound script interval, 1..5 ticks (default 5)
  --scenery-script-interval N Distant scenery sound script interval, 1..5 ticks (default 5)
  --ai-script-near METRES    Vehicle sound scripts run at 50 Hz within this range (default 0/off)
  --scenery-script-near METRES Scenery sound scripts run at 50 Hz within this range (default 0/off)
  --range METRES             Scenery range (80 to 1200, default 1000)
  --volume N                 Master volume in [0,1]
  --auto-start-bus            Start new menu-selected buses with driver light
  --auto-indicators           Cancel turn indicators after steering returns
  --auto-heating              Manage cabin temperature towards 17 C
  --auto-metar                Fetch nearest NOAA weather on new journeys (off)
  --auto-lights               Automatic dipped and full beams (default off)
  --auto-interior-lights      Switch passenger lighting at dusk and dawn
  --map-theme light|dark|oled|ui  Driving and service maps (default light)
  --speed-units auto|mph|km/h  Speed display units (default auto)
  --auto-doors                Serve scheduled stops with automatic doors
  --no-driving-aids          Hide the default driving overlay (toggle with F8)
  --hud-editor               Open the driving overlay editor
  --hud-preview              Preview the full-size overlay in the editor
  --route-markers / --no-route-markers  Show authored directional arrows in the world
  --minimap-3d --minimap-buildings  Perspective driving map and building blocks
  --baked-minimap            Sample cached top-down road tiles (default Vanilla)
  --vsync / --no-vsync      Synchronize presentation with the display (default on)
  --cold --menu --fullscreen --no-audio --no-ui --no-shadows --no-mirrors
  --no-standins              Disable substitute vehicle bodies and scenery

Testing
  --headless                 Simulation only. Default 600 ticks, auto runs to parking
  --compare-frames A.csv B.csv  Compare timing CSVs and verify scene counts
  --coupling N               Inspect joint N (1-based, Shift + F3 cycles)
  --frame-chart              Show live frame intervals and ignition (Shift + F9)
  --benchmark-kowloon        Launch the ten-minute uncapped Kowloon automatic drive (first argument)
  --benchmark-sweep SECONDS   Run one uncapped baseline during a visible automatic drive
  --benchmark N              Measure 1..100000 draws (CPU planner with --headless)
  --warmup N                 Unmeasured draws first (default 8, max 10000)
  --benchmark-step N         Ticks per draw including warmup (0..100, default 1)
  --benchmark-hz N           Interpolate at a simulated display rate (1..1000 Hz)
  --benchmark-csv OUT.csv    Save per-frame times, tick and draw counts
  --benchmark-report OUT.svg Save a standalone timing chart
  --inspect-frame            Validate scene and print draw counts on the CPU
  --list-layers              Show filter names without loading any content
  --hide LAYER[,LAYER...]    Hide geometry or effects before render planning
  --scene-report FILE.json   Write a structured report of the final frame
  --hidden                   Render with a hidden window, 1 tick by default
  --render-every-frame       Draw every hidden frame before the final capture
  --frames N                 Exact 20 ms ticks, exit after N
  --capture OUT.png          Write last render, implies 1 tick unless --frames
  --capture-initial          Capture the loaded scene before advancing simulation
  --log-file FILE            Append diagnostic records outside the installation
                             Interactive desktop launches default to a user-state log
  --log-level LEVEL          DEBUG, INFO, WARN or ERROR (default INFO)
  --trace OUT.csv            Write one row per simulation tick
  --mouse-drive              Enable mouse steering and pedals. Click to engage, right click to stop
  --autodrive                Follow a mapped service with native vehicle controls
  --verify-trip              Run headless automatic service, return 2 if incomplete
  --route-audit OUT.json     Inspect wheel support and guide faults during a headless
                             AUTO, --drive or --demo run. Add --collisions for body checks
  --save FILE                Save the native journey on exit
  --resume FILE              Replay a native save and continue the journey
  --demo                     Deterministic departure, stop and door sequence
  --drive FILE               Replay tick-indexed native commands
  --seed N                   Simulation seed (1)
  --diagnostics              Show rendering and mirror statistics
  --verbose                  Emit content and loading diagnostics
  --help                     Show usage
)";
}
} // namespace openbus::app
