#include "depot.hpp"
#include "platform/platform.hpp"
#include "terrain.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>

using namespace openbus;
namespace {
constexpr auto usage = R"(Usage
  omsi-core eval '3 4 + 2 *'
  omsi-core run path/to/vehicle.bus [options]
  omsi-core run path/to/file.osc [options]
  omsi-core map path/to/global.cfg [--tile X Z --point X Z | --spawn N | --check-terrain]
  omsi-core timetable path/to/line.ttl [--tour N --trip N]
  omsi-core timetable path/to/trip.ttp [--profile-index N --start SECONDS]

Options
  --frames N       Run N frame blocks after init (default 1)
  --ai             Select frame_ai
  --dt SECONDS     System timegap per frame (default 0.02)
  --set ID=NUMBER  Initialize a numeric local variable
  --text ID=TEXT   Initialize a string local variable
  --sys ID=NUMBER  Set a system variable, for example time=43200
  --trigger ID     Run a trigger after init, before frames (repeatable)
  --at N:ID        Fire trigger ID before frame N, starting at 0 (repeatable)
  --parent BUS     Use the named front vehicle for a [scriptshare] trailer
  --fonts FOLDER   Read font identifiers from .oft files (auto for vehicles)
  --hof FILE       Load a depot file for stop and destination lookups
  --tickets FILE   Load a .otp ticket pack for prices and display names
  --schedule FILE  Select a .ttl line entry or a .ttp trip for GetTT callbacks
  --tour N         Tour position in a .ttl file, starting at 0
  --trip N         Trip position within the selected tour, starting at 0
  --profile-index N  Time profile in a .ttp file, starting at 0
  --start SECONDS  Depart at this time of day for a .ttp file (default 0)
  --next-stop N    Set the active schedule's next stop index (default 0)
  --delay SECONDS  Provide the timetable delay, default 0
  --map FILE       Read a map for terrain-only GetHeightAbovePoint at --spawn N
  --spawn N        Select a map entry point by zero-based index
  --tile X Z       Select grid coordinates in the map command
  --point X Z      Sample at local metres within the selected tile
  --check-terrain  Read and validate every present grid in the map command
  --first-tile     Map only. Resolve duplicate grid locations using file order
  --entry ID       Run one named block instead of the normal sequence
  --get ID         Print a numeric local, or prefix with $ for string
  --seed N         Set the deterministic Delphi random seed (default 1)
  --number TEXT    Set vehicle identifier for NrSpecRandom
  --events         Print sound requests, change requests and script messages
  --list           List available blocks and exit
  --strict         Fail if a host callback was unavailable
  --strict-scripts Require strict parsing of installed vehicle definitions

Script events are reported only. No sounds, DLLs or plugin code run here.
)";

std::uint32_t count(const std::string &value) {
  std::uint32_t n{};
  auto [p, ec] = std::from_chars(value.data(), value.data() + value.size(), n);
  if (ec != std::errc{} || p != value.data() + value.size())
    throw std::runtime_error("invalid unsigned integer " + value);
  return n;
}

std::pair<std::string, std::string> assignment(const std::string &arg) {
  const auto sep = arg.find('=');
  if (sep == std::string::npos || sep == 0)
    throw std::runtime_error("expected name=value, got " + arg);
  return {key(arg.substr(0, sep)), arg.substr(sep + 1)};
}

int coordinate(const std::string &text) {
  int value{};
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size())
    throw std::invalid_argument("invalid tile coordinate " + text);
  return value;
}

struct MapArgs {
  std::optional<std::pair<int, int>> tile;
  std::optional<std::pair<float, float>> point;
  std::optional<std::size_t> spawn;
  bool check = false, first_tile = false;
};

