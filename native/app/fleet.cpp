#include "fleet.hpp"
#include "timetable/ai.hpp"

#include <algorithm>
#include <charconv>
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
  std::string line, group;
  fs::path bus;
  while (std::getline(input, line)) {
    if (line.empty())
      continue;
    if (line[0] == '[') {
      bus.clear();
      const auto tag = key(trimmed(line));
      if (tag == "[aigroup_depot]") {
        if (!std::getline(input, line))
          break;
        group = key(trimmed(line));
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
                   stamp(cols[4])});
  }
  return out;
}

Fleet::Fleet(Session &s) : sim(s) {
  if (!s.options.buses)
    return;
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
                             member.paint, member.first, member.last});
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

Fleet::Unit Fleet::choose(const ScheduledBus &bus) {
  Unit unit;
  unit.run = bus.trip_name;
  const auto group = key(trimmed(bus.group));
  const auto id = bus.id * 2654435761u + sim.options.seed;
  std::vector<const FleetRecord *> active;
  for (const auto &r : records)
    if (r.group == group && r.active(sim.state().date))
      active.push_back(&r);
  std::string number = std::to_string(3000 + id % 1000), plate;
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
  return unit;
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
  vars["velocity"] = bus.speed * 3.6f;
  vars["elec_busbar_main"] = 1;
  vars["elec_busbar_avail"] = 1;
  vars["lights_stand"] = vars["lights_abbl"] = vars["ai_light"] =
      night ? 1.f : 0.f;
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
