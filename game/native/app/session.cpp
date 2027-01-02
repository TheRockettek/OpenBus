#include "session.hpp"
#include "log.hpp"
#include "user_files.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace openbus::app {
namespace {
using Action = vehicle::Action;
using Gear = vehicle::Gear;
const std::map<std::string, Action> actions{
    {"parking", Action::ToggleParkingBrake},
    {"start", Action::StartEngine},
    {"stop", Action::StopEngine},
    {"front", Action::ToggleDoorFront},
    {"rear", Action::ToggleDoorRear},
    {"request", Action::DoorRequest},
    {"horn", Action::HornOn},
    {"horn-off", Action::HornOff},
    {"headlights", Action::ToggleHeadlights},
    {"high", Action::ToggleHighBeam},
    {"left", Action::IndicatorLeft},
    {"right", Action::IndicatorRight},
    {"off", Action::IndicatorsOff},
    {"hazards", Action::ToggleHazards},
    {"wiper", Action::WiperNext},
    {"cab-light", Action::ToggleCabLight},
    {"lights", Action::ToggleInteriorLights},
    {"next", Action::NextStop},
    {"previous", Action::PreviousStop}};

const std::vector<Command> demo{
    {0, "drive", {}},       {0, "parking", {}},       {0, "brake", "0.7"},
    {35, "brake", "0"},     {48, "throttle", "0.75"}, {58, "left", {}},
    {138, "off", {}},       {205, "horn", {}},        {217, "horn-off", {}},
    {285, "throttle", "0"}, {290, "brake", "0.87"},   {440, "parking", {}},
    {445, "neutral", {}},   {452, "front", {}},       {570, "front", {}},
    {590, "brake", "0"}};

int gear_position(std::string_view text) {
  int gear = 0;
  const auto end = text.data() + text.size();
  auto [after, error] = std::from_chars(text.data(), end, gear);
  if (error != std::errc{} || after != end || gear < -1 || gear > 6)
    throw std::invalid_argument("manual gear must be an integer from -1 to 6");
  return gear;
}

float axis(const Command &c) {
  float v = numeric(c.parameter);
  if (!(v >= (c.name == "steer" ? -1 : 0) && v <= 1))
    throw std::runtime_error("drive axis out of range");
  return v;
}

std::string clean(std::string s) {
  std::replace(s.begin(), s.end(), '\n', ' ');
  std::replace(s.begin(), s.end(), '\r', ' ');
  return s;
}
} // namespace

std::vector<Command> read_commands(const fs::path &path) {
  std::ifstream file(path);
  if (!file)
    throw std::runtime_error("cannot open drive file " + path.string());
  std::vector<Command> out;
  std::string line;
  unsigned row = 0;
  while (std::getline(file, line)) {
    ++row;
    std::istringstream tokens(line.substr(0, line.find('#')));
    tokens >> std::ws;
    if (tokens.eof())
      continue;
    auto fail = [&] {
      throw std::runtime_error(path.string() + ":" + std::to_string(row) +
                               ": invalid replay command");
    };
    Command cmd{};
    if (!(tokens >> cmd.frame >> cmd.name) || cmd.frame < 0 ||
        (!out.empty() && cmd.frame < out.back().frame) || out.size() >= 1000000)
      fail();
    const auto &k = cmd.name;
    if (k == "throttle" || k == "brake" || k == "steer" || k == "clutch" ||
        k == "trigger") {
      if (!(tokens >> cmd.parameter))
        fail();
      if (k != "trigger") {
        try {
          axis(cmd);
        } catch (const std::exception &) {
          fail();
        }
      }
    } else if (k == "shift") {
      if (!(tokens >> cmd.parameter))
        fail();
      try {
        gear_position(cmd.parameter);
      } catch (const std::exception &) {
        fail();
      }
    } else if (!actions.contains(k) && k != "drive" && k != "neutral" &&
               k != "reverse")
      fail();
    std::string leftover;
    if (tokens >> leftover)
      fail();
    out.push_back(std::move(cmd));
  }
  if (file.bad())
    throw std::runtime_error("error reading " + path.string());
  return out;
}

std::string_view gear_name(Gear g) {
  if (g == Gear::Drive)
    return "D";
  if (g == Gear::Reverse)
    return "R";
  return "N";
}
std::string_view view_name(View v) {
  switch (v) {
  case View::Cab:
    return "Driver";
  case View::Exterior:
    return "Exterior";
  case View::Passenger:
    return "Passenger";
  case View::Map:
    return "Map";
  case View::Free:
    return "Free camera";
  }
  return {};
}

