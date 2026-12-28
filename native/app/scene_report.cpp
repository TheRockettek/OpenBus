#include "scene_report.hpp"
#include "command_menu.hpp"

#include "presentation.hpp"
#include "render/plan.hpp"
#include "user_files.hpp"

#include <charconv>
#include <cmath>
#include <iostream>
#include <sstream>
#include <tuple>

namespace openbus::app {
namespace {
constexpr std::string_view header = R"({"schema":"omsi-native-scene/v1",)";
constexpr std::size_t row_limit = 100000, report_limit = 128u * 1024u * 1024u;

void quoted(std::ostream &out, std::string_view text) {
  // Keep authored UTF-8. Malformed filenames are still safe to inspect.
  bool utf8 = true;
  try {
    (void)from_utf8(text);
  } catch (const std::exception &) {
    utf8 = false;
  }
  constexpr char hex[] = "0123456789abcdef";
  out << '"';
  for (char raw : text) {
    const auto c = static_cast<unsigned char>(raw);
    if (c == '\\' || c == '"')
      out << '\\' << raw;
    else if (c < 32 || (!utf8 && c >= 128))
      out << "\\u00" << hex[c >> 4] << hex[c & 15];
    else
      out << raw;
  }
  out << '"';
}

std::string relative_name(const Session &sim, const fs::path &file) {
  if (!file.is_absolute())
    return file.generic_string();
  const auto local = file.lexically_relative(sim.content.root());
  if (local.empty() || *local.begin() == "..")
    return file.filename().string();
  return local.generic_string();
}
std::string local_message(const Session &sim, std::string text) {
  const auto root = sim.content.root().string();
  if (!root.empty())
    for (auto i = text.find(root); i != text.npos; i = text.find(root, i + 6))
      text.replace(i, root.size(), "<game>");
  return text;
}
void summary(SceneTable &out, const Session &sim, const Presentation &scene,
             const render::Frame &f) {
  render::Planner planner;
  const auto &plan = planner.prepare(f);
  const auto stats = plan.stats();
  const auto report = render::inspect(f, plan);
  const auto actors = scene.actor_cache();
  const auto traffic = sim.landscape.traffic.stats();
  const auto &m = sim.bus->machine();
  const auto &s = sim.state();
  out.columns = {"measure", "value", "unit"};
  auto add = [&](std::string_view measure, Cell value,
                 std::string_view unit = "") {
    out.add({measure, std::move(value), unit});
  };
  add("tick", sim.frame, "20 ms");
  add("date", date_string(s.date));
  add("clock", clock_string(s.time, true));
  add("map", relative_name(sim, sim.selection.map));
  add("bus", relative_name(sim, sim.selection.vehicle.bus));
  add("body", scene.body_source());
  add("view", view_name(scene.cameras.view));
  add("initial_load", sim.initial_load);
  add("current_load", sim.route.onboard);
  add("width", f.width, "px");
  add("height", f.height, "px");
  add("draws", f.draws.size());
  add("visible", stats.visible);
  add("culled", stats.culled);
  add("opaque", plan.main.opaque.size(), "packets");
  add("transparent", plan.main.transparent.size(), "packets");
  add("triangles", stats.triangles);
  add("shadow_calls", plan.casters.size());
  add("shadow_triangles", report.shadow_triangles);
  add("mirror_calls", report.mirror_calls);
  add("mirror_triangles", stats.mirror_triangles);
  add("unique_meshes", report.meshes);
  add("vertices", report.vertices);
  add("indices", report.indices);
  add("mesh_bytes", report.mesh_bytes, "bytes");
  add("generated_images", report.images);
  add("image_bytes", report.image_bytes, "bytes");
  add("external_textures", report.external_textures);
  add("night_surfaces", report.night_surfaces);
  add("cab_interactions", scene.interaction_count());
  add("actor_rigs", actors.rigs);
  add("actor_unavailable", actors.unavailable);
  add("actor_poses", actors.poses);
  add("actor_bytes", actors.geometry_bytes, "bytes");
  add("actor_hits", actors.hits);
  add("actor_builds", actors.builds);
  add("actor_evictions", actors.evictions);
  add("traffic_lanes", traffic.lanes);
  add("traffic_connections", traffic.connections);
  add("traffic_sources", traffic.sources);
  add("traffic_exits", traffic.exits);
  add("traffic_signals", traffic.signals);
  add("traffic_agents", sim.landscape.traffic.agents().size());
  add("scheduled_buses", sim.scheduled.buses().size());
  add("scheduled_trains", sim.scheduled.trains().size());
  add("bus_models", scene.service_count());
  add("bus_substitutes", scene.service_substitutes());
  add("rail_models", scene.rail_models());
  add("rail_substitutes", scene.rail_substitutes());
  add("engine_on", s.engine_on);
  add("traction_ready", s.traction_ready);
  add("speed", s.speed, "m/s");
  add("distance", s.distance, "m");
  add("sun_altitude", f.environment.sun_altitude, "deg");
  add("light", f.environment.light.y, "direct green multiplier");
  add("script_instructions", m.executed);
  add("script_events", m.event_count);
  add("unhandled_kinds", m.unhandled.size());
}
void textures(SceneTable &out, const Session &sim, const render::Frame &f) {
  // References, not GPU cache residency. Count distinct slot assignments.
  std::map<std::pair<fs::path, std::string_view>, std::size_t> uses;
  auto add = [&](const fs::path &path, std::string_view role) {
    if (!path.empty())
      ++uses[{path, role}];
  };
  const auto &e = f.environment;
  if (e.sky_enabled) {
    add(e.sky_base, "sky");
    add(e.sky_overlay, "sky");
    add(e.moon_texture, "moon");
    add(e.sun_texture, "sun");
    add(e.cloud_texture, "clouds");
  }
  if (e.rain > .001f)
    add(e.precipitation_texture, "precipitation");
  for (const auto &d : f.draws) {
    if (d.ground_light)
      add(d.ground_light->image, "ground");
    for (std::size_t i = 0; i < d.mesh->materials.size(); ++i) {
      add(d.material(i).texture, "base");
      if (d.material_bindings().empty())
        continue;
      const auto &b = d.material_bindings().at(i);
      add(b.light_map, "light");
      add(b.night_map, "night");
      for (const auto &map : b.extra_light_maps)
        add(map, "light");
      add(b.environment, "reflection");
      add(b.environment_mask, "reflection_mask");
      add(b.bump_map, "bump");
      add(b.transparency, "opacity");
      add(b.detail_map, "detail");
      add(b.coverage_mask, "coverage");
    }
  }
  out.columns = {"slot", "uses", "storage", "path", "width", "height"};
  for (const auto &[ref, n] : uses) {
    const auto &[path, role] = ref;
    const auto image = f.images.find(path);
    const auto mirror =
        std::find_if(f.mirrors.begin(), f.mirrors.end(),
                     [&](const auto &m) { return m.texture == path; });
    int w = 0, h = 0;
    std::string storage;
    if (image != f.images.end()) {
      storage = "generated";
      w = image->second->width;
      h = image->second->height;
    } else if (mirror != f.mirrors.end()) {
      storage = "mirror";
      w = mirror->width;
      h = mirror->height;
    } else if (path.is_absolute()) {
      std::error_code ec;
      storage = fs::is_regular_file(path, ec) ? "file" : "missing";
    } else
      storage = "virtual";
    out.add({role, n, storage, relative_name(sim, path), w, h});
  }
}
void audio_stats(SceneTable &out, const audio::Stats *a) {
  out.columns = {"measure", "value"};
  out.add({"mixer", a ? "connected" : "absent"});
  if (!a)
    return;
  out.add({"nodes", a->nodes});
  out.add({"loaded", a->loaded});
  out.add({"missing", a->missing});
  out.add({"active", a->active});
  out.add({"events", a->events});
  out.add({"dropped", a->dropped});
  out.add({"spoken", a->spoken});
  out.add({"speech_missing", a->speech_missing});
  out.add({"speech_dropped", a->speech_dropped});
  out.add({"trailer_nodes", a->trailer_nodes});
  out.add({"traffic_nodes", a->traffic_nodes});
  out.add({"nearby", a->nearby});
  out.add({"footsteps", a->footsteps});
  out.add({"steps_dropped", a->steps_dropped});
  out.add({"announcements", a->announcements});
  out.add({"announcement_fallbacks", a->announcement_fallbacks});
  out.add({"decoded_bytes", a->bytes});
  out.add({"mixed_frames", a->frames});
  out.add({"profiles", a->profiles});
  out.add({"profile_errors", a->profile_errors});
  out.add({"rail_nearby", a->rail_nearby});
  out.add({"scripted_nearby", a->scripted_nearby});
  out.add({"traffic_script_calls", a->traffic_script_calls});
  out.add({"traffic_script_errors", a->traffic_script_errors});
  out.add({"traffic_active", a->traffic_active});
  out.add({"walkers_nearby", a->walkers_nearby});
  out.add({"outdoor_steps", a->outdoor_steps});
  out.add({"ambient_profiles", a->ambient_profiles});
  out.add({"ambient_errors", a->ambient_errors});
  out.add({"ambient_skipped", a->ambient_skipped});
  out.add({"ambient_nearby", a->ambient_nearby});
  out.add({"ambient_scripted", a->ambient_scripted});
  out.add({"ambient_script_calls", a->ambient_script_calls});
  out.add({"ambient_script_errors", a->ambient_script_errors});
  out.add({"ambient_events", a->ambient_events});
  out.add({"ambient_active", a->ambient_active});
  out.add({"ambient_replacements", a->ambient_replacements});
  out.add({"traffic_horns", a->traffic_horns});
}
} // namespace

Cell::Cell(double value) : literal(true) {
  if (!std::isfinite(value)) {
    text = "null";
    return;
  }
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof buffer, value,
                                    std::chars_format::general, 9);
  if (result.ec != std::errc{})
    throw std::runtime_error("number cannot be displayed");
  text.assign(buffer, result.ptr);
}
void Cell::json(std::ostream &out) const {
  if (literal)
    out << text;
  else
    quoted(out, std::string_view(text));
}
void SceneTable::add(std::vector<Cell> row) {
  if (row.size() != columns.size())
    throw std::logic_error("scene table row length differs");
  if (rows.size() >= row_limit)
    ++omitted;
  else
    rows.push_back(std::move(row));
}
void SceneTable::write(std::ostream &out) const {
  out << "{\"columns\":[";
  bool first = true;
  for (auto c : columns) {
    if (!first)
      out << ',';
    quoted(out, c);
    first = false;
  }
  out << "],\"omitted\":" << omitted << ",\"rows\":[";
  first = true;
  for (const auto &row : rows) {
    if (!first)
      out << ',';
    out << "\n[";
    bool start = true;
    for (const auto &c : row) {
      if (!start)
        out << ',';
      c.json(out);
      start = false;
    }
    out << ']';
    first = false;
  }
  out << "]}";
}

