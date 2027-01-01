#include "vehicle.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace openbus::vehicle {

namespace {
using View = std::string_view;
constexpr float degree = std::numbers::pi_v<float> / 180;

Mat4 pose(Point3 position, float heading, float pitch, float roll) {
  return Mat4::translation(position) * Mat4::rotation({0, 1, 0}, heading) *
         Mat4::rotation({1, 0, 0}, -pitch) * Mat4::rotation({0, 0, 1}, roll);
}

// Directives start at column zero. Some .bus files have inline annotations
// after numbers, blank model names, and old values left on untagged lines.
struct Lines {
  std::string data;
  View rest;
  std::size_t line = 0;
  explicit Lines(const std::filesystem::path &file)
      : data(read_text(file)), rest(data) {}

  View next() {
    if (rest.empty())
      throw std::runtime_error("missing parameter");
    ++line;
    auto end = rest.find_first_of("\r\n");
    auto value = rest.substr(0, end);
    if (end == View::npos) {
      rest = {};
    } else {
      rest.remove_prefix(end + (rest.substr(end).starts_with("\r\n") ? 2 : 1));
    }
    return value.substr(0, value.find_last_not_of(" \t") + 1);
  }

  float value() {
    auto token = next();
    auto first = token.find_first_not_of(" \t");
    if (first == View::npos)
      throw std::runtime_error("missing number");
    token.remove_prefix(first);
    token = token.substr(0, token.find_first_of(" \t'"));
    if (token.find(',') != View::npos) {
      std::string decimal(token);
      std::replace(decimal.begin(), decimal.end(), ',', '.');
      return numeric(decimal);
    }
    return numeric(token);
  }

  Point3 point() {
    const float x = value(), z = value(), y = value();
    return {x, y, z};
  }

  Camera camera(bool extended = false) {
    Camera c;
    c.position = point();
    c.near_offset = value();
    c.fov = value();
    c.yaw = value() * degree;
    c.pitch = value() * degree;
    if (extended)
      c.distance = value();
    return c;
  }
};

void validate(const Spec &s) {
  auto in_range = [](float x, float lo, float hi) {
    return lo <= x && x <= hi;
  };
  if (!in_range(s.mass_kg, 50, 200000))
    throw std::runtime_error("missing or invalid [mass] in tonnes");
  if (!in_range(s.max_curvature, 0, 2) || !in_range(s.pivot, -100, 100) ||
      !in_range(s.centre_of_mass_height, 0, 20) ||
      !in_range(s.rolling_force, 0, 1e6f))
    throw std::runtime_error(
        "invalid steering geometry, centre of gravity or rolling resistance");
  if (s.axles.empty())
    throw std::runtime_error("expected at least one [newachse]");
  for (const auto &p : {s.coupling_front, s.coupling_back}) {
    if (p && (!in_range(p->x, -20, 20) || !in_range(p->y, -20, 20) ||
              !in_range(p->z, -100, 100)))
      throw std::runtime_error("coupling position outside bus limits");
  }
  for (const auto &a : s.axles) {
    if (!in_range(a.diameter, 0.05f, 10) || !in_range(a.track, 0.05f, 10) ||
        !in_range(a.longitudinal, -100, 100) ||
        !in_range(a.stiffness, 1, 1e8f) || !in_range(a.max_force, 1, 1e8f) ||
        !in_range(a.damping, 0, 1e8f))
      throw std::runtime_error(
          "missing or invalid [newachse] geometry or suspension");
  }
}
} // namespace

