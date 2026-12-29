#include "commands.hpp"
#include "platform/platform.hpp"
#ifdef OPENBUS_TIMETABLE_DESKTOP
#include "desktop.hpp"
#endif

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace openbus::timetable {
namespace {

void usage() {
  std::cout
      << R"(omsi-timetable --game-dir DIR [--map NAME] [--project FILE.omt] [actions]

  --map NAME               Choose an installed map, default Grundorf
  --chrono YYYY-MM-DD      Apply the selected timetable and station overlays
  --project FILE.omt       Open a saved draft, inferring map and Chrono date
  --stations               List installed station IDs and display names
  --next ID                Suggest the next station along each directed link
  --connect FROM TO        Print the shortest positive-distance station path
  --import-line NAME       Add an installed line to this project
  --import-trip NAME       Add an installed trip to this project
  --tracks                 List active installed track basenames
  --paths TILE             List directed motor lanes by tile index
  --markers TILE           List map stop objects by tile index
  --import-track NAME      Add an installed motor track to this project
  --next-path TRACK        Show motor lanes continuing the project track
  --track-stops TRACK      Show physical stops aligned with the project track
  --groups                 List active installed AI groups and member counts
  --import-group NAME      Add a weighted vehicle or depot group to the project
  --script FILE            Apply UTF-8 commands, one per line
  --command TEXT           Apply an edit command, may be repeated
  --show                   Print project tours, departures and timed profiles
  --validate               Check the edited project without writing
  --save FILE.omt          Save the validated project outside the installation
  --export NEW_DIR         Write authored definitions to a new folder
  --diagram LINE FILE.svg  Render a space-time diagram to a new file
  --reference TRIP         Choose a trip for the diagram's ordered station axis
  --service-day YYYY-MM-DD Filter the diagram by weekday, holidays and term
  --editor                 Open the graphical workbench in a desktop build
  --page NAME              Open tours, trips, diagram, checks, tracks or fleet
  --width N --height N     Set the editor window size
  --hidden --frames N      Render a bounded hidden editor session
  --capture NEW.png        Capture the final frame of a bounded session
  --help                   Show this reference and all edit commands

Set OPENBUS_DIR to supply the content folder without --game-dir.
The command line applies edits in argument order before validation or export.

)" << command_help();
}

Id id(std::string_view value, bool zero = false) {
  Id result = 0;
  auto [p, ec] =
      std::from_chars(value.data(), value.data() + value.size(), result);
  if (ec != std::errc{} || p != value.data() + value.size() ||
      (!zero && !result))
    throw std::invalid_argument(zero ? "expected a nonnegative index"
                                     : "expected a positive ID");
  return result;
}

void print_path(const TrackPath &path) {
  const auto &p = path.lane;
  std::cout << "tile=" << p.tile << " object=" << p.object << " slot=" << p.slot
            << " ordinal=" << path.ordinal << " length_m=" << p.length << '\n';
}

void show(const Project &project) {
  std::cout << "Map " << project.base().map_folder.filename().string() << "   "
            << project.lines.size() << " lines   " << project.trips.size()
            << " trips\n";
  for (const auto &track : project.tracks) {
    std::cout << "Track " << std::quoted(track.name)
              << " paths=" << track.paths.size() << '\n';
    for (std::size_t i = 0; i < track.paths.size(); ++i) {
      std::cout << "  " << i << "   ";
      print_path(track.paths[i]);
    }
  }
  for (const auto &group : project.ai.groups) {
    std::cout << "Group " << std::quoted(group.name) << ' '
              << (group.depot ? "depot" : "weighted")
              << " hof=" << std::quoted(group.hof) << '\n';
    for (std::size_t i = 0; i < group.members.size(); ++i) {
      const auto &m = group.members[i];
      std::cout << "  " << i << ' ' << std::quoted(m.file);
      if (group.depot)
        std::cout << " number=" << std::quoted(m.number)
                  << " plate=" << std::quoted(m.plate)
                  << " paint=" << std::quoted(m.paint) << " first=" << m.first
                  << " last=" << m.last;
      else
        std::cout << " weight=" << m.weight;
      std::cout << '\n';
    }
  }
  for (const auto &line : project.lines) {
    std::cout << "Line " << std::quoted(line.name) << ' '
              << (line.player ? "player" : "ai")
              << " priority=" << line.priority << '\n';
    for (std::size_t i = 0; i < line.tours.size(); ++i) {
      const auto &tour = line.tours[i];
      std::cout << "  tour " << i << ' ' << std::quoted(tour.name) << ' '
                << std::quoted(tour.group) << " days=" << tour.days << '\n';
      for (std::size_t j = 0; j < tour.trips.size(); ++j) {
        const auto &dep = tour.trips[j];
        std::cout << "    " << j << "   " << clock_label(dep.start) << "   "
                  << std::quoted(dep.trip) << " profile=" << dep.profile
                  << '\n';
      }
    }
  }
  for (const auto &trip : project.trips) {
    std::cout << "Trip " << std::quoted(trip.name) << "   " << trip.line
              << "   " << trip.destination;
    if (!trip.track.empty())
      std::cout << "   track=" << std::quoted(trip.track);
    std::cout << '\n';
    for (std::size_t i = 0; i < trip.profiles.size(); ++i) {
      const auto &profile = trip.profiles[i];
      std::cout << "  profile " << i << ' ' << std::quoted(profile.name)
                << " duration_s=" << profile.duration << '\n';
      const auto result = project.schedule({trip.name, i, 0});
      for (std::size_t j = 0; j < result.stops.size(); ++j) {
        const auto &row = result.stops[j];
        std::cout << "    " << j << "   " << row.object_id << "   "
                  << clock_label(row.arrival) << "   "
                  << clock_label(row.departure) << "   mode=" << row.stopping
                  << "   " << std::lround(row.distance) << " m   "
                  << to_utf8(row.name) << '\n';
      }
    }
  }
}

int run(int argc, char **argv) {
  fs::path root, source, save, output, diagram;
  std::string map, line, reference;
  std::optional<Date> date, service_day;
  bool dates = false, list = false, summary = false, validate = false,
       groups = false, tracks = false;
  std::optional<Id> paths, markers;
  std::string following, candidates;
#ifdef OPENBUS_TIMETABLE_DESKTOP
  bool editor = false, editor_args = false;
  DesktopOptions presentation;
#endif
  std::optional<Id> station;
  std::optional<std::pair<Id, Id>> route;
  std::vector<std::string> edits;
  if (argc == 1) {
    usage();
    return 0;
  }
  for (int i = 1; i < argc; ++i) {
    const std::string option = argv[i];
    const auto arg = [&]() -> std::string {
      if (++i >= argc || !*argv[i])
        throw std::invalid_argument("missing value after " + option);
      return argv[i];
    };
    if (option == "--help" || option == "-h") {
      usage();
      return 0;
    }
    if (option == "--game-dir")
      root = arg();
    else if (option == "--map")
      map = arg();
    else if (option == "--chrono") {
      date = parse_date(arg());
      dates = true;
    } else if (option == "--service-day")
      service_day = parse_date(arg());
    else if (option == "--project")
      source = arg();
    else if (option == "--save")
      save = arg();
    else if (option == "--export")
      output = arg();
    else if (option == "--diagram") {
      line = arg();
      diagram = arg();
    } else if (option == "--reference")
      reference = arg();
    else if (option == "--script")
      edits.push_back(read_text(arg()));
    else if (option == "--command")
      edits.push_back(arg());
    else if (option == "--import-trip" || option == "--import-line" ||
             option == "--import-group" || option == "--import-track") {
      std::ostringstream command;
      command << option.substr(2) << ' ' << std::quoted(arg());
      edits.push_back(command.str());
    } else if (option == "--stations")
      list = true;
    else if (option == "--groups")
      groups = true;
    else if (option == "--tracks")
      tracks = true;
    else if (option == "--paths")
      paths = id(arg(), true);
    else if (option == "--markers")
      markers = id(arg(), true);
    else if (option == "--next-path")
      following = arg();
    else if (option == "--track-stops")
      candidates = arg();
    else if (option == "--next")
      station = id(arg());
    else if (option == "--connect") {
      const auto from = id(arg());
      route = std::pair{from, id(arg())};
    } else if (option == "--show")
      summary = true;
    else if (option == "--validate")
      validate = true;
#ifdef OPENBUS_TIMETABLE_DESKTOP
    else if (option == "--editor")
      editor = true;
    else if (option == "--hidden") {
      presentation.hidden = true;
      editor_args = true;
    } else if (option == "--capture") {
      presentation.capture = arg();
      editor_args = true;
    } else if (option == "--frames") {
      presentation.frames = id(arg());
      editor_args = true;
    } else if (option == "--width") {
      presentation.width = static_cast<int>(id(arg()));
      editor_args = true;
    } else if (option == "--height") {
      presentation.height = static_cast<int>(id(arg()));
      editor_args = true;
    } else if (option == "--page") {
      editor_args = true;
      const auto page = key(arg());
      if (page == "tours")
        presentation.view.page = Page::Tours;
      else if (page == "trips")
        presentation.view.page = Page::Trips;
      else if (page == "diagram")
        presentation.view.page = Page::Diagram;
      else if (page == "checks")
        presentation.view.page = Page::Checks;
      else if (page == "tracks")
        presentation.view.page = Page::Tracks;
      else if (page == "fleet")
        presentation.view.page = Page::Fleet;
      else
        throw std::invalid_argument(
            "expected tours, trips, diagram, checks, tracks or fleet");
    }
#else
    else if (option == "--editor")
      throw std::invalid_argument("this build has no desktop workbench");
#endif
    else
      throw std::invalid_argument("unknown option " + option);
  }
  if (root.empty())
    if (const auto *folder = std::getenv("OPENBUS_DIR"); folder && *folder)
      root = folder;
  if (root.empty())
    throw std::invalid_argument("provide --game-dir DIR or set OPENBUS_DIR");
  const Content content(root);
  auto project =
      source.empty()
          ? Project::create(content,
                            fs::path("Maps") / (map.empty() ? "Grundorf" : map),
                            date)
          : Project::open(content, source);
  if (!source.empty() && !map.empty() &&
      key(project.base().map_folder.filename().string()) != key(map))
    throw std::invalid_argument(
        "selected map differs from the timetable project");
  if (dates && project.service_date() != date)
    throw std::invalid_argument(
        "selected Chrono date differs from the timetable project");
  for (const auto &edit : edits)
    timetable::apply(project, edit);
  const bool query = list || groups || station || route || tracks || markers ||
                     paths || !following.empty() || !candidates.empty();
#ifdef OPENBUS_TIMETABLE_DESKTOP
  if (editor) {
    if (query || summary || validate || !diagram.empty() || !output.empty())
      throw std::invalid_argument(
          "choose --editor or command-line reports and export");
    presentation.view.file = save.empty() ? source : save;
    presentation.view.dirty =
        !edits.empty() || (!source.empty() && !save.empty() && source != save);
    presentation.view.reference = reference;
    presentation.view.day = service_day;
    return desktop(content, std::move(project), presentation);
  }
  if (editor_args)
    throw std::invalid_argument("editor options require --editor");
#endif
  if (list)
    for (const auto &[stop, name] : project.base().station_names())
      std::cout << stop << '\t' << to_utf8(name) << '\n';
  if (groups)
    for (const auto &group : project.installed_groups().groups)
      std::cout << std::quoted(group.name) << '\t'
                << (group.depot ? "depot" : "weighted") << '\t'
                << group.members.size() << '\t' << std::quoted(group.hof)
                << '\n';
  if (tracks)
    for (const auto &file : project.base().definitions(".ttr"))
      std::cout << std::quoted(file.stem().string()) << '\n';
  if (paths)
    for (const auto &path : project.paths(*paths))
      print_path(path);
  if (markers)
    for (const auto &marker : project.markers(*markers))
      std::cout << marker.id << '\t' << std::quoted(marker.name)
                << " x=" << marker.position.x << " z=" << marker.position.z
                << " heading=" << marker.heading << '\n';
  if (!following.empty())
    for (const auto &path : project.next_paths(project.track(following)))
      print_path(path);
  if (!candidates.empty())
    for (const auto &stop : project.suggestions(project.track(candidates)))
      std::cout << stop.id << '\t' << std::quoted(stop.name)
                << " tile=" << stop.tile << " entry=" << stop.entry
                << " along_m=" << stop.along << " side_m=" << stop.lateral
                << " distance_m=" << stop.distance << '\n';
  if (station)
    for (const auto &next : project.next(*station))
      std::cout << next.id << '\t' << next.distance << " m\t" << next.name
                << '\n';
  if (route) {
    const auto ids = project.connect(route->first, route->second);
    std::cout << "stations";
    for (auto stop : ids)
      std::cout << ' ' << stop;
    std::cout << '\n';
  }
  if (!validate && query && !summary && source.empty() && save.empty() &&
      edits.empty() && diagram.empty() && output.empty())
    return 0;
  const auto issues = project.validate();
  bool blocked = false;
  for (const auto &issue : issues) {
    blocked |= issue.error;
    std::cerr << (issue.error ? "Error in " : "Warning in ") << issue.source
              << "   " << issue.message << '\n';
  }
  if (blocked)
    return 1;
  if (summary)
    show(project);
  if (!diagram.empty()) {
    const auto plot = project.diagram(line, reference, service_day);
    project.save_diagram(plot, diagram);
    std::cout << "Diagram " << diagram << " runs=" << plot.runs.size()
              << " rows=" << plot.rows.size() << " omitted=" << plot.omitted
              << " unmatched=" << plot.unmatched << '\n';
  } else if (!reference.empty() || service_day)
    throw std::invalid_argument(
        "--reference and --service-day require --diagram");
  if (!output.empty()) {
    project.export_data(output);
    std::cout << "Exported timetable definitions to " << output << '\n';
  }
  if (!save.empty()) {
    project.save(save);
    std::cout << "Project " << save
              << " revision=" << descriptor(content, save).revision << '\n';
  }
  std::cout << "Validated lines=" << project.lines.size()
            << " trips=" << project.trips.size()
            << " warnings=" << issues.size() << '\n';
  return 0;
}

} // namespace
} // namespace openbus::timetable

int main(int argc, char **argv) {
  try {
    openbus::platform::Arguments arguments(argc, argv);
    return openbus::timetable::run(argc, argv);
  } catch (const std::exception &e) {
    std::cerr << "omsi-timetable   " << e.what() << '\n';
    return 1;
  }
}