SceneTable inspect_table(TableId table, const Session &sim,
                         const Presentation &scene, const render::Frame &frame,
                         const audio::Stats *sound) {
  SceneTable out;
  const auto &landscape = sim.landscape;
  const auto &bus = static_cast<const vehicle::Bus &>(*sim.bus);
  switch (table) {
  case TableId::Summary:
    summary(out, sim, scene, frame);
    break;
  case TableId::Textures:
    textures(out, sim, frame);
    break;
  case TableId::Audio:
    audio_stats(out, sound);
    break;
  case TableId::Layers: {
    out.columns = {"layer", "enabled", "source", "kept", "description"};
    auto before = scene.source_counts(frame),
         after = render::count_layers(frame);
    for (std::size_t i = 0; i < render::layers.size(); ++i)
      out.add({render::layers[i].key, !sim.options.hidden_layers[i], before[i],
               after[i], render::layers[i].description});
    break;
  }
  case TableId::Geometry: {
    out.columns = {"layer", "id", "parts", "triangles", "mesh",   "vertices",
                   "x",     "y",  "z",     "ground",    "caster", "parent"};
    std::map<const Mesh *, std::size_t> meshes;
    for (const auto &d : frame.draws) {
      auto [it, fresh] = meshes.try_emplace(d.mesh.get(), meshes.size());
      const auto p = d.world.point({});
      std::size_t triangles = 0;
      for (const auto &part : d.mesh->parts)
        triangles += part.index_count / 3;
      const auto parent =
          d.source.parent == render::Layer::Other
              ? std::string_view{}
              : render::layers.at(render::index(d.source.parent)).key;
      out.add({render::layers.at(render::index(d.source.layer)).key,
               d.source.id, d.mesh->parts.size(), triangles, it->second,
               d.mesh->vertices.size(), p.x, p.y, p.z, d.ground, d.casts_shadow,
               parent});
    }
    break;
  }
  case TableId::Objects: {
    out.columns = {"id", "tile", "kind",   "file",   "x",
                   "y",  "z",    "parent", "signal", "editor_only"};
    for (const auto &[i, r] : landscape.loaded)
      for (const auto &o : r.tile.objects) {
        const auto p = r.origin + o.transform.point({});
        out.add({o.id, i,
                 o.surface     ? "surface"
                 : o.carpark_p ? "parking"
                 : o.tree      ? "tree"
                               : "prop",
                 relative_name(sim, o.file), p.x, p.y, p.z, o.parent_id,
                 o.signal, o.editor_only});
      }
    break;
  }
  case TableId::Tiles:
    out.columns = {"index",   "tile_x",      "tile_z",    "file",
                   "objects", "paths",       "stops",     "surfaces",
                   "parked",  "substitutes", "unresolved"};
    for (const auto &[i, r] : landscape.loaded) {
      const auto &tile = landscape.map.tiles.at(i);
      out.add({i, tile.x, tile.z, relative_name(sim, tile.filename),
               r.tile.objects.size(), r.tile.paths.size(), r.tile.stops.size(),
               r.tile.surfaces.size(), r.parked, r.substitutes, r.unresolved});
    }
    break;
  case TableId::Paths: {
    out.columns = {"object",   "index",     "tile",   "kind",
                   "width_m",  "agents",    "signal", "samples",
                   "length_m", "direction", "spline"};
    std::map<std::pair<std::uint32_t, int>, std::size_t> agents;
    for (const auto &a : landscape.traffic.agents())
      ++agents[{a.object_id, a.path}];
    for (const auto &[i, r] : landscape.loaded)
      for (const auto &p : r.tile.paths) {
        double distance = 0;
        for (std::size_t n = 1; n < p.points.size(); ++n)
          distance += length(p.points[n] - p.points[n - 1]);
        out.add({p.object_id, p.index, i, p.kind, p.width,
                 agents[{p.object_id, p.index}], p.signal, p.points.size(),
                 distance, p.direction, p.spline});
      }
    break;
  }
  case TableId::Stops:
    out.columns = {
        "id",        "tile",   "name",        "side",         "x",
        "y",         "z",      "heading_deg", "boarding_min", "boarding_max",
        "alighting", "range_m"};
    for (const auto &[i, r] : landscape.loaded)
      for (const auto &s : r.tile.stops) {
        const auto p = r.origin + s.position;
        out.add({s.id, i, s.name, s.side, p.x, p.y, p.z, s.heading,
                 s.boarding_min, s.boarding_max, s.alighting, s.range});
      }
    break;
  case TableId::Vehicles: {
    out.columns = {"kind", "id",      "speed_mps", "model",  "x",   "y",
                   "z",    "width_m", "length_m",  "object", "path"};
    auto add = [&](std::string_view type, std::uint64_t id, float speed,
                   const fs::path &model, const Mat4 &pose, float w,
                   float length_m, std::uint32_t object = 0, int path = -1) {
      const auto p = pose.point({});
      out.add({type, id, speed, relative_name(sim, model), p.x, p.y, p.z, w,
               length_m, object, path});
    };
    add("player", 0, sim.state().speed, sim.selection.vehicle.bus,
        sim.state().transform(), bus.spec().size.x, bus.spec().size.z);
    std::size_t section = 0;
    for (const auto &t : bus.trailers())
      add("trailer", ++section, sim.state().speed, t.bus, t.transform(),
          t.spec.size.x, t.spec.size.z);
    for (const auto &a : landscape.traffic.agents())
      if (a.kind == 0)
        add("car", a.id, a.speed, scene.road_source(a.id, false), a.transform,
            a.width, a.length, a.object_id, a.path);
    for (const auto &s : sim.scheduled.buses())
      add("service", s.id, s.speed, scene.road_source(s.id, true), s.transform,
          0, 0);
    for (const auto &t : sim.scheduled.trains()) {
      auto id = t.id;
      for (const auto &car : t.cars)
        add("rail", id++, t.speed, car.vehicle, car.transform, 0, car.length);
    }
    for (const auto &[_, r] : landscape.loaded)
      for (const auto &p : r.parked_bodies)
        add("parked", p.id, 0, {}, p.world, p.size.x, p.size.z, p.id);
    break;
  }
  case TableId::Services:
    out.columns = {"kind",      "id",        "line",    "destination",
                   "next_stop", "speed_mps", "delay_s", "doors",
                   "tour",      "trip",      "stop",    "group"};
    for (const auto &d : sim.scheduled.buses())
      out.add({"bus", d.id, d.line, d.destination, d.next_stop, d.speed,
               d.delay, d.doors, d.tour, d.trip, d.stop, d.group});
    for (const auto &d : sim.scheduled.trains())
      out.add({"rail", d.id, d.line, d.destination, d.next_stop, d.speed, "",
               d.doors, d.tour, d.trip, d.stop, d.group});
    break;
  case TableId::People: {
    out.columns = {"role", "id", "motion", "section", "x",
                   "y",    "z",  "seat",   "link",    "alighting"};
    for (const auto &a : landscape.traffic.agents())
      if (a.kind == 1) {
        const auto p = a.transform.point({});
        out.add({"walker", a.id, a.stopped ? "waiting" : "walking", "world",
                 p.x, p.y, p.z, "", "", false});
      }
    if (sim.cabin) {
      auto person = [&](const passengers::Rider &r, bool outside) {
        const auto &p = r.position;
        out.add({outside ? "outside" : "passenger", r.id,
                 r.seated    ? "seated"
                 : r.walking ? "walking"
                 : r.buying  ? "buying"
                             : "standing",
                 outside ? Cell("world") : Cell(r.section), p.x, p.y, p.z,
                 r.seat == passengers::none ? Cell("") : Cell(r.seat),
                 r.link == passengers::none ? Cell("") : Cell(r.link),
                 r.alighting});
      };
      for (const auto &r : sim.cabin->outside())
        person(r, true);
      for (const auto &r : sim.cabin->riders())
        person(r, false);
    }
    break;
  }
  case TableId::Scripts: {
    out.columns = {"scope", "name", "value", "unit"};
    const auto &m = bus.machine();
    auto numbers = [&](std::string_view name, const Numbers &values) {
      std::map<std::string, float> ordered(values.begin(), values.end());
      for (const auto &[k, v] : ordered)
        out.add({name, k, v, "number"});
    };
    numbers("local", m.locals);
    numbers("system", m.system);
    std::map<std::string, std::size_t> lengths;
    for (const auto &[k, v] : m.string_vars)
      lengths[k] = v.size();
    for (const auto &[k, n] : lengths)
      out.add({"string", k, n, "UTF-16 units"});
    break;
  }
  case TableId::Issues: {
    out.columns = {"source", "detail", "count"};
    for (const auto &text : landscape.warnings)
      out.add({"map", local_message(sim, text), 1});
    for (const auto tile : landscape.unavailable)
      out.add({"unavailable tile", tile, 1});
    const auto &miss = bus.machine().unhandled;
    std::map<std::string, std::size_t> ordered(miss.begin(), miss.end());
    for (const auto &[k, n] : ordered)
      out.add({"script", k, n});
    if (sim.missing_surface_ticks)
      out.add({"terrain", "missing surface", sim.missing_surface_ticks});
    if (sim.impacts)
      out.add({"traffic", "impacts", sim.impacts});
    if (sound && sound->missing)
      out.add({"audio", "missing clips", sound->missing});
    break;
  }
  case TableId::Labels:
    out.columns = {"text",   "object", "occurrence", "file", "matches",
                   "tile_x", "tile_z", "x",          "y",    "z"};
    for (const auto &text : map_text(sim)) {
      std::size_t number = 0;
      for (const auto &m : text.matches)
        out.add({text.text, m.id, ++number, m.object, text.matches.size(), m.x,
                 m.z, m.position.x, m.position.y, m.position.z});
    }
    break;
  case TableId::Count:
    throw std::out_of_range("invalid inspection category");
  }
  return out;
}

void write_scene_report(const Session &sim, const Presentation &scene,
                        const render::Frame &frame, const audio::Stats *sound) {
  const auto &file = sim.options.scene_report;
  if (file.empty())
    return;
  verify_output(sim.content, file);
  std::ostringstream out;
  out << header << "\n\"tick\":" << sim.frame << ",\n\"hidden\":";
  quoted(out, render::layer_names(sim.options.hidden_layers));
  out << ",\n\"tables\":{";
  for (std::size_t i = 0; i < tables.size(); ++i) {
    if (i)
      out << ',';
    out << "\n\"" << tables[i].key << "\":";
    const auto table =
        inspect_table(static_cast<TableId>(i), sim, scene, frame, sound);
    table.write(out);
    if (!out || out.view().size() > report_limit)
      throw std::runtime_error("scene report too large");
  }
  out << "\n}}\n";
  write_user_file(sim.content, file, out.view(),
                  [](std::string_view first) { return first == header; });
  std::cout << "scene_report_bytes=" << out.view().size()
            << " scene_tables=" << tables.size() << '\n';
}
} // namespace openbus::app
