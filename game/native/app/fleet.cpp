#include "fleet.hpp"
#include "platform/platform.hpp"
#include "setup.hpp"
#include "timetable/ai.hpp"
#include "vehicle/script_texture.hpp"

#include <algorithm>
#include <charconv>
#include <random>
#include <sstream>

namespace openbus::app {
namespace {
std::string trimmed(std::string value) {
  const auto left = value.find_first_not_of(" \t\r");
  return left == value.npos
             ? ""
             : value.substr(left, value.find_last_not_of(" \t\r") - left + 1);
}
int stamp(std::string_view value) {
  int number = 0;
  auto [end, ec] =
      std::from_chars(value.data(), value.data() + value.size(), number);
  return ec == std::errc{} && end == value.data() + value.size() &&
                 value.size() == 8
             ? number
             : 0;
}
Text upper(std::string text) {
  auto label = from_utf8(trimmed(std::move(text)));
  for (auto &c : label)
    if ((c >= u'a' && c <= u'z') || c == u'ä' || c == u'ö' || c == u'ü')
      c -= 32;
  return label;
}
Text rows(Text value) {
  if (value.size() <= 16)
    return value;
  auto cut = value.rfind(u' ', 16);
  if (cut == Text::npos)
    return value.substr(0, 16);
  return value.substr(0, cut) + u"@" + value.substr(cut + 1, 16);
}
} // namespace

bool FleetRecord::active(std::chrono::year_month_day d) const {
  const int day = static_cast<int>(d.year()) * 10000 +
                  int(unsigned(d.month())) * 100 + int(unsigned(d.day()));
  return (!first || day >= first) && (!last || day <= last);
}

std::vector<FleetRecord> read_fleet(const Content &content,
                                    const fs::path &file) {
  std::vector<FleetRecord> out;
  if (file.empty())
    return out;
  std::istringstream input(read_text(content.require(file)));
  std::string line, group, hof;
  fs::path bus;
  std::vector<fs::path> legacy_models;
  bool legacy = false;
  while (std::getline(input, line)) {
    if (line.empty())
      continue;
    if (line[0] == '[') {
      bus.clear();
      legacy = false;
      const auto tag = key(trimmed(line));
      if (tag == "[ailist]") {
        // Legacy depots reference the zero-based installation vehicle list.
        if (!std::getline(input, line) || !std::getline(input, line) ||
            !std::getline(input, line))
          break;
        unsigned count = 0;
        line = trimmed(line);
        const auto [end, error] =
            std::from_chars(line.data(), line.data() + line.size(), count);
        if (error != std::errc{} || end != line.data() + line.size() ||
            count > 65536)
          continue;
        for (unsigned i = 0; i < count && std::getline(input, line); ++i)
          legacy_models.push_back(content.find(trimmed(line)));
      } else if (tag == "[aigroup_depot]") {
        if (!std::getline(input, line))
          break;
        group = key(trimmed(line));
        if (!std::getline(input, line))
          break;
        hof = trimmed(line);
      } else if (tag == "[aigroup_depot_typgroup]") {
        if (!std::getline(input, line))
          break;
        line = trimmed(line);
        unsigned index = 0;
        const auto [end, error] =
            std::from_chars(line.data(), line.data() + line.size(), index);
        if (error == std::errc{} && end == line.data() + line.size() &&
            index < legacy_models.size() &&
            key(legacy_models[index].extension().string()) == ".bus") {
          bus = legacy_models[index];
          legacy = true;
        }
      } else if (tag == "[aigroup_depot_typgroup_2]") {
        if (!std::getline(input, line))
          break;
        const auto source = trimmed(line);
        if (key(fs::path(source).extension().string()) == ".bus")
          bus = content.find(source);
      }
      continue;
    }
    if (bus.empty())
      continue;
    if (legacy) {
      const auto number = trimmed(line);
      if (!std::getline(input, line))
        break;
      out.push_back({bus, group, number, trimmed(line), {}, 0, 0, hof});
      continue;
    }
    std::array<std::string, 5> cols;
    std::istringstream cells(line);
    for (auto &field : cols) {
      if (!std::getline(cells, field, '\t'))
        break;
      field = trimmed(field);
    }
    if (cols[0].empty() || cols[0].starts_with("'"))
      continue;
    out.push_back({bus, group, cols[0], cols[1], cols[2], stamp(cols[3]),
                   stamp(cols[4]), hof});
  }
  return out;
}

Fleet::Fleet(Session &s) : sim(s) {
  if (s.options.buses)
    load_roster();
}

void Fleet::load_roster() {
  if (roster_loaded)
    return;
  roster_loaded = true;
  auto &s = sim;
  try {
    records =
        read_fleet(s.content, s.content.find(s.selection.map, "ailists.cfg"));
  } catch (const std::exception &ex) {
    s.landscape.warn(std::string("Vehicle roster: ") + ex.what());
  }
  const auto &view = s.selection.vehicle.selection.timetable;
  if (!view || !view->ai)
    return;
  // A project shadows complete groups. Preserve all untouched depots,
  // including records still selected by inherited lines.
  std::erase_if(records, [&](const auto &entry) {
    return view->ai->find(entry.group) != nullptr;
  });
  for (const auto &group : view->ai->groups)
    if (group.depot) {
      for (const auto &member : group.members) {
        const auto bus = s.content.find(member.file);
        if (!bus.empty())
          records.push_back({bus, key(group.name), member.number, member.plate,
                             member.paint, member.first, member.last,
                             group.hof});
      }
    }
}

const Fleet::Type &Fleet::load(const fs::path &file) {
  auto &entry = types[file];
  if (entry.loaded)
    return entry;
  entry.loaded = true;
  try {
    // The timetable driver currently supplies one rigid footprint.
    const auto spec = vehicle::Spec::load(file);
    if (!spec.couple_back.empty() || spec.coupling_front || spec.size.z < 7 ||
        spec.size.z > 14.5f)
      return entry;
    auto model = sim.library.model(file);
    const auto parts = model->instances({}, .5f, assets::View::AI);
    // Some rigid buses lack just a detachable placard. Keep a substantially
    // complete full-size AI body, never an empty shell or stray instruments.
    const auto failed = model->failed_mesh_count();
    if (!parts.empty() &&
        (failed == 0 ||
         (failed <= parts.size() / 10 &&
          assets::body_extent(parts, spec.size) == assets::BodyExtent::Full)))
      entry.model = std::move(model);
    if (entry.model) {
      const auto cabin = passengers::Layout::load(sim.content, file);
      if (!cabin.drivers.empty())
        entry.driver = cabin.drivers.front();
    }
  } catch (const std::exception &ex) {
    sim.landscape.warn("Fleet " + file.filename().string() + ": " + ex.what());
  }
  return entry;
}

std::shared_ptr<const assets::Model>
Fleet::remote_model(const RemoteBus &peer) {
  // Match only identifiers computed from locally listed vehicles.
  if (!local_models) {
    auto &catalog = local_models.emplace();
    const auto &own = sim.selection.vehicle.bus;
    catalog.emplace(model_id(own, sim.content), own);
    for (const auto &name : bus_names(sim.content, false)) {
      const auto file = sim.content.find("Vehicles", platform::path(name));
      if (!file.empty())
        catalog.emplace(model_id(file, sim.content), file);
    }
  }
  const auto it = local_models->find(peer.model);
  if (it != local_models->end())
    return remote_model(peer.id, load(it->second).model);
  return remote_model(peer.id);
}

std::shared_ptr<const assets::Model>
Fleet::remote_model(std::string_view player_id,
                    std::shared_ptr<const assets::Model> local_match) {
  if (local_match || !sim.options.standins)
    return local_match;

  // Multiplayer can use the map roster even with scheduled traffic off.
  // Give each model one chance regardless of its depot's fleet size.
  if (!remote_candidates) {
    load_roster();
    auto &extra = remote_candidates.emplace();
    timetable::AiList groups;
    try {
      groups = timetable::AiList::read(
          sim.content.find(sim.selection.map, "ailists.cfg"), false);
    } catch (const std::exception &ex) {
      sim.landscape.warn(std::string("Multiplayer AI groups: ") + ex.what());
    }
    const auto &view = sim.selection.vehicle.selection.timetable;
    if (view && view->ai)
      groups.overlay(*view->ai);
    // Weighted traffic groups can contain buses as well as cars. Keep
    // them separate from scheduled assignments and ignore disabled rows.
    for (const auto &group : groups.groups)
      if (!group.depot)
        for (const auto &member : group.members)
          if (member.weight && key(member.file).ends_with(".bus"))
            if (auto file = sim.content.find(member.file); !file.empty())
              extra.push_back(std::move(file));
  }
  auto models = *remote_candidates;
  for (const auto &record : records)
    if (record.active(sim.state().date) &&
        key(record.bus.extension().string()) == ".bus")
      models.push_back(record.bus);
  std::ranges::sort(models);
  models.erase(std::unique(models.begin(), models.end()), models.end());

  // Keep appearance independent of arrival order and simulation randomness.
  std::vector<std::uint32_t> seed{sim.options.seed};
  for (char c : player_id)
    seed.push_back(static_cast<unsigned char>(c));
  std::seed_seq sequence(seed.begin(), seed.end());
  std::mt19937 random(sequence);
  std::shuffle(models.begin(), models.end(), random);
  for (const auto &file : models)
    if (const auto &type = load(file); type.model)
      return type.model;
  return {};
}

Fleet::Unit Fleet::choose(const ScheduledBus &bus) {
  Unit unit;
  unit.run = bus.trip_name;
  const auto group = key(trimmed(bus.group));
  const auto id = bus.id * 2654435761u + sim.options.seed;
  std::vector<const FleetRecord *> active;
  for (const auto &r : records)
    if (r.group == group && r.active(sim.state().date))
      active.push_back(&r);
  std::string number = std::to_string(3000 + id % 1000), plate, hof;
  if (!active.empty())
    hof = active.front()->hof;
  for (std::size_t n = 0; n < active.size(); ++n) {
    auto &entry = *active[(id % active.size() + n) % active.size()];
    const auto &type = load(entry.bus);
    if (!type.model)
      continue;
    unit.model = type.model;
    unit.driver = type.driver;
    if (!entry.paint.empty())
      for (const auto &skin : unit.model->liveries())
        if (key(skin.name) == key(entry.paint)) {
          unit.paint = &skin;
          break;
        }
    number = entry.number;
    plate = entry.registration;
    hof = entry.hof;
    break;
  }
  if (!unit.model && sim.options.standins) {
    auto path = sim.content.find("Vehicles/MAN_SD202/MAN_D92.bus");
    if (!path.empty()) {
      const auto &type = load(path);
      unit.model = type.model;
      unit.driver = type.driver;
    }
    if (!unit.model && !sim.bus->trailer()) {
      unit.model = sim.vehicle_model;
      if (sim.cabin && !sim.cabin->layout().drivers.empty())
        unit.driver = sim.cabin->layout().drivers.front();
    }
    unit.substitute = true;
  }
  if (unit.paint)
    unit.variables = unit.paint->variables;
  auto &signs = unit.signs;
  signs["number"] = from_utf8(number);
  signs["ident"] = from_utf8(plate.empty() ? number : plate);
  signs["setlineto"] = signs["matrix_nr"] = upper(bus.line);
  auto label = rows(upper(bus.destination));
  // These three rows wrap in the stock D-series destination material.
  while (std::count(label.begin(), label.end(), u'@') < 2)
    label += u'@';
  signs["matrix_terminus"] = std::move(label);
  signs["ibis_cabindisplay"] = from_utf8(bus.destination);
  set_destination(unit, bus, hof);
  return unit;
}

fs::path Fleet::find_hof(const fs::path &bus, std::string name) {
  if (name.empty())
    name = sim.selection.map.filename().string();
  if (key(fs::path(name).extension().string()) != ".hof")
    name += ".hof";
  if (auto local = sim.content.find(bus.parent_path(), name); !local.empty())
    return local;
  auto [found, fresh] = shared_hofs.try_emplace(key(name));
  if (fresh) {
    const auto player = sim.selection.vehicle.depot;
    if (!player.empty() && key(player.filename().string()) == key(name))
      found->second = player;
    else {
      std::vector<fs::path> folders;
      if (const auto vehicles = sim.content.find("Vehicles"); !vehicles.empty())
        for (const auto &item : fs::directory_iterator(vehicles))
          if (item.is_directory())
            folders.push_back(item.path());
      std::sort(folders.begin(), folders.end());
      for (const auto &folder : folders)
        if (auto file = sim.content.find(folder, name); !file.empty()) {
          found->second = file;
          break;
        }
    }
  }
  return found->second;
}

void Fleet::set_destination(Unit &unit, const ScheduledBus &bus,
                            const std::string &hof) {
  if (!unit.model)
    return;
  const auto &info = unit.model->info();
  try {
    const auto file = find_hof(info.source, hof);
    if (file.empty())
      return;
    auto depot = depots.find(file);
    if (depot == depots.end())
      depot = depots.emplace(file, Depot::load(file)).first;
    const auto &terms = depot->second.termini;
    const auto destination = key(trimmed(bus.destination));
    const auto qualified = key(trimmed(bus.line + " " + bus.destination));
    const auto matches = [&](const auto &item, const std::string &name) {
      return key(trimmed(to_utf8(item.name))) == name;
    };
    auto term = std::ranges::find_if(
        terms, [&](const auto &item) { return matches(item, qualified); });
    if (term == terms.end())
      term = std::ranges::find_if(
          terms, [&](const auto &item) { return matches(item, destination); });
    if (term == terms.end())
      return;
    auto [entry, fresh] = programs.try_emplace(info.source);
    if (fresh)
      entry->second = Program::vehicle(info.source);
    if (!entry->second)
      return;
    const auto &program = *entry->second;
    VehicleHost host;
    host.depot = depot->second;
    if (!info.script_textures.empty()) {
      if (font_host.fonts.empty())
        if (const auto folder = sim.content.find("Fonts"); !folder.empty())
          font_host.load_fonts(folder);
      host.fonts = font_host.fonts;
    }
    vehicle::Config config;
    config.script_textures = info.script_textures;
    config.glyph = [&](std::string_view font,
                       char16_t ch) -> std::optional<vehicle::ScriptGlyph> {
      if (auto glyph = sim.library.glyph(font, ch))
        return vehicle::ScriptGlyph{glyph->atlas,  glyph->x,
                                    glyph->y,      glyph->width,
                                    glyph->height, glyph->advance};
      return {};
    };
    config.texture_source =
        [&](std::string_view name) -> std::shared_ptr<const Image> {
      auto image = sim.library.texture(info.source, name);
      return image.empty() ? nullptr : sim.library.image(image);
    };
    vehicle::detail::ScriptTextures textures(config);
    textures.bind(host);
    Machine vm;
    vm.seed = sim.options.seed;
    vm.locals = unit.variables;
    vm.string_vars = unit.signs;
    vm.string_vars["yard"] = host.depot->name;
    vm.system["timegap"] = .1f;
    vm.system["gettime"] = sim.state().time;
    vm.locals["ai"] = 1;
    vm.locals["wearlifespan"] = 1;
    vm.callback = [&](std::string_view name, Machine &machine) {
      return textures.handle(name, machine) || host.handle(name, machine);
    };
    const auto run = [&](const std::string &name, unsigned limit = 1000000) {
      if (program.blocks.contains(name))
        vm.run(program, name, limit);
    };
    run("init", 8000000);
    vm.locals["ai"] = 1;
    vm.locals["elec_busbar_main"] = vm.locals["elec_busbar_avail"] = 1;
    const float index = static_cast<float>(term - terms.begin());
    vm.locals["ai_target_index"] = vm.locals["target_index_int"] =
        vm.locals["ibis_terminusindex"] = index;
    vm.locals["ibis_terminuscode"] = static_cast<float>(term->code);
    int line_number = 0;
    std::from_chars(bus.line.data(), bus.line.data() + bus.line.size(),
                    line_number);
    const auto &routes = depot->second.routes;
    const bool powerblind =
        program.blocks.contains("macro:signcontroller_init") &&
        program.blocks.contains("macro:powerblind_settarget");
    const auto route = std::ranges::find_if(routes, [&](const auto &entry) {
      return entry.terminus_code == term->code &&
             (powerblind || entry.code / 100 == line_number ||
              key(to_utf8(entry.line)) == key(bus.line));
    });
    vm.locals["ibis_liniekurs"] = static_cast<float>(line_number);
    vm.locals["ibis_linie_complex"] = 100 * vm.locals["ibis_liniekurs"];
    vm.locals["ibis_routeindex"] =
        route == routes.end() ? -1.f
                              : static_cast<float>(route - routes.begin());
    vm.locals["ibis_route"] =
        route == routes.end() ? 0.f : static_cast<float>(route->code % 100);
    vm.string_vars["setlineto"] = upper(bus.line);
    if (vm.string_vars["setlineto"].size() < 3)
      vm.string_vars["setlineto"].insert(
          0, 3 - vm.string_vars["setlineto"].size(), u' ');
    run("trigger:ai_scheduled_settarget");
    // AI frame scripts own the sign updates. Older vehicles without an AI
    // frame expose the sign macros directly; never simulate player physics.
    for (int i = 0; i < 3; ++i) {
      textures.begin_frame();
      if (program.blocks.contains("frame_ai"))
        run("frame_ai");
      else {
        run("macro:powerblind_frame");
        run("macro:rollband_frame");
        run("macro:matrix_frame");
      }
    }
    unit.variables = std::move(vm.locals).release();
    if (unit.paint)
      for (const auto &[name, value] : unit.paint->variables)
        unit.variables[name] = value;
    // Preserve the generic timetable text for a matrix script that did
    // not produce a usable label, while retaining all authored blind data.
    for (auto name : {"matrix_nr", "matrix_terminus"}) {
      auto &value = vm.string_vars[name];
      if (value.find_first_not_of(u" @\t\r\n") == Text::npos)
        value = unit.signs.at(name);
    }
    unit.signs = std::move(vm.string_vars);
    // The installed Kowloon HOF names the MB_HKWK bitmap set. Legacy
    // Enviro scripts address HANOVER, while the supplied full-size
    // artwork is installed under HANOVER_ORANGE_FULL.
    if (key(file.stem().string()) == "hk west kowloon")
      for (auto name : {"rollband_tex_v", "rollband_tex_h"}) {
        auto image = unit.signs.find(name);
        if (image == unit.signs.end())
          continue;
        auto path = to_utf8(image->second);
        const auto family = key(path).find("hanover\\");
        if (family == std::string::npos ||
            sim.library.texture(info.source, path) != fs::path{})
          continue;
        path.replace(family, 7, "HANOVER_ORANGE_FULL");
        if (!sim.library.texture(info.source, path).empty())
          image->second = from_utf8(path);
      }
    unit.scripts.resize(info.script_textures.size());
    for (std::size_t i = 0; i < unit.scripts.size(); ++i)
      if (const auto *image = textures.image(i);
          image && textures.revision(i) > 1)
        unit.scripts[i] = std::make_shared<Image>(*image);
  } catch (const std::exception &error) {
    sim.landscape.warn("Fleet destination " + info.source.filename().string() +
                       ": " + error.what());
  }
}

std::optional<FleetRecord> Fleet::assignment(std::uint32_t id) const {
  const auto unit = units.find(id);
  if (unit == units.end() || !unit->second.model)
    return {};
  const auto &visible = unit->second;
  FleetRecord result;
  result.bus = visible.model->info().source;
  if (const auto n = visible.signs.find("number"); n != visible.signs.end())
    result.number = to_utf8(n->second);
  if (const auto p = visible.signs.find("ident"); p != visible.signs.end())
    result.registration = to_utf8(p->second);
  if (visible.paint)
    result.paint = visible.paint->name;
  return result;
}

Fleet::Unit &Fleet::update(const ScheduledBus &bus, float dt, bool night) {
  auto [it, inserted] = units.try_emplace(bus.id);
  auto &unit = it->second;
  if (inserted || unit.run != bus.trip_name)
    unit = choose(bus);
  unit.wheel = std::fmod(unit.wheel + dt * bus.speed / .51f,
                         2 * std::numbers::pi_v<float>);
  auto &vars = unit.variables;
  vars["ai"] = 1;
  vars["velocity"] = bus.speed * 3.6f;
  vars["elec_busbar_main"] = 1;
  vars["elec_busbar_avail"] = 1;
  vars["lights_stand"] = vars["lights_abbl"] = vars["ai_light"] =
      night ? 1.f : 0.f;
  const bool blink = std::fmod(sim.state().time, .75f) < .38f;
  const float left = bus.blinker == 1 && blink ? 1.f : 0.f;
  const float right = bus.blinker == 2 && blink ? 1.f : 0.f;
  vars["lights_blinker_l"] = vars["ai_blinker_l"] = left;
  vars["lights_blinker_r"] = vars["ai_blinker_r"] = right;
  // SD202 models bind individual front, side and rear lamps.
  for (char bulb = '1'; bulb <= '5'; ++bulb) {
    vars[std::string("lights_blinker_l_bulb_") + bulb] = left;
    vars[std::string("lights_blinker_r_bulb_") + bulb] = right;
  }
  vars["lights_brems"] = vars["ai_brakelights"] = bus.braking ? 1.f : 0.f;
  for (auto name : {"door_0", "door_1", "door_2", "door_3"})
    vars[name] = bus.doors;
  for (auto name : {"wheel_rotation_0_l", "wheel_rotation_0_r",
                    "wheel_rotation_1_l", "wheel_rotation_1_r"})
    vars[name] = unit.wheel;
  return unit;
}
void Fleet::retain(std::span<const ScheduledBus> active) {
  std::erase_if(units, [&](const auto &item) {
    return std::none_of(active.begin(), active.end(),
                        [&](const auto &bus) { return item.first == bus.id; });
  });
}
} // namespace openbus::app
