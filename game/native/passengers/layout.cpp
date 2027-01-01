#include "passenger.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>

namespace openbus::passengers {
namespace {

namespace fs = std::filesystem;

// Passenger configuration also uses braces for properties of the previous
// record. An indented example in the introductory notes is never active.
struct Reader {
  fs::path path;
  std::istringstream file;
  std::size_t line = 0;
  explicit Reader(const fs::path &file_name)
      : path(file_name), file(read_text(file_name)) {}

  [[noreturn]] void fail(const std::string &reason) const {
    throw std::runtime_error(path.string() + ":" + std::to_string(line) + ": " +
                             reason);
  }
  bool read(std::string &value) {
    if (!std::getline(file, value))
      return false;
    ++line;
    value.resize(value.find_last_not_of(" \t\r") + 1);
    return true;
  }
  bool tag(std::string &id) {
    while (read(id)) {
      if (!id.starts_with('[') && !id.starts_with('{'))
        continue;
      id = key(id.substr(0, id.find_first_of("]}") + 1));
      if (!id.empty())
        return true;
    }
    return false;
  }
  std::string text() {
    std::string result;
    if (!read(result))
      fail("unexpected end of file");
    result.erase(0, result.find_first_not_of(" \t"));
    return result;
  }
  std::string token() {
    auto value = text();
    return value.substr(0, value.find_first_of(" \t'"));
  }
  int integer() {
    const auto s = token();
    int value = 0;
    auto [end, status] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (status != std::errc{} || end != s.data() + s.size())
      fail("invalid integer " + s);
    return value;
  }
  std::size_t index() {
    const auto value = integer();
    if (value < 0 || value > 65535)
      fail("invalid cabin index");
    return static_cast<std::size_t>(value);
  }
  float value() {
    auto s = token();
    std::replace(s.begin(), s.end(), ',', '.');
    try {
      const auto number = numeric(s);
      if (std::abs(number) > 10000)
        fail("parameter out of range");
      return number;
    } catch (const std::invalid_argument &e) {
      fail(e.what());
    }
  }
  Point3 point() {
    const float x = value(), z = value(), y = value();
    return {x, y, z};
  }
};

void paths(Layout &layout, const fs::path &path) {
  Reader input(path);
  std::string id;
  int sound = -1;
  float height = 2;
  while (input.tag(id)) {
    if (id == "[pathpnt]") {
      if (layout.points.size() >= 4096)
        input.fail("too many path points");
      layout.points.push_back(input.point());
    } else if (id == "[pathlink]" || id == "[pathlink_oneway]") {
      if (layout.links.size() >= 16384)
        input.fail("too many path links");
      layout.links.push_back({input.index(), input.index(),
                              id == "[pathlink_oneway]", height, 0, sound});
    } else if (id == "[next_roomheight]")
      height = input.value();
    else if (id == "[next_stepsound]")
      sound = input.integer();
    else if (id == "[stepsoundpack]") {
      const auto count = input.index();
      if (count > 1024)
        input.fail("too many step sounds");
      auto &pack = layout.step_sounds.emplace_back();
      for (std::size_t i = 0; i < count; ++i)
        pack.push_back(input.text());
    }
  }
  if (layout.points.empty())
    input.fail("no cabin path points");
  for (auto &link : layout.links) {
    if (link.from >= layout.points.size() || link.to >= layout.points.size())
      input.fail("path link references a missing point");
    if (link.step_sound < 0 ||
        static_cast<std::size_t>(link.step_sound) >= layout.step_sounds.size())
      link.step_sound = -1;
    link.distance = length(layout.points[link.to] - layout.points[link.from]);
  }
}

std::size_t nearest(const Layout &layout, Point3 foot,
                    const std::vector<bool> &portal) {
  std::size_t result = none;
  float best = std::numeric_limits<float>::max();
  for (std::size_t i = 0; i < layout.points.size(); ++i) {
    const auto d = layout.points[i] - foot;
    // Prefer the correct deck and interior aisle over the curb-side
    // edge of a door. Seats on raised plinths use their floor anchor.
    const float score =
        d.x * d.x + d.z * d.z + 9 * d.y * d.y + (portal[i] ? 2.0f : 0);
    if (score < best) {
      best = score;
      result = i;
    }
  }
  return result;
}

void positions(Layout &layout, const fs::path &path) {
  Reader input(path);
  std::string id;
  std::size_t seat_index = 0;
  Seat *last = nullptr;
  std::vector<bool> portal(layout.points.size());
  auto point = [&]() {
    const auto index = input.index();
    if (index >= layout.points.size())
      input.fail("cabin references a missing path point");
    return index;
  };
  while (input.tag(id)) {
    if (id == "[passpos]" || id == "[drivpos]") {
      auto &list = id == "[drivpos]" ? layout.drivers : layout.seats;
      if (list.size() >= 1000)
        input.fail("too many cabin positions");
      last = &list.emplace_back();
      last->script_index = seat_index++;
      last->position = input.point();
      last->height = input.value();
      last->heading = input.value() * std::numbers::pi_v<float> / 180;
    } else if (id == "[illumination_interior]") {
      for (std::size_t i = 0; i < 4; ++i) {
        const int value = input.integer();
        if (last)
          last->lights[i] = value;
      }
    } else if (id == "[entry]" || id == "[exit]") {
      auto &list = id == "[entry]" ? layout.entries : layout.exits;
      if (list.size() >= 64)
        input.fail("too many cabin doors");
      const auto node = point();
      portal[node] = true;
      list.push_back({node, id == "[entry]"});
    } else if (id == "{noticketsale}" && !layout.entries.empty()) {
      layout.entries.back().ticket_sale = false;
    } else if (id == "[linktonextveh]")
      layout.next_vehicle = point();
    else if (id == "[linktoprevveh]")
      layout.previous_vehicle = point();
    else if (id == "[stamper]" || id == "[ticket_sale]") {
      auto &item = id == "[stamper]" ? layout.validator : layout.ticket_sale;
      auto &spot = item.emplace();
      spot.point = point();
      spot.position = input.point();
    } else if (id == "[ticket_sale_money_point]" ||
               id == "[ticket_sale_change_point]" ||
               id == "[ticket_sale_money_point_2]" ||
               id == "[ticket_sale_change_point_2]") {
      auto &item =
          id.starts_with("[ticket_sale_money") ? layout.money : layout.change;
      auto &spot = item.emplace();
      spot.position = input.point();
      spot.spread_x = input.value();
      spot.spread_z = input.value();
      if (id.ends_with("_2]"))
        spot.attachment = input.text();
    }
  }
  if (layout.seats.empty() && layout.drivers.empty())
    input.fail("missing cabin positions");
  for (auto *list : {&layout.seats, &layout.drivers}) {
    for (auto &seat : *list) {
      auto foot = seat.position;
      foot.y -= seat.height;
      seat.point = nearest(layout, foot, portal);
    }
  }
}
} // namespace

std::vector<std::size_t> Layout::door_map() const {
  std::vector<std::pair<float, std::size_t>> portals;
  for (const auto *list : {&entries, &exits})
    for (const auto &door : *list) {
      const auto part = section(door.point);
      const auto z =
          points.at(door.point).z +
          (part < section_offsets.size() ? section_offsets[part].z : 0);
      portals.emplace_back(z, door.point);
    }
  std::sort(portals.rbegin(), portals.rend());
  std::vector<std::size_t> numbers(points.size());
  std::size_t number = 0;
  float start = 0;
  for (const auto &[z, point] : portals) {
    // Two passenger lanes or the inward/outward routes of a double
    // leaf share a doorway. Bound its total width, avoiding chains of
    // intermediate points joining distinct doors.
    if (number == 0 || start - z >= 1.45f) {
      ++number;
      start = z;
    }
    numbers[point] = number;
  }
  return numbers;
}

Layout Layout::load(const Content &content, const fs::path &vehicle) {
  const auto path = content.require(vehicle);
  Reader input(path);
  fs::path cabin, navigation;
  std::string id;
  while (input.tag(id)) {
    if (id == "[passengercabin]")
      cabin = content.require(path.parent_path(), input.text());
    else if (id == "[paths]")
      navigation = content.require(path.parent_path(), input.text());
  }
  if (cabin.empty() || navigation.empty())
    input.fail("expected [passengercabin] and [paths]");
  Layout result;
  paths(result, navigation);
  positions(result, cabin);
  result.point_sections.assign(result.points.size(), 0);
  result.section_offsets.emplace_back();
  return result;
}

Layout Layout::linked(const Content &content, const fs::path &file) {
  const auto path = content.require(file);
  auto main = load(content, path);
  if (!main.previous_vehicle)
    return main;
  const Content local(path.parent_path());
  std::set<fs::path> visited{path};
  auto front = vehicle::Spec::load(path);
  auto current = path;
  auto portal = main.previous_vehicle;
  while (!front.couple_back.empty()) {
    const auto tail = local.require(current.parent_path(), front.couple_back);
    if (!visited.insert(tail).second || visited.size() > 32)
      throw std::runtime_error(tail.string() +
                               ": cyclic or oversized cabin chain");
    auto back = vehicle::Spec::load(tail);
    auto rear = load(content, tail);
    if (!portal || !rear.next_vehicle || !front.coupling_back ||
        !back.coupling_front || !back.script_shared || front.reverse_back)
      throw std::runtime_error(tail.string() + ": incompatible cabin gangways");
    if (rear.seats.size() + main.seats.size() > 1000)
      throw std::runtime_error(tail.string() +
                               ": more than 1000 passenger positions");

    const auto offset = main.points.size();
    const auto section = main.section_offsets.size();
    const auto first_seat = main.seats.size() + main.drivers.size();
    const auto shift = *front.coupling_back - *back.coupling_front;
    main.section_offsets.push_back(main.section_offsets.back() + shift);
    main.points.insert(main.points.end(), rear.points.begin(),
                       rear.points.end());
    main.point_sections.insert(main.point_sections.end(), rear.points.size(),
                               section);
    for (auto link : rear.links) {
      link.from += offset;
      link.to += offset;
      if (link.step_sound >= 0)
        link.step_sound += static_cast<int>(main.step_sounds.size());
      main.links.push_back(link);
    }
    main.step_sounds.insert(main.step_sounds.end(), rear.step_sounds.begin(),
                            rear.step_sounds.end());
    for (auto door : rear.exits) {
      door.point += offset;
      main.exits.push_back(door);
    }
    for (auto seat : rear.seats) {
      seat.point += offset;
      seat.script_index += first_seat;
      seat.trailer = true;
      seat.section = section;
      main.seats.push_back(seat);
    }
    // Each gangway spans the two authored points, which can lie away
    // from the actual joint. Riders transform through the live poses.
    const auto a = *portal, b = *rear.next_vehicle + offset;
    const auto delta = main.points[b] + shift - main.points[a];
    main.gangways.push_back(main.links.size());
    if (section == 1) {
      main.trailer_point = offset;
      main.trailer_offset = shift;
      main.gangway = main.links.size();
    }
    main.links.push_back({a, b, false, 2, length(delta), -1});
    portal = rear.previous_vehicle;
    if (portal)
      *portal += offset;
    front = std::move(back);
    current = tail;
  }
  return main;
}

Mat4 Seat::transform() const {
  return Mat4::translation(position) * Mat4::rotation({0, 1, 0}, heading);
}

Mat4 Rider::transform() const {
  return Mat4::translation(position) * Mat4::rotation({0, 1, 0}, heading);
}

} // namespace openbus::passengers
