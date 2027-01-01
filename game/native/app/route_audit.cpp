#include "route_audit.hpp"
#include "report_json.hpp"
#include "session.hpp"
#include "user_files.hpp"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace openbus::app {
namespace {
constexpr std::string_view header = R"({"schema":"openbus-route-audit/v1",)";
constexpr std::size_t event_limit = 4096;

// Thresholds flag candidates for visual review. A steady grade can produce
// a large height change at speed, so allow 35% of horizontal patch travel.
constexpr float step_margin = .18f, slope_allowance = .35f;
constexpr float axle_split = .45f, travel_limit = .5f;
} // namespace

std::string_view surface_name(SurfaceSource source) {
  switch (source) {
  case SurfaceSource::Terrain:
    return "terrain";
  case SurfaceSource::Road:
    return "road";
  case SurfaceSource::Edge:
    return "edge";
  default:
    return "other";
  }
}

RouteAudit::RouteAudit(const Session &sim)
    : previous(sim.bus->wheel_contacts()), resets(sim.resets) {
  bodies.push_back(sim.state().transform());
  for (const auto &trailer : sim.bus->trailers())
    bodies.push_back(trailer.transform());
}

void RouteAudit::record(const Session &sim, Key key, Point3 p, float value,
                        SurfaceSource source) {
  const int frame = sim.frame;
  // Keep a single peak and an inclusive tick range per uninterrupted event.
  if (auto it = recent.find(key); it != recent.end()) {
    auto &event = events[it->second];
    if (event.last + 1 == frame) {
      event.last = frame;
      if (std::abs(value) > std::abs(event.value)) {
        event.peak = frame;
        event.stop = sim.route.index;
        event.position = p;
        event.tile = sim.landscape.tile_at(p);
        event.source = source;
        event.value = value;
      }
      return;
    }
  }
  if (events.size() >= event_limit) {
    ++omitted;
    return;
  }
  recent[key] = events.size();
  events.push_back({key, frame, frame, frame, sim.route.index, p, source, value,
                    sim.landscape.tile_at(p)});
}

void RouteAudit::observe(const Session &sim, bool automatic) {
  const auto &state = sim.state();
  const bool reset = resets != sim.resets;
  resets = sim.resets;
  if (reset)
    recent.clear();
  auto current = sim.bus->wheel_contacts();
  if (state.surface_missing)
    record(sim, {"missing_surface", 0, -1, 0}, state.position, 0);
  for (std::size_t i = 0; i < current.size(); ++i) {
    const auto &wheel = current[i];
    ++samples;
    terrain += wheel.source == SurfaceSource::Terrain;
    roads += wheel.source == SurfaceSource::Road;
    edges += wheel.source == SurfaceSource::Edge;
    const auto note = [&](std::string_view kind, float value) {
      record(sim, {kind, wheel.section, static_cast<int>(i), 0}, wheel.patch,
             value, wheel.source);
    };
    max_travel = std::max(max_travel, std::abs(wheel.travel));
    if (std::abs(wheel.travel) > travel_limit)
      note("travel_m", wheel.travel);
    if (wheel.right) {
      const auto split = wheel.patch.y - current[i - 1].patch.y;
      max_split = std::max(max_split, std::abs(split));
      if (std::abs(split) > axle_split)
        note("right_minus_left_m", split);
    }
    if (!reset && previous.size() == current.size()) {
      const auto delta = wheel.patch - previous[i].patch;
      max_step = std::max(max_step, std::abs(delta.y));
      if (std::abs(delta.y) >
          step_margin + slope_allowance * std::hypot(delta.x, delta.z))
        note("step_m", delta.y);
    }
  }
  previous = std::move(current);

  if (state.contact)
    record(sim, {"contact_mps", state.contact_section, -1, state.contact->id},
           state.contact->point, state.impact_speed);
  if (!sim.options.needs_collision_index())
    return;
  // AUTO bypasses the physical sweep. Test its actual completed segment
  // against static objects only, without rewinding moving traffic.
  auto inspect = [&](std::size_t section, const vehicle::Spec &spec, Mat4 to) {
    auto &from = bodies.at(section);
    if (automatic && !reset) {
      if (auto hit =
              sim.landscape.collision.sweep(from, to, spec.size, spec.centre))
        record(sim, {"auto_overlap", section, -1, hit->id}, hit->point, 0);
    }
    from = to;
  };
  inspect(0, sim.bus->spec(), state.transform());
  std::size_t section = 0;
  for (const auto &trailer : sim.bus->trailers())
    inspect(++section, trailer.spec, trailer.transform());
}