Session::Session(Options o, Progress progress)
    : options(std::move(o)),
      content(options.root.empty() ? discover_game() : options.root),
      selection(select(content, options)),
      sky(render::Sky::load(content, selection.map)),
      library(content, options.scenery_lod != 0),
      landscape(content, selection, options, library) {
  validate_duty(content, options, selection, landscape);
  std::set<fs::path> outputs;
  const auto controls = options.controls.empty() ||
                                options.controls == "none" ||
                                options.controls == "omsi"
                            ? default_config_file("controls.conf")
                            : options.controls;
  for (const auto &file : {options.capture, options.trace, options.scene_report,
                           options.route_audit, options.save, options.logbook,
                           options.export_weather, options.export_settings,
                           options.benchmark.csv, options.benchmark.report}) {
    if (file.empty())
      continue;
    verify_output(content, file);
    const auto canonical = fs::weakly_canonical(fs::absolute(file));
    if (key(canonical.extension().string()) == ".omd")
      throw std::runtime_error("choose an output other than a driver card");
    if (!outputs.insert(canonical).second)
      throw std::runtime_error("each output needs a different file");
    if (!controls.empty() &&
        canonical == fs::weakly_canonical(fs::absolute(controls)))
      throw std::runtime_error("the input profile is also an output");
    if (!options.settings_file.empty() && file != options.export_settings &&
        canonical == fs::weakly_canonical(fs::absolute(options.settings_file)))
      throw std::runtime_error("native settings file is also an output");
    if (!options.project_file.empty() &&
        canonical == fs::weakly_canonical(fs::absolute(options.project_file)))
      throw std::runtime_error("the edit project is also an output");
    if (!options.user_weather.empty() && file != options.export_weather &&
        canonical == fs::weakly_canonical(fs::absolute(options.user_weather)))
      throw std::runtime_error("weather input is also an output");
    if (!options.drive.empty() &&
        canonical == fs::weakly_canonical(fs::absolute(options.drive)))
      throw std::runtime_error("the drive file is also an output");
    if (!options.resume.empty() && file != options.save &&
        canonical == fs::weakly_canonical(fs::absolute(options.resume)))
      throw std::runtime_error(
          "the resume file is also a trace, capture or logbook");
  }
  if (!options.drive.empty())
    commands = read_commands(options.drive);
  if (options.demo)
    commands = demo;
  const auto start = landscape.spawn(landscape.start);
  stream_center = start.position;
  if (progress)
    progress("Loading nearby map tiles", .08f);
  landscape.stream(stream_center,
                   progress
                       ? Progress([&](std::string_view phase, float fraction) {
                           progress(phase, .08f + .52f * fraction);
                         })
                       : Progress{});
  if (!landscape.tile_at(stream_center))
    throw std::runtime_error("no terrain at selected entry point");
  if (progress)
    progress("Preparing player vehicle", .62f);
  auto &config = selection.vehicle;
  {
    vehicle_model = library.model(config.bus);
    config.script_textures = vehicle_model->info().script_textures;
    if (!options.livery.empty()) {
      for (const auto &skin : vehicle_model->liveries())
        if (key(skin.name) == key(options.livery)) {
          livery = &skin;
          break;
        }
      if (!livery)
        throw std::invalid_argument("unknown livery, see --list-liveries");
    }
    config.glyph = [this](std::string_view font,
                          char16_t ch) -> std::optional<vehicle::ScriptGlyph> {
      auto g = library.glyph(font, ch);
      if (!g)
        return {};
      return vehicle::ScriptGlyph{g->atlas, g->x,      g->y,
                                  g->width, g->height, g->advance};
    };
    config.texture_source =
        [this](std::string_view name) -> std::shared_ptr<const Image> {
      auto file = library.texture(selection.vehicle.bus, name);
      if (file.empty())
        return {};
      return library.image(file);
    };
  }
  config.sun_altitude = [this](std::chrono::year_month_day date,
                               float seconds) {
    return sky.altitude(date, seconds);
  };
  for (const auto &warning : sky.warnings)
    landscape.warn(warning);
  config.position = start.position;
  config.heading = start.heading;
  config.on_depot = [this](const Mat4 &body, Point3 size, Point3 centre) {
    return landscape.on_depot(body, size, centre);
  };
  config.repair_time_min = landscape.repair_time_min;
  config.wear_lifespan = options.wear_lifespan;
  config.tyre_response = options.tyre_response;
  config.suspension_response = options.suspension_response;
  config.passenger_balance = options.passenger_balance;
  config.surface = [this](float x, float z) { return landscape.sample(x, z); };
  if (options.collisions) {
    config.collision_query =
        [this](const Mat4 &before, const Mat4 &after, Point3 size,
               Point3 center, bool,
               float dt) -> std::optional<vehicle::Contact> {
      auto hit = landscape.collision.sweep(before, after, size, center,
                                           &landscape.traffic, dt);
      if (!hit)
        return {};
      return vehicle::Contact{hit->fraction, hit->normal, hit->point,
                              hit->velocity, hit->id};
    };
  }
  if (options.duty)
    config.service_day = options.duty->service_day;
  config.prepared_schedule =
      route.join(content, config.schedule, config.selection, options.trip_count,
                 options.date);
  for (const auto &leg : route.services)
    config.service_boundaries.push_back(leg.last);
  bus = std::make_unique<vehicle::Bus>(config);
  if (options.duty && options.duty->speed > 0) {
    std::string reason;
    if (!bus->rolling_start(options.duty->speed, &reason))
      throw std::runtime_error(
          (reason.empty() ? "Vehicle cannot join at this speed" : reason) +
          ". Choose a stationary relief stop or another bus.");
  }
  if (options.coupling > bus->trailers().size())
    throw std::invalid_argument(
        "no joint " + std::to_string(options.coupling) + " on a bus with " +
        std::to_string(bus->trailers().size()) + " articulated joints");
  if (options.fuel && !bus->set_fuel_fraction(*options.fuel))
    throw std::runtime_error(
        "this vehicle cannot set the requested fuel level");
  if (!state().manual &&
      std::any_of(commands.begin(), commands.end(),
                  [](const auto &c) { return c.name == "shift"; }))
    throw std::invalid_argument(
        "shift requires a manual gearbox, check --bus and --manual");
  const auto &initial = options.sign;
  if (initial.code || !initial.line.empty()) {
    const auto &terms = bus->host().depot;
    auto target = initial.code.value_or(0);
    if (!initial.code && terms) {
      for (const auto &t : terms->termini)
        if (to_utf8(t.name) == state().destination) {
          target = t.code;
          break;
        }
    }
    if (!sign(initial.line.empty() ? state().line : initial.line, target,
              options.instruments.ibis_target_only == target)) {
      if (options.specified.contains("--destination") ||
          options.specified.contains("--line") ||
          (initial.matrix.empty() && initial.first.empty() &&
           initial.second.empty()))
        throw std::invalid_argument(
            "sign unavailable, check --hof and --list-destinations");
      landscape.warn("Destination code missing, using the saved display text");
    }
    status_seconds = 0;
  }
  // Seed the visible matrix before an installed script starts its own update
  // cycle.
  auto set_text = [&](const char *name, const std::string &text) {
    if (!text.empty())
      bus->machine().string_vars[name] = from_utf8(text);
  };
  set_text("matrix_nr", initial.matrix_number);
  set_text("matrix_terminus", initial.matrix);
  set_text("matrix_terminus_l1", initial.first);
  set_text("matrix_terminus_l2", initial.second);
  if (!options.plate.empty()) {
    bus->machine().string_vars["ident"] = from_utf8(options.plate);
    bus->machine().string_vars["kennzeichen"] = from_utf8(options.plate);
  }
  if (livery) {
    for (const auto &[name, value] : livery->variables)
      bus->machine().locals[name] = value;
    bus->machine().string_vars[key(livery->group)] = from_utf8(livery->name);
  }
  if (progress)
    progress("Preparing road traffic and scheduled services", .76f);
  landscape.traffic.set_update_interval(options.traffic_interval);
  landscape.traffic.set_model(options.adaptive_traffic
                                  ? world::TrafficModel::Adaptive
                                  : world::TrafficModel::Vanilla);
  landscape.traffic.set_seamless_spawning(options.seamless_traffic);
  step_traffic(landscape.traffic, 0, *bus);
  landscape.traffic.spawn(options.cars, options.walkers, state().position,
                          options.range);
  scheduled.start(content, selection, options, landscape, *bus, options.buses);
  peak_services = scheduled.buses().size();
  for (const auto &warning : scheduled.warnings())
    landscape.warn("Scheduled traffic: " + warning);
  if (!config.tickets.empty() && !selection.money.empty()) {
    try {
      desk = std::make_unique<ticketing::Desk>(content, selection.money,
                                               config.tickets, options.seed);
      desk->mode(static_cast<ticketing::Mode>(options.ticket_mode));
      desk->automatic(options.autodrive);
    } catch (const std::exception &ex) {
      landscape.warn(std::string("Ticketing: ") + ex.what());
    }
  }
  if (options.manual_sales && !desk)
    throw std::runtime_error(
        "manual sales require a ticket pack and money system");
  bus->set_event_sink([this](auto kind, auto name) {
    if (desk)
      desk->event(kind, name);
    if (audio)
      audio(kind, name);
  });
  try {
    clouds = cloud_types(content);
  } catch (const std::exception &e) {
    landscape.warn(std::string("Cloud catalogue unavailable: ") + e.what());
  }
  weather(options.cloud, options.rain, options.temperature);
  if (options.autodrive && sky.altitude(state().date, state().time) < 5 &&
      !state().headlights)
    bus->command(Action::ToggleHeadlights);
  if (progress)
    progress("Preparing route and passengers", .88f);
  route.passenger_factor = options.passenger_factor;
  if (options.map_demand)
    route.density = passengers::Density::load(content, selection.map);
  route.start(landscape, *bus, config.schedule);
  if (options.stop && *options.stop < route.stands.size()) {
    route.seek(*bus, *options.stop);
  }
  try {
    cabin = std::make_unique<passengers::Cabin>(content, config.bus);
    if (cabin->capacity()) {
      route.capacity = cabin->capacity();
      cabin->set_ground([this](float x, float z) -> std::optional<float> {
        if (const auto ground = landscape.sample(x, z))
          return ground->elevation;
        return {};
      });
    } else
      cabin.reset();
  } catch (const std::exception &ex) {
    landscape.warn(std::string("Cabin layout unavailable: ") + ex.what());
  }
  if (options.estimate_load) {
    if (!options.duty)
      throw std::invalid_argument(
          "initial passenger estimate requires a scheduled duty");
    initial_load = passengers::estimate_load(
        selection.prior_calls, route.seed, route.capacity,
        route.passenger_factor, route.density);
    if (options.expected_load && *options.expected_load != initial_load)
      throw std::runtime_error(
          "estimated load changed, check map and vehicle capacity");
    route.onboard = initial_load;
    if (cabin)
      cabin->restore(initial_load, *bus, route.seed);
    else
      bus->set_passengers(initial_load);
  }
  if (progress)
    progress("Finalizing simulation", .98f);
  report.start(*this);
  log::write(
      log::Level::Info, "session",
      "Map " + landscape.map.friendly_name + " | " + bus->spec().model + " | " +
          (options.adaptive_traffic ? "Adaptive traffic" : "Vanilla traffic") +
          (options.seamless_traffic ? ", seamless spawning" : ""));
  if (options.project)
    std::cout << "map_project=1\n";
  std::cout << "Map " << landscape.map.friendly_name << " | "
            << landscape.map.spawns[landscape.start].name << " | "
            << bus->spec().model << " | " << state().line << " "
            << state().destination << '\n';
  for (const auto &note : bus->program().notes)
    log::write(log::Level::Warn, "script", clean(note));
  if (options.verbose) {
    const auto &player = state();
    std::cout << "Spawn " << player.position.x << " " << player.position.y
              << " " << player.position.z << " heading=" << player.heading
              << " origin tile=" << landscape.map.spawns[landscape.start].tile
              << '\n';
    for (std::size_t i = 0; i < route.stands.size(); ++i) {
      const auto &stand = route.stands[i];
      std::cout << "Stand " << i << " " << stand.stop.name
                << " id=" << stand.stop.id << " position=" << stand.position.x
                << "," << stand.position.z << " heading=" << stand.stop.heading
                << " paths=" << route.legs[i].size()
                << " points=" << route.lines[i].size() << '\n';
    }
  }
}

