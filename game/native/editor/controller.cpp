#include "controller.hpp"
#include "coordinates.hpp"
#include "platform/platform.hpp"
#include "survey.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace openbus::editor {
namespace {
struct Args {
  std::istringstream row;
  explicit Args(std::string_view command) : row(std::string(command)) {
    row.imbue(std::locale::classic());
  }
  bool more() {
    row >> std::ws;
    return !row.eof();
  }
  void end() {
    if (more())
      throw std::runtime_error("unexpected trailing arguments");
  }
  template <class T> T number() {
    T value{};
    if (!(row >> value) || !std::isfinite(static_cast<double>(value)))
      throw std::runtime_error("missing or invalid number");
    return value;
  }
  std::string text() {
    std::string value;
    if (!(row >> std::quoted(value)))
      throw std::runtime_error("expected a name or quoted text");
    return value;
  }
  Centre point() { return {number<float>(), number<float>()}; }
};
} // namespace

Controller::Controller(Workspace &w) : workspace(w) {
  if (!w.map().spawns.empty()) {
    const auto &s = w.map().spawns.front();
    if (w.map().tiles.at(s.tile).available()) {
      spawn(0);
      return;
    }
  }
  for (const auto &loc : w.map().tiles)
    if (loc.available()) {
      centre({loc.x, loc.z}, {loc.width * .5f, loc.width * .5f});
      return;
    }
  throw std::runtime_error("map has no available terrain");
}
void Controller::centre(TileId id, Centre point) {
  const auto i = workspace.index(id);
  (void)workspace.map().sample(i, point.x, point.z);
  tile = id;
  focus = point;
  selected.reset();
}
void Controller::reconcile() {
  selected.reset();
  try {
    (void)workspace.index(tile);
    return;
  } catch (const std::out_of_range &) {
  }
  for (const auto &location : workspace.map().tiles)
    if (location.available()) {
      centre({location.x, location.z},
             {location.width * .5f, location.width * .5f});
      return;
    }
  throw std::runtime_error("map has no available terrain");
}
void Controller::spawn(std::size_t entry) {
  const auto &s = workspace.map().spawns.at(entry);
  const auto width = workspace.map().tiles.at(s.tile).width;
  centre(workspace.tile_id(s.tile), {std::clamp(s.position.x, 0.f, width),
                                     std::clamp(s.position.z, 0.f, width)});
}
void Controller::choose(Site site) {
  (void)workspace.describe(site);
  selected = site;
  tile = site.tile;
}
Site Controller::selection() const {
  if (!selected)
    throw std::runtime_error("select scenery first");
  return *selected;
}
void Controller::status(std::ostream &out) const {
  const auto &state = workspace.history();
  out << "map=" << std::quoted(platform::utf8(state.folder.filename()))
      << " tile=" << tile.x << ',' << tile.z << " focus=" << focus.x << ','
      << focus.z << " undo=" << state.cursor
      << " redo=" << state.steps.size() - state.cursor
      << " vertices=" << state.active.terrain.size()
      << " placements=" << state.active.scenery.size()
      << " paint=" << state.active.paint.size()
      << " dirty=" << workspace.dirty()
      << " new_tiles=" << state.active.tiles.size()
      << " layers=" << state.layers.size()
      << " detached=" << state.active.detach.size();
  if (selected)
    out << " selected=" << selected->id << '/' << selected->repetition;
  out << '\n';
}