void print_map(const TerrainMap &map, const MapArgs &args) {
  if ((args.tile && args.spawn) || (args.point && !args.tile))
    throw std::invalid_argument(
        "use --spawn N or --tile X Z with optional --point X Z");
  std::size_t present = 0;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    if (map.tiles[i].terrain.empty())
      continue;
    ++present;
    if (args.check)
      (void)map.grid(i);
  }
  std::cout << (map.friendly_name.empty() ? map.name : map.friendly_name)
            << (map.world_coordinates ? " (world grid)" : " (local grid)")
            << '\n'
            << map.tiles.size() << " tiles, " << present << " terrain files, "
            << map.tiles.size() - present << " missing, " << map.spawns.size()
            << " entry points\n";
  if (!map.duplicates.empty())
    std::cout << map.duplicates.size() << " duplicate tile declarations\n";
  if (args.check)
    std::cout << present << " grids validated\n";
  std::size_t index = 0;
  auto point = args.point;
  std::cout << std::setprecision(9);
  if (args.tile)
    index = map.find(args.tile->first, args.tile->second);
  else if (args.spawn) {
    if (*args.spawn >= map.spawns.size())
      throw std::out_of_range("unknown map entry point");
    const auto &spawn = map.spawns[*args.spawn];
    index = spawn.tile;
    point = {spawn.position.x, spawn.position.z};
    std::cout << "spawn=" << spawn.name << "\nvehicle_y=" << spawn.position.y
              << '\n';
  } else {
    std::cout << "index\ttile_x\ttile_z\tlocal_x\theight\tlocal_z\tentry\n";
    for (std::size_t i = 0; i < map.spawns.size(); ++i) {
      const auto &entry = map.spawns[i];
      const auto &t = map.tiles[entry.tile];
      std::cout << i << '\t' << t.x << '\t' << t.z << '\t' << entry.position.x
                << '\t' << entry.position.y << '\t' << entry.position.z << '\t'
                << entry.name << '\n';
    }
    return;
  }
  const auto &tile = map.tiles.at(index);
  const auto &values = map.grid(index).elevations;
  auto [lo, hi] = std::minmax_element(values.begin(), values.end());
  std::cout << "tile=" << tile.filename << "\nwidth_m=" << tile.width
            << "\nminimum_m=" << *lo << "\nmaximum_m=" << *hi << '\n';
  if (point) {
    const auto [x, z] = *point;
    const auto h = map.sample(index, x, z);
    std::cout << "elevation_m=" << h.elevation << "\nnormal=" << h.normal.x
              << ' ' << h.normal.y << ' ' << h.normal.z << '\n';
    if (args.spawn)
      std::cout << "clearance_m=" << map.clearance(*args.spawn, {0, 0, 0})
                << '\n';
  }
}