void Session::start_trace() {
  if (!options.trace.empty()) {
    trace.exceptions(std::ios::failbit | std::ios::badbit);
    trace.open(options.trace);
    trace << "tick,time_s,x_m,y_m,z_m,heading_rad,speed_kmh,distance_m,rpm,"
             "gear,parking,steer,throttle,brake,"
             "front,rear,stop_index,onboard,missing_surface,manual_gear,"
             "transmission_gear,clutch,service_index,layover_s,"
             "lane_match,route_lane,lane_offset_m,speed_limit_kmh,speeding,"
             "overspeed_events,overspeed_s,peak_excess_kmh,"
             "signal_object,signal_index,signal_aspect,signal_distance_m,"
             "signals_passed,red_entries,"
             "contact,impact_speed_mps,sun_altitude_deg,local_time_s,delay_s,"
             "automatic,completed_calls,passed_points,"
             "hard_braking,hard_turns,moving_open,outside_c,outside_rh,outside_"
             "water_g_m3,cabin_c,cabin_rh,cabin_water_g_m3,"
             "screen_precipitation,wiper_mode,wiper_position,heater_on,fan_"
             "setting,temp_setting,stop_brake_active,"
             "door_1,door_2,door_3,door_4,door_5,platform_riders,cabin_riders";
    for (std::size_t i = 1; i <= bus->trailers().size(); ++i)
      for (auto field :
           {"valid", "yaw_rad", "pitch_rad", "rate_rad_s", "speed_m_s",
            "axle_n", "torque_nm", "world_x_n", "world_y_n", "world_z_n",
            "parent_x_n", "parent_y_n", "parent_z_n"})
        trace << ",joint" << i << "_" << field;
    trace << '\n' << std::fixed << std::setprecision(5);
  }
}

void Session::remember(std::string name, std::string parameter) {
  if (!recording)
    return;
  if (history.size() >= 1000000) {
    overflow = true;
    return;
  }
  history.push_back({frame, std::move(name), std::move(parameter)});
}

bool Session::gear(Gear value) {
  remember(value == Gear::Drive
               ? "drive"
               : (value == Gear::Reverse ? "reverse" : "neutral"));
  return bus->set_gear(value);
}

bool Session::shift(int position) {
  if (position < -1 || position > 6 || !state().manual)
    return false;
  remember("shift", std::to_string(position));
  return bus->shift(position);
}

bool Session::sign(std::string line, int code, bool target_only) {
  if (line.size() > 64 || line.find_first_of("\r\n\t") != line.npos ||
      !bus->set_sign(line, code, target_only))
    return false;
  remember("sign", std::to_string(code) + " " + line);
  message(state().line + "   " + state().destination);
  return true;
}

bool Session::trigger(std::string name) {
  remember("trigger", name);
  return send_trigger(name);
}
bool Session::drag(std::string_view name, float dx, float dy) {
  const auto event = key(name) + "_drag";
  if (!bus->program().blocks.contains("trigger:" + event))
    return false;
  if (recording) {
    std::ostringstream args;
    args << std::setprecision(9) << dx << ' ' << dy << ' ' << name;
    remember("drag", args.str());
  }
  return send_drag(event, dx, dy);
}

bool Session::send_drag(std::string_view event, float dx, float dy) {
  auto &system = bus->machine().system;
  // Movement is relative to this event, never the next script frame.
  struct Motion {
    Numbers &vars;
    std::string name;
    bool present;
    float value;
    ~Motion() {
      if (present)
        vars[name] = value;
      else
        vars.erase(name);
    }
  };
  Motion x{system, "mouse_x", system.contains("mouse_x"), system["mouse_x"]};
  Motion y{system, "mouse_y", system.contains("mouse_y"), system["mouse_y"]};
  system["mouse_x"] = dx;
  system["mouse_y"] = dy;
  return bus->trigger(event);
}

bool Session::send_trigger(std::string_view name) {
  auto action = key(name);
  if (action.starts_with("trigger:"))
    action.erase(0, 8);
  if (action != "vehicle_repair")
    return bus->trigger(name);
  // Quote before resetting the malfunction script. The skipped minutes
  // belong to this command and must not be recorded a second time.
  const auto work = bus->maintenance();
  const auto advance =
      double(state().time) + double(work.repair_minutes) * 60.0;
  using namespace std::chrono;
  const auto days_skipped = days(static_cast<int>(advance / 86400.));
  const auto target = year_month_day{sys_days{state().date} + days_skipped};
  if (!target.ok() || int(target.year()) > 9999 || !bus->trigger(name))
    return false;
  if (work.repair_minutes > 0) {
    const auto seconds = static_cast<float>(std::fmod(advance, 86400.));
    set_calendar(target, std::min(seconds, 86399.9921875f));
  }
  return true;
}

bool Session::fare(FareAction action, std::size_t index) {
  if (!desk) {
    message("No fare desk available");
    return false;
  }
  switch (action) {
  case FareAction::Automatic:
    remember("fare-auto", std::to_string(index));
    desk->automatic(index != 0);
    message(desk->automatic() ? "Automatic ticket sales"
                              : "Manual ticket sales");
    return true;
  case FareAction::Issue:
    remember("fare-issue", std::to_string(index));
    return desk->issue(*bus, index);
  case FareAction::Coin:
    remember("fare-coin", std::to_string(index));
    return desk->coin(*bus, index);
  case FareAction::Complete:
    remember("fare-complete");
    return desk->complete(*bus);
  }
  return false;
}

void Session::reset(std::size_t id) {
  remember("reset", std::to_string(id));
  const auto target = landscape.spawn(id);
  landscape.stream(target.position);
  if (!landscape.tile_at(target.position)) {
    landscape.stream(state().position);
    message("No terrain at this entry point");
    return;
  }
  stream_center = target.position;
  landscape.start = id;
  bus->teleport(target.position, target.heading);
  beam_clear_since = -1;
  for (auto &poses : previous_poses)
    poses.clear();
  if (!state().parking_brake)
    bus->command(Action::ToggleParkingBrake);
  bus->set_gear(Gear::Neutral);
  landscape.traffic.set_update_interval(options.traffic_interval);
  landscape.traffic.set_seamless_spawning(options.seamless_traffic);
  step_traffic(landscape.traffic, 0, *bus);
  scheduled.step(0, landscape, *bus);
  report.reset(*this);
  if (desk)
    desk->reset();
  route.start(landscape, *bus, selection.vehicle.schedule);
  auto_signal = signal_hold = 0;
  assist_indicator = 0;
  assist_turned = false;
  assist_doors = DoorAssist::Idle;
  assist_parking = false;
  assist_door_retry = assist_front = assist_rear = 0;
  if (cabin) {
    cabin->reset(0);
    route.capacity = cabin->capacity();
  }
  message(landscape.map.spawns[id].name);
  ++resets;
}

