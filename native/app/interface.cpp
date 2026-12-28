#include "interface.hpp"
#include "canvas.hpp"
#include "pause.hpp"

#include <iomanip>
#include <sstream>

namespace openbus::app {
namespace {
using render::rgb;
constexpr auto ink = rgb(0x10202a), white = rgb(0xf5f8f3), gray = rgb(0xb9c6cb),
               mint = rgb(0x76edbc);
constexpr auto amber = rgb(0xffc768), panel = rgb(0x0d1b24, .93f),
               slate = rgb(0x293f4b);
std::string metres(float distance) {
  if (distance < 1000)
    return std::to_string(std::lround(distance)) + " m";
  std::ostringstream os;
  os << std::fixed << std::setprecision(1) << distance * .001f << " km";
  return os.str();
}

void minimap(Canvas c, const Session &sim, const Presentation &scene) {
  const auto &state = sim.state();
  const float x = c.w - 199, y = c.h - 199, m = x + 88, n = y + 88;
  const bool perspective = sim.options.minimap_3d;
  constexpr auto ground = rgb(0xe2e8ec);
  c.box(x, y, 176, 176, perspective ? rgb(0xb2d5ed) : ground, 12);
  if (perspective) {
    c.box(x, y + 47, 176, 129, ground, 12);
    c.box(x, y + 47, 176, 20, ground);
  }
  const auto forward = state.transform().vector({0, 0, 1});
  const auto direction = [&](Point3 v) OPENBUS_TRACE_LEAF {
    return Point3{v.x * forward.z - v.z * forward.x, 0,
                  -(v.z * forward.z + v.x * forward.x)};
  };
  const auto project = [&](Point3 p) OPENBUS_TRACE_LEAF {
    const auto local = direction(p - state.position);
    if (!perspective)
      return local * .74f;
    // Virtual camera behind the bus, pitched towards the road.
    const float depth = std::max(5.f, 58.f - local.z);
    return Point3{local.x * 85.f / depth, 0,
                  -41.f +
                      (59.f * 58.f - (p.y - state.position.y) * 85.f) / depth};
  };
  const auto inside = [](Point3 p) OPENBUS_TRACE_LEAF {
    return std::abs(p.x) < 67 && std::abs(p.z) < 67;
  };
  struct MapSegment {
    Point3 from, to;
    float scale;
  };
  // The top-down square has a half-diagonal of about 149 m at a
  // horizontal unit heading. Reject paths whose actual bounds miss a
  // slightly larger square, including paths extending outside their tile.
  const float extent =
      160.f / std::max(.000001f, std::hypot(forward.x, forward.z));
  const auto outside = [&](std::span<const Point3> line,
                           Point3 offset) OPENBUS_TRACE_LEAF {
    if (perspective)
      return false;
    float min_x = extent, max_x = -extent, min_z = extent, max_z = -extent;
    for (const auto &point : line) {
      const auto relative = offset + point - state.position;
      min_x = std::min(min_x, relative.x);
      max_x = std::max(max_x, relative.x);
      min_z = std::min(min_z, relative.z);
      max_z = std::max(max_z, relative.z);
    }
    return min_x >= extent || max_x <= -extent || min_z >= extent ||
           max_z <= -extent;
  };
  // Clip segments at the map border, including roads crossing the entire view.
  const auto clip_path =
      [&](std::span<const Point3> line, Point3 offset,
          std::vector<MapSegment> &segments) OPENBUS_TRACE_LEAF {
        if (line.size() < 2 || outside(line, offset))
          return;
        auto previous = offset + line.front();
        for (std::size_t i = 1; i < line.size(); ++i) {
          auto start = previous, end = offset + line[i];
          previous = end;
          if (perspective) {
            const float near = 53.f;
            const float da = direction(start - state.position).z;
            const float db = direction(end - state.position).z;
            if (da >= near && db >= near)
              continue;
            if (da >= near)
              start += (end - start) * ((da - near) / (da - db));
            else if (db >= near)
              end = start + (end - start) * ((near - da) / (db - da));
          }
          const auto a = project(start), b = project(end);
          const auto d = b - a;
          float lo = 0, hi = 1;
          const auto clip = [&](float p, float q) OPENBUS_TRACE_LEAF {
            if (std::abs(p) < 1e-6f)
              return q >= 0;
            if (p < 0)
              lo = std::max(lo, q / p);
            else
              hi = std::min(hi, q / p);
            return lo <= hi;
          };
          if (clip(-d.x, a.x + 78) && clip(d.x, 78 - a.x) &&
              clip(-d.z, a.z + 78) && clip(d.z, 78 - a.z)) {
            const auto from = a + d * lo, to = a + d * hi;
            const float scale =
                perspective
                    ? std::clamp(
                          58.f / std::max(5.f,
                                          58.f - direction((start + end) * .5f -
                                                           state.position)
                                                     .z),
                          .15f, 1.3f)
                    : 1.f;
            segments.push_back({from, to, scale});
          }
        }
      };
  const auto draw_segments = [&](std::span<const MapSegment> segments,
                                 render::Color color, float thickness) {
    for (const auto &segment : segments)
      c.line(m + segment.from.x, n + segment.from.z, m + segment.to.x,
             n + segment.to.z, color, thickness * segment.scale);
  };
  std::array<std::vector<MapSegment>, 4> roads;
  for (const auto &[id, r] : sim.landscape.loaded)
    for (const auto &p : r.tile.paths) {
      if (p.kind != 0 || p.points.size() < 2)
        continue;
      float speed = 0;
      for (const auto &rule : p.rules)
        if (rule.type == "speedlimit" && rule.value > 0)
          speed = rule.value;
      // Width and spline context help classify roads without an explicit limit.
      const int tier = speed >= 80    ? 3
                       : speed >= 50  ? 2
                       : speed >= 30  ? 1
                       : speed > 0    ? 0
                       : p.width >= 5 ? 2
                       : p.spline     ? 1
                                      : 0;
      clip_path(p.points, r.origin, roads[static_cast<std::size_t>(tier)]);
    }
  constexpr std::array colors{rgb(0xffffff), rgb(0xfaf1d5), rgb(0xf8d78d),
                              rgb(0xffb969)};
  for (std::size_t tier = 0; tier < roads.size(); ++tier) {
    const float width = 4.f + float(tier) * 1.2f;
    // Both strokes use exactly the same projected and clipped segments.
    draw_segments(roads[tier], rgb(0xb3bec8), width + 1.2f);
    draw_segments(roads[tier], colors[tier], width);
  }
  if (perspective && sim.options.minimap_buildings) {
    struct Face {
      std::array<Point3, 4> points;
      float depth;
      render::Color color;
    };
    std::vector<Face> faces;
    constexpr std::array<std::array<unsigned, 4>, 5> sides{
        {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 1, 3, 2}, {4, 6, 7, 5}, {2, 3, 7, 6}}};
    for (const auto &[id, region] : sim.landscape.loaded)
      for (const auto &building : region.buildings) {
        std::array<Point3, 8> corners;
        std::array<float, 8> depths;
        bool visible = true;
        float left = 78, right = -78, top = 78, bottom = -78;
        for (unsigned i = 0; i < corners.size(); ++i) {
          const auto lo = building.minimum, hi = building.maximum;
          const auto world = building.pose.point(
              {i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
          corners[i] = project(world);
          depths[i] = direction(world - state.position).z;
          visible &= depths[i] < 53;
          left = std::min(left, corners[i].x);
          right = std::max(right, corners[i].x);
          top = std::min(top, corners[i].z);
          bottom = std::max(bottom, corners[i].z);
        }
        if (!visible || left >= 78 || right <= -78 || top >= 78 ||
            bottom <= -78)
          continue;
        for (std::size_t i = 0; i < sides.size(); ++i) {
          Face face{{},
                    0,
                    i == 4  ? rgb(0xc4c9ce)
                    : i < 2 ? rgb(0x9daab4)
                            : rgb(0xb0bbc4)};
          for (std::size_t j = 0; j < 4; ++j) {
            const auto index = sides[i][j];
            face.points[j] = corners[index];
            face.depth += depths[index];
          }
          faces.push_back(face);
        }
      }
    // Paint farther faces first, keeping route cues and bus icons above them.
    std::stable_sort(
        faces.begin(), faces.end(),
        [](const auto &a, const auto &b) { return a.depth < b.depth; });
    for (const auto &face : faces) {
      // Clip the projected face to the map rectangle, preserving buildings
      // that intersect the edge of the view.
      std::vector<Point3> polygon(face.points.begin(), face.points.end());
      for (const auto axis : {Point3{1, 0, 0}, Point3{-1, 0, 0},
                              Point3{0, 0, 1}, Point3{0, 0, -1}}) {
        if (polygon.empty())
          break;
        std::vector<Point3> clipped;
        auto a = polygon.back();
        for (const auto b : polygon) {
          const float da = dot(a, axis) - 78, db = dot(b, axis) - 78;
          if ((da <= 0) != (db <= 0))
            clipped.push_back(a + (b - a) * (da / (da - db)));
          if (db <= 0)
            clipped.push_back(b);
          a = b;
        }
        polygon = std::move(clipped);
      }
      for (auto &point : polygon)
        point = (point + Point3{m, 0, n}) * c.scale;
      for (std::size_t i = 2; i < polygon.size(); ++i)
        c.out.triangle(polygon[0], polygon[i - 1], polygon[i], face.color);
    }
  }
  std::vector<MapSegment> route;
  for (const auto &path : sim.route.lines)
    clip_path(path, {}, route);
  draw_segments(route, rgb(0x497cfe), 3.2f);
  for (const auto &stop : sim.route.stands) {
    if (!stop.located)
      continue;
    auto p = project(stop.position);
    if (!inside(p))
      continue;
    const float size = &stop == sim.route.current() ? 5.f : 3.f;
    c.box(m + p.x - size, n + p.z - size, size * 2, size * 2, rgb(0x3266d8),
          size);
    c.box(m + p.x - 2, n + p.z - 2, 4, 4, white, 2);
  }
  const auto marker = [&](const Mat4 &pose, const std::string &line,
                          render::Color color) {
    const auto p = project(pose.point({}));
    if ((perspective && direction(pose.point({}) - state.position).z >= 53) ||
        !inside(p))
      return;
    const auto forward_point = project(pose.point({0, 0, 5}));
    const auto facing = normalized(forward_point - p, {0, 0, -1});
    const float w = 14, h = 24;
    const float px = m + p.x, py = n + p.z;
    const auto end = facing * (h * .5f);
    const auto side = Point3{-facing.z, 0, facing.x} * 3;
    c.line(px - end.x, py - end.z, px + end.x, py + end.z, ink, w);
    c.line(px - end.x + facing.x, py - end.z + facing.z, px + end.x - facing.x,
           py + end.z - facing.z, color, w - 2);
    const auto tip = end + facing * 5;
    for (float sign : {-1.f, 1.f}) {
      c.line(px + end.x + sign * side.x, py + end.z + sign * side.z, px + tip.x,
             py + tip.z, ink, 3);
      c.line(px + end.x + sign * side.x, py + end.z + sign * side.z, px + tip.x,
             py + tip.z, white, 1.8f);
    }
    if (!line.empty()) {
      const float rotation = std::atan2(facing.z, facing.x);
      for (auto shift : {Point3{-1, 0, 0}, Point3{1, 0, 0}, Point3{0, 0, -1},
                         Point3{0, 0, 1}})
        c.out.text((px - h / 2 + shift.x) * c.scale,
                   (py - 6 + shift.z) * c.scale, 10 * c.scale, line, white,
                   h * c.scale, render::Overlay::Align::Center, rotation);
      c.out.text((px - h / 2) * c.scale, (py - 6) * c.scale, 10 * c.scale, line,
                 ink, h * c.scale, render::Overlay::Align::Center, rotation);
    }
  };
  for (const auto &bus : sim.scheduled.buses())
    if (inside(project(bus.transform.point({}))))
      marker(bus.transform, bus.line, scene.service_color(bus.id));
  marker(state.transform(), state.line, scene.player_color());
  if (perspective)
    return;
  c.box(x + 8, y + 142, 160, 25, rgb(0xe2e8ec), 4);
  c.text(x + 13, y + 148, 11, "100 m", rgb(0x455768));
  c.line(x + 83, y + 156, x + 157, y + 156, rgb(0x455768), 1.5f);
}

std::string tenths(float value) {
  if (value < 0)
    return "—";
  std::ostringstream out;
  out << std::fixed << std::setprecision(1) << value;
  return out.str();
}

void gauges(Canvas c, const Session &sim, const Presentation &scene) {
  auto &s = sim.state();
  const auto &rt = sim.route;
  const float x = 22, y = c.h - 120;
  c.box(x, y, 322, 98, panel, 12);
  const auto v = std::to_string(std::lround(std::abs(s.speed_kmh)));
  const auto &road = rt.road();
  const auto equipment = sim.bus->equipment();
  const bool limit =
      road.located && road.speed_limit > 0 && road.speed_limit < 80;
  const bool gate = road.signal_aspect >= 0 && road.signal_distance >= 0 &&
                    road.signal_distance <= 120;
  if (limit || gate) {
    const auto red = rgb(0xed6159);
    c.box(x, y - 53, gate ? 202.f : 53.f, 46, panel, 10);
    if (limit) {
      c.box(x + 8, y - 48, 36, 36, red, 18);
      c.box(x + 11, y - 45, 30, 30, white, 15);
      const auto sign = std::to_string(std::lround(road.speed_limit * 3.6f));
      c.text(x + (sign.size() == 1   ? 21.f
                  : sign.size() == 2 ? 16.f
                                     : 13.f),
             y - 40, 16, sign, ink, 26);
    }
    if (gate) {
      const int lamp = road.signal_aspect;
      const auto color = lamp >= 6 ? mint : lamp >= 3 ? amber : red;
      c.box(x + 54, y - 37, 13, 13, color, 7);
      c.text(x + 76, y - 41, 15,
             lamp >= 6   ? "Go"
             : lamp >= 3 ? "Wait"
                         : "Stop",
             color, 49);
      c.text(x + 128, y - 41, 15, metres(road.signal_distance), white, 64);
    }
  }
  c.text(x + 16, y + 4, 48, v, road.speeding ? amber : white, 82);
  c.text(x + 19, y + 66, 13, "km/h", gray);
  c.box(x + 106, y + 18, 39, 40, s.parking_brake ? amber : mint, 7);
  const auto gear = s.manual && s.manual_gear > 0
                        ? std::to_string(s.manual_gear)
                        : std::string(gear_name(s.gear));
  if (equipment.range > 0)
    c.text(x + 111, y + 24, 19, "D" + std::to_string(equipment.range), ink, 30);
  else
    c.text(x + 117, y + 22, 23, gear, ink);
  c.text(x + 107, y + 65, 12, s.parking_brake ? "PARK" : "GEAR",
         s.parking_brake ? amber : gray);
  c.text(x + 164, y + 15, 16, std::to_string(std::lround(s.rpm)) + " rpm",
         white);
  c.text(x + 164, y + 60, 14,
         s.door_front > .05f || s.door_rear > .05f
             ? "Doors open"
             : (s.engine_on        ? std::string(view_name(scene.cameras.view))
                : s.traction_ready ? "Electric ready"
                                   : "Engine off"),
         s.door_front > .05f || s.door_rear > .05f || !s.traction_ready ? amber
                                                                        : gray,
         132);
  c.box(x + 165, y + 46, 135, 4, slate, 2);
  c.box(x + 165, y + 46, 135 * std::clamp(s.rpm / 2400, 0.f, 1.f), 4, mint, 2);
  if (s.manual) {
    c.box(x + 151, y + 18, 5, 40, slate, 2);
    const float travel = std::clamp(s.clutch, 0.f, 1.f) * 40;
    if (travel > 0)
      c.box(x + 151, y + 58 - travel, 5, travel, s.clutch > .8f ? mint : amber,
            2);
  }
  if (s.indicator_left)
    c.text(x + 258, y + 9, 25, "←", mint);
  if (s.indicator_right)
    c.text(x + 284, y + 9, 25, "→", mint);
  const auto &game = sim.landscape.map;
  c.box(22, 22, 382, 91, panel, 12);
  c.box(36, 36, 58, 34, mint, 6);
  std::string line = s.line.empty() ? "—" : s.line;
  c.text(51, 38, 21, line, ink, 33);
  c.text(108, 35, 21,
         s.destination.empty() ? game.friendly_name : s.destination, white,
         275);
  c.text(
      37, 77, 14,
      s.stop.empty()
          ? game.spawns[sim.landscape.start].name
          : (rt.complete ? "Service complete"
             : rt.waypoint(rt.index)
                 ? (rt.waypoint_halt(rt.index) ? "Halt   " : "Via   ") + s.stop
                 : "Next   " + s.stop),
      gray, 250);
  if (rt.current() && !rt.complete)
    c.text(307, 76, 15, metres(rt.distance), mint, 83);
  if (!rt.services.empty()) {
    c.box(22, 121, 382, 36, panel, 9);
    const auto &leg = rt.services.at(rt.service);
    c.text(37, 129, 14,
           "Leg " + std::to_string(rt.service + 1) + " of " +
               std::to_string(rt.services.size()) + "    •    Trip " +
               std::to_string(leg.trip),
           white, 146);
    c.text(189, 129, 14,
           rt.layover > 0 ? "Depart in " + clock_string(std::ceil(rt.layover))
                          : "Due " + clock_string(leg.arrival),
           rt.layover > 0 ? amber : mint, 202);
  }
  if (const auto &host = sim.bus->host();
      host.schedule && !rt.complete &&
      host.next_stop < host.schedule->stops.size()) {
    const auto &stop = host.schedule->stops[host.next_stop];
    const auto delay =
        std::lround(host.delay_seconds + stop.departure - stop.arrival);
    const auto seconds = std::abs(delay);
    std::ostringstream label;
    label << (delay > 0 ? "Late " : delay < 0 ? "Early " : "On time ");
    if (seconds >= 3600)
      label << seconds / 3600 << ':' << std::setw(2) << std::setfill('0');
    label << seconds / 60 % 60 << ':' << std::setw(2) << std::setfill('0')
          << seconds % 60;
    const float top = rt.services.empty() ? 121.f : 165.f;
    c.box(22, top, 382, 36, panel, 9);
    c.text(37, top + 8, 14, "Next stop arrival", gray, 180);
    c.text(220, top + 8, 14, label.str(), delay > 0 ? amber : mint, 174);
  }
  c.box(c.w - 233, 22, 211, 67, panel, 11);
  c.text(c.w - 217, 30, 21, clock_string(s.time), white, 119);
  c.text(c.w - 93, 34, 14,
         std::to_string(std::lround(sim.options.temperature)) + " °C", mint,
         59);
  c.text(c.w - 216, 61, 13, game.friendly_name, gray, 106);
  c.text(c.w - 93, 61, 13, std::to_string(rt.onboard) + " pax", gray, 62);
  minimap(c, sim, scene);
  if (scene.substitute()) {
    c.box(c.w - 233, 99, 211, 32, panel, 8);
    c.text(c.w - 216, 106, 13,
           scene.body_source() == "hybrid" ? "Supplemented interior"
                                           : "Substitute vehicle body",
           amber, 182);
  }
  if (equipment.kneeling_requested || equipment.retarder_level ||
      equipment.retarder_active) {
    const float top = scene.substitute() ? 139.f : 99.f;
    c.box(c.w - 233, top, 211, 34, panel, 8);
    const auto label =
        equipment.kneeling_requested
            ? "Kneeling requested"
            : "Retarder   " + std::to_string(equipment.retarder_level) +
                  (equipment.retarder_active ? "    Braking" : "    Set");
    c.text(c.w - 216, top + 7, 14, label,
           equipment.retarder_active ? mint : amber, 184);
  }
  std::string hint;
  const auto work = sim.bus->maintenance();
  const auto ignition = sim.bus->ignition();
  if (work.refuelling)
    hint = "Refuelling    " + std::to_string(std::lround(100 * work.fraction)) +
           " %    •    Shift + I to stop";
  else if (s.surface_missing)
    hint = "Map edge   •   Home to return to entry point";
  else if (sim.status_seconds > 0)
    hint = sim.status;
  else if (work.engine_fault || work.electrical_fault ||
           work.transmission_fault || work.flat_battery)
    hint = "Vehicle fault    •    Shift + I for maintenance";
  else if (work.fuel && work.fraction < .05f)
    hint = "Low fuel    •    Shift + I for tank level";
  else if (ignition.stopping)
    hint = "Shutting down    •    " + tenths(ignition.elapsed) + " s";
  else if (ignition.starting && !s.traction_ready)
    hint = std::string(ignition.holding ? "Starter engaged"
                                        : "Starting sequence") +
           "    •    " + tenths(ignition.elapsed) + " s";
  else if (!s.traction_ready)
    hint = "I   Start engine";
  else if (rt.complete)
    hint = "Service complete";
  else if (rt.at_stop && (rt.leaving || rt.boarding))
    hint = "Boarding   " + std::to_string(rt.boarding) +
           "     •     Alighting   " + std::to_string(rt.leaving);
  else if (rt.layover > 0)
    hint = "Departure in   " + service_time(std::ceil(rt.layover));
  else if (sim.bus->shift_requires_brake())
    hint = "Hold the brake until the gear engages";
  else if (rt.at_stop && !s.parking_brake && s.door_front < .05f &&
           std::abs(s.speed) < .15f && sim.bus->front_requires_parking())
    hint = "Set the parking brake for the front door";
  else if (s.stop_requested)
    hint = "Stop requested";
  else if (s.manual && s.parking_brake && s.elapsed < 20)
    hint = "Hold left Ctrl   •   1–6 gears     N neutral     R reverse";
  else if (s.parking_brake && s.elapsed < 20)
    hint = "1   Drive      Space   Release brake      F1   Controls";
  if (!hint.empty()) {
    c.box(c.w / 2 - 211, c.h - 64, 422, 42, panel, 9);
    c.text(c.w / 2 - 193, c.h - 54, 15, hint, white, 385);
  }
}

std::string suspension(float value) {
  return std::to_string(std::lround(value * 1000)) + " mm";
}
void equipment_page(Canvas c, const Session &s, float x, float y) {
  const auto e = s.bus->equipment();
  const auto &t = s.bus->terminal();
  auto section = [&](float top, std::string name, std::string value,
                     bool present, std::string keys, std::string note) {
    c.box(x + 27, y + top, 790, 90, slate, 9);
    c.text(x + 43, y + top + 10, 19, name, white, 237);
    c.text(x + 289, y + top + 12, 16, present ? value : "Unavailable",
           present ? mint : gray, 502);
    c.text(x + 43, y + top + 49, 15, keys, present ? mint : gray, 237);
    c.text(x + 289, y + top + 49, 14, note, gray, 507);
  };
  section(82, "Body height",
          e.kneeling_requested ? "Kneeling requested"
                               : "Standard height requested",
          e.kneeling, ";   Lower      '   Raise",
          "Front suspension     L   " + suspension(e.suspension_left) +
              "     R   " + suspension(e.suspension_right));
  section(183, "Retarder",
          "Level " + std::to_string(e.retarder_level) + " of " +
              std::to_string(e.retarder_levels) +
              (e.retarder_active ? "     •     Braking" : "     •     Idle"),
          e.retarder, "−  Less    =  More    \\   Toggle",
          "Use the pedal brake to stop. Engagement depends on the bus.");
  section(284, "Automatic range",
          e.range ? "Limited to D" + std::to_string(e.range)
                  : "Full drive range",
          e.ranges > 0, "0   Cycle      1   Full drive",
          s.state().manual
              ? "Manual transmission. Hold left Ctrl while selecting a gear."
              : "The selector limits the highest gear. Drive restores normal "
                "shifting.");
  const std::string display = t.atron      ? "ATRON"
                              : t.efad     ? "EFAD"
                              : t.afr4     ? "AFR4"
                              : t.ibis     ? "IBIS"
                              : t.ticketer ? "Ticketer"
                                           : "Console";
  section(385, "On-board computer",
          display + (t.wayfarer  ? "     •     Wayfarer"
                     : t.printer ? "     •     Ticket printer"
                                 : ""),
          t.atron || t.efad || t.afr4 || t.ibis || t.ticketer || t.printer,
          "Keypad divide   Console",
          "Open the live panel to enter a route or issue a ticket.");
  c.text(x + 30, y + 505, 15,
         "Close with F1.     Y    Cab and climate      /    Driver report      "
         "Backspace    Timetable",
         gray, 777);
}

void controls(Canvas c, const Session &s, bool equipment) {
  const bool manual = s.state().manual;
  const float x = c.w / 2 - 422, y = c.h / 2 - 275;
  c.box(x, y, 844, 550, ink, 18);
  c.text(x + 30, y + 21, 27, equipment ? "Cab equipment" : "Driving controls");
  c.box(x + 435, y + 17, 222, 37, slate, 7);
  c.text(x + 450, y + 26, 15,
         equipment ? "Tab    Driving controls" : "Tab    Cab equipment", mint,
         196);
  c.text(x + 704, y + 26, 15, "F1   Close", mint);
  if (equipment) {
    equipment_page(c, s, x, y);
    return;
  }
  constexpr std::array<std::pair<const char *, const char *>, 24> keys{
      {{"W / S", "Accelerate / brake"},
       {"A / D", "Steer left / right"},
       {"1 / 2 / 3", "Drive / neutral / reverse"},
       {"Space", "Parking brake"},
       {"I", "Start or stop engine"},
       {"F / G", "Front / rear doors"},
       {"B", "Request a stop"},
       {"Q / E / X", "Indicate left / right / cancel"},
       {"Z / H", "Hazards / hold horn"},
       {"L / K", "Headlights / high beam"},
       {"J / U / V", "Cab / interior lights / wipers"},
       {"Pg Up / Down", "Previous / next stop"},
       {"Tab", "Switch cab and exterior"},
       {"F2 / F3 / F4", "Cab / exterior / passenger"},
       {"F5 / F6", "Map / free camera"},
       {"[   ]", "Cycle viewpoints"},
       {"Mouse wheel", "Zoom"},
       {"Right drag", "Look around"},
       {"Left click", "Operate dashboard"},
       {"F8 / F9", "HUD / diagnostics"},
       {"Home", "Reset at entry point"},
       {"P / Esc", "Pause / options"},
       {"F11", "Toggle fullscreen"},
       {"Free camera", "WASD move, T / Y rise / fall"}}};
  for (std::size_t i = 0; i < keys.size(); ++i) {
    const float col = x + 30 + static_cast<float>(i / 12) * 394,
                row = y + 79 + static_cast<float>(i % 12) * 37;
    if (i == 2 && manual) {
      c.text(col, row, 15, "Ctrl + 1–6", mint, 118);
      c.text(col + 129, row, 15, "Clutch + gear, N neutral, R back", white,
             241);
      continue;
    }
    c.text(col, row, 15, keys[i].first, mint, 118);
    c.text(col + 129, row, 15, keys[i].second, white, 241);
  }
  c.line(x + 29, y + 67, x + 815, y + 67, slate);
  c.text(x + 30, y + 518, 14,
         "Ctrl + F1  Devices     O  Driver     T  Tickets     `  Console     "
         "Del  Sign     F7  Save     F10  Service     F12  Load",
         gray, 769);
}
} // namespace

render::Frame loading_screen(int w, int h, std::string_view label,
                             float fraction) {
  render::Frame f;
  f.width = w;
  f.height = h;
  f.environment.shadows = f.environment.sky_enabled = false;
  f.environment.cloud = 0;
  Canvas c(f);
  const float x = c.w / 2 - 216, y = c.h / 2 - 75;
  c.box(0, 0, c.w, c.h, ink);
  c.text(x, y, 15, "OMSI     /     LINUX", mint);
  c.text(x, y + 32, 29, "Loading the route");
  c.box(x, y + 100, 432, 5, slate, 2);
  c.box(x, y + 100, 432 * std::clamp(fraction, 0.f, 1.f), 5, mint, 2);
  c.text(x, y + 123, 14, std::string(label), gray, 430);
  return f;
}

void FrameHistory::observe(std::uint64_t now) {
  if (previous && now > previous) {
    elapsed[next] = static_cast<float>(now - previous) / 1e6f;
    count = std::min(count + 1, elapsed.size());
    next = (next + 1) % elapsed.size();
  }
  previous = now;
}

void FrameHistory::draw(render::Frame &frame, const Session &sim) const {
  Canvas c(frame);
  const float x = c.w - 389, y = 186;
  c.box(x, y, 367, 210, panel, 11);
  c.text(x + 16, y + 13, 14, "FRAME INTERVAL    /    ms", mint);
  c.text(x + 264, y + 13, 13, "Shift + F9", gray);
  const auto sorted = [&] {
    auto values = elapsed;
    std::sort(values.begin(),
              values.begin() + static_cast<std::ptrdiff_t>(count));
    return values;
  }();
  const auto p95 = count ? sorted[(95 * count - 1) / 100] : 0.f;
  constexpr float width = 2.77f;
  const float range = std::max(40.f, std::ceil(p95 / 10) * 10);
  c.box(x + 16, y + 43, 334, 62, ink, 4);
  for (const float guide : {1000.f / 60, 1000.f / 30}) {
    const float gy = y + 105 - guide * 62 / range;
    c.line(x + 16, gy, x + 350, gy, slate);
  }
  for (std::size_t i = 0; i < count; ++i) {
    const float value =
        elapsed[(next + elapsed.size() - count + i) % elapsed.size()];
    const float h = std::clamp(value * 62 / range, 1.f, 62.f);
    const auto at = static_cast<float>(elapsed.size() - count + i);
    c.box(x + 17 + width * at, y + 105 - h, 2, h,
          value > 1000.f / 30 ? amber : mint);
  }
  if (count)
    c.text(x + 16, y + 113, 13,
           "P50  " + tenths(sorted[(count - 1) / 2]) + "     P95  " +
               tenths(p95) + "     Peak  " + tenths(sorted[count - 1]) +
               "     × " + std::to_string(count),
           white, 336);
  else
    c.text(x + 16, y + 113, 13, "Waiting for a second frame", gray);
  const auto state = sim.bus->ignition();
  std::string key = state.stopping   ? "Stopping"
                    : state.starting ? (state.holding ? "Starter" : "Starting")
                    : sim.state().engine_on      ? "Running"
                    : sim.state().traction_ready ? "Electric"
                    : state.powered              ? "Powered"
                                                 : "Off";
  c.text(x + 16, y + 146, 14, "Engine   " + key, white, 156);
  c.text(x + 185, y + 146, 14, "Delay   " + tenths(state.starter_delay) + " s",
         gray, 161);
  c.text(x + 16, y + 174, 14,
         "Air  1   " + tenths(state.pressure_1_bar) + " bar", mint, 158);
  c.text(x + 185, y + 174, 14,
         "Air  2   " + tenths(state.pressure_2_bar) + " bar", mint, 158);
}

Interface::Interface(const Session &s)
    : setup(s.options.menu), new_game(s.options.start_screen),
      aids(s.options.benchmark.sweep_seconds != 0), lesson(s) {
  if (s.options.sheet == Sheet::Actions || s.options.sheet == Sheet::Labels)
    commands.show(s, *this, s.options.sheet == Sheet::Labels);
  else if (s.options.sheet == Sheet::Pause)
    menu = true;
  else if (s.options.sheet == Sheet::Inspector)
    inspector.show();
  else if (s.options.sheet == Sheet::Duties)
    duties.show(s);
  else if (s.options.sheet == Sheet::Drivers)
    drivers.show(s);
  else if (s.options.sheet == Sheet::Save || s.options.sheet == Sheet::Load)
    saves.show(s.content, s.options.sheet == Sheet::Save);
  else if (s.options.sheet == Sheet::Settings)
    settings.show(s);
  else if (s.options.sheet == Sheet::Maintenance)
    maintenance.show();
  else if (s.options.sheet == Sheet::Weather)
    atmosphere.show(s);
  else if (s.options.sheet == Sheet::Equipment)
    help = equipment_help = true;
  else if (s.options.sheet == Sheet::Climate || s.options.sheet == Sheet::Doors)
    climate.show(s.options.sheet == Sheet::Doors);
  else
    sheet.show(s, s.options.sheet);
  if (s.options.terminal)
    terminal.show();
  configuring = s.options.input_setup;
  stats = s.options.diagnostics;
  timings.visible = s.options.frame_chart;
  coupling = s.options.coupling;
  autodrive = s.options.autodrive;
  mouse.enable(s.options.mouse_drive);
}

void Interface::move(int offset) {
  const auto count = static_cast<int>(PauseForm::rows.size());
  menu_pressed = -1;
  if (selected < 0)
    selected = offset > 0 ? 0 : count - 1;
  else
    selected = (selected + offset + count) % count;
}
void Interface::activate_menu(Session &s) {
  menu = false;
  menu_pressed = -1;
  switch (selected) {
  case 1:
    new_game = setup = true;
    break;
  case 2:
    saves.show(s.content, true);
    break;
  case 3:
    settings.show(s);
    break;
  case 4:
    quit = true;
    break;
  default:
    break;
  }
  selected = -1;
}
void Interface::menu_release(Session &s, float x, float y, int width,
                             int height) {
  if (!menu)
    return;
  selected = PauseForm(width, height).hit(x, y);
  if (selected >= 0 && menu_pressed == selected)
    activate_menu(s);
  menu_pressed = -1;
}

bool Interface::manual_sale(const Session &s) const {
  return s.desk && !s.desk->automatic() && s.desk->sale();
}

void Interface::fare_control(Session &s, int control) {
  if (!manual_sale(s))
    return;
  const bool issued = s.desk->sale()->issued;
  auto &index = issued ? coin : ticket;
  const auto n =
      issued ? s.desk->currency().coins.size() : s.desk->tickets().size();
  if (control == 2) {
    s.fare(Session::FareAction::Complete);
    return;
  }
  if (!n)
    return;
  if (control == 0) {
    if (!s.fare(issued ? Session::FareAction::Coin : Session::FareAction::Issue,
                index))
      s.message(issued ? "Choose a smaller coin"
                       : "Check ticket or wait for printer");
  } else
    index = (index + (control > 0 ? 1 : n - 1)) % n;
}

bool Interface::pointer(Session &s, float x, float y, int width, int height,
                        bool down) {
  const auto scale = Canvas::factor(width, height);
  const float rx = (x - static_cast<float>(width) / 2) / scale;
  const float ry = (y - static_cast<float>(height) / 2) / scale;
  if (settings.open()) {
    settings.pointer(s, x, y, width, height, down);
    return true;
  }
  if (maintenance.open()) {
    maintenance.pointer(s, rx, ry, down);
    return true;
  }
  if (atmosphere.open()) {
    atmosphere.pointer(s, rx, ry, down);
    return true;
  }
  if (!live_panel() && !sheet.open() && !help && !menu &&
      (s.options.ui || lesson.open()) &&
      lesson.pointer(s, rx, ry, static_cast<float>(height) / scale, down))
    return true;
  if (climate.open()) {
    climate.pointer(s, rx, ry, down);
    return true;
  }
  if (terminal.open()) {
    terminal.pointer(s, rx, ry, down);
    return true;
  }
  if (sheet.open()) {
    sheet.pointer(s, rx, ry, down);
    return true;
  }
  if (help) {
    if (down && rx >= 13 && rx <= 235 && ry >= -258 && ry <= -221)
      equipment_help = !equipment_help;
    else if (down)
      help = false;
    return true;
  }
  if (menu) {
    selected = PauseForm(width, height).hit(x, y);
    if (down)
      menu_pressed = selected;
    return true;
  }
  if (paused || !manual_sale(s))
    return false;
  const float local_x = x / scale - 22,
              local_y = y / scale - (stats ? 177 : 135);
  if (local_x < 0 || local_x > 366 || local_y < 0 || local_y > 250)
    return false;
  if (down && local_y >= 133 && local_y <= 179)
    fare_control(s, local_x < 57 ? -1 : (local_x >= 309 ? 1 : 0));
  if (down && local_y >= 190 && local_y <= 228)
    fare_control(s, 2);
  return true;
}

namespace {
void draw_coupling(Canvas c, const Session &sim, std::size_t index) {
  const auto sections = sim.bus->trailers();
  if (!index || index > sections.size())
    return;
  const auto &t = sections[index - 1];
  const auto &load = t.coupling;
  const float x = 22, y = sim.route.services.empty() ? 127.f : 170.f;
  c.box(x, y, 382, 320, panel, 11);
  c.text(x + 16, y + 14, 15,
         "COUPLING    " + std::to_string(index) + " / " +
             std::to_string(sections.size()),
         mint);
  c.text(x + 232, y + 15, 13, "Shift + F3    Next", gray, 136);
  const float deg = 180.f / std::numbers::pi_v<float>;
  const auto turn = t.joint_yaw * deg;
  c.text(x + 16, y + 42, 14,
         "Yaw   " + tenths(std::abs(turn)) + "°" +
             (turn < -.05f  ? " L"
              : turn > .05f ? " R"
                            : ""),
         white, 143);
  c.text(x + 156, y + 42, 14,
         "Pitch   " + std::string(t.joint_pitch * deg < -.05f ? "−" : "") +
             tenths(std::abs(t.joint_pitch * deg)) + "°",
         white, 124);
  c.text(x + 274, y + 42, 14,
         std::to_string(std::lround(t.speed * 3.6f)) + " km/h", white, 96);
  if (!load.valid) {
    c.text(x + 16, y + 112, 16, "Coupling load unavailable", amber, 348);
    c.text(x + 16, y + 141, 14, "Check road contact on every section.", gray,
           348);
    return;
  }
  const auto gauge = [&](int row, const char *name, float raw,
                         bool torque = false) {
    const float top = y + 76 + static_cast<float>(row) * 28;
    const float value = raw * .001f, limit = torque ? 15.f : 50.f;
    const float offset = 74 * std::clamp(value / limit, -1.f, 1.f);
    auto color =
        std::abs(value) > limit ? amber : (torque ? rgb(0x95c8fd) : mint);
    c.text(x + 16, top, 14, name, gray, 108);
    c.box(x + 124, top + 6, 148, 7, slate, 3);
    if (std::abs(offset) > .2f)
      c.box(x + 198 + std::min(0.f, offset), top + 6, std::abs(offset), 7,
            color, 2);
    c.box(x + 197, top + 3, 2, 13, white);
    c.text(x + 283, top, 14,
           std::string(value < -.05f ? "−" : "") + tenths(std::abs(value)) +
               (torque ? " kNm" : " kN"),
           color, 92);
  };
  gauge(0, "World X", load.world.x);
  gauge(1, "World Y", load.world.y);
  gauge(2, "World Z", load.world.z);
  gauge(3, "Drive torque", load.wheel_torque, true);
  gauge(4, "Body right", load.parent.x);
  gauge(5, "Body up", load.parent.y);
  gauge(6, "Body forward", load.parent.z);
  c.text(x + 16, y + 283, 13,
         "Estimated pin load   •   ±50 kN     Drive   ±15 kNm", gray, 350);
}

void draw_sale(Canvas c, const Session &s, const Interface &ui) {
  const auto &desk = *s.desk;
  const auto &sale = *desk.sale();
  const auto &fare = desk.tickets().at(sale.ticket);
  const float x = 22, y = ui.stats ? 177 : 135;
  c.box(x, y, 366, 250, ink, 13);
  c.text(x + 18, y + 14, 13, "TICKET SALE", mint);
  c.text(x + 234, y + 14, 13, "T    Automatic", gray, 119);
  c.text(x + 18, y + 40, 19, fare.english.empty() ? fare.name : fare.english,
         white, 326);
  c.text(x + 18, y + 77, 13, "Fare", gray);
  c.text(x + 126, y + 77, 13, "Received", gray);
  c.text(x + 235, y + 77, 13, "Change due", gray);
  c.text(x + 18, y + 96, 16, desk.format(sale.price), white, 103);
  c.text(x + 126, y + 96, 16, desk.format(sale.paid), white, 103);
  c.text(x + 235, y + 96, 16, desk.format(sale.due()),
         sale.due() ? amber : mint, 110);
  c.box(x + 16, y + 133, 37, 43, slate, 7);
  c.box(x + 313, y + 133, 37, 43, slate, 7);
  c.text(x + 28, y + 136, 25, "‹", white);
  c.text(x + 325, y + 136, 25, "›", white);
  std::string choice;
  if (sale.issued && !desk.currency().coins.empty())
    choice = "Return " + desk.format(desk.currency().coins.at(ui.coin).value);
  else {
    const auto &selected = desk.tickets().at(ui.ticket);
    choice = "Print " +
             (selected.english.empty() ? selected.name : selected.english);
  }
  c.box(x + 59, y + 133, 248, 43, mint, 7);
  c.text(x + 71, y + 145, 15, choice, ink, 222);
  c.box(x + 16, y + 188, 334, 34, slate, 6);
  c.text(x + 29, y + 195, 14, "End    Complete this sale", white, 305);
  c.text(x + 21, y + 226, 12, "Comma / period   Choose       Enter   Apply",
         gray, 329);
}
} // namespace

void Interface::draw(render::Frame &f, const Session &s,
                     const Presentation &scene) const {
  Canvas c(f);
  if (commands.open()) {
    commands.draw(f, s, *this);
    return;
  }
  if (inspector.open()) {
    inspector.draw(f, s, scene);
    return;
  }
  if (duties.open()) {
    duties.draw(f, s, scene);
    return;
  }
  if (drivers.open()) {
    drivers.draw(f, s);
    return;
  }
  if (saves.open()) {
    saves.draw(f, s);
    return;
  }
  if (settings.open()) {
    settings.draw(f, s);
    return;
  }
  if (maintenance.open()) {
    maintenance.draw(f, s);
    return;
  }
  if (atmosphere.open()) {
    atmosphere.draw(f, s);
    return;
  }
  if (lesson.open()) {
    lesson.draw(f, s);
    return;
  }
  if (climate.open()) {
    climate.draw(f, s);
    return;
  }
  if (terminal.open()) {
    terminal.draw(f, s);
    return;
  }
  if (sheet.open()) {
    sheet.draw(f, s);
    return;
  }
  if (menu && !help) {
    PauseForm(f.width, f.height).draw(f.ui, selected, menu_pressed);
    return;
  }
  if (s.options.ui && !help) {
    if (aids)
      gauges(c, s, scene);
    else if (s.status_seconds > 0 && !s.status.empty())
      c.text(4, 4, 15, s.status, rgb(0xff0000), c.w - 8);
  }
  if (const auto *actor = scene.cameras.followed(s);
      actor && s.options.ui && !menu && !help) {
    c.box(c.w / 2 - 166, 22, 332, 69, panel, 9);
    c.text(c.w / 2 - 151, 30, 16,
           "Viewing   " + actor->line + "    " + actor->destination, mint, 301);
    c.text(c.w / 2 - 151, 59, 13,
           std::to_string(std::lround(3.6f * actor->speed)) +
               " km/h    •    F3 returns to your bus",
           gray, 302);
  } else if (lesson.available() && s.options.ui && !menu && !help)
    lesson.draw(f, s);
  else if (autodrive && s.options.ui && !menu && !help) {
    c.box(c.w / 2 - 137, 22, 274, 42, panel, 9);
    const auto status = s.route.layover > 0
                            ? "Waiting for time"
                            : (driver_status.empty() ? "Ready" : driver_status);
    c.text(c.w / 2 - 122, 32, 15, "AUTO   /   " + status, mint, 244);
  }
  if (coupling && !menu && !help && !manual_sale(s))
    draw_coupling(c, s, coupling);
  else if (stats && !menu && !help) {
    auto row = "FPS  " + std::to_string(std::lround(fps)) + "     Draws  " +
               std::to_string(last.calls) + "     Triangles  " +
               std::to_string(last.triangles) + "     Textures  " +
               std::to_string(last.textures);
    const float top = s.options.ui && !s.route.services.empty() ? 170.f : 127.f;
    c.box(22, top, 490, 35, panel, 6);
    c.text(34, top + 7, 14, row, mint, 465);
    int i = 0;
    for (const auto &mirror : f.mirrors) {
      const float x = 22 + static_cast<float>(i) * 162, y = top + 51;
      c.box(x, y, 158, 181, panel, 7);
      f.ui.picture((x + 4) * c.scale, (y + 4) * c.scale, 150 * c.scale,
                   150 * c.scale, mirror.texture);
      c.text(x + 9, y + 157, 12, "Mirror " + std::to_string(i), gray);
      ++i;
    }
  }
  if (timings.visible && !menu && !help)
    timings.draw(f, s);
  if (!menu && !help && !paused && manual_sale(s))
    draw_sale(c, s, *this);
  else if (!menu && !help && !paused && s.options.ui && aids &&
           !mouse.enabled() && !hover.empty()) {
    c.box(c.w / 2 - 165, c.h - 108, 330, 35, panel, 7);
    c.text(c.w / 2 - 149, c.h - 100, 14, hover, mint, 296);
  }
  if (paused && !menu && !help) {
    c.box(c.w / 2 - 119, c.h / 2 - 33, 238, 66, panel, 11);
    c.text(c.w / 2 - 92, c.h / 2 - 14, 20, "Paused    •    P to drive", white,
           186);
  }
  if (help)
    controls(c, s, equipment_help);
  else if (s.options.ui && !paused && !mouse.enabled() && !manual_sale(s))
    commands.draw_arrow(f);
}
} // namespace openbus::app
