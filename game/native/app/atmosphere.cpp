#include "atmosphere.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>

namespace openbus::app {
namespace {
constexpr auto header = "OMSI-NATIVE-WEATHER 1";
constexpr float radians = std::numbers::pi_v<float> / 180.f;
void checked(bool pass) {
  if (!pass)
    throw std::invalid_argument("invalid weather parameter or preset");
}
std::string trim(std::string line) {
  auto p = line.find_first_not_of(" \t\r");
  if (p == line.npos)
    return {};
  return line.substr(p, line.find_last_not_of(" \t\r") - p + 1);
}
std::string cloud_name(const Atmosphere &weather) {
  if (!weather.air.cloud_type.empty())
    return weather.air.cloud_type;
  if (weather.cloud < .14f)
    return "-1";
  if (weather.cloud < .4f)
    return "Cumulus 1";
  if (weather.cloud < .65f)
    return "Cumulus 2";
  return weather.cloud < .89f ? "Cumulus 3" : "Overcast 1";
}
bool name_ok(std::string_view name) {
  return name.size() <= 128 &&
         std::none_of(name.begin(), name.end(), [](char c) {
           return static_cast<unsigned char>(c) < 32 || c == 127 || c == '/' ||
                  c == '\\' || c == '[' || c == ']';
         });
}
} // namespace

Atmosphere Atmosphere::preset(const situation::Weather &w) {
  Atmosphere state;
  auto &p = state.air;
  state.cloud = w.cloud;
  state.rain = w.rain;
  state.temperature = std::clamp(w.temperature, -60.f, 65.f);
  p.dewpoint = std::clamp(w.dewpoint, -100.f, 65.f);
  p.visibility = std::clamp(w.visibility, 5.f, 100000.f);
  p.lightness = std::clamp(w.lightness, 0.f, 2.f);
  p.wetness = std::clamp(w.ground_wetness / 255.f, 0.f, 1.f);
  p.ground_moisture = std::clamp(w.ground_moisture, 0.f, 255.f);
  p.ground_coverage = std::clamp(w.ground_coverage, 0.f, 255.f);
  p.pressure = std::clamp(w.pressure, 400.f, 1200.f);
  p.cloud_height = std::clamp(w.cloud_height, 0.f, 20000.f);
  if (name_ok(w.cloud_type))
    p.cloud_type = w.cloud_type;
  state.wind(std::clamp(w.wind_speed, 0.f, 80.f), w.wind_direction);
  p.precipitation = w.precipitation;
  p.snow = w.snow;
  p.snowy_road = w.snow_on_road;
  state.validate();
  return state;
}
void Atmosphere::apply(Options &o) const {
  validate();
  o.cloud = cloud;
  o.rain = rain;
  o.temperature = temperature;
  o.climate = air;
}

bool Atmosphere::snow() const {
  return air.precipitation == 2 || (air.precipitation != 1 && temperature <= 0);
}
float Atmosphere::visible_range() const {
  // 00753224 limits the entered visibility by the byte precipitation rate.
  const auto rate = std::lround(255.f * rain);
  if (!rate)
    return air.visibility;
  const auto cap = (snow() ? 20000.f : 100000.f) / static_cast<float>(rate);
  return air.visibility > 0 ? std::min(air.visibility, cap) : cap;
}
float Atmosphere::speed() const { return std::hypot(air.wind_x, air.wind_z); }
float Atmosphere::bearing() const {
  if (speed() < 1e-6f)
    return 0;
  return std::fmod(360.f + std::atan2(-air.wind_x, -air.wind_z) / radians,
                   360.f);
}
void Atmosphere::wind(float velocity, float from) {
  const auto a = std::fmod(from, 360.f) * radians;
  air.wind_x = -std::sin(a) * velocity;
  air.wind_z = -std::cos(a) * velocity;
}
void Atmosphere::validate() const {
  auto in = [](float x, float low, float high) {
    return x >= low && x <= high;
  };
  checked(in(cloud, 0, 1) && in(rain, 0, 1) && in(temperature, -60, 65) &&
          (!air.dewpoint || in(*air.dewpoint, -100, 65)) &&
          in(air.visibility, 0, 100000) && in(air.lightness, 0, 2) &&
          in(air.wetness, 0, 1) && in(air.wind_x, -80, 80) &&
          in(air.wind_z, -80, 80) && air.precipitation >= 0 &&
          air.precipitation <= 255 && in(air.pressure, 400, 1200) &&
          in(air.cloud_height, 0, 20000) && in(air.ground_moisture, 0, 255) &&
          in(air.ground_coverage, 0, 255) && name_ok(air.cloud_type));
}
bool Atmosphere::extended() const {
  return air.pressure != 1013 || air.cloud_height != 300 ||
         !air.cloud_type.empty() || air.ground_coverage != 0 ||
         air.ground_moisture != 0;
}
std::string Atmosphere::encode() const {
  validate();
  std::ostringstream out;
  out << std::setprecision(std::numeric_limits<float>::max_digits10) << cloud
      << ' ' << rain << ' ' << temperature << ' '
      << air.dewpoint.value_or(-999.f) << ' ' << air.visibility << ' '
      << air.lightness << ' ' << air.wind_x << ' ' << air.wind_z << ' '
      << air.wetness << ' ' << air.snow << ' ' << air.snowy_road << ' '
      << air.precipitation << ' ' << air.pressure << ' ' << air.cloud_height
      << ' ' << air.ground_moisture << ' ' << air.ground_coverage << ' '
      << std::quoted(air.cloud_type);
  return out.str();
}
Atmosphere Atmosphere::decode(std::string_view line) {
  checked(line.size() < 1024);
  std::istringstream in{std::string(line)};
  Atmosphere v;
  auto &p = v.air;
  float dew = 0;
  checked(bool(in >> v.cloud >> v.rain >> v.temperature >> dew >>
               p.visibility >> p.lightness >> p.wind_x >> p.wind_z >>
               p.wetness >> p.snow >> p.snowy_road >> p.precipitation >>
               p.pressure >> p.cloud_height >> p.ground_moisture >>
               p.ground_coverage >> std::quoted(p.cloud_type)));
  in >> std::ws;
  checked(in.eof());
  if (dew != -999)
    p.dewpoint = dew;
  v.validate();
  return v;
}

void Atmosphere::save(const Content &c, const fs::path &path) const {
  validate();
  if (key(path.extension().string()) != ".owt")
    throw std::invalid_argument("weather output needs an .owt extension");
  // The first untagged line identifies files this application can replace.
  // The remaining data follows the standard local preset field order.
  const int rate = static_cast<int>(std::lround(255.f * rain));
  std::ostringstream out;
  out << std::setprecision(std::numeric_limits<float>::max_digits10) << header
      << "\r\n"
      << "[name]\r\nLinux weather\r\n\r\n[description]\r\nLocal weather "
         "preset\r\n[end]\r\n\r\n"
      << "[fog]\r\n"
      << (air.visibility > 0 ? air.visibility : 50000.f) << "\r\n"
      << air.lightness << "\r\n\r\n"
      << "[wind]\r\n"
      << bearing() << "\r\n"
      << speed() << "\r\n\r\n"
      << "[temp]\r\n"
      << temperature << "\r\n"
      << air.dewpoint.value_or(temperature - 10) << "\r\n\r\n"
      << "[press]\r\n"
      << air.pressure << "\r\n\r\n"
      << "[clouds]\r\n"
      << cloud_name(*this) << "\r\n"
      << air.cloud_height << "\r\n\r\n"
      << "[precip]\r\n"
      << (rate ? (snow() ? 2 : 1) : 0) << "\r\n"
      << rate << "\r\n0\r\n"
      << (snow() ? -1.1111112f : -2.f - 3.f * rain) << "\r\n0\r\n\r\n"
      << "[groundwet]\r\n"
      << air.ground_moisture << "\r\n"
      << air.ground_coverage << "\r\n"
      << air.wetness * 255.f << "\r\n\r\n";
  if (air.snow)
    out << "[snow]\r\n";
  if (air.snowy_road)
    out << "[snowOnRoad]\r\n";
  write_user_file(c, path, out.str(),
                  [](std::string_view s) { return s == header; });
}
Atmosphere Atmosphere::user_file(const fs::path &path) {
  if (path.empty() || fs::is_symlink(path) || !fs::is_regular_file(path) ||
      fs::file_size(path) > 256 * 1024)
    throw std::invalid_argument("expected a local weather file up to 256 KiB");
  const auto local = fs::canonical(path);
  return preset(situation::load_weather(Content(local.parent_path()), local));
}

std::vector<CloudLayer> cloud_types(const Content &c) {
  std::vector<CloudLayer> result;
  const auto cfg = c.find("Weather/clouds.cfg");
  if (cfg.empty() || !fs::is_regular_file(cfg) ||
      fs::file_size(cfg) > 256 * 1024)
    return result;
  std::istringstream in(read_text(cfg));
  const auto root = c.find("Texture");
  auto field = [&]() {
    std::string s;
    std::getline(in, s);
    return trim(s);
  };
  for (std::string line; result.size() < 256 && std::getline(in, line);) {
    if (!line.starts_with('[') || key(trim(line)) != "[cloudtype]")
      continue;
    CloudLayer layer;
    layer.name = field();
    const auto file = field(), size = field(), mode = key(field());
    if (layer.name.empty() || !name_ok(layer.name) || file.empty() ||
        !name_ok(file) || (mode != "ovc" && mode != "sct"))
      continue;
    auto [p, ec] =
        std::from_chars(size.data(), size.data() + size.size(), layer.size);
    if (ec != std::errc{} || p != size.data() + size.size() ||
        !(layer.size >= 1 && layer.size <= 100000))
      continue;
    layer.overcast = mode == "ovc";
    if (!root.empty()) {
      auto path = c.find(root, file);
      if (path.parent_path() == root && fs::is_regular_file(path))
        layer.texture = std::move(path);
    }
    result.push_back(std::move(layer));
  }
  return result;
}
const CloudLayer *cloud_type(std::span<const CloudLayer> data,
                             std::string_view name) {
  if (name.empty() || name == "-1")
    return nullptr;
  const auto wanted = key(name);
  for (const auto &layer : data)
    if (key(layer.name) == wanted)
      return &layer;
  return nullptr;
}
void apply_weather(const Atmosphere &preset, Options &o) {
  auto v = preset;
  auto keep = [&](const char *flag) { return o.specified.contains(flag); };
  auto &p = v.air;
  if (keep("--temperature")) {
    v.temperature = o.temperature;
    p.precipitation = 0;
  }
  if (keep("--rain"))
    v.rain = o.rain;
  if (keep("--cloud-type")) {
    p.cloud_type = o.climate.cloud_type;
    v.cloud = o.cloud;
  }
  if (keep("--cloud"))
    v.cloud = o.cloud;
  if (keep("--dewpoint"))
    p.dewpoint = o.climate.dewpoint;
  if (keep("--pressure"))
    p.pressure = o.climate.pressure;
  if (keep("--visibility"))
    p.visibility = o.climate.visibility;
  if (keep("--lightness"))
    p.lightness = o.climate.lightness;
  if (keep("--wetness"))
    p.wetness = o.climate.wetness;
  if (keep("--cloud-height"))
    p.cloud_height = o.climate.cloud_height;
  if (keep("--precipitation"))
    p.precipitation = o.climate.precipitation;
  if (keep("--snow-cover")) {
    p.snow = o.climate.snow;
    p.snowy_road = o.climate.snowy_road;
  }
  v.apply(o);
}
void resolve_wind(Options &o) {
  if (!o.wind_speed && !o.wind_from)
    return;
  auto v = Atmosphere::current(o);
  v.wind(o.wind_speed.value_or(v.speed()), o.wind_from.value_or(v.bearing()));
  v.apply(o);
}
void describe_weather(const Atmosphere &v, const CloudLayer *layer,
                      std::ostream &out) {
  const auto &p = v.air;
  out << "air_c=" << v.temperature << " dew_c=";
  if (p.dewpoint)
    out << *p.dewpoint;
  else
    out << "auto";
  out << " pressure_hpa=" << p.pressure << " wind_mps=" << v.speed()
      << " wind_from_deg=" << v.bearing() << " visibility_m=" << p.visibility
      << " effective_visibility_m=" << v.visible_range()
      << " lightness=" << p.lightness << " cloud_cover=" << v.cloud
      << " cloud_height_m=" << p.cloud_height << " preset_cloud="
      << std::quoted(p.cloud_type.empty() ? std::string("procedural")
                                          : p.cloud_type)
      << " cloud_texture=" << bool(layer && !layer->texture.empty())
      << " precipitation="
      << (v.rain == 0 ? "dry"
          : v.snow()  ? "snow"
                      : "rain")
      << " rate=" << std::lround(v.rain * 255.f)
      << " road_wetness=" << p.wetness << " ground_snow=" << p.snow
      << " road_snow=" << p.snowy_road << '\n';
}
} // namespace openbus::app