bool Session::snow() const { return Atmosphere::current(options).snow(); }
void Session::weather(float cloud, float rain, float temperature) {
  options.cloud = std::clamp(cloud, 0.f, 1.f);
  options.rain = std::clamp(rain, 0.f, 1.f);
  options.temperature = std::clamp(temperature, -60.f, 65.f);
  if (recording) {
    std::ostringstream values;
    values << std::setprecision(9) << options.cloud << ' ' << options.rain
           << ' ' << options.temperature;
    remember("weather", values.str());
  }
  apply_conditions();
}
void Session::conditions(const Atmosphere &next) {
  next.apply(options);
  if (recording)
    remember("atmosphere", next.encode());
  apply_conditions();
}
void Session::apply_conditions() {
  const auto &climate = options.climate;
  const bool covered = climate.snowy_road || (options.rain > .01f && snow());
  const bool wet = options.rain > .01f || climate.wetness > .01f;
  bus->set_weather(options.temperature, options.rain,
                   covered ? 2 : (wet ? 1 : 0));
  bus->machine().system["weather_snow_cover"] = climate.snow ? 1.f : 0.f;
  bus->machine().locals["preciptype"] =
      options.rain > 0 ? (snow() ? 2.f : 1.f) : 0.f;
  if (climate.dewpoint)
    bus->set_dewpoint(std::min(*climate.dewpoint, options.temperature));
  else
    bus->set_humidity(.5f);
  bus->set_wind(climate.wind_x, climate.wind_z);
  refresh_season();
}

void Session::refresh_season() {
  using namespace std::chrono;
  using assets::Season;
  static const std::map<std::string, Season> names{
      {"summer", Season::Summer},          {"spring", Season::Spring},
      {"autumn", Season::Autumn},          {"dry", Season::SummerDry},
      {"winter", Season::Winter},          {"snow", Season::WinterSnow},
      {"snowfall", Season::WinterSnowfall}};
  if (options.season != "auto")
    season = names.at(options.season);
  else if (options.climate.snowy_road || (options.rain > .01f && snow()))
    season = Season::WinterSnowfall;
  else if (options.climate.snow)
    season = Season::WinterSnow;
  else {
    const auto date = state().date;
    const auto ordinal =
        (sys_days(date) - sys_days(date.year() / January / 1)).count() + 1;
    try {
      season = library.season_for_day(selection.map, static_cast<int>(ordinal));
    } catch (const std::exception &ex) {
      landscape.warn(std::string("Season selection failed: ") + ex.what());
      season = Season::Summer;
    }
  }
}
void Session::calendar(std::chrono::year_month_day date, float seconds) {
  if (!date.ok() || int(date.year()) < 1 || int(date.year()) > 9999 ||
      !(seconds >= 0 && seconds < 86400))
    throw std::invalid_argument("invalid date or time");
  if (recording) {
    std::ostringstream value;
    value << date_string(date) << ' ' << std::setprecision(9) << seconds;
    remember("calendar", value.str());
  }
  set_calendar(date, seconds);
}
void Session::set_calendar(std::chrono::year_month_day date, float seconds) {
  bus->set_date(date);
  bus->set_time(seconds);
  landscape.traffic.set_time(state().time);
  scheduled.step(0, landscape, *bus);
  refresh_season();
}
void Session::time(float seconds) {
  if (recording) {
    std::ostringstream value;
    value << std::setprecision(9) << seconds;
    remember("time", value.str());
  }
  bus->set_time(seconds);
  landscape.traffic.set_time(state().time);
  scheduled.step(0, landscape, *bus);
}
std::optional<float> Session::next_stop_wait() const {
  const auto &host = bus->host();
  if (!host.schedule || route.complete ||
      host.next_stop >= host.schedule->stops.size())
    return {};
  const auto &stops = host.schedule->stops;
  const float now = stops[host.next_stop].departure + host.delay_seconds;
  for (auto i = host.next_stop; i < stops.size(); ++i) {
    if (route.waypoint(i) && !route.waypoint_halt(i))
      continue;
    const auto &stop = stops[i];
    const bool here = i == host.next_stop && (route.at_stop || route.served);
    const float due =
        !here && stop.arrival > now ? stop.arrival : stop.departure;
    if (due > now && due - now <= 86400)
      return due - now;
  }
  return {};
}

void Session::advance_clock(float seconds) {
  using namespace std::chrono;
  const auto date = state().date;
  if (state().time + seconds >= 86400 && date == year{9999} / December / 31)
    throw std::invalid_argument("End of calendar reached");
  bus->advance_clock(seconds);
  if (recording) {
    std::ostringstream out;
    out << std::setprecision(9) << seconds;
    remember("advance-clock", out.str());
  }
  route.layover = std::max(0.f, route.layover - seconds);
  landscape.traffic.set_time(state().time);
  scheduled.step(0, landscape, *bus);
  if (date != state().date)
    refresh_season();
}

void Session::continue_trip() {
  const auto &file = selection.vehicle.schedule;
  const auto &host = bus->host();
  if (!route.complete || !host.schedule ||
      key(file.extension().string()) != ".ttl")
    throw std::invalid_argument(
        "No following tour trip. Select a new service.");
  auto choice = options.selection;
  choice.trip += options.trip_count;
  choice.timetable = host.schedule->timetable;
  choice.start_seconds.reset();
  auto next = Schedule::load(file, choice);
  if (next.stops.size() < 2)
    throw std::invalid_argument("Next trip has no playable stops");

  // Preserve any explicit timetable shift, including on later continuations.
  if (options.selection.start_seconds) {
    auto original = choice;
    original.trip = options.selection.trip;
    const auto previous = Schedule::load(file, original);
    const float shift =
        *options.selection.start_seconds - previous.stops.at(0).departure;
    for (auto &stop : next.stops) {
      stop.arrival += shift;
      stop.departure += shift;
    }
    choice.start_seconds = next.stops.front().departure;
  }
  const double service_now =
      host.schedule->stops.at(host.next_stop).departure + host.delay_seconds;
  const auto day =
      std::chrono::sys_days(state().date) -
      std::chrono::days{std::lround((service_now - state().time) / 86400.)};

  // Resolve the new route before retiring the completed one.
  Route pending;
  pending.line_revision = route.line_revision + 1;
  pending.seed = route.seed;
  pending.capacity = route.capacity;
  pending.passenger_factor = route.passenger_factor;
  pending.density = route.density;
  pending.demand_time = state().time;
  pending.load_stands(landscape, next, file);
  if (!pending.stands.front().located)
    throw std::runtime_error("Next trip's starting stop is unavailable");
  bus->begin_trip(std::move(next), day);
  report.reset(*this, true);
  if (desk)
    desk->reset();
  if (cabin)
    cabin->reset(0);
  bus->set_passengers(0);
  route = std::move(pending);
  route.seek(*bus, 0);
  options.selection = choice;
  options.trip_count = 1;
  options.stop.reset();
  scheduled.reserve_trip(file, choice, *bus->host().schedule, landscape);
  assist_parking = false;
  assist_doors = DoorAssist::Idle;
  assist_door_retry = assist_front = assist_rear = 0;
  remember("next-trip");
  message("Next trip   " + state().line + "   " + state().destination);
}

void Session::message(std::string value) {
  status = std::move(value);
  status_seconds = 2.5f;
}
bool Session::action(Action a) {
  if (recording)
    for (const auto &[name, value] : actions)
      if (value == a) {
        remember(name);
        break;
      }
  const bool ok = bus->command(a);
  if (ok && a == Action::HornOn)
    horn_tap = horn_down = true;
  if (a == Action::HornOff)
    horn_down = false;
  if (!ok)
    message("Control unavailable");
  return ok;
}