Spec Spec::load(const std::filesystem::path &file) {
  Lines lines(file);
  Spec s;
  float outer = 0, inner = 0;
  try {
    while (!lines.rest.empty()) {
      auto raw = lines.next();
      if (raw.empty() || raw.front() == ' ' || raw.front() == '\t')
        continue;
      const auto tag = key(raw);
      if (tag == "[friendlyname]") {
        s.make = lines.next();
        s.model = lines.next();
        s.livery = lines.next();
      } else if (tag == "[mass]")
        s.mass_kg = lines.value() * 1000;
      else if (tag == "[momentofintertia]" || tag == "[momentofinertia]")
        s.inertia = lines.point() * 1000;
      else if (tag == "[boundingbox]") {
        s.size = lines.point();
        s.centre = lines.point();
      } else if (tag == "[schwerpunkt]")
        s.centre_of_mass_height = lines.value();
      else if (tag == "[rollwiderstand]")
        s.rolling_force = lines.value();
      else if (tag == "[rot_pnt_long]")
        s.pivot = lines.value();
      else if (tag == "[inv_min_turnradius]")
        s.max_curvature = lines.value();
      else if (tag == "[kmcounter_init]") {
        const auto year = lines.value();
        const auto annual = lines.value();
        if (!(year >= 0 && year <= 9999 && year == std::trunc(year) &&
              annual >= 0 && annual <= 10000000 &&
              annual == std::trunc(annual)))
          throw std::runtime_error("invalid odometer year or annual distance");
        s.odometer_year = static_cast<int>(year);
        s.odometer_per_year = static_cast<int>(annual);
      } else if (tag == "[scriptshare]")
        s.script_shared = true;
      else if (tag == "[coupling_front]")
        s.coupling_front = lines.point();
      else if (tag == "[coupling_back]")
        s.coupling_back = lines.point();
      else if (tag == "[couple_back]") {
        s.couple_back = lines.next();
        const auto flip = key(lines.next());
        if (flip != "true" && flip != "false" && flip != "1" && flip != "0")
          throw std::runtime_error("invalid trailer orientation");
        s.reverse_back = flip == "true" || flip == "1";
      } else if (tag == "[coupling_front_character]") {
        s.max_joint_yaw = lines.value() * degree;
        s.min_joint_pitch = lines.value() * degree;
        s.max_joint_pitch = lines.value() * degree;
        const auto type = lines.value();
        if (type < 0 || type > 255 || type != std::floor(type))
          throw std::runtime_error("invalid coupling type");
        s.joint_type = static_cast<int>(type);
      } else if (tag == "[add_camera_driver]")
        s.driver_cameras.push_back(lines.camera());
      else if (tag == "[add_camera_pax]")
        s.passenger_cameras.push_back(lines.camera());
      else if (tag == "[add_camera_reflexion]")
        s.mirrors.push_back(lines.camera());
      else if (tag == "[add_camera_reflexion_2]")
        s.mirrors.push_back(lines.camera(true));
      else if (tag == "[set_camera_std]") {
        const float index = lines.value();
        if (index >= 0 && index <= 65535)
          s.default_camera = static_cast<std::size_t>(index);
      } else if (tag == "[set_camera_outside_center]")
        s.outside_centre = lines.point();
      else if (tag == "[newachse]") {
        if (s.axles.size() == 32)
          throw std::runtime_error("too many axles");
        s.axles.emplace_back();
        outer = inner = 0;
      } else if (!s.axles.empty() && tag.starts_with("achse_")) {
        auto &a = s.axles.back();
        if (tag == "achse_long")
          a.longitudinal = lines.value();
        else if (tag == "achse_maxwidth")
          outer = lines.value();
        else if (tag == "achse_minwidth")
          inner = lines.value();
        else if (tag == "achse_raddurchmesser")
          a.diameter = lines.value();
        else if (tag == "achse_feder")
          a.stiffness = lines.value() * 1000;
        else if (tag == "achse_daempfer")
          a.damping = lines.value() * 1000;
        else if (tag == "achse_maxforce")
          a.max_force = lines.value() * 1000;
        else if (tag == "achse_antrieb")
          a.driven = lines.value() != 0;
        a.track = (outer + inner) * 0.5f;
      }
    }
    validate(s);
  } catch (const std::exception &e) {
    throw std::runtime_error(file.string() + ":" + std::to_string(lines.line) +
                             ": " + e.what());
  }
  if (s.default_camera >= s.driver_cameras.size())
    s.default_camera = 0;
  return s;
}

Mat4 State::transform() const { return pose(position, heading, pitch, roll); }

Mat4 Trailer::transform() const { return pose(position, heading, pitch, roll); }

} // namespace openbus::vehicle