int run(int argc, char **argv) {
  if (argc == 1 || std::string_view(argv[1]) == "--help") {
    std::cout << usage;
    return 0;
  }
  const bool eval = std::string_view(argv[1]) == "eval";
  const bool map_mode = std::string_view(argv[1]) == "map";
  const bool timetable = std::string_view(argv[1]) == "timetable";
  if (argc < 3 || (!eval && !timetable && !map_mode &&
                   std::string_view(argv[1]) != "run")) {
    std::cerr << usage;
    return 2;
  }
  Machine vm;
  std::uint32_t frames = eval ? 0 : 1;
  std::string entry;
  VehicleHost host;
  std::filesystem::path parent, fonts, schedule;
  ScheduleSelection selection;
  MapArgs map_args;
  std::filesystem::path map_path;
  std::optional<TerrainMap> terrain;
  if (map_mode)
    map_path = argv[2];
  if (timetable)
    schedule = argv[2];
  std::multimap<std::uint32_t, std::string> scheduled;
  std::vector<std::string> triggers, requested;
  bool ai = false, strict = false, strict_scripts = false, list = false;
  vm.system["timegap"] = 0.02f;
  for (int i = 3; i < argc; ++i) {
    const std::string flag = argv[i];
    auto take = [&]() -> std::string {
      if (++i >= argc)
        throw std::invalid_argument("missing value for " + flag);
      return argv[i];
    };
    if (flag == "--spawn" && !timetable)
      map_args.spawn = count(take());
    else if (flag == "--tile" && map_mode) {
      const int x = coordinate(take()), z = coordinate(take());
      map_args.tile = {x, z};
    } else if (flag == "--point" && map_mode) {
      const auto x = numeric(take()), z = numeric(take());
      map_args.point = {x, z};
    } else if (flag == "--check-terrain" && map_mode)
      map_args.check = true;
    else if (flag == "--first-tile" && map_mode)
      map_args.first_tile = true;
    else if (map_mode)
      throw std::invalid_argument("unknown map option " + flag);
    else if (flag == "--map" && !timetable)
      map_path = take();
    else if (flag == "--frames")
      frames = count(take());
    else if (flag == "--ai")
      ai = true;
    else if (flag == "--strict")
      strict = true;
    else if (flag == "--strict-scripts")
      strict_scripts = true;
    else if (flag == "--list")
      list = true;
    else if (flag == "--dt")
      vm.system["timegap"] = numeric(take());
    else if (flag == "--entry")
      entry = key(take());
    else if (flag == "--seed")
      vm.seed = count(take());
    else if (flag == "--number")
      host.number = from_utf8(take());
    else if (flag == "--parent")
      parent = take();
    else if (flag == "--fonts")
      fonts = take();
    else if (flag == "--hof")
      host.depot = Depot::load(take());
    else if (flag == "--tickets")
      host.tickets = load_tickets(take());
    else if (flag == "--schedule" && !timetable)
      schedule = take();
    else if (flag == "--tour")
      selection.tour = count(take());
    else if (flag == "--trip")
      selection.trip = count(take());
    else if (flag == "--profile-index")
      selection.profile = count(take());
    else if (flag == "--start")
      selection.start_seconds = numeric(take());
    else if (flag == "--next-stop")
      host.next_stop = count(take());
    else if (flag == "--delay")
      host.delay_seconds = numeric(take());
    else if (flag == "--at") {
      const auto arg = take();
      const auto sep = arg.find(':');
      if (sep == std::string::npos || sep + 1 == arg.size())
        throw std::invalid_argument("expected FRAME:TRIGGER");
      scheduled.emplace(count(arg.substr(0, sep)),
                        "trigger:" + key(arg.substr(sep + 1)));
    } else if (flag == "--trigger")
      triggers.emplace_back("trigger:" + key(take()));
    else if (flag == "--get")
      requested.push_back(take());
    else if (flag == "--set" || flag == "--sys" || flag == "--text") {
      const auto [k, v] = assignment(take());
      if (flag == "--text")
        vm.string_vars[k] = from_utf8(v);
      else if (flag == "--set")
        vm.locals[k] = numeric(v);
      else
        vm.system[k] = numeric(v);
    } else if (flag == "--events") {
      vm.event = [](auto type, auto name) {
        std::cout << type << ' ' << name << '\n';
      };
    } else {
      throw std::invalid_argument("unknown option " + flag);
    }
  }
  if (!map_path.empty()) {
    terrain = TerrainMap::load(map_path, map_mode && !map_args.first_tile
                                             ? TerrainMap::Coordinates::Unique
                                             : TerrainMap::Coordinates::First);
    if (map_mode) {
      print_map(*terrain, map_args);
      return 0;
    }
    if (!map_args.spawn || *map_args.spawn >= terrain->spawns.size())
      throw std::invalid_argument(
          "select --spawn N from the map's entry points");
    const auto spawn = *map_args.spawn;
    (void)terrain->grid(terrain->spawns[spawn].tile);
    host.height_above_point = [&terrain, spawn](float x, float y, float z) {
      return terrain->clearance(spawn, {x, y, z});
    };
  } else if (map_args.spawn || map_mode)
    throw std::invalid_argument("expected a map path");
  if (vm.system.at("timegap") <= 0)
    throw std::invalid_argument("timegap must be positive");
  if (!scheduled.empty() &&
      (scheduled.rbegin()->first >= frames || !entry.empty()))
    throw std::invalid_argument("scheduled trigger outside frame range");
  if (!schedule.empty()) {
    host.schedule = Schedule::load(schedule, selection);
    const auto &service = *host.schedule;
    if (host.next_stop && host.next_stop >= service.stops.size())
      throw std::invalid_argument("next stop outside scheduled trip");
    if (timetable) {
      std::cout << "Line " << to_utf8(service.line) << " to "
                << to_utf8(service.target) << " (" << to_utf8(service.profile)
                << ")\n"
                << "index\tmetres\tarrival_s\tdeparture_s\tname\n"
                << std::fixed << std::setprecision(3);
      std::size_t i = 0;
      for (const auto &s : service.stops)
        std::cout << i++ << '\t' << s.distance << '\t' << s.arrival << '\t'
                  << s.departure << '\t' << to_utf8(s.name) << '\n';
      return 0;
    }
  } else if (timetable || selection.tour || selection.trip ||
             selection.profile || selection.start_seconds || host.next_stop) {
    throw std::invalid_argument("select a timetable first");
  }
  Program program;
  if (eval) {
    program = Program::expression(argv[2]);
  } else if (key(std::filesystem::path(argv[2]).extension().string()) ==
             ".osc") {
    program.add_script(read_text(argv[2]), argv[2]);
  } else {
    program = Program::vehicle(argv[2], parent,
                               strict_scripts ? ScriptPolicy::Strict
                                              : ScriptPolicy::Installed);
    if (fonts.empty()) {
      const auto root =
          std::filesystem::canonical(argv[2]).parent_path().parent_path();
      if (key(root.filename().string()) == "vehicles" &&
          std::filesystem::is_directory(root.parent_path() / "Fonts"))
        fonts = root.parent_path() / "Fonts";
    }
  }
  for (const auto &note : program.notes)
    std::cerr << "note: " << note << '\n';
  if (list) {
    std::vector<std::string> entries;
    for (const auto &[name, _] : program.blocks)
      entries.push_back(name);
    std::sort(entries.begin(), entries.end());
    for (const auto &name : entries)
      std::cout << name << '\n';
    return 0;
  }
  if (!fonts.empty())
    host.load_fonts(fonts);
  vm.callback = [&](std::string_view name, Machine &state) {
    return host.handle(name, state);
  };
  if (!entry.empty()) {
    vm.run(program, entry);
  } else {
    if (program.blocks.contains("init"))
      vm.run(program, "init");
    for (const auto &trigger : triggers)
      vm.run(program, trigger);
    const auto frame = ai ? "frame_ai" : "frame";
    const double dt = vm.system.at("timegap"), start = vm.system["time"],
                 clock = vm.system["gettime"];
    for (std::uint32_t i = 0; i < frames; ++i) {
      vm.system["time"] =
          static_cast<float>(std::fmod(start + i * dt, 86400.0));
      vm.system["gettime"] = static_cast<float>(clock + i * dt);
      const auto [first, end] = scheduled.equal_range(i);
      for (auto it = first; it != end; ++it)
        vm.run(program, it->second);
      vm.run(program, frame);
    }
  }
  std::cout << std::setprecision(9);
  if (!eval) {
    std::cout << program.scripts << " scripts, " << program.constant_files
              << " constant files, " << program.blocks.size() << " blocks, "
              << program.constants.size() << " constants, "
              << program.curves.size() << " curves\n"
              << vm.executed << " instructions, " << vm.event_count
              << " events, " << vm.unhandled.size()
              << " unhandled callback types\n";
  }
  if (eval || requested.empty()) {
    std::cout << "number=" << vm.stack[0]
              << "\nstring=" << std::quoted(to_utf8(vm.strings[0])) << '\n';
  }
  for (const auto &item : requested) {
    const auto id = key(item);
    if (id.starts_with('$') && vm.string_vars.contains(id.substr(1)))
      std::cout << item << "="
                << std::quoted(to_utf8(vm.string_vars.at(id.substr(1))))
                << '\n';
    else if (vm.locals.contains(id))
      std::cout << item << "=" << vm.locals.at(id) << '\n';
    else
      throw std::runtime_error("variable was never read or set: " + item);
  }
  std::map<std::string, std::size_t> missing(vm.unhandled.begin(),
                                             vm.unhandled.end());
  for (const auto &[name, calls] : missing)
    std::cerr << "unhandled (M.V." << name << ") x" << calls << '\n';
  return strict && !missing.empty() ? 3 : 0;
}
} // namespace

int main(int argc, char **argv) {
  try {
    openbus::platform::Arguments arguments(argc, argv);
    return run(argc, argv);
  } catch (const std::exception &e) {
    std::cerr << "omsi-core: " << e.what() << '\n';
    return 1;
  }
}