void Session::execute(const Command &c) {
  const auto &k = c.name;
  bool ok = true;
  if (k == "steer")
    scripted.steer = axis(c);
  else if (k == "throttle")
    scripted.throttle = axis(c);
  else if (k == "brake")
    scripted.brake = axis(c);
  else if (k == "clutch")
    scripted.clutch = axis(c);
  else if (k == "shift")
    ok = bus->shift(gear_position(c.parameter));
  else if (k == "drive")
    ok = bus->set_gear(Gear::Drive);
  else if (k == "reverse")
    ok = bus->set_gear(Gear::Reverse);
  else if (k == "neutral")
    ok = bus->set_gear(Gear::Neutral);
  else if (k == "drag") {
    std::istringstream args(c.parameter);
    float x{}, y{};
    std::string name;
    if (!(args >> x >> y >> std::ws) || !std::getline(args, name) ||
        !std::isfinite(x) || !std::isfinite(y))
      throw std::invalid_argument("invalid cab movement");
    ok = send_drag(key(name) + "_drag", x, y);
  } else if (k == "trigger")
    ok = send_trigger(c.parameter);
  else if (auto it = actions.find(k); it != actions.end())
    ok = bus->command(it->second);
  else
    throw std::invalid_argument("unknown replay action: " + k);
  if (!ok && log::sink().enabled(log::Level::Debug))
    log::write(log::Level::Debug, "input",
               "Command declined at tick " + std::to_string(frame) + ": " + k);
}

// Advance one fixed simulation tick. Commands and vehicle physics precede
// traffic and route updates so passengers and reports see the same bus state.
Mat4 Session::presentation_pose(float fraction, std::size_t section) const {
  const auto current =
      section ? bus->trailers()[section - 1].transform() : state().transform();
  if (fraction >= 1 || section >= previous_poses[0].size())
    return current;
  // Match the civilian solver's presentation delay so a car travelling
  // beside a moving cab does not oscillate against discrete player ticks.
  if (options.traffic_interval == 2 && section < previous_poses[1].size())
    return world::interpolate_pose(previous_poses[1][section],
                                   previous_poses[0][section], fraction);
  return world::interpolate_pose(previous_poses[0][section], current, fraction);
}

bool Session::in_beam(const vehicle::State &s, Point3 target) {
  const auto delta = target - s.position;
  const float dx = std::sin(s.heading), dz = std::cos(s.heading);
  const float ahead = delta.x * dx + delta.z * dz;
  // Cover adjacent lanes near the cab and bends up to about 14 degrees.
  return ahead > 0 && ahead <= 240 && std::abs(delta.y) < 4 + ahead * .08f &&
         std::abs(delta.x * dz - delta.z * dx) < 3 + ahead * .25f;
}

void Session::apply_assists(vehicle::Controls &c, bool automatic) {
  const auto &s = state();
  if (options.auto_lights && frame % 5 == 0) {
    const float altitude = sky.altitude(s.date, s.time);
    const bool dark = altitude < 2 || (altitude < 5 && s.headlights);
    const auto &locals = bus->machine().locals;
    const auto high = locals.find("lights_sw_fern");
    const bool full = high != locals.end() && high->second > .5f;
    // Dipped lights cover twilight. Reserve high beams for the end of
    // civil twilight and require two uninterrupted seconds after dipping.
    const bool clear =
        altitude < -6.f && s.headlights &&
        std::ranges::none_of(
            landscape.traffic.agents(),
            [&](const auto &a) {
              return a.kind != 1 && in_beam(s, a.transform.point({}));
            }) &&
        std::ranges::none_of(
            scheduled.buses(),
            [&](const auto &a) { return in_beam(s, a.transform.point({})); }) &&
        std::ranges::none_of(
            landscape.loaded,
            [&](const auto &entry) {
              return std::ranges::any_of(
                  entry.second.parked_bodies, [&](const auto &car) {
                    return in_beam(s, car.world.point(car.centre));
                  });
            }) &&
        std::ranges::none_of(
            scheduled.trains(),
            [&](const auto &train) {
              return std::ranges::any_of(train.cars, [&](const auto &car) {
                return in_beam(s, car.transform.point({}));
              });
            });
    if (!clear)
      beam_clear_since = -1;
    else if (beam_clear_since < 0)
      beam_clear_since = frame;
    const bool use_full =
        clear &&
        (full || static_cast<float>(frame - beam_clear_since) * tick >= 2.f);
    if (high != locals.end() && full != use_full)
      bus->command(Action::ToggleHighBeam);
    if (dark != s.headlights && !full)
      bus->command(Action::ToggleHeadlights);
  }
  if (automatic) {
    if (std::abs(c.steer) >= .32f) {
      auto_signal = c.steer < 0 ? -1 : 1;
      signal_hold = 40;
    } else if (signal_hold > 0 && --signal_hold == 0)
      auto_signal = 0;
    if (frame % 5 == 0 && bus->indicator_direction() != auto_signal)
      bus->command(auto_signal < 0   ? Action::IndicatorLeft
                   : auto_signal > 0 ? Action::IndicatorRight
                                     : Action::IndicatorsOff);
  } else if (options.auto_indicators) {
    const int direction = bus->indicator_direction();
    if (direction != assist_indicator) {
      assist_indicator = direction;
      assist_turned = false;
    }
    if (direction) {
      const float steering = s.steer * static_cast<float>(direction);
      if (steering >= .30f)
        assist_turned = true;
      if (assist_turned && steering <= .08f &&
          bus->command(Action::IndicatorsOff)) {
        assist_turned = false;
        assist_indicator = 0;
      }
    }
  }
  if (frame % 50 == 0) {
    if (options.auto_heating) {
      const auto air = bus->climate();
      // A small deadband avoids toggling the heating at the comfort target.
      const bool cold = air.cabin_temperature < 16.5f;
      const bool warm = air.cabin_temperature > 17.5f;
      const bool heat =
          cold || (!warm && air.heater_on && air.outside_temperature < 17.f);
      if (air.heater && air.heater_on != heat)
        bus->trigger("vehicle_heater");
      if (air.temperature_control && cold && air.temperature_setting < .9f)
        bus->trigger("vehicle_temp_more");
      if (air.temperature_control && warm && air.temperature_setting > .1f)
        bus->trigger("vehicle_temp_less");
      const bool cool =
          air.outside_temperature >= 17.f && (warm || (!cold && air.aircon_on));
      if (air.aircon && air.aircon_on != cool)
        bus->trigger("vehicle_aircon");
      if (air.fan && (heat || cool) && air.fan_setting < .45f)
        bus->trigger("vehicle_fan_more");
      else if (air.fan && !heat && !cool && air.fan_setting > 0)
        bus->trigger("vehicle_fan_less");
      if (air.cabin_temperature > 24.f)
        bus->passenger_windows(true);
      else if (air.cabin_temperature < 22.f)
        bus->passenger_windows(false);
    }
    if (options.auto_interior_lights) {
      const float altitude = sky.altitude(s.date, s.time);
      if (altitude < 2.f)
        bus->passenger_lights(true);
      else if (altitude > 5.f)
        bus->passenger_lights(false);
    }
  }
  // AUTO already controls the full passenger exchange, including its brakes.
  if (!options.auto_doors || automatic) {
    assist_doors = DoorAssist::Idle;
    assist_parking = false;
    return;
  }
  assist_door_retry = std::max(0.f, assist_door_retry - tick);
  const bool moving_doors = std::abs(s.door_front - assist_front) > .001f ||
                            std::abs(s.door_rear - assist_rear) > .001f;
  assist_front = s.door_front;
  assist_rear = s.door_rear;
  if (assist_doors == DoorAssist::Idle) {
    if (assist_door_retry > 0 || route.complete || route.served ||
        !route.at_stop || !route.current() || !route.current()->located ||
        route.waypoint(route.index) || std::abs(s.speed) >= .15f ||
        c.throttle > .05f)
      return;
    assist_doors = DoorAssist::Loading;
    assist_stop = route.index;
    assist_door_retry = .25f;
  }
  if (std::abs(s.speed) >= .15f) {
    c.throttle = 0;
    c.brake = std::max(c.brake, .65f);
    return;
  }
  if (route.index != assist_stop || route.complete ||
      (route.served && (!cabin || !cabin->crossing_doors())))
    assist_doors = DoorAssist::Closing;
  const bool front = s.door_front > .05f;
  const bool rear = s.door_rear > .05f;
  if (!front && !rear && !moving_doors &&
      (assist_doors == DoorAssist::Closing ||
       (assist_door_retry <= 0 && c.throttle > .05f))) {
    if (assist_parking && s.parking_brake)
      bus->command(Action::ToggleParkingBrake);
    assist_parking = false;
    assist_doors = DoorAssist::Idle;
    return;
  }
  c.throttle = 0;
  c.brake = std::max(c.brake, .65f);
  if (moving_doors || assist_door_retry > 0)
    return;
  const bool opening = assist_doors == DoorAssist::Loading;
  const bool need_rear = opening && cabin &&
                         (route.leaving || cabin->rear_crossing()) &&
                         bus->has_rear_door() && !cabin->exit_available(*bus);
  const bool operate_front = opening ? !front : front;
  const bool operate_rear = opening ? need_rear && !rear : rear;
  if (!operate_front && !operate_rear)
    return;
  const bool use_front = operate_front;
  if (!s.parking_brake && (use_front ? bus->front_requires_parking()
                                     : bus->rear_requires_parking())) {
    if (std::abs(s.speed) < .05f && bus->command(Action::ToggleParkingBrake))
      assist_parking = true;
    assist_door_retry = .5f;
    return;
  }
  if (!bus->command(use_front ? Action::ToggleDoorFront
                              : Action::ToggleDoorRear) &&
      !front && !rear) {
    // A missing or interlocked controller must not trap the manual driver.
    if (assist_parking && s.parking_brake)
      bus->command(Action::ToggleParkingBrake);
    assist_parking = false;
    assist_doors = DoorAssist::Idle;
  }
  assist_door_retry = opening ? 3.f : 4.f;
}