std::string_view commands() {
  return R"(Commands use tile coordinates, metres and clockwise degrees
  status | history | tiles | spawns | undo | redo
  origin [LAT LON [HEIGHT]]     Show or set the geographic origin of a local map
  origin clear                  Remove the local conversion
  geo [X Z [Y]]                 Show world tile and geographic coordinates
  locate LAT LON [ELEVATION]    Convert to local coordinates and focus if available
  convert LAT LON [HEIGHT]     Validate and project a local map to the world grid
  atlas [WORLD_X WORLD_Z]       List projected tiles or inspect a target
  world-grid on|off             Preview the projected terrain grid
  coverage [tile|map]           Report world extents and elevation range
  profile WORLD_X WORLD_Z       Sample the projected terrain and report gaps
  properties                    Print map display name and description
  title "Display name"          Change the display name in this project
  description ["line 1" ...]    Set description lines, no lines clears it
  newtile TX TZ HEIGHT          Add terrain at an unoccupied grid position
  tile TX TZ                    Open map grid coordinates
  spawn INDEX                   Centre on a zero-based entry
  focus X Z                     Set the initial desktop focus
  preview day|night             Set desktop lighting without changing the journal
  sample X Z                    Print interpolated terrain height and normal
  vertex COL ROW HEIGHT         Set a grid vertex (0 through 60)
  raise X Z RADIUS METRES       Positive raise or negative lower
  level X Z RADIUS HEIGHT       Blend toward a target elevation
  smooth X Z RADIUS STRENGTH    Smooth terrain with strength 0 to 1
  layers                        List ground textures on this map
  textures ["filter"]           Search available Texture/ paths
  layer add "MAIN" "DETAIL" REPEATS DETAIL_REPEATS [PIXELS]
  layer set INDEX "MAIN" "DETAIL" REPEATS DETAIL_REPEATS [PIXELS]
                                Use "" to omit detail and 64..1024 for mask size
  paint INDEX X Z RADIUS [A]    Paint ground texture with opacity A (default 1)
  erase X Z RADIUS [A]          Reveal the original ground (default 1)
  assets ["filter"]             Search installed SCO paths
  objects ["filter"]            List current tile placements
  find "text" | find "#ID"      Search map paths, labels or an exact ID
  validate [tile|map]           Check references, terrain seams and duplicate IDs
  crossing X Z Y HEADING ARMS APPROACH [level]   Generate a T or four-way junction
  optimise [tile|map] [apply]   Preview or hide exact duplicate scenery
  lane ID PATH fwd|rev speed KMH | priority N | close | open | auto | reset
  lane ID PATH fwd|rev link TARGET PATH fwd|rev
  lane ID PATH fwd|rev only TARGET PATH fwd|rev [TARGET PATH fwd|rev ...]
  reset-lanes                   Restore all automatic lane rules on this tile
  roads | lanes                 List splines or matching motor lane ends
  road FILE X Z Y HEADING LENGTH RADIUS RISE [SNAP [GRADE_IN GRADE_OUT]]
  reshape ID X Z Y HEADING LENGTH RADIUS RISE [SNAP [GRADE_IN GRADE_OUT]]
  junction FILE X Z Y HEADING [SNAP]
  Append "join ID TARGET_LANE LOCAL_LANE" after snap (and grades for roads)
  bake DIR                      Export a fresh OMSI map directory
  links [tile|map]              Locate absent spline predecessors and successors
  trim-links [tile|map]         Detach only the invalid spline references
  tracks [tile|map]             Locate missing timetable paths and disconnected links
  seams [tile|map]              Preview terrain edge mismatches over 1 mm
  stitch [tile|map]             Copy edge heights in one undoable project step
  dependencies [tile|map] ["filter"]
                                Inventory scenery, roads, meshes and images
  lightmaps [tile|map]          Rebuild lamp fields in memory and compare
  palette "PATH.sco"            Choose the placement brush
  add "PATH.sco" X Z [LIFT [YAW]]
  select ID [REPETITION]        Select existing or added scenery
  move X Z [LIFT [YAW]]         Set position and optional offsets
  turn DEGREES | lift METRES    Apply relative rotation or height
  label SLOT "text"             Replace one zero-based text slot
  hide | show                   Change selection visibility
)";
}
void Controller::execute(std::string_view command, std::ostream &out) {
  if (command.size() > 16384)
    throw std::runtime_error("command too long");
  Args args(command);
  if (!args.more() || args.row.peek() == '#')
    return;
  const auto cmd = key(args.text());
  auto &w = workspace;
  if (cmd == "help") {
    args.end();
    out << commands();
  } else if (cmd == "crossing") {
    auto p = args.point();
    float y = args.number<float>(), heading = args.number<float>();
    int arms = args.number<int>();
    float approach = args.number<float>();
    const bool level = args.more();
    if (level && key(args.text()) != "level")
      throw std::runtime_error("expected level");
    args.end();
    w.crossing(tile, {p.x, y, p.z}, heading, arms, approach, level);
    out << w.history().steps.back().title << '\n';
  } else if (cmd == "optimise") {
    auto area = args.more() ? key(args.text()) : "tile";
    if (area != "map" && area != "tile")
      throw std::runtime_error("expected tile or map");
    bool apply = args.more();
    if (apply && key(args.text()) != "apply")
      throw std::runtime_error("expected apply");
    args.end();
    w.optimise(area == "map" ? std::nullopt : std::optional{tile}, apply, out);
  } else if (cmd == "bake") {
    auto path = platform::path(args.text());
    args.end();
    w.bake(path);
    out << "Baked " << platform::utf8(path) << '\n';
  } else if (cmd == "reset-lanes") {
    args.end();
    w.reset_lanes(tile);
  } else if (cmd == "lane") {
    auto read_id = [&] {
      auto object = args.number<uint32_t>();
      int path = args.number<int>();
      auto dir = key(args.text());
      if (dir != "fwd" && dir != "rev")
        throw std::runtime_error("Expected fwd or rev");
      return world::LaneId{w.index(tile), object, path, dir == "rev"};
    };
    auto id = read_id();
    auto rule = w.settings(id);
    auto action = key(args.text());
    if (action == "speed")
      rule.speed = args.number<int>();
    else if (action == "priority")
      rule.priority = args.number<int>();
    else if (action == "close" || action == "open")
      rule.closed = action == "close";
    else if (action == "auto")
      rule.exits.clear();
    else if (action == "reset")
      rule = {};
    else if (action == "link") {
      auto target = read_id();
      args.end();
      w.connect_lanes(id, target);
      return;
    } else if (action == "only") {
      rule.exits.clear();
      const auto &graph = w.motor_graph(tile);
      if (!graph.contains(id))
        throw std::runtime_error("Unknown incoming lane");
      do {
        auto target = read_id();
        std::optional<world::LaneId> match;
        for (auto k : graph.at(id).exits)
          if (k.object == target.object && k.path == target.path &&
              k.reverse == target.reverse) {
            if (match)
              throw std::runtime_error("Ambiguous lane");
            match = k;
          }
        if (!match)
          throw std::runtime_error("Exit is disconnected");
        rule.exits.push_back(*match);
      } while (args.more());
    } else
      throw std::runtime_error("Unknown lane operation");
    args.end();
    w.configure(id, rule);
    out << "Lane " << id.object << "/" << id.path << " updated\n";
  } else if (cmd == "roads" || cmd == "lanes") {
    args.end();
    if (cmd == "lanes")
      w.lanes(tile, out);
    else
      for (auto &s : w.load(w.index(tile)).splines)
        out << s.id << " "
            << platform::utf8(s.file.lexically_relative(w.content().root()))
            << " XZY " << s.start.x << " " << s.start.z << " " << s.start.y
            << " heading " << s.heading << " length " << s.length << " radius "
            << s.radius << '\n';
  } else if (cmd == "road" || cmd == "junction" || cmd == "reshape") {
    detail::Road r;
    r.tile = tile;
    r.junction = cmd == "junction";
    if (cmd == "reshape")
      r = w.segment(tile, args.number<uint32_t>());
    else
      r.file = platform::path(args.text());
    auto value = [&] { return args.number<float>(); };
    r.start.x = value();
    r.start.z = value();
    r.start.y = value();
    r.heading = value();
    if (!r.junction) {
      r.length = value();
      r.radius = value();
      r.rise = value();
    }
    float snap = args.more() ? value() : 0.f;
    if (!r.junction && args.more()) {
      r.grade_in = value();
      r.grade_out = value();
    }
    std::optional<Workspace::Join> join;
    if (args.more()) {
      if (key(args.text()) != "join")
        throw std::runtime_error("expected join ID TARGET_LANE LOCAL_LANE");
      join = Workspace::Join{args.number<uint32_t>(), args.number<int>(),
                             args.number<int>()};
    }
    args.end();
    auto id = w.road(r, snap, join);
    out << "Road " << id << '\n';
  } else if (cmd == "status") {
    args.end();
    status(out);
  } else if (cmd == "history") {
    args.end();
    const auto &data = w.history();
    for (std::size_t i = 0; i < data.steps.size(); ++i)
      out << (i < data.cursor ? "* " : "- ") << i + 1 << ' '
          << data.steps[i].title << " edits=" << data.steps[i].size() << '\n';
  } else if (cmd == "origin") {
    if (args.more()) {
      if (args.row.peek() == 'c' || args.row.peek() == 'C') {
        if (key(args.text()) != "clear")
          throw std::runtime_error("expected clear or coordinates");
        args.end();
        w.origin({});
      } else {
        const Geographic point{args.number<double>(), args.number<double>(),
                               args.more() ? args.number<double>() : 0};
        args.end();
        w.origin(point);
      }
    }
    describe_origin(w, out);
  } else if (cmd == "geo") {
    const bool specified = args.more();
    const auto x = specified ? args.number<double>() : focus.x;
    const auto z = specified ? args.number<double>() : focus.z;
    const auto y =
        args.more() ? std::optional{args.number<double>()} : std::nullopt;
    args.end();
    describe_point(w, tile, x, z, y, out);
  } else if (cmd == "locate") {
    const auto latitude = args.number<double>(),
               longitude = args.number<double>();
    const bool altitude = args.more();
    const auto y = altitude ? args.number<double>() : 0;
    args.end();
    locate(*this, {latitude, longitude, y}, altitude, out);
  } else if (cmd == "convert") {
    const Geographic origin{args.number<double>(), args.number<double>(),
                            args.more() ? args.number<double>() : 0};
    args.end();
    w.convert(origin);
    projected = true;
    describe_atlas(w, {}, out);
  } else if (cmd == "atlas") {
    std::optional<TileId> target;
    if (args.more())
      target = TileId{args.number<int>(), args.number<int>()};
    args.end();
    describe_atlas(w, target, out);
  } else if (cmd == "world-grid") {
    const auto mode = key(args.text());
    args.end();
    if (mode != "on" && mode != "off")
      throw std::runtime_error("expected on or off");
    if (mode == "on" && !w.projection())
      throw std::runtime_error("set an origin first");
    projected = mode == "on";
    out << "world-grid=" << mode << '\n';
  } else if (cmd == "coverage") {
    const auto scope = args.more() ? key(args.text()) : "map";
    args.end();
    if (scope != "tile" && scope != "map")
      throw std::runtime_error("expected tile or map");
    coverage(w, scope == "tile" ? std::optional{tile} : std::nullopt, out);
  } else if (cmd == "profile") {
    const TileId target{args.number<int>(), args.number<int>()};
    args.end();
    profile(w, target, out);
  } else if (cmd == "properties") {
    args.end();
    out << "title " << std::quoted(w.map().friendly_name) << "\ndescription";
    for (const auto &line : w.map().description)
      out << ' ' << std::quoted(line);
    out << '\n';
  } else if (cmd == "title") {
    auto title = args.text();
    args.end();
    w.properties(std::move(title), std::nullopt);
  } else if (cmd == "description") {
    std::vector<std::string> lines;
    while (args.more())
      lines.push_back(args.text());
    w.properties(std::nullopt, std::move(lines));
  } else if (cmd == "newtile") {
    TileId id{args.number<int>(), args.number<int>()};
    const auto height = args.number<float>();
    args.end();
    w.create_tile(id, height);
    const auto width = w.map().tiles.at(w.index(id)).width;
    centre(id, {width * .5f, width * .5f});
  } else if (cmd == "tiles") {
    args.end();
    for (const auto &item : w.map().tiles)
      out << item.x << ' ' << item.z << ' ' << item.filename
          << " width=" << item.width << " terrain=" << item.available()
          << " generated=" << item.generated << '\n';
  } else if (cmd == "spawns") {
    args.end();
    std::size_t i = 0;
    for (const auto &item : w.map().spawns)
      out << i++ << ' ' << item.name << " x=" << item.position.x
          << " z=" << item.position.z << '\n';
  } else if (cmd == "tile") {
    TileId id{args.number<int>(), args.number<int>()};
    args.end();
    const auto width = w.map().tiles.at(w.index(id)).width;
    centre(id, {width * .5f, width * .5f});
  } else if (cmd == "spawn") {
    const auto n = args.number<int>();
    args.end();
    if (n < 0)
      throw std::runtime_error("negative entry index");
    spawn(static_cast<std::size_t>(n));
  } else if (cmd == "sample" || cmd == "focus") {
    const auto p = args.point();
    args.end();
    if (cmd == "focus")
      centre(tile, p);
    else {
      const auto h = w.map().sample(w.index(tile), p.x, p.z);
      out << "height=" << h.elevation << " normal=" << h.normal.x << ','
          << h.normal.y << ',' << h.normal.z << '\n';
    }
  } else if (cmd == "vertex" || cmd == "raise" || cmd == "level" ||
             cmd == "smooth") {
    auto p = args.point();
    const auto radius = cmd == "vertex" ? 0.f : args.number<float>();
    const auto amount = args.number<float>();
    args.end();
    if (cmd == "vertex") {
      const float width = w.map().tiles.at(w.index(tile)).width;
      if (p.x != std::round(p.x) || p.z != std::round(p.z))
        throw std::runtime_error("expected integer vertex coordinates");
      p.x = p.x / TerrainGrid::cells * width;
      p.z = p.z / TerrainGrid::cells * width;
    }
    const auto mode = cmd == "raise"    ? Brush::Raise
                      : cmd == "smooth" ? Brush::Smooth
                                        : Brush::Level;
    w.sculpt(tile, std::span{&p, 1}, radius, mode, amount);
  } else if (cmd == "layers") {
    args.end();
    std::size_t n = 0;
    for (const auto &layer : w.history().layers) {
      out << "layer=" << n << " texture=";
      if (layer.texture.empty())
        out << "unavailable";
      else
        out << std::quoted(platform::utf8(
            layer.texture.lexically_relative(w.content().root())));
      out << " scale=" << layer.scale << " detail_scale=" << layer.detail_scale
          << " detail="
          << std::quoted(platform::utf8(
                 layer.detail.lexically_relative(w.content().root())))
          << " log2=" << layer.resolution_log2
          << " pixels=" << w.history().resolution.at(n++) << '\n';
    }
  } else if (cmd == "layer") {
    const auto mode = key(args.text());
    std::optional<std::size_t> slot;
    if (mode == "set")
      slot = args.number<std::size_t>();
    else if (mode != "add")
      throw std::runtime_error("expected layer add or layer set INDEX");
    detail::Ground layer;
    layer.texture = platform::path(args.text());
    layer.detail = platform::path(args.text());
    layer.scale = args.number<float>();
    layer.detail_scale = args.number<float>();
    if (args.more())
      layer.resolution = args.number<int>();
    else if (slot)
      layer.resolution = w.ground(*slot).resolution;
    args.end();
    const auto result = w.ground(slot, std::move(layer));
    out << "layer=" << result << '\n';
  } else if (cmd == "textures") {
    const auto filter = args.more() ? args.text() : std::string{};
    args.end();
    for (const auto &file : w.textures(filter))
      out << platform::utf8(file) << '\n';
  } else if (cmd == "paint" || cmd == "erase") {
    const int index = cmd == "paint" ? args.number<int>() : -1;
    if (cmd == "paint" && index < 0)
      throw std::runtime_error("expected a nonnegative texture layer");
    const auto point = args.point();
    const float radius = args.number<float>();
    const float opacity = args.more() ? args.number<float>() : 1.f;
    args.end();
    w.paint(tile, std::span{&point, 1}, radius, index, opacity);
  } else if (cmd == "objects" || cmd == "assets") {
    const auto filter = args.more() ? key(args.text()) : std::string{};
    args.end();
    if (cmd == "assets") {
      for (const auto &file : w.catalogue(filter))
        out << platform::utf8(file) << '\n';
    } else {
      const auto region = w.load(w.index(tile));
      for (const auto &object : region.objects) {
        if (object.editor_only)
          continue;
        const auto name =
            platform::utf8(object.file.lexically_relative(w.content().root()));
        if (key(name).find(filter) == std::string::npos)
          continue;
        const auto p = object.transform.point({});
        out << "id=" << object.id << " repetition=" << object.repetition
            << " x=" << p.x << " z=" << p.z << " y=" << p.y << ' '
            << std::quoted(name) << '\n';
      }
      for (const auto &text : region.warnings)
        if (text.starts_with("Project "))
          out << "warning " << text << '\n';
    }
  } else if (cmd == "preview") {
    const auto mode = key(args.text());
    args.end();
    if (mode != "day" && mode != "night")
      throw std::runtime_error("expected day or night");
    night = mode == "night";
    out << "preview=" << mode << '\n';
  } else if (cmd == "find") {
    const auto filter = args.text();
    args.end();
    survey(w, {}, Survey::Find, filter, out);
  } else if (cmd == "tracks" || cmd == "seams" || cmd == "stitch" ||
             cmd == "links" || cmd == "trim-links") {
    const auto scope = args.more() ? key(args.text()) : "tile";
    if (scope != "map" && scope != "tile")
      throw std::runtime_error("expected tile or map");
    args.end();
    const auto owner = scope == "tile" ? std::optional{tile} : std::nullopt;
    if (cmd == "tracks")
      tracks(w, owner, out);
    else if (cmd == "links" || cmd == "trim-links")
      w.links(owner, cmd == "trim-links", out);
    else
      w.stitch(owner, cmd == "stitch", out);
  } else if (cmd == "validate" || cmd == "dependencies" || cmd == "lightmaps") {
    const auto scope = args.more() ? key(args.text()) : "tile";
    if (scope != "map" && scope != "tile")
      throw std::runtime_error("expected tile or map");
    const auto filter =
        cmd == "dependencies" && args.more() ? args.text() : std::string{};
    args.end();
    const auto mode = cmd == "validate"    ? Survey::Validate
                      : cmd == "lightmaps" ? Survey::Lightmaps
                                           : Survey::Dependencies;
    survey(w, scope == "tile" ? std::optional{tile} : std::nullopt, mode,
           filter, out);
  } else if (cmd == "palette") {
    const auto path = platform::path(args.text());
    args.end();
    palette = w.model_path(path).lexically_relative(w.content().root());
  } else if (cmd == "select") {
    const auto id = args.number<std::int64_t>();
    if (id < 1 || id > std::numeric_limits<std::uint32_t>::max())
      throw std::runtime_error("invalid scenery id");
    const auto rep = args.more() ? args.number<int>() : 0;
    args.end();
    choose({tile, static_cast<std::uint32_t>(id), rep});
    const auto value = w.describe(*selected);
    out << "selected=" << selected->id << " x=" << value.x << " z=" << value.z
        << " lift=" << value.lift << " yaw=" << value.yaw
        << " hidden=" << value.hidden
        << " file=" << std::quoted(platform::utf8(value.file)) << '\n';
  } else if (cmd == "add" || cmd == "move") {
    const auto path = cmd == "add" ? platform::path(args.text()) : fs::path{};
    const auto point = args.point();
    const auto old =
        cmd == "move" ? w.describe(selection()) : detail::Scenery{};
    const auto lift = args.more() ? args.number<float>() : old.lift;
    const auto yaw = args.more() ? args.number<float>() : old.yaw;
    args.end();
    const Point3 position{point.x, lift, point.z};
    if (cmd == "move")
      w.pose(selection(), position, yaw);
    else {
      selected = w.add(tile, path, position, yaw);
      palette = path;
      out << "added=" << selected->id << '\n';
    }
  } else if (cmd == "turn" || cmd == "lift") {
    const auto delta = args.number<float>();
    args.end();
    auto item = w.describe(selection());
    if (cmd == "turn")
      item.yaw += delta;
    else
      item.lift += delta;
    w.pose(selection(), {item.x, item.lift, item.z}, item.yaw);
  } else if (cmd == "label") {
    const int slot = args.number<int>();
    const auto value = args.text();
    args.end();
    w.label(selection(), slot, value);
  } else if (cmd == "hide" || cmd == "show") {
    args.end();
    w.hidden(selection(), cmd == "hide");
  } else if (cmd == "undo" || cmd == "redo") {
    args.end();
    if (cmd == "undo")
      w.undo();
    else
      w.redo();
    reconcile();
  } else
    throw std::runtime_error("unknown editor command " + cmd);
}

void Controller::batch(std::istream &input, std::ostream &out) {
  std::string command;
  std::size_t line = 1, bytes = 0;
  try {
    for (char c{}; input.get(c);) {
      if (++bytes > detail::max_bytes || command.size() > 16384 || c == '\0')
        throw std::runtime_error("invalid or oversized command stream");
      if (c != '\n')
        command += c;
      else {
        execute(command, out);
        command.clear();
        ++line;
      }
    }
    if (!input.eof())
      throw std::runtime_error("error reading commands");
    if (!command.empty())
      execute(command, out);
  } catch (const std::exception &e) {
    throw std::runtime_error("batch line " + std::to_string(line) + ": " +
                             e.what());
  }
}
} // namespace openbus::editor
