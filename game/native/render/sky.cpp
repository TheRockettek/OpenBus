#include "sky.hpp"
#include "data_reader.hpp"

#include <cmath>
#include <locale>
#include <sstream>

namespace openbus::render {
namespace {
using namespace std::chrono;
constexpr double pi = std::numbers::pi, deg = pi / 180,
                 tilt = .4090877233749509;
constexpr Point3 x_axis{1, 0, 0}, y_axis{0, 1, 0}, z_axis{0, 0, 1};
float unit(float x) { return std::clamp(x, 0.f, 1.f); }
Point3 mix(Point3 a, Point3 b, float t) { return a + (b - a) * unit(t); }
float smooth(float t) {
  t = unit(t);
  return t * t * (3 - 2 * t);
}
Point3 color(std::uint32_t value) {
  const auto a = rgb(value);
  return {a[0], a[1], a[2]};
}
Mat4 spin(Point3 axis, double angle) {
  return Mat4::rotation(axis,
                        static_cast<float>(std::remainder(angle, 2 * pi)));
}
struct Solar {
  double sidereal{}, latitude{};
  Point3 sun;
  float altitude{}, dst{};
};
Solar observe(const Site &site, Sky::Date date, float time) {
  if (!date.ok() || !std::isfinite(time))
    throw std::invalid_argument("invalid sky date or clock");
  const sys_days day{date};
  const auto ordinal = static_cast<double>(
      (day - sys_days(date.year() / January / 1)).count() + 1);
  const float dst = site.daylight(day, time);
  // THimmel.Calculate 005d8b80. Retain the 365 divisor in a leap year,
  // and the original sine product for declination, without an extra asin.
  const double sidereal =
      (time / 3600. + 6.69 + 24 * ordinal / 365 - site.utc_hours - dst) * pi /
          12 +
      site.longitude * deg;
  const double orbit = 2 * pi * (ordinal - 80) / 365;
  const double hour =
      sidereal - std::atan2(std::cos(tilt) * std::sin(orbit), std::cos(orbit));
  const double dec = std::sin(tilt) * std::sin(orbit);
  const double lat = site.latitude * deg;
  // TGestirn.Calculate 005d8548, expanded into Cartesian components to
  // avoid a singular azimuth when the sun is directly above the observer.
  const double south = std::cos(dec) * std::cos(hour);
  const double y = south * std::cos(lat) + std::sin(dec) * std::sin(lat);
  const double z = std::sin(dec) * std::cos(lat) - south * std::sin(lat);
  return {sidereal,
          lat,
          {static_cast<float>(-std::sin(hour) * std::cos(dec)),
           static_cast<float>(y), static_cast<float>(z)},
          static_cast<float>(std::asin(std::clamp(y, -1., 1.)) / deg),
          dst};
}

float number(data::Reader &input, float lo, float hi) {
  float v = input.number();
  if (v < lo || v > hi)
    input.fail("sky parameter out of range");
  return v;
}
sys_days date_field(data::Reader &input) {
  const auto v = input.integer<unsigned>();
  if (v < 10000101 || v > 99991231)
    input.fail("expected YYYYMMDD in daylight interval");
  year_month_day date =
      year{static_cast<int>(v / 10000)} / month{v / 100 % 100} / day{v % 100};
  if (!date.ok())
    input.fail("invalid daylight interval date");
  return sys_days(date);
}
void settings(Sky &sky, const Content &content,
              const std::filesystem::path &path) {
  data::Reader reader(path);
  std::string tag;
  while (reader.tag(tag)) {
    if (tag == "[sky_textures]") {
      for (auto &texture : sky.textures) {
        auto name = reader.text();
        texture = content.find(name);
        if (texture.empty())
          sky.warnings.push_back("unavailable sky texture " + name);
      }
    } else if (tag == "[twilight_start_end]") {
      sky.dawn = number(reader, -89.999f, -.001f);
      sky.daylight = number(reader, .001f, 89.999f);
    } else if (tag == "[lightcolor_a]" || tag == "[lightcolor_b]" ||
               tag == "[lightcolor_c]") {
      auto &curve = tag == "[lightcolor_a]"   ? sky.primary
                    : tag == "[lightcolor_b]" ? sky.secondary
                                              : sky.diffuse;
      auto channel = [&] { return number(reader, 0, 255) / 255.f; };
      for (auto &stop : curve)
        stop = {channel(), channel(), channel()};
    }
  }
}
Point3 tint(char type) {
  // TObjStars.GenerateObject packs blue, green, red into a D3DCOLOR.
  switch (type) {
  case 'A':
    return color(0xf0f4ff);
  case 'B':
    return color(0xe0d9ff);
  case 'F':
    return color(0xfeffe1);
  case 'G':
    return color(0xfffcb9);
  case 'K':
    return color(0xffe493);
  case 'M':
    return color(0xffc693);
  case 'O':
    return color(0xd1c6ff);
  case 'W':
    return color(0xd7cdff);
  default:
    return {1, 1, 1};
  }
}
std::shared_ptr<const StarCatalog> catalog(Sky &sky,
                                           const std::filesystem::path &path) {
  auto stars = std::make_shared<StarCatalog>();
  std::istringstream file(read_text(path));
  std::string line;
  std::size_t skipped = 0;
  while (std::getline(file, line)) {
    if (line.find_first_not_of(" \t\r") == std::string::npos)
      continue;
    std::istringstream row(line);
    row.imbue(std::locale::classic());
    double ra = 0, dec = 0;
    float brightness = 0;
    char type{};
    if (!(row >> ra >> dec >> brightness >> type) ||
        !(ra >= 0 && ra <= 360 && dec >= -90 && dec <= 90 && brightness > 0 &&
          std::isfinite(brightness))) {
      ++skipped;
      continue;
    }
    if (stars->size() >= 65535)
      throw std::runtime_error("too many stars");
    ra *= deg;
    dec *= deg;
    Point3 p{static_cast<float>(std::sin(ra) * std::cos(dec)),
             static_cast<float>(std::sin(dec)),
             static_cast<float>(-std::cos(ra) * std::cos(dec))};
    const float power = 4 * std::sqrt(brightness);
    stars->push_back({p, tint(type) * unit(power), std::min(2.f, power)});
  }
  if (skipped)
    sky.warnings.push_back(std::to_string(skipped) + " invalid star records");
  return stars;
}
} // namespace

Site Site::read(const std::filesystem::path &path) {
  Site result;
  data::Reader reader(path);
  std::string tag;
  while (reader.tag(tag)) {
    if (tag == "[timezone]")
      result.utc_hours = number(reader, -24, 24);
    else if (tag == "[location]") {
      result.latitude = number(reader, -90, 90);
      result.longitude = number(reader, -180, 180);
    } else if (tag == "[dst]") {
      Shift s{date_field(reader), date_field(reader), number(reader, 0, 24),
              number(reader, 0, 24), number(reader, -24, 24)};
      if (s.last < s.first || (s.first == s.last && s.start >= s.end))
        reader.fail("reversed daylight interval");
      if (result.shifts.size() >= 4096)
        reader.fail("too many daylight intervals");
      result.shifts.push_back(s);
    }
  }
  return result;
}

float Site::daylight(Day date, float seconds) const {
  for (const auto &s : shifts) {
    if (date < s.first || date > s.last)
      continue;
    if ((date == s.first && seconds < s.start * 3600) ||
        (date == s.last && seconds >= s.end * 3600))
      return 0;
    return s.hours;
  }
  return 0;
}

Sky::Sky() {
  // Complete defaults for a custom installation with no environment file.
  primary = {Point3{}, {}, {.78f, .4f, .09f}, {1, 1, .94f}, {1, 1, 1}};
  secondary = {Point3{.02f, .02f, .04f},
               {.04f, .04f, .08f},
               {.12f, .08f, .16f},
               {.23f, .27f, .31f},
               {.31f, .35f, .39f}};
  diffuse = {Point3{.01f, .01f, .02f},
             {.06f, .06f, .1f},
             {.16f, .2f, .24f},
             {.86f, .86f, .86f},
             {.9f, .9f, 1}};
}
Sky Sky::load(const Content &content, const std::filesystem::path &map) {
  Sky result;
  const auto timezone_file = content.find(map, "timezone.txt");
  const auto env = content.find("envir.cfg");
  const auto stars_file = content.find("helper/stars.dat");
  if (!timezone_file.empty()) {
    try {
      result.site = Site::read(timezone_file);
    } catch (const std::exception &ex) {
      result.warnings.push_back(ex.what());
    }
  }
  if (!env.empty()) {
    try {
      auto copy = result;
      settings(copy, content, env);
      result = std::move(copy);
    } catch (const std::exception &ex) {
      result.warnings.push_back(ex.what());
    }
  }
  if (!stars_file.empty()) {
    try {
      result.stars = catalog(result, stars_file);
    } catch (const std::exception &ex) {
      result.warnings.push_back(ex.what());
    }
  }
  result.sun_texture = content.find("Texture/sonne.bmp");
  result.moon_texture = content.find("Texture/mond.bmp");
  return result;
}

float Sky::altitude(Date date, float time) const {
  return observe(site, date, time).altitude;
}

Point3 Sky::interpolate(const Curve &curve, float elevation) const {
  const float knots[] = {-90, dawn, 0, daylight, 90};
  for (std::size_t i = 1; i < curve.size(); ++i)
    if (elevation <= knots[i])
      return mix(curve[i - 1], curve[i],
                 (elevation - knots[i - 1]) / (knots[i] - knots[i - 1]));
  return curve.back();
}

Environment Sky::sample(Date date, float seconds, float cloud,
                        float rain) const {
  if (!std::isfinite(cloud) || !std::isfinite(rain))
    throw std::invalid_argument("invalid sky weather");
  const auto o = observe(site, date, seconds);
  Environment e;
  e.seconds = seconds;
  e.sun = o.sun;
  e.sun_altitude = o.altitude;
  e.daylight_hours = o.dst;
  e.rain = unit(rain);
  e.cloud = std::max(unit(cloud), e.rain * .95f);
  e.equator_to_world =
      spin(x_axis, pi / 2 - o.latitude) * spin(y_axis, o.sidereal);
  // 007f4bd8 returns 1 on 2000-01-01. D3DX composes row vectors.
  const double days =
      static_cast<double>(
          (sys_days(date) - sys_days(year{2000} / January / 1)).count() + 1) +
      seconds / 86400.;
  const double node = 2 * pi * (.6239 + days / 6789.);
  const double orbit = 2 * pi * (.5709 + days / 27.322) + node;
  e.moon_to_world = e.equator_to_world * spin(z_axis, tilt) *
                    spin(y_axis, node) * spin(z_axis, .08979719) *
                    spin(y_axis, -orbit);
  e.moon = normalized(e.moon_to_world.vector(-z_axis));
  e.stars = stars;
  const float alt = o.altitude, night = unit(alt / dawn),
              day = unit(alt / daylight);
  const float illumination = unit(.5f - .5f * dot(o.sun, e.moon));
  e.moonlight = illumination * smooth(e.moon.y * 4) * (1 - e.cloud) * night;
  e.starlight = smooth((night - .18f) * 1.5f) * (1 - .66f * e.moonlight);
  e.moon_texture = moon_texture;
  e.sun_texture = sun_texture;
  e.sky_base = textures[1];
  e.sky_overlay = alt < 0 ? textures[2] : textures[0];
  e.sky_blend = alt < 0 ? night : day;
  if (e.sky_blend >= 1.f) {
    e.sky_base = e.sky_overlay;
    e.sky_blend = 0;
  }
  if (e.sky_blend == 0.f)
    e.sky_overlay = e.sky_base;
  if (e.sky_base.empty() || e.sky_overlay.empty()) {
    e.sky_base.clear();
    e.sky_overlay.clear();
  }

  e.light_curves = Environment::LightCurves{interpolate(primary, alt),
                                            interpolate(secondary, alt),
                                            interpolate(diffuse, alt)};
  const auto warm = mix({.92f, .40f, .19f}, {.63f, .78f, .89f}, day);
  e.horizon = mix({.009f, .012f, .026f}, mix(warm, {.47f, .48f, .51f}, e.cloud),
                  1 - night);
  e.zenith = mix({.001f, .002f, .009f},
                 mix({.035f, .19f, .47f}, {.25f, .30f, .35f}, e.cloud),
                 (.24f + .76f * day) * (1 - night));
  e.fog_density = .0012f + .00085f * e.cloud + .004f * e.rain;
  e.shadows = e.sun.y > .06f && e.cloud < .93f;
  e.haze(0, 1);
  return e;
}
Point3 Environment::cloud_origin(Point3 eye) const {
  const auto offset = [&](float position, float speed) {
    // Reduce the drift while it is still in double precision.
    return static_cast<float>(std::remainder(
        (double(position) - double(speed) * seconds) / cloud_period, 1.));
  };
  const float height = std::max(5.f, cloud_height + vehicle_center.y - eye.y);
  return {offset(eye.x, wind.x), height / cloud_period, offset(eye.z, wind.z)};
}

namespace {
// Sample straight alpha at texel centres with the sky shader's repeat mode.
float cloud_alpha(const Image &image, float u, float v) {
  validate(image);
  if (!std::isfinite(u) || !std::isfinite(v))
    throw std::invalid_argument("invalid cloud coordinate");
  const auto texel = [](float t, int size) {
    return (t - std::floor(t)) * static_cast<float>(size) - .5f;
  };
  const float x = texel(u, image.width), y = texel(v, image.height);
  const auto i = static_cast<int>(std::floor(x)),
             j = static_cast<int>(std::floor(y));
  const auto alpha = [&](int col, int row) {
    std::size_t a =
        static_cast<std::size_t>(col < 0 ? image.width - 1 : col % image.width);
    std::size_t b = static_cast<std::size_t>(row < 0 ? image.height - 1
                                                     : row % image.height);
    return image.rgba[4 * (b * static_cast<std::size_t>(image.width) + a) + 3] /
           255.f;
  };
  const auto ax = x - std::floor(x), ay = y - std::floor(y);
  return std::lerp(std::lerp(alpha(i, j), alpha(i + 1, j), ax),
                   std::lerp(alpha(i, j + 1), alpha(i + 1, j + 1), ax), ay);
}
} // namespace

void Environment::haze(float visibility, float lightness, const Image *sheet,
                       Point3 eye) {
  if (snow && rain > 0)
    lightness = std::max(lightness, .8f);
  else if (overcast_texture)
    lightness = std::min(lightness, .7f);
  if (visibility > 0)
    fog_density = std::max(fog_density, 1.731f / visibility);
  sky_exposure = lightness;
  horizon *= lightness;
  zenith *= lightness;
  if (!light_curves) {
    overhead *= lightness;
    ambient *= std::max(.3f, lightness);
    light *= lightness;
    return;
  }
  // TWeather.RenderClouds starts with a solar altitude ramp in radians
  // and attenuates the solar disc by cloud opacity. The primary camera
  // supplies a single value for the world, including its mirror views.
  const float altitude = sun_altitude * std::numbers::pi_v<float> / 180;
  float opacity = overcast_texture ? 1.f : unit(cloud);
  if (sheet && !overcast_texture && sun.y > 0) {
    const auto p = cloud_origin(eye);
    opacity = cloud_alpha(*sheet, p.x + p.y * sun.x / sun.y,
                          p.z + p.y * sun.z / sun.y);
  }
  const float t =
      unit((altitude + .02f) / .04f) * (1 - opacity * cloud_opacity);
  // TWeather.SetFogDensity, helper 00752d38. Visibility zero denotes
  // the host's unlimited range. A sight distance of 1 km halves direct
  // irradiance. Each light keeps its own RGB curve.
  const float clear = visibility > 0 ? std::exp2(-1000.f / visibility) : 1.f;
  const auto illuminate = [&](float amount) {
    const float exposure = amount + (1 - amount) * .9f * lightness;
    const float transmission = clear * (.3f + .7f * amount);
    const float scatter = .2f + .8f * (1 - amount);
    const float primary = unit((1 - scatter) * transmission);
    light = light_curves->primary * (primary * exposure);
    overhead =
        light_curves->secondary * (unit(scatter * transmission) * exposure);
    ambient = light_curves->diffuse * (unit(1 - .45f * primary) * exposure);
  };
  // Named cloud types use a separate switching sample. A passing cloud
  // can dim the sun without switching every window in a street.
  illuminate(cloud_texture.empty() ? t : overcast_texture ? 0.f : .5f);
  light_curves->switch_brightness = brightness();
  if (!cloud_texture.empty())
    illuminate(t);
}
Environment Environment::outdoor(float time, float cloud, float rain) {
  static const Sky sky;
  return sky.sample(std::chrono::year{1992} / std::chrono::June / 1, time,
                    cloud, rain);
}

} // namespace openbus::render