void Session::step(vehicle::Controls c, bool automatic) {
  while (cursor < commands.size() && commands[cursor].frame == frame)
    execute(commands[cursor++]);
  if (!commands.empty())
    c = scripted;
  if (desk)
    desk->automatic(automatic);
  if (automatic || options.auto_lights || options.auto_indicators ||
      options.auto_heating || options.auto_interior_lights ||
      options.auto_doors)
    apply_assists(c, automatic);
  // AUTO retains the world index for road guidance but never sweeps the
  // player body. Reinstall the configured query on manual takeover.
  if (options.collisions && collision_bypassed != automatic) {
    bus->set_collision_query(automatic ? vehicle::SweepQuery{}
                                       : selection.vehicle.collision_query);
    collision_bypassed = automatic;
  }
  if (!automatic && auto_signal) {
    if (bus->indicator_direction() == auto_signal)
      bus->command(Action::IndicatorsOff);
    auto_signal = signal_hold = 0;
  }
  last = c;
  const auto date = state().date;
  const auto prior = state().contact;
  previous_poses[0].swap(previous_poses[1]);
  previous_poses[0].clear();
  previous_poses[0].push_back(state().transform());
  for (const auto &trailer : bus->trailers())
    previous_poses[0].push_back(trailer.transform());
  bus->step(tick, c);
  if (date != state().date)
    refresh_season();
  const auto &s = state();
  if (!std::isfinite(s.position.x + s.position.y + s.position.z + s.rpm +
                     s.speed + s.heading))
    throw std::runtime_error("nonfinite vehicle state at tick " +
                             std::to_string(frame));
  if (s.surface_missing)
    ++missing_surface_ticks;
  if (s.contact) {
    ++contact_ticks;
    if (!prior || prior->id != s.contact->id) {
      if (s.impact_speed > .3f)
        ++impacts;
      message(s.trailer_contact ? "Trailer contact" : "Vehicle contact");
      if (log::sink().enabled(log::Level::Debug)) {
        std::ostringstream detail;
        detail << "Contact at tick " << frame << " object=" << s.contact->id
               << " trailer=" << s.trailer_contact
               << " section=" << s.contact_section
               << " speed_mps=" << s.impact_speed;
        log::write(log::Level::Debug, "collision", detail.str());
      }
    }
  }
  landscape.observer = s.position;
  if (length(s.position - stream_center) > 32) {
    stream_center = s.position;
    landscape.stream(stream_center, {}, season);
  } else
    landscape.anticipate(s.position, season);
  auto &traffic = landscape.traffic;
  const auto player = traffic_player(*bus);
  std::optional<world::TrafficWorker::Spawn> spawn;
  if (frame % 150 == 0)
    spawn = world::TrafficWorker::Spawn{options.cars, options.walkers,
                                        s.position, options.range};
  traffic_worker.begin(traffic, tick, player.head, player.parts(), spawn);
  Route::Observation observation;
  unsigned served{};
  std::size_t calling{};
  float delay{};
  try {
    // These updates use only player, route and cabin state. The road
    // observation is evaluated against completed traffic below.
    if (desk)
      desk->update(tick, *bus);
    served = route.served_count;
    calling = s.next_stop;
    delay = bus->host().delay_seconds;
    observation = route.prepare_step(landscape, *bus);
    route.step_service(tick, landscape, *bus, desk.get(), cabin.get(),
                       !automatic);
    if (cabin) {
      const auto *stand = route.current();
      if (stand && !route.complete &&
          std::hypot(stand->position.x - s.position.x,
                     stand->position.z - s.position.z) < 90.f)
        cabin->queue(route.waiting(), stand->position, route.stand_heading(),
                     route.leaving, stand->waiting);
      else
        cabin->queue(0, {}, 0);
      cabin->buyer(desk && desk->sale());
      cabin->update(tick, route.onboard, *bus, route.boarded, route.alighted);
    }
  } catch (...) {
    try {
      traffic_worker.finish();
    } catch (...) {
    }
    throw;
  }
  traffic_worker.finish();
  // Scheduled services depend on the civilian collision snapshot and may
  // load terrain routes. Keep their ordered commit on the session thread.
  scheduled.step(tick, landscape, player);
  peak_services = std::max(peak_services, scheduled.buses().size());
  route.observe_road(tick, traffic, observation);
  report.step(*this, automatic, served, calling, delay);
  peak_speed = std::max(peak_speed, std::abs(s.speed_kmh));
  if (status_seconds > 0)
    status_seconds -= tick;
  if (trace.is_open()) {
    const auto &road = route.road();
    const auto air = bus->climate();
    const auto &d = report.drive;
    trace << frame << ',' << s.elapsed << ',' << s.position.x << ','
          << s.position.y << ',' << s.position.z << ',' << s.heading << ','
          << s.speed_kmh << ',' << s.distance << ',' << s.rpm << ','
          << gear_name(s.gear) << ',' << s.parking_brake << ',' << s.steer
          << ',' << s.throttle << ',' << s.brake << ',' << s.door_front << ','
          << s.door_rear << ',' << s.next_stop << ',' << route.onboard << ','
          << s.surface_missing << ',' << s.manual_gear << ','
          << s.transmission_gear << ',' << s.clutch << ',' << route.service
          << ',' << route.layover << ',' << road.located << ',' << road.guided
          << ',' << road.offset << ',' << road.speed_limit * 3.6f << ','
          << road.speeding << ',' << road.overspeed_events << ','
          << road.overspeed_seconds << ',' << road.peak_excess * 3.6f << ','
          << road.signal_object << ',' << road.signal_index << ','
          << road.signal_aspect << ',' << road.signal_distance << ','
          << road.signals_passed << ',' << road.red_entries << ','
          << (s.contact ? 1 : 0) << ',' << s.impact_speed << ','
          << sky.altitude(s.date, s.time) << ',' << s.time << ','
          << bus->host().delay_seconds << ',' << automatic << ',' << d.stops
          << ',' << d.waypoints << ',' << d.braking << ',' << d.turns << ','
          << d.unsafe_doors << ',' << air.outside_temperature << ','
          << air.outside_relative_humidity << ','
          << air.outside_absolute_humidity << ',' << air.cabin_temperature
          << ',' << air.relative_humidity << ',' << air.absolute_humidity << ','
          << air.precipitation_rate << ',' << air.wiper_mode << ','
          << air.wiper_position << ',' << air.heater_on << ','
          << air.fan_setting << ',' << air.temperature_setting << ','
          << air.stop_brake_active;
    for (std::size_t i = 1; i <= 5; ++i)
      trace << ',' << bus->door_opening(i);
    trace << ',' << (cabin ? cabin->outside().size() : 0) << ','
          << (cabin ? cabin->riders().size() : 0);
    for (const auto &t : bus->trailers()) {
      const auto &c = t.coupling;
      trace << ',' << c.valid << ',' << t.joint_yaw << ',' << t.joint_pitch
            << ',' << c.yaw_rate << ',' << t.speed << ',' << c.tyre_effort
            << ',' << c.wheel_torque << ',' << c.world.x << ',' << c.world.y
            << ',' << c.world.z << ',' << c.parent.x << ',' << c.parent.y << ','
            << c.parent.z;
    }
    trace << '\n';
  }
  ++frame;
}
void Session::finish() const {
  std::size_t stops = 0, paths = 0, objects = 0, junctions = 0, missing = 0,
              replacements = 0, triangles = 0, parking = 0;
  for (const auto &[id, r] : landscape.loaded) {
    stops += r.tile.stops.size();
    paths += r.tile.paths.size();
    objects += r.tile.objects.size();
    junctions += r.junctions;
    missing += r.unresolved;
    replacements += r.substitutes;
    parking += r.parked;
    triangles += r.tile.surfaces.size();
  }
  const auto &s = state();
  std::cout << "engine_on=" << s.engine_on
            << " traction_ready=" << s.traction_ready << '\n';
  if (options.wheel_feedback) {
    const auto f = bus->feedback(options.wheel_gain, options.wheel_vibration);
    std::cout << "wheel_signal_port=" << *options.wheel_feedback
              << " spring=" << f.spring << " saturation=" << f.saturation
              << " centre=" << f.centre << " friction=" << f.friction
              << " vibration=" << f.vibration << " period_us=" << f.period_us
              << '\n';
  }
  if (!route.services.empty()) {
    std::cout << "tour_trips=" << route.services.size()
              << " current_trip=" << route.services.at(route.service).trip
              << " service_index=" << route.service
              << " layover_s=" << route.layover << '\n';
  }
  if (route.services.empty() && options.hold_for_time)
    std::cout << "layover_s=" << route.layover << '\n';
  if (s.manual) {
    std::cout << "manual_gear=" << s.manual_gear
              << " transmission_gear=" << s.transmission_gear
              << " clutch=" << s.clutch << '\n';
  }
  if (options.needs_collision_index()) {
    const auto stats = landscape.collision.stats();
    std::cout << "collision_boxes=" << stats.boxes
              << " collision_meshes=" << stats.meshes
              << " collision_triangles=" << stats.faces
              << " unavailable_colliders=" << stats.unavailable
              << " contact_ticks=" << contact_ticks << " impacts=" << impacts
              << '\n';
  }
  if (desk) {
    const auto &stats = desk->stats();
    std::cout << "tickets_sold=" << stats.sold << " stamped=" << stats.stamped
              << " passes=" << stats.passes
              << " fare_mistakes=" << stats.mistakes
              << " revenue_minor=" << stats.revenue
              << " fare_pending=" << (desk->sale() != nullptr) << '\n';
  }
  std::cout << "ticket_mode=" << options.ticket_mode
            << " passenger_factor=" << options.passenger_factor
            << " map_demand=" << options.map_demand
            << " demand_multiplier=" << route.density.at(s.time) << '\n';
  if (options.duty)
    std::cout << "duty_service_day=" << date_string(options.duty->service_day)
              << " duty_stop=" << *options.stop
              << " duty_object=" << options.duty->stop_id
              << " duty_station_m=" << options.duty->station
              << " duty_speed_mps=" << options.duty->speed
              << " estimated_load=" << options.estimate_load
              << " initial_load=" << initial_load
              << " duty_clock=" << clock_string(options.time, true) << '\n';
  std::cout << "scheduled_buses=" << scheduled.buses().size()
            << " peak_scheduled_buses=" << peak_services
            << " scheduled_trains=" << scheduled.trains().size() << '\n';
  if (options.verbose)
    for (const auto &agent : scheduled.buses())
      std::cout << "AI service " << agent.id << " " << agent.line << " "
                << agent.destination << " stop=" << agent.stop
                << " speed=" << agent.speed << " delay=" << agent.delay << "\n";
  const auto &road = route.road();
  std::cout << "lane_match=" << road.located << " route_lane=" << road.guided
            << " lane_offset_m=" << road.offset
            << " speed_limit_kmh=" << road.speed_limit * 3.6f
            << " speeding=" << road.speeding
            << " overspeed_events=" << road.overspeed_events
            << " overspeed_s=" << road.overspeed_seconds
            << " peak_excess_kmh=" << road.peak_excess * 3.6f << '\n'
            << "signal_object=" << road.signal_object
            << " signal_index=" << road.signal_index
            << " signal_aspect=" << road.signal_aspect
            << " signal_distance_m=" << road.signal_distance
            << " signals_passed=" << road.signals_passed
            << " red_entries=" << road.red_entries << '\n';
  const auto &timetable = selection.vehicle.selection.timetable;
  if (timetable && !timetable->project_id.empty())
    std::cout << "timetable_project=" << timetable->project_id << '\n';
  const auto service = bus->maintenance();
  std::cout << "wear_lifespan=" << options.wear_lifespan
            << " tyre_response=" << options.tyre_response
            << " suspension_response=" << options.suspension_response
            << " passenger_balance=" << options.passenger_balance
            << " junction_grades=" << options.junction_grades
            << " auto_clearance=" << options.auto_clearance
            << " fuel_available=" << service.fuel
            << " tank_l=" << service.capacity << " fuel_l=" << service.litres
            << " fuel_fraction=" << service.fraction
            << " fuel_used_l=" << service.litres_used
            << " flow_lph=" << service.litres_per_hour
            << " on_depot=" << service.on_depot
            << " refuelling=" << service.refuelling
            << " washing=" << service.washing << " dirt=" << service.dirt
            << " dirt_wiped=" << service.dirt_wiped
            << " dirt_rate=" << service.dirt_rate
            << " repair_minutes=" << service.repair_minutes
            << " callout_minutes=" << service.callout_minutes
            << " engine_fault=" << service.engine_fault
            << " transmission_fault=" << service.transmission_fault
            << " electrical_fault=" << service.electrical_fault
            << " door_fault=" << service.door_fault
            << " failed_lamps=" << service.failed_lamps
            << " flat_battery=" << service.flat_battery << '\n';
  describe_weather(Atmosphere::current(options),
                   cloud_type(clouds, options.climate.cloud_type), std::cout);
  const auto celestial =
      sky.sample(s.date, s.time, options.cloud, options.rain);
  std::cout << "latitude=" << sky.site.latitude
            << " longitude=" << sky.site.longitude
            << " timezone_hours=" << sky.site.utc_hours
            << " dst_hours=" << celestial.daylight_hours
            << " sun_altitude_deg=" << celestial.sun_altitude
            << " moon_height=" << celestial.moon.y
            << " stars=" << (sky.stars ? sky.stars->size() : 0)
            << " sky_warnings=" << sky.warnings.size() << '\n';
  if (cabin) {
    const auto &outside = cabin->outside();
    const auto departing =
        std::count_if(outside.begin(), outside.end(),
                      [](const auto &r) { return r.alighting; });
    std::cout << "platform_riders=" << outside.size()
              << " platform_departing=" << departing
              << " cabin_riders=" << cabin->riders().size() << '\n';
  }
  std::cout << "door_count=" << bus->door_count();
  for (std::size_t i = 1; i <= bus->door_count(); ++i)
    std::cout << " door_" << i << "_opening=" << bus->door_opening(i);
  std::cout << '\n';
  const auto equipment = bus->equipment();
  std::cout << "kneeling=" << equipment.kneeling
            << " kneel_requested=" << equipment.kneeling_requested
            << " front_left_mm=" << equipment.suspension_left * 1000
            << " front_right_mm=" << equipment.suspension_right * 1000
            << " retarder_level=" << equipment.retarder_level
            << " retarder_levels=" << equipment.retarder_levels
            << " retarder_active=" << equipment.retarder_active
            << " auto_range=" << equipment.range
            << " auto_ranges=" << equipment.ranges << '\n';
  const auto ignition = bus->ignition();
  std::cout << "ignition_power=" << ignition.powered
            << " starting=" << ignition.starting
            << " stopping=" << ignition.stopping
            << " cranking=" << ignition.holding
            << " key_time_s=" << ignition.elapsed
            << " starter_delay_s=" << ignition.starter_delay
            << " tank_1_bar=" << ignition.pressure_1_bar
            << " tank_2_bar=" << ignition.pressure_2_bar << '\n';
  const auto air = bus->climate();
  std::cout << "outside_c=" << air.outside_temperature
            << " outside_rh=" << air.outside_relative_humidity
            << " outside_water_g_m3=" << air.outside_absolute_humidity
            << " cabin_c=" << air.cabin_temperature
            << " cabin_rh=" << air.relative_humidity
            << " cabin_water_g_m3=" << air.absolute_humidity
            << " screen_precipitation=" << air.precipitation_rate
            << " heater_on=" << air.heater_on
            << " fan_setting=" << air.fan_setting
            << " temp_setting=" << air.temperature_setting
            << " defrost_on=" << air.defrost_on
            << " aircon_on=" << air.aircon_on
            << " wiper_mode=" << air.wiper_mode
            << " wiper_modes=" << air.wiper_modes
            << " wiper_position=" << air.wiper_position
            << " washer_on=" << air.washing
            << " stop_brake_on=" << air.stop_brake_on
            << " stop_brake_active=" << air.stop_brake_active << '\n';
  const auto terminal = bus->terminal();
  std::cout << "terminal="
            << (terminal.atron      ? "ATRON"
                : terminal.efad     ? "EFAD"
                : terminal.afr4     ? "AFR4"
                : terminal.ibis     ? "IBIS"
                : terminal.ticketer ? "Ticketer"
                                    : "none")
            << " terminal_line=" << terminal.line
            << " terminal_route=" << terminal.route
            << " terminal_destination=" << terminal.destination
            << " terminal_mode=" << terminal.mode
            << " terminal_printer=" << terminal.printer
            << " terminal_fare=" << terminal.fare
            << " terminal_fare_mask=" << terminal.fare_mask
            << " terminal_products=" << (desk ? desk->tickets().size() : 0)
            << " terminal_wayfarer=" << terminal.wayfarer << '\n';
  std::cout << "vehicle_sections=" << bus->trailers().size() + 1 << '\n';
  if (!bus->trailers().empty()) {
    std::size_t id = 1;
    for (const auto &t : bus->trailers()) {
      const auto &c = t.coupling;
      std::cout << "trailer=" << t.bus.filename()
                << " articulation_rad=" << t.joint_yaw << " section=" << id++
                << " pitch_rad=" << t.joint_pitch
                << " pin_load_valid=" << c.valid
                << " axle_effort_n=" << c.tyre_effort
                << " wheel_torque_nm=" << c.wheel_torque
                << " pin_world_n=" << c.world.x << ',' << c.world.y << ','
                << c.world.z << " pin_parent_n=" << c.parent.x << ','
                << c.parent.y << ',' << c.parent.z << '\n';
    }
  }
  std::cout << std::fixed << std::setprecision(3)
            << "date=" << date_string(s.date)
            << " local_time=" << clock_string(s.time)
            << " season=" << int(season) << '\n'
            << "ticks=" << frame << " elapsed_s=" << s.elapsed
            << " speed_kmh=" << s.speed_kmh << " peak_kmh=" << peak_speed
            << " distance_m=" << s.distance << " rpm=" << s.rpm
            << " gear=" << gear_name(s.gear) << " parking=" << s.parking_brake
            << " missing_surface_ticks=" << missing_surface_ticks
            << " missing_surface=" << s.surface_missing
            << " door_front=" << s.door_front << " door_rear=" << s.door_rear
            << '\n'
            << "tiles=" << landscape.loaded.size() << " objects=" << objects
            << " junctions=" << junctions << " parked_cars=" << parking
            << " substitutes=" << replacements << " unresolved=" << missing
            << " surface_triangles=" << triangles << " paths=" << paths
            << " agents=" << landscape.traffic.agents().size()
            << " stops=" << stops << " route_paths=" << route.paths_found
            << " served=" << route.served_count
            << " waypoints_passed=" << route.passed_count
            << " passenger_stops=" << (route.served_count - route.passed_count)
            << " onboard=" << route.onboard << " boarded=" << route.boarded
            << " alighted=" << route.alighted << " capacity=" << route.capacity
            << '\n'
            << "script_notes=" << bus->program().notes.size()
            << " instructions=" << bus->machine().executed
            << " unhandled=" << bus->machine().unhandled.size()
            << " map_warnings=" << landscape.warnings.size()
            << " asset_warnings=" << library.warnings().size() << '\n';
  const auto mesh_stats = library.mesh_optimization_stats();
  if (mesh_stats.meshes || mesh_stats.cache_meshes)
    std::cout << "meshopt_meshes=" << mesh_stats.meshes
              << " meshopt_source_vertices=" << mesh_stats.source_vertices
              << " meshopt_vertices=" << mesh_stats.vertices
              << " meshopt_saved_vertex_bytes="
              << (mesh_stats.source_vertices - mesh_stats.vertices) *
                     sizeof(Vertex)
              << " meshopt_cache_meshes=" << mesh_stats.cache_meshes
              << " meshopt_cache_triangles=" << mesh_stats.cache_triangles
              << " meshopt_cache_vertices=" << mesh_stats.cache_vertices
              << '\n';
  for (const auto &[name, count] : bus->machine().unhandled)
    log::write(log::Level::Warn, "script",
               "Unhandled callback " + name + " x " + std::to_string(count));
  if (options.verbose) {
    const auto &scripts = bus->machine().string_vars;
    std::cout << "Destination " << std::quoted(s.line) << ' '
              << std::quoted(s.destination);
    for (const auto *var : {"matrix_nr", "matrix_terminus"}) {
      if (const auto it = scripts.find(var); it != scripts.end())
        std::cout << ' ' << var << '='
                  << std::quoted(clean(to_utf8(it->second)));
    }
    std::cout << '\n';
  }
  if (options.stop_report)
    report.print();
  for (const auto &w : library.warnings())
    log::write(log::Level::Warn, "asset", clean(w));
}
} // namespace openbus::app
