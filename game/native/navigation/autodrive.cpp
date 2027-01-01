#include "autodrive.hpp"

#include <algorithm>
#include <limits>

namespace openbus::navigation {
namespace {

using app::Guide;
using vehicle::Action;
using vehicle::Gear;

Point3 flat(Point3 p) { return {p.x, 0, p.z}; }
Point3 tangent(const Guide &path, float s) {
  return normalized(flat(path.sample(s + 1.5f) - path.sample(s - 1.5f)),
                    {0, 0, 1});
}

struct Projection {
  float along{}, offset = std::numeric_limits<float>::infinity();
};

// Project onto the polyline in the horizontal plane. Extrapolate a short
// approach from the first tangent, since a spawn may precede the first path.
Projection project(const Guide &path, Point3 position, float lo, float hi) {
  Projection nearest;
  for (std::size_t i = 1; i < path.points.size(); ++i) {
    const float start = path.distances[i - 1], end = path.distances[i];
    // The first segment includes the 30 m spawn approach. While
    // approaching from more than one preview window away even the
    // upper search bound can still precede the first authored point.
    if ((i == 1 ? -30.0f : start) > hi)
      break;
    if (end < lo)
      continue;
    const Point3 a = path.points[i - 1];
    const auto direction = flat(path.points[i] - a) / (end - start);
    const float first = std::max(lo - start, i == 1 ? -30.f : 0.f);
    const float last = std::min(hi - start, end - start);
    if (last < first)
      continue;
    const float local =
        std::clamp(dot(flat(position - a), direction), first, last);
    const float distance = length(flat(position - a) - direction * local);
    if (distance < nearest.offset)
      nearest = {start + local, distance};
  }
  return nearest;
}

float safe_speed(float speed, float distance) {
  // Desired service deceleration around 1.25 m/s². Leave room for
  // pneumatic and controller response before every speed reduction.
  return std::sqrt(speed * speed + 2.5f * std::max(0.0f, distance - 0.7f));
}
float posted_speed(float limit, float bumper_distance) {
  // The nose enters the new zone first. Reserve three metres for brake
  // response and a small steady-state margin on a downhill approach.
  return safe_speed(std::max(.5f, limit - .3f), bumper_distance - 3);
}
float corner_speed(const Guide &guide, float s) {
  const auto a = guide.sample(s - 2), b = guide.sample(s),
             c = guide.sample(s + 2);
  auto u = flat(b - a), v = flat(c - b);
  if (length(u) < 0.05f || length(v) < 0.05f)
    return 90.f / 3.6f;
  float curvature =
      2 * length(normalized(u) - normalized(v)) / (length(u) + length(v));
  return std::sqrt(1.45f / std::max(0.001f, curvature));
}

// On a tight turn the front corner follows a larger circle than the rear
// axle. Bias the rear axle towards the inside of the bend to share the
// swept width between the two sides. Limit the shift to stay in the lane.
float bend_offset(const Guide &guide, float distance, float front,
                  float width) {
  const auto a = guide.sample(distance - 8), b = guide.sample(distance),
             c = guide.sample(distance + 8);
  const auto u = flat(b - a), v = flat(c - b);
  const float lu = length(u), lv = length(v);
  if (lu < 1 || lv < 1)
    return 0;
  const float curvature = 2 * cross(u / lu, v / lv).y / (lu + lv);
  // For lane radius R and axle radius r, balance the inside wheel
  // envelope (r - w/2) and the outside front corner around R.
  // Their mean is R when r = R - front²/(4R + 2w).
  const auto shift =
      front * front * curvature / (4 + 2 * width * std::abs(curvature));
  return std::clamp(shift, -1.25f, 1.25f);
}

// At a ramp exit the outside of a bend may drop straight to a lower
// carriageway. During a slow turn inspect both sides of the deck ahead.
// Ask for another 75 cm on the inside only where it still has support.
float deck_offset(const app::Landscape &landscape, const Guide &guide,
                  float progress, float bend, float speed, float front,
                  float width) {
  if (std::abs(bend) <= .35f || speed >= 5)
    return 0;
  for (float d = 2; d <= 16; d += 1.5f) {
    const float station = progress + d;
    const float lean = bend_offset(guide, station, front, width);
    if (std::abs(lean) < .36f || lean * bend < 0)
      continue;
    const auto p = guide.sample(station);
    const auto dir = tangent(guide, station);
    const auto inward = Point3{dir.z, 0, -dir.x} * std::copysign(1.f, lean);
    const auto outer = p - inward * (width * .5f + 1.35f);
    const auto outside = landscape.sample(outer.x, outer.z);
    if (!outside || std::abs(outside->elevation - p.y) <= .55f)
      continue;
    const auto inner = p + inward * (width * .5f + .75f);
    const auto inside = landscape.sample(inner.x, inner.z);
    if (inside && std::abs(inside->elevation - p.y) < .35f)
      return std::copysign(.75f, lean);
  }
  return 0;
}

// A parked car may overhang the lane even with its marker well clear of
// the centreline. Project the actual oriented body onto the local normal.
struct Clearance {
  float offset{}, extra{};
};

Clearance clearance_offset(const app::Landscape &landscape, const Guide &guide,
                           float distance, float width, float front,
                           Point3 position, float speed) {
  const auto aim = guide.sample(distance);
  float left = 0, right = 0, outside = 0;
  float available_left = std::numeric_limits<float>::infinity(),
        available_right = available_left;
  enum class Source { parked, queue, car, passing, bus, forecast };
  const auto consider = [&](const Mat4 &pose, Point3 centre, float w, float l,
                            Source source) {
    const bool parked = source == Source::parked;
    const bool predicted = !parked && source != Source::queue;
    const auto relative = centre - aim;
    if (dot(relative, relative) > 22 * 22 || std::abs(relative.y) > 3)
      return;
    const auto spot = project(guide, centre, distance - 22, distance + 22);
    if (spot.offset > 6)
      return;
    const auto forward = tangent(guide, spot.along);
    const auto lateral = Point3{forward.z, 0, -forward.x};
    const auto side = dot(centre - guide.sample(spot.along), lateral);
    // During a lane change a slow parallel queue may still be beside
    // the bus when its centre is already behind our front corner.
    // Leave space beside it. Use braking for a vehicle directly ahead.
    float inward = 0;
    if (!parked) {
      if (std::abs(side) < 1.4f)
        return;
      const float alignment = dot(forward, pose.vector({0, 0, 1}));
      // A car arriving from behind can reach the same exit as
      // the bus. Reserve lateral room for its approaching flank.
      if (predicted && alignment > -.94f &&
          !(source == Source::passing && alignment > .975f))
        return;
      // At the inside of a turn the front and rear of a stopped
      // vehicle straddle different guide tangents. Its projection
      // can differ by up to about 40 degrees from our reverse axis.
      if (alignment < -.75f) {
        // On the outside of a bend, the front corner can sweep
        // beyond the guide even when the axle is well inside it.
        // Compare the predicted corner with the near front corner
        // of the opposing vehicle in the outgoing lane's frame.
        const float sign = std::copysign(1.f, side);
        const auto corner = centre + pose.vector({.5f * w * sign, 0, .5f * l});
        const auto near = project(guide, corner, distance - 30, distance + 22);
        const auto axle = near.along - front;
        const auto lean = bend_offset(guide, axle, front, width);
        const bool car = source == Source::car || source == Source::passing;
        if (lean * sign < (car ? -.9f : -.25f) && axle > 1.5f) {
          const auto dir = tangent(guide, axle),
                     exit = tangent(guide, near.along);
          const Point3 normal{exit.z, 0, -exit.x};
          const auto tip =
              guide.sample(axle) + dir * front +
              Point3{dir.z, 0, -dir.x} * (lean + .5f * width * sign);
          const float room = sign * dot(corner - tip, normal);
          const float u =
              std::clamp((16 - std::abs(axle - distance)) / 10, 0.f, 1.f);
          const bool approaching =
              source == Source::bus || source == Source::forecast;
          const float narrow =
              approaching ? .5f * (width + w) + 1.15f - std::abs(side) : 0.f;
          const float extra =
              std::clamp(std::max(.35f - room, narrow), 0.f, .85f) * u * u *
              (3 - 2 * u);
          outside = std::max(outside, extra);
          if (side > 0)
            left = std::max(left, extra);
          else
            right = std::max(right, extra);
        }
        // On paired curves, the oncoming vehicle's leading corner
        // can lie closer to the guide than its centre and side
        // suggest. Keep the inside of our axle clear of it too.
        if (source == Source::bus) {
          const auto shift = bend_offset(guide, near.along, front, width);
          if (shift * sign > .25f) {
            const auto dir = tangent(guide, near.along);
            const float room = sign * dot(corner - guide.sample(near.along),
                                          Point3{dir.z, 0, -dir.x}) -
                               .5f * width - std::abs(shift);
            const float u = std::clamp(
                (18 - std::abs(near.along - distance)) / 10, 0.f, 1.f);
            const float extra =
                std::clamp(.45f - room, 0.f, 1.25f) * u * u * (3 - 2 * u);
            if (side > 0)
              left = std::max(left, extra);
            else
              right = std::max(right, extra);
          }
        }
        if (predicted)
          return;
        // An oncoming queue on the inside of a left turn may
        // leave room for the centreline but not the planned
        // inward shift of the rear axle. Preserve that clearance.
        const float shift = bend_offset(guide, spot.along, front, width);
        if (shift * side <= 0)
          return;
        inward = std::abs(shift);
      } else if (alignment < .975f)
        return;
    }
    const float span = .5f * (std::abs(dot(lateral, pose.vector({w, 0, 0}))) +
                              std::abs(dot(lateral, pose.vector({0, 0, l}))));
    const float room = std::abs(side) - span - .5f * width - inward;
    // A fast car may be passing just as the opposite front corner
    // reaches a row of parked cars. Bound any evasive adjustment
    // by the actual space on that side, including 20 cm clearance.
    if (parked && std::abs(spot.along - distance) < front + 4) {
      auto &available = side > 0 ? available_right : available_left;
      available = std::min(available, std::max(0.f, room - .2f));
    }
    if (room >= .45f)
      return;
    const float u =
        std::clamp((19 - std::abs(spot.along - distance)) / 11, 0.f, 1.f);
    const float shift =
        std::min(parked ? 1.25f : .8f, .45f - room) * u * u * (3 - 2 * u);
    if (side > 0)
      left = std::max(left, shift);
    else
      right = std::max(right, shift);
  };
  for (const auto &[_, region] : landscape.loaded)
    for (const auto &car : region.parked_bodies)
      consider(car.world, car.world.point(car.centre), car.size.x, car.size.z,
               Source::parked);
  for (const auto *actors :
       {&landscape.traffic.agents(), &landscape.traffic.buses()})
    for (const auto &actor : *actors) {
      if (actor.kind != 1 && actor.speed < 2)
        consider(actor.transform, actor.transform.point({}), actor.width,
                 actor.length, Source::queue);
      // A moving oncoming bus can arrive at a narrow exit while
      // our front corner is still sweeping across the other lane.
      // Use this forecast only for the outside of a tight turn.
      else if (actor.kind == 2) {
        consider(actor.transform, actor.transform.point({}), actor.width,
                 actor.length, Source::bus);
        consider(
            actor.transform,
            actor.transform.point({0, 0, std::min(18.f, actor.speed * 2.5f)}),
            actor.width, actor.length, Source::forecast);
      } else if (actor.kind == 0) {
        // A fast car beside a slower bus can reach the outside
        // of a bend before its flank clears the front corner.
        // Do not steer away from general parallel traffic.
        const auto delta = actor.transform.point({}) - position;
        const float along = dot(delta, actor.transform.vector({0, 0, 1}));
        const float side = dot(delta, actor.transform.vector({1, 0, 0}));
        const auto source = actor.speed > speed + 2 && speed < 6 &&
                                    along >= -10 && along < 8 &&
                                    std::abs(side) < 3.5f
                                ? Source::passing
                                : Source::car;
        consider(actor.transform, actor.transform.point({}), actor.width,
                 actor.length, source);
        if (length(actor.transform.point({}) - aim) < 32) {
          std::array<Mat4, 10> ahead;
          const auto n = landscape.traffic.preview(
              actor.id, std::span(ahead).first(
                            std::size_t(std::min(10.f, actor.speed + 1))));
          if (n > 1)
            consider(ahead[n - 1], ahead[n - 1].point({}), actor.width,
                     actor.length, source);
        }
      }
    }
  return {std::clamp(right - left, -available_left, available_right), outside};
}

} // namespace

BerthAim berth_aim(const app::Guide &guide, float preview, float station,
                   float door_to_pivot) {
  const auto point = guide.sample(preview);
  const float remaining = station - preview;
  // A long vehicle stops its rear axle before the station. Complete a
  // parallel lane change before that point, blending over the approach.
  const float approach = std::max(15.f, 4.f * door_to_pivot);
  const float u =
      std::clamp((door_to_pivot + approach - remaining) / approach, 0.f, 1.f);
  if (u <= 0)
    return {point, 0};
  const auto platform = guide.sample(station);
  const auto forward = normalized(flat(platform - guide.sample(station - 1.5f)),
                                  tangent(guide, station));
  // Preserve a curved approach when the berth immediately follows a turn.
  const auto incoming = tangent(guide, station - door_to_pivot - 8);
  if (dot(incoming, forward) < .9f)
    return {point, 0};
  const Point3 right{forward.z, 0, -forward.x};
  // Leave normal steering intact unless the rear-axle stopping station
  // is materially displaced from the final lane.
  const auto axle = guide.sample(station - door_to_pivot);
  if (std::abs(dot(platform - axle, right)) < .75f)
    return {point, 0};
  const float blend = u * u * (3 - 2 * u);
  const float offset = dot(platform - point, right);
  // Only adjust the lateral target; longitudinal braking retains the
  // authored station and the physical distance from the axle to the door.
  return {point + right * (offset * blend), blend};
}

bool berth_aligned(const app::Guide &guide, float station, Point3 door_centre,
                   Point3 forward) {
  const auto lane = tangent(guide, station);
  const Point3 lateral{lane.z, 0, -lane.x};
  const auto delta = flat(door_centre - guide.sample(station));
  return dot(lane, forward) > .8f && std::abs(dot(delta, lateral)) <= 1.35f &&
         std::abs(dot(delta, lane)) <= 2.5f;
}

void Driver::reset() { *this = {}; }

// The route-following policy produces driver inputs. A manual gearbox adds
// clutch and lever decisions while the installed vehicle script owns torque.
vehicle::Controls Driver::update(app::Session &session, float dt) {
  if (!service_initialized) {
    if (const auto &schedule = session.bus->host().schedule) {
      const auto &route = session.route;
      if (route.services.empty())
        session.bus->set_service(schedule->line, schedule->target,
                                 schedule->profile);
      else {
        const auto &leg = route.services.at(route.service);
        session.bus->set_service(leg.line, leg.target, leg.profile,
                                 route.service, leg.first);
      }
    }
    service_initialized = true;
  }
  auto controls = follow(session, dt);
  climate_timer -= dt;
  if (climate_timer <= 0) {
    climate_timer = 1;
    auto &bus = *session.bus;
    const auto air = bus.climate();
    const int wipers =
        session.options.rain > .01f
            ? std::min(air.wiper_modes, session.options.rain > .5f ? 2 : 1)
            : 0;
    if (air.wiper_mode != wipers)
      bus.trigger(air.wiper_mode < wipers ? "vehicle_wiper_more"
                                          : "vehicle_wiper_less");
    if (!session.options.auto_heating) {
      const bool cold = air.cabin_temperature < 19;
      const bool hot = air.cabin_temperature > 24;
      if (air.heater && ((cold && !air.heater_on) ||
                         (air.cabin_temperature > 22 && air.heater_on)))
        bus.trigger("vehicle_heater");
      if (air.aircon && ((hot && !air.aircon_on) ||
                         (air.cabin_temperature < 22 && air.aircon_on)))
        bus.trigger("vehicle_aircon");
      if (air.temperature_control && cold && air.temperature_setting < .8f)
        bus.trigger("vehicle_temp_more");
      if (air.temperature_control && hot && air.temperature_setting > .2f)
        bus.trigger("vehicle_temp_less");
      if (air.fan && (cold || hot) && air.fan_setting < .45f)
        bus.trigger("vehicle_fan_more");
    }
    if (air.defrost && air.relative_humidity > .85f && !air.defrost_on)
      bus.trigger("vehicle_defrost");
    if (air.defrost && air.relative_humidity < .65f && air.defrost_on)
      bus.trigger("vehicle_defrost");
  }
  if (session.state().manual)
    drive_manual(*session.bus, controls, dt);
  return controls;
}

// Translate the shared speed and stop policy into a driver's lever and
// clutch inputs. The bus and its installed script own every gear change,
// pedal slew, engine RPM and torque calculation.
void Driver::drive_manual(vehicle::Bus &bus, vehicle::Controls &controls,
                          float dt) {
  const auto &state = bus.state();
  const int gear = state.manual_gear;
  const float speed = state.speed;
  shift_lock = std::max(0.f, shift_lock - dt);
  shift_hold = std::max(0.f, shift_hold - dt);
  const bool stopping = controls.brake > .05f && controls.throttle == 0;
  if (phase != Phase::approach || (!state.engine_on && !state.traction_ready) ||
      (stopping && speed < .5f)) {
    controls.throttle = 0;
    controls.clutch = 1;
    shift_hold = shift_lock = 0;
    shift_target = 0;
    if (gear && state.clutch > .8f)
      bus.shift(0);
    return;
  }
  if (!shift_target && shift_hold <= 0) {
    if (gear <= 0 || (speed < 1.5f && gear > 1))
      shift_target = 1;
    else if (shift_lock <= 0 && state.clutch < .1f) {
      if (gear < 6 && state.rpm > 1850 && controls.throttle > .1f)
        shift_target = gear + 1;
      if (gear > 1 && state.rpm < 960)
        shift_target = gear - 1;
    }
  }
  if (shift_target || shift_hold > 0) {
    controls.throttle = 0;
    controls.clutch = 1;
    if (speed < .15f)
      controls.brake = std::max(.45f, controls.brake);
    if (shift_target && state.clutch > .85f && bus.shift(shift_target)) {
      shift_target = 0;
      shift_hold = .12f;
      shift_lock = 1.4f;
    }
    message = "Changing gear";
    return;
  }
  if (stopping && (state.rpm < 930 || speed < 2.f)) {
    controls.clutch = 1;
    return;
  }
  // The pedal takes one second to rise. Feed torque progressively as
  // the friction surfaces engage and avoid free revving during a shift.
  if (gear == 1 && speed < 1.35f && !stopping) {
    // Keep the bite point until wheel speed can sustain idle with
    // first gear fully coupled. Ease off the load if revs fall.
    controls.clutch =
        std::clamp(.35f + (850 - state.rpm) * .00015f, .33f, .45f);
    controls.throttle = std::min(controls.throttle, .60f);
  } else if (state.clutch > .1f)
    controls.throttle = std::min(controls.throttle,
                                 std::clamp(.85f - state.clutch, .18f, .60f));
}

vehicle::Controls Driver::follow(app::Session &session, float dt) {
  const auto &route = session.route;
  const auto &state = session.state();
  const auto &bus = session.bus->spec();
  if (!(dt > 0 && std::isfinite(dt)))
    throw std::invalid_argument("invalid controller step");
  if (resets != session.resets || route.index != stop_index) {
    const auto initialized = service_initialized;
    const auto climate = climate_timer;
    reset();
    service_initialized = initialized;
    climate_timer = climate;
    stop_index = route.index;
    resets = session.resets;
  }
  timer += dt;
  retry = std::max(0.0f, retry - dt);
  const bool doors_closing =
      state.door_front < previous_front || state.door_rear < previous_rear;
  previous_front = state.door_front;
  previous_rear = state.door_rear;
  vehicle::Controls c;
  c.brake = 0.8f;
  auto issue = [&](Action action) {
    if (retry > 0)
      return false;
    bool accepted = session.bus->command(action);
    retry = accepted ? 1.0f : 0.4f;
    return accepted;
  };
  if (route.complete) {
    message = "Route complete";
    if (std::abs(state.speed) < 0.1f) {
      if (!state.manual && state.gear != Gear::Neutral)
        session.bus->set_gear(Gear::Neutral);
      if (!state.parking_brake)
        issue(Action::ToggleParkingBrake);
    }
    phase = Phase::parked;
    return c;
  }
  const auto leg = std::max<std::size_t>(1, stop_index);
  if (leg >= route.guides.size() || route.guides[leg].points.size() < 2) {
    message = "Waiting for a station link";
    return c;
  }

  const auto &guide = route.guides[leg];
  const auto target = stop_index == 0 ? guide.start : guide.end;
  const bool waypoint = route.waypoint(stop_index);
  const bool pass = waypoint && !route.waypoint_halt(stop_index);
  const auto forward =
      Point3{std::sin(state.heading), 0, std::cos(state.heading)};
  const auto right = Point3{forward.z, 0, -forward.x};
  const auto pivot = state.position + forward * bus.pivot;
  const float front = bus.size.z * 0.5f + bus.centre.z - bus.pivot;
  const bool acquire = revision != route.revision || timer <= dt;
  revision = route.revision;
  auto here = project(guide, pivot, acquire ? -30 : progress - 4,
                      acquire ? guide.distances.back() : progress + 18);
  progress = here.along;
  const float goal = target.value_or(guide.distances.back());
  const float to_stop = goal - progress - (front - 1.25f);
  const float speed = std::max(state.speed, 0.0f);
  if (here.offset > 12) {
    message = "Outside the route corridor";
    return c;
  }

  // Use the actual vehicle pivot and steering limit. Physics slews the
  // steering wheel, so even at low speeds preview a few metres of turn.
  const float lookahead = std::clamp(3.4f + 0.65f * speed, 4.5f, 10.5f);
  const float preview = std::max(0.0f, progress + lookahead);
  const auto direction = tangent(guide, preview);
  const auto berth = !waypoint && target && stop_index > 0
                         ? berth_aim(guide, preview, goal, front - 1.25f)
                         : BerthAim{guide.sample(preview)};
  const auto bend =
      bend_offset(guide, progress + .5f * lookahead, front, bus.size.x);
  const auto clearance =
      session.options.collisions
          ? clearance_offset(session.landscape, guide, preview, bus.size.x,
                             front, state.position, speed)
          : Clearance{};
  const float deck = deck_offset(session.landscape, guide, progress, bend,
                                 speed, front, bus.size.x);
  const float limit = 1.25f + clearance.extra + std::abs(deck);
  const auto aim = berth.point + Point3{direction.z, 0, -direction.x} *
                                     std::clamp(bend * (1 - berth.alignment) +
                                                    clearance.offset + deck,
                                                -limit, limit);
  const auto delta = flat(aim - pivot);
  const float curvature =
      2 * dot(delta, right) / std::max(2.0f, dot(delta, delta));
  c.steer =
      std::clamp(curvature / std::max(0.001f, bus.max_curvature), -1.0f, 1.0f);
  if (session.options.auto_clearance && session.bus->trailers().empty()) {
    // Forecast at 10 Hz. Measure the guide command before applying any
    // correction so a successful avoidance never amplifies itself.
    preview_elapsed += dt;
    if (!previous_target || preview_elapsed + 1e-6f >= .1f) {
      const float trend =
          (c.steer - previous_target.value_or(c.steer)) / preview_elapsed;
      steering_bias = corner_clearance(session.landscape.collision,
                                       &session.landscape.traffic, bus, state,
                                       c.steer, trend);
      previous_target = c.steer;
      preview_elapsed = 0;
    }
    c.steer = std::clamp(c.steer + steering_bias, -1.f, 1.f);
  }

  if (state.manual && phase == Phase::loading && route.layover > 15 &&
      std::abs(state.speed) < .1f) {
    // Some manual buses shut down automatically after a long idle.
    // Secure the stationary vehicle, respect the installed shutdown
    // and leave time to restart before the scheduled departure.
    if (!state.parking_brake)
      issue(Action::ToggleParkingBrake);
    message = "Waiting for departure";
    return c;
  }
  if (!state.engine_on && !state.traction_ready) {
    message = "Starting engine";
    issue(Action::StartEngine);
    return c;
  }
  const auto door_centre = pivot + forward * (front - 1.25f);
  bool aligned = target && berth_aligned(guide, goal, door_centre, forward);
  // A matched origin can start directly in an authored terminal berth,
  // before the outgoing lane is tangent to the parked vehicle.
  if (stop_index == 0 && state.distance < 2 && route.at_stop)
    aligned = true;
  // The first stop at a terminal can be on a parking bay beside the
  // outgoing timetable path. Check the authored physical entrance
  // against the actual stop marker when it is closer than the guide.
  if (!aligned && target && session.cabin && route.current() &&
      route.current()->located) {
    const auto &stand = *route.current();
    const auto &layout = session.cabin->layout();
    const float heading = stand.stop.heading * std::numbers::pi_v<float> / 180;
    const auto pose = state.transform();
    if (dot(forward, {std::sin(heading), 0, std::cos(heading)}) > .7f)
      for (const auto &entry : layout.entries)
        if (layout.section(entry.point) == 0 &&
            length(flat(pose.point(layout.points[entry.point]) -
                        stand.position)) <= 2.5f) {
          aligned = true;
          break;
        }
  }
  if (!waypoint && phase == Phase::approach && aligned && route.at_stop &&
      to_stop < 1.1f && std::abs(state.speed) < 0.15f) {
    phase = Phase::opening;
    retry = timer = 0;
  }
  if (phase == Phase::opening) {
    // Some single-door controllers explicitly require the parking
    // brake for opening, independently of the service brake pedal.
    if (session.bus->front_requires_parking() && !state.parking_brake) {
      message = "Securing parking brake";
      if (std::abs(state.speed) < .05f)
        issue(Action::ToggleParkingBrake);
      return c;
    }
    message = "Opening front door";
    if (state.door_front > 0.25f) {
      // An acknowledged front opening no longer needs a retry. Let the
      // rear exit operate immediately when passengers need to get off.
      retry = 0;
      phase = Phase::loading;
    } else if (issue(Action::ToggleDoorFront))
      retry = 3;
    return c;
  }
  if (phase == Phase::loading) {
    message =
        route.layover > 0 ? "Waiting for departure" : "Passenger exchange";
    if (session.cabin && session.bus->door_count() > 1 &&
        (route.leaving || session.cabin->rear_crossing()) &&
        !session.cabin->exit_available(*session.bus)) {
      if (session.bus->rear_requires_parking() && !state.parking_brake) {
        message = "Securing brake for rear door";
        if (std::abs(state.speed) < .05f)
          issue(Action::ToggleParkingBrake);
      } else {
        message = "Opening rear door";
        if (state.door_rear < .1f && issue(Action::ToggleDoorRear))
          retry = 3;
      }
      return c;
    }
    if (route.served && (!session.cabin || !session.cabin->crossing_doors())) {
      if (stop_index + 1 == route.stands.size()) {
        if (!state.manual)
          session.bus->set_gear(Gear::Neutral);
        if (!state.parking_brake)
          session.bus->command(Action::ToggleParkingBrake);
      }
      phase = Phase::closing;
      retry = 0;
    }
    return c;
  }
  if (phase == Phase::closing) {
    message = "Closing doors";
    if (!state.parking_brake &&
        ((state.door_front > .05f && session.bus->front_requires_parking()) ||
         (state.door_rear > .05f && session.bus->rear_requires_parking()))) {
      message = "Securing brake for doors";
      if (std::abs(state.speed) < .05f)
        issue(Action::ToggleParkingBrake);
      return c;
    }
    if (doors_closing)
      retry = std::max(retry, .3f);
    if (state.door_front <= .05f && state.door_rear <= .05f) {
      phase = Phase::approach;
      retry = 0;
    } else if (state.door_front > .05f && issue(Action::ToggleDoorFront))
      retry = 4;
    else if (state.door_rear > .05f && issue(Action::ToggleDoorRear))
      retry = 4;
    return c;
  }

  if (state.door_front > 0.05f || state.door_rear > 0.05f) {
    // Taking over a bus with open doors away from a passenger call must
    // actively close them before engaging drive and releasing the brake.
    phase = Phase::closing;
    message = "Closing doors";
    return c;
  }
  if (!state.manual && state.gear != Gear::Drive) {
    // Selector triggers read the previous tick's pedal. Stop on the service
    // brake before applying the parking brake, including on AUTO takeover.
    c.brake = 1.f;
    if (std::abs(state.speed) >= .05f || state.brake < 1.f) {
      message = "Braking for Drive";
      return c;
    }
    if (!state.parking_brake) {
      message = "Securing parking brake for Drive";
      issue(Action::ToggleParkingBrake);
      return c;
    }
    message = "Selecting drive";
    if (session.bus->set_gear(Gear::Drive))
      retry =
          0; // The parking request succeeded. Release can follow engagement.
    return c;
  }
  if (!state.manual && session.bus->shift_requires_brake()) {
    // Some selector relays keep the transmission in neutral until
    // the service brake has stayed applied throughout engagement.
    message = "Holding brake for Drive";
    c.brake = 1.f;
    return c;
  }
  if (state.parking_brake) {
    message = "Releasing parking brake";
    if (!state.manual)
      c.brake = 1.f;
    issue(Action::ToggleParkingBrake);
    return c;
  }

  float desired = 90.f / 3.6f;
  const float preview_distance = std::max(65.f, speed * speed / 2.5f + 25);
  for (float d = 0;
       d <= preview_distance && progress + d < guide.distances.back();
       d += 1.25f) {
    desired =
        std::min(desired, safe_speed(corner_speed(guide, progress + d), d - 3));
  }
  // Passing a non-stopping marker keeps the current speed envelope.
  // Look into the next link so a corner, stop or light immediately
  // beyond the marker cannot surprise a vehicle still approaching it.
  float room = to_stop;
  const auto &traffic = session.landscape.traffic;
  const auto prior_amber = amber_stop;
  amber_stop.reset();
  const auto stop_for_signal = [&](const Guide &link, const app::LaneSpan &lane,
                                   float clearance) {
    const int value = traffic.aspect(lane.object, lane.signal);
    if (value < 0)
      return false;
    if (value < 6)
      return true;
    if (value >= 9) {
      if (value >= 12)
        return false;
      // Once braking, keep the decision until this signal changes.
      // Reapplying the initial reaction-time test every tick can
      // release the brake just before a stopped vehicle reaches red.
      const auto gate = link.sample(lane.begin);
      if (clearance <= speed * .8f &&
          (!prior_amber || length(*prior_amber - gate) > .5f))
        return false;
      amber_stop = gate;
      return true;
    }
    // Some transit-only lamps omit amber entirely. Treat the last
    // three seconds as a warning if the nose cannot clear the line
    // before the scheduled change. A short release can be the entire
    // green window. Include launch from rest at a waiting signal.
    const auto close = traffic.direct_red(lane.object, lane.signal);
    if (!close || *close > 3)
      return false;
    // Four-way stops sometimes release one direction for just
    // 1.2 seconds at walking pace. At that speed braking takes
    // less than half a second. Creep up to the stop plane while
    // the lamp is green and retain a short braking reserve.
    if (lane.speed_limit > 0 && lane.speed_limit < 2 && clearance < .8f &&
        speed < 2)
      return *close < .35f && *close * speed <= clearance + .88f;
    const auto moving = std::max(0.f, *close - .45f);
    const auto launch =
        .5f * moving * moving * std::clamp(2.f - speed, 0.f, 1.f);
    return *close * std::max(speed * .8f, speed - .8f) + launch <=
           clearance + .9f;
  };
  // Near a steep grade transition the chassis can still be descending
  // while the nose has reached the next ramp. Reserve up to another
  // half metre on an approach whose last five metres exceed 5% grade.
  const auto signal_margin = [](const Guide &link, float station) {
    const auto rise = link.sample(station).y - link.sample(station - 5).y;
    return std::clamp(2 * std::abs(rise) - .5f, 0.f, .5f);
  };
  bool braking_for_signal = false;
  const bool continuing = pass && target &&
                          stop_index + 1 < route.guides.size() &&
                          route.guides[stop_index + 1].start;
  if (continuing) {
    const auto &next = route.guides[stop_index + 1];
    const float start = *next.start;
    room = to_stop + next.end.value_or(next.distances.back()) - start;
    if (to_stop < preview_distance) {
      for (float d = 0;
           d + to_stop < preview_distance && start + d < next.distances.back();
           d += 1.25f)
        desired = std::min(desired, safe_speed(corner_speed(next, start + d),
                                               to_stop + d - 3));
      for (const auto &lane : next.lanes) {
        if (lane.end < start ||
            lane.begin - start + to_stop > preview_distance + 15)
          continue;
        desired = std::min(desired,
                           posted_speed(lane.speed_limit,
                                        lane.begin - start + to_stop - 1.25f));
        const float clearance = lane.begin - start + to_stop - 2.05f;
        if (lane.signal < 0 || clearance < -1 || clearance >= room)
          continue;
        if (stop_for_signal(next, lane, clearance)) {
          room = clearance - signal_margin(next, lane.begin);
          braking_for_signal = true;
        }
      }
    }
  }
  message = continuing ? "Passing waypoint"
            : target   ? "Following route"
                       : "Following loaded lanes";
  for (const auto &lane : guide.lanes) {
    if (lane.end < progress || lane.begin > progress + preview_distance + 15)
      continue;
    desired = std::min(
        desired, posted_speed(lane.speed_limit, lane.begin - progress - front));
    const float clearance = lane.begin - progress - front - 0.8f;
    if (lane.signal < 0 || clearance < -1.0f || clearance >= room)
      continue;
    if (stop_for_signal(guide, lane, clearance)) {
      room = clearance - signal_margin(guide, lane.begin);
      braking_for_signal = true;
    }
  }
  if (braking_for_signal)
    message = "Traffic signal";
  for (const auto *actors : {&traffic.agents(), &traffic.buses()})
    for (const auto &other : *actors) {
      const auto p = other.transform.point({});
      auto relative = p - state.position;
      if (dot(relative, relative) > 70 * 70 || std::abs(relative.y) > 4)
        continue;
      const auto there = project(guide, p, progress, progress + 60);
      const auto direction_here = tangent(guide, there.along);
      const auto heading = other.transform.vector({0, 0, 1});
      const auto alignment = dot(heading, direction_here);
      if (continuing && to_stop < 60) {
        // The centre of a queue beyond a waypoint may be outside
        // the current link. Use the outgoing guide for the same
        // braking test before the active timetable row changes.
        const auto &next = route.guides[stop_index + 1];
        const auto start = *next.start;
        const auto point = project(next, p, start, start + 60);
        const float gap =
            to_stop + point.along - start - 1.25f - .5f * other.length;
        const float parallel = dot(heading, tangent(next, point.along));
        if (point.along >= start &&
            point.offset < .5f * (bus.size.x + other.width) + .2f &&
            parallel > -.5f && gap >= -1 && gap < room) {
          const auto following = std::max(0.f, parallel * other.speed);
          desired =
              std::min(desired, safe_speed(following, gap - 2 - speed * .7f));
          if (following < .4f || gap < 1.8f) {
            room = gap - 1.8f;
            message = "Waiting for traffic";
          }
        }
      }
      const bool changing_lanes =
          here.offset > 1.5f && dot(direction, forward) > .97f;
      if (session.options.collisions && (speed < 1.5f || changing_lanes) &&
          std::abs(c.steer) > .3f && other.kind != 1 &&
          other.speed > speed + 2 && dot(heading, forward) > .97f) {
        // Before pulling out of a bay, check the mirror on the
        // turning side. A rapidly passing vehicle can approach from
        // behind the guide's first point during the brake release.
        const float along = dot(relative, heading);
        const float side = dot(relative, Point3{heading.z, 0, -heading.x});
        if (side * c.steer > 0 &&
            std::abs(side) < .5f * (bus.size.x + other.width) + 1.6f &&
            along > -(2 * other.speed + 3) &&
            along < front + bus.pivot + .5f * other.length + 1) {
          if (speed < 1.5f) {
            room = 0;
            message = "Yielding before pulling out";
          } else {
            // A through waypoint can transfer the guide to an
            // adjacent lane while a car is still passing at speed.
            // Hold the present lane until its rear has cleared.
            c.steer = std::clamp(dot(heading, right), -.1f, .1f);
            desired = std::min(desired, speed - 1.5f);
            message = "Yielding before lane change";
          }
        }
      }
      if (other.kind == 0 && other.speed > speed && speed > 2 &&
          alignment > .94f && there.offset > 1.45f && there.offset < 4 &&
          dot(relative, forward) > 0 && dot(relative, forward) < 12) {
        // A passing car can be ahead of the driver's eye before its
        // rear has cleared the swept front corner during a lane change.
        // Let it finish passing rather than steering out of our lane.
        const auto next =
            project(guide, p + heading * other.speed, progress, progress + 35);
        if (next.offset < .5f * (bus.size.x + other.width) + .2f &&
            next.offset < there.offset - .25f)
          desired = std::min(desired, std::max(0.f, speed - 2.f));
      }
      // A second through car can reach the nose while the automatic
      // transmission is creeping into a left turn. Before releasing
      // the brakes test the next 1.5 m against its chosen arc.
      if (other.kind == 0 && other.speed > 4 && speed < 1.5f &&
          dot(heading, forward) < -.85f && dot(relative, forward) > 0 &&
          std::abs(dot(relative, right)) < 10 &&
          dot(tangent(guide, progress + 18), right) < -.45f) {
        std::array<Mat4, 71> poses;
        const auto count = traffic.preview(
            other.id, std::span(poses).first(
                          std::size_t(std::min(71.f, 1 + other.speed * 4.5f))));
        world::Agent probe = other, own;
        own.width = bus.size.x;
        own.length = bus.size.z;
        own.transform =
            state.transform() * Mat4::translation({0, 0, bus.pivot + 1.5f}) *
            Mat4::rotation({0, 1, 0}, 1.5f * curvature) *
            Mat4::translation({bus.centre.x, 0, bus.centre.z - bus.pivot});
        for (std::size_t j = 1; j < count; ++j) {
          probe.transform = poses[j];
          if (!world::footprints_overlap(own, probe, .23f))
            continue;
          room = 0;
          message = "Waiting to turn across traffic";
          break;
        }
      }
      // Two tight turn arcs can be nearly tangent at their closest
      // approach. A centreline crossing test then has no intersection
      // even though the bus nose can sweep into the other car's rear.
      if (session.options.collisions && other.kind == 0 && other.speed > 1 &&
          speed > 1 && there.offset < 1.5f && alignment < -.85f &&
          dot(direction_here, right) < -.25f && dot(heading, right) > .35f &&
          dot(relative, forward) > 0) {
        std::array<Mat4, 70> poses;
        const auto count =
            traffic.preview(other.id,
                            std::span(poses).first(std::size_t(
                                std::min(70.f, 1 + 5 * other.speed))),
                            .5f);
        world::Agent probe = other, own;
        own.width = bus.size.x;
        own.length = bus.size.z;
        const auto pose = state.transform();
        for (std::size_t j = 1; j < count; ++j) {
          const auto distance = .5f * float(j) * speed / other.speed;
          if (distance - 3 >= room)
            break;
          own.transform = pose * Mat4::translation({bus.centre.x, 0,
                                                    bus.centre.z + distance});
          probe.transform = poses[j];
          if (!world::footprints_overlap(own, probe, .2f))
            continue;
          room = distance - 3;
          message = "Yielding on a bend";
          break;
        }
      }
      // Either vehicle may be turning across the other's through lane.
      // Early in the turn the projected headings are still opposed.
      // Check the chosen arc for a crossing before a tangent estimate
      // becomes useful. The preview stops at a signal hold.
      const bool across = dot(heading, right) > .65f;
      const bool approaching = dot(heading, forward) < -.8f &&
                               dot(heading, right) > -.12f &&
                               dot(relative, forward) < 35 && there.offset < 5;
      // The route may turn sharply away from an approaching through
      // car. Its nearest point on the guide can already be on the
      // outgoing road, so also compare both current travel frames.
      // On a gradual turn, a distant oncoming car can appear to the
      // right in the current frame while its chosen arc crosses ours.
      const bool fast = route.road().speed_limit > 50.f / 3.6f;
      const bool opposing =
          fast ? dot(heading, forward) < -.9f && dot(relative, forward) < 65 &&
                     dot(relative, right) > -12 && dot(relative, right) < 15
               : dot(heading, forward) < -.96f && dot(relative, forward) < 40 &&
                     dot(relative, right) > -6;
      if (other.kind == 0 && other.speed > 2 &&
          (((across || approaching) && alignment < -.85f) || opposing) &&
          ((fast && opposing) || dot(relative, right) < -1) &&
          dot(relative, forward) > 0) {
        std::array<Mat4, 70> path;
        const auto count = traffic.preview(
            other.id, std::span(path).first(std::size_t(
                          std::clamp(other.speed * 4 + (opposing ? 9 : 1), 2.f,
                                     fast ? 70.f : 46.f))));
        for (std::size_t j = 1; j < count; ++j) {
          const auto crossing =
              project(guide, path[j].point({}), progress, progress + 60);
          if (crossing.offset > .55f ||
              std::abs(path[j].point({}).y - guide.sample(crossing.along).y) >
                  1.5f)
            continue;
          const auto dir = tangent(guide, crossing.along);
          const float lateral =
              dot(path[j].vector({0, 0, 1}), Point3{dir.z, 0, -dir.x});
          const bool through =
              opposing && dot(dir, right) < (fast ? -.22f : -.5f) &&
              dot(path[j].vector({0, 0, 1}), forward) < (fast ? -.88f : -.94f);
          const bool turn = (across && dot(dir, right) <= -.25f) || through;
          const bool cut =
              approaching && dot(dir, forward) > .95f && lateral > .45f;
          const float incidence = std::abs(lateral);
          if ((!turn && !cut) || incidence < .45f)
            break;
          const float margin = (bus.size.x + other.width) * .5f / incidence + 1;
          const float gap = crossing.along - progress - front - margin;
          const float arrival = float(j) / other.speed;
          // A vehicle can start turning after its nose is already
          // inside the normal reserve. Keep braking until our nose
          // has reached the crossing or the car has cleared it.
          if ((gap >= -1 || (cut && crossing.along > progress + front)) &&
              gap < room && gap < speed * (arrival + 1.8f) + 2) {
            room = gap;
            message = turn ? "Yielding before left turn"
                           : "Yielding to turning traffic";
          }
          break;
        }
      }
      // A turning or crossing vehicle can cut across the intended
      // corridor without ever having a parallel heading. Predict the
      // crossing in the guide's local frame before the front enters it.
      if (other.kind != 1 && std::abs(alignment) < .84f && other.speed > .5f) {
        const Point3 normal{direction_here.z, 0, -direction_here.x};
        const float side = dot(p - guide.sample(there.along), normal);
        const float rate = dot(heading, normal) * other.speed;
        if (side * rate < 0 && std::abs(rate) > .25f) {
          const float arrival = -side / rate;
          const float reach =
              .5f * (other.length * std::abs(alignment) +
                     other.width * std::abs(dot(heading, normal)));
          auto forecast = p + heading * (arrival * other.speed);
          bool valid_forecast = arrival < 3;
          if (valid_forecast && other.kind == 0) {
            // Use the actual chosen lane arc; a tangent forecast can
            // cross a route even when the car turns away before it.
            std::array<Mat4, 2> preview;
            const auto count = traffic.preview(
                other.id, preview, std::max(.25f, arrival * other.speed));
            valid_forecast = count >= 2;
            if (valid_forecast)
              forecast = preview[1].point({});
          }
          const auto crossing =
              project(guide, forecast, progress, progress + 60);
          const float clearance = crossing.along - progress - front - reach;
          if (valid_forecast &&
              crossing.offset <= .5f * (bus.size.x + other.width) &&
              std::abs(forecast.y - guide.sample(crossing.along).y) <= 1.5f &&
              clearance > -.5f && clearance < speed * (arrival + 1.5f) + 2 &&
              clearance < room) {
            // During a left turn, waiting at the lane centre
            // intersection can already occupy the oncoming lane.
            // Leave room for both vehicles' widths before it.
            const bool oncoming = dot(heading, forward) < -.6f;
            const float reserve = oncoming ? bus.size.x + other.width : 0;
            // On a bend an opposing car can still be to the
            // right of the current tangent while crossing the
            // outgoing left turn. Its straight-line forecast
            // overstates room for our swept nose. Allow a
            // second of travel before the normal braking target.
            const bool around_bend =
                oncoming && dot(relative, right) > 0 &&
                dot(tangent(guide, progress + 18), right) < -.45f;
            room = clearance - 1.5f - reserve - (around_bend ? speed : 0.f);
            message = "Yielding to crossing traffic";
          }
        }
      }
      const float gap = there.along - progress - front - 0.5f * other.length;
      if (there.offset > 0.5f * (bus.size.x + other.width) + 0.15f ||
          gap < -1 || gap >= room)
        continue;
      // An opposing through lane can be ignored here. A stopped queue
      // across our turn still occupies the guide until its signal clears.
      if (alignment < -0.5f &&
          !(other.kind == 0 && other.speed < .5f && alignment > -.84f))
        continue;
      const float following = std::max(0.0f, alignment * other.speed);
      desired =
          std::min(desired, safe_speed(following, gap - 2.0f - speed * 0.7f));
      if (following < 0.4f || gap < 1.8f) {
        room = gap - 1.8f;
        message = "Waiting for traffic";
      }
    }
  // Allow for the current travelling brake's pressure build-up before
  // reaching the stopping point. This reduces late sharp applications.
  desired = std::min(desired, safe_speed(0, room - .35f * speed));
  // A gradient change near a signal can eat up the final stopping
  // allowance while the proportional brake is still building pressure.
  if (braking_for_signal && room < 1.5f && speed > 2.4f &&
      speed * speed > 7 * (room + .05f))
    return c;
  // An automatic gearbox can creep a little faster than the usual
  // low-speed threshold. Never run through the target while balancing
  // that creep against the proportional travelling brake.
  if (room <= 0 || (room < 0.75f && speed < 0.5f)) {
    if (room == to_stop)
      message = !target                 ? "Waiting for the next tile"
                : !waypoint && !aligned ? "Aligning with stop lane"
                                        : "Stopping";
    if (room >= -.15f && speed >= .05f && speed < .5f)
      c.brake = std::max(filtered_brake, .35f);
    return c;
  }

  const float error = desired - state.speed;
  const float brake = std::clamp(-0.24f * error, 0.0f, 1.0f);
  filtered_brake = std::lerp(filtered_brake, brake, std::min(1.0f, dt * 8));
  c.brake = filtered_brake;
  if (c.brake < 0.03f && error > 0) {
    c.brake = 0;
    // Compensate for gravity on uphill sections while respecting the same
    // speed envelope and brake controller on descents and approaches.
    const float grade = std::max(0.f, std::sin(state.pitch));
    c.throttle = std::clamp(0.18f + 4.f * grade + 0.35f * error, 0.0f, 1.0f);
  }
  return c;
}

} // namespace openbus::navigation