void RouteAudit::write(const Session &sim, std::string_view driver, bool parked,
                       std::string_view end_reason) const {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << header << std::setprecision(9) << std::boolalpha << "\n\"map\":";
  const auto &root = sim.content.root();
  json_string(out, report_path(root, platform::path(sim.options.map)));
  out << ",\"bus\":";
  json_string(out, report_path(root, sim.selection.vehicle.bus));
  out << ",\"schedule\":";
  json_string(out, report_path(root, sim.selection.vehicle.schedule));
  out << ",\"end_reason\":";
  json_string(out, end_reason);
  out << ",\"driver\":";
  json_string(out, driver);
  out << ",\"ticks\":" << sim.frame
      << ",\"distance_m\":" << sim.state().distance << ",\"parked\":" << parked
      << ",\"served\":" << sim.route.served_count
      << ",\"expected\":" << sim.expected_stops()
      << ",\"stop\":" << sim.route.index << ",\"boarded\":" << sim.route.boarded
      << ",\"alighted\":" << sim.route.alighted
      << ",\"onboard\":" << sim.route.onboard << ",\"resets\":" << sim.resets
      << ",\"body_checks\":" << sim.options.needs_collision_index()
      << ",\"auto_clearance\":" << sim.options.auto_clearance
      << ",\"tyre_response\":" << sim.options.tyre_response
      << ",\"suspension_response\":" << sim.options.suspension_response
      << ",\"passenger_balance\":" << sim.options.passenger_balance
      << ",\"junction_grades\":" << sim.options.junction_grades
      << ",\"missing_surface_ticks\":" << sim.missing_surface_ticks
      << ",\"impacts\":" << sim.impacts << ",\n\"wheel_samples\":" << samples
      << ",\"terrain_samples\":" << terrain << ",\"road_samples\":" << roads
      << ",\"edge_samples\":" << edges << ",\"max_step_m\":" << max_step
      << ",\"max_travel_m\":" << max_travel
      << ",\"max_axle_split_m\":" << max_split << ",\n\"visits\":[";
  // Reuse the driver's actual stop log, including pass-through waypoints.
  // A joined service can share a terminal with the preceding trip.
  for (std::size_t i = 0; i < sim.report.visits.size(); ++i) {
    const auto &visit = sim.report.visits[i];
    if (i)
      out << ',';
    out << "{\"stop\":" << visit.index << ",\"name\":";
    json_string(out, visit.stop);
    out << ",\"run\":" << visit.run << ",\"elapsed_s\":" << visit.elapsed
        << ",\"delay_s\":" << visit.delay << ",\"boarded\":" << visit.boarded
        << ",\"alighted\":" << visit.alighted
        << ",\"onboard\":" << visit.onboard << '}';
  }
  out << "],\n\"guide_issues\":[";
  std::size_t issues = 0;
  for (std::size_t i = 0; i < sim.route.stands.size(); ++i) {
    const auto &stand = sim.route.stands[i];
    const auto failure = i && i < sim.route.guides.size()
                             ? std::string_view(sim.route.guides[i].failure)
                             : std::string_view{};
    if (stand.located && failure.empty())
      continue;
    if (issues++)
      out << ',';
    out << "{\"stop\":" << i << ",\"name\":";
    json_string(out, stand.stop.name);
    out << ",\"located\":" << stand.located << ",\"failure\":";
    json_string(out, report_message(root, std::string(failure)));
    out << '}';
  }
  out << "],\n\"omitted_samples\":" << omitted << ",\"events\":[";
  bool first = true;
  for (const auto &event : events) {
    const auto &[kind, section, wheel, object] = event.key;
    const auto p = event.position;
    if (!first)
      out << ',';
    first = false;
    out << "\n{\"kind\":\"" << kind << "\",\"first\":" << event.first
        << ",\"last\":" << event.last << ",\"peak\":" << event.peak
        << ",\"stop\":" << event.stop << ",\"section\":" << section
        << ",\"wheel\":" << wheel << ",\"object\":" << object
        << ",\"source\":\"" << surface_name(event.source)
        << "\",\"value\":" << event.value << ",\"x\":" << p.x
        << ",\"y\":" << p.y << ",\"z\":" << p.z << ",\"tile\":";
    if (event.tile) {
      // The region may have streamed out since the observed tick.
      const auto &tile = sim.landscape.map.tiles.at(*event.tile);
      const auto local = p - sim.landscape.origins.at(*event.tile);
      out << "{\"index\":" << *event.tile << ",\"x\":" << tile.x
          << ",\"z\":" << tile.z << ",\"local_x\":" << local.x
          << ",\"local_z\":" << local.z << '}';
    } else
      out << "null";
    out << '}';
  }
  out << "]}\n";
  write_user_file(
      sim.content, sim.options.route_audit, out.view(),
      [](std::string_view first_line) { return first_line == header; });
  std::cout << "route_events=" << events.size() << " guide_issues=" << issues
            << " wheel_samples=" << samples << " omitted_samples=" << omitted
            << '\n';
}
} // namespace openbus::app
