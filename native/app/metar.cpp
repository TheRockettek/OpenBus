#include "metar.hpp"
#include "editor/projection.hpp"
#include "session.hpp"
#include <cmath>
#include <numbers>
#include <regex>
#include <sstream>

namespace openbus::app {
std::span<const Station> stations() {
  static constexpr Station list[]{
#include "metar_stations.inc"
  };
  return list;
}

std::size_t nearest_station(const Session &s) {
  double lat = s.sky.site.latitude, lon = s.sky.site.longitude;
  if (s.landscape.map.world_coordinates) {
    if (const auto i = s.landscape.tile_at(s.state().position)) {
      const auto &tile = s.landscape.map.tiles.at(*i);
      const auto offset = s.state().position - s.landscape.origins.at(*i);
      const auto geo = editor::Projection{}.location(
          {tile.x, tile.z, offset.x, offset.z, 0});
      lat = geo.latitude;
      lon = geo.longitude;
    }
  }
  return nearest_station(lat, lon);
}

std::size_t nearest_station(double latitude, double longitude) {
  constexpr double rad = std::numbers::pi / 180;
  double best = -2;
  std::size_t index = 0;
  // Maximise the dot product of the two unit vectors across the date line.
  for (std::size_t i = 0; i < stations().size(); ++i) {
    const auto &s = stations()[i];
    const double score = std::sin(latitude * rad) * std::sin(s.latitude * rad) +
                         std::cos(latitude * rad) * std::cos(s.latitude * rad) *
                             std::cos((longitude - s.longitude) * rad);
    if (score > best) {
      best = score;
      index = i;
    }
  }
  return index;
}

Atmosphere decode_metar(std::string_view code, const std::string &report,
                        std::chrono::system_clock::time_point now) {
  using namespace std::chrono;
  const std::runtime_error invalid("Incomplete or mismatched METAR");
  if (report.size() > 8192)
    throw invalid;
  std::istringstream in(report);
  int y, h, m;
  unsigned mo, d;
  char a, b, c;
  std::string id, token;
  if (!(in >> y >> a >> mo >> b >> d >> h >> c >> m >> id) || a != '/' ||
      b != '/' || c != ':' || y < 1900 || y > 9999 || mo > 12 || d > 31 ||
      h < 0 || h > 23 || m < 0 || m > 59)
    throw invalid;
  const year_month_day date = year{y} / month{mo} / day{d};
  if (!date.ok())
    throw invalid;
  const auto stamp = sys_days(date) + hours(h) + minutes(m);
  if (now - stamp > days(30) || stamp > now + minutes(15))
    throw std::runtime_error("Outdated or future NOAA observation");
  if (id == "METAR" || id == "SPECI")
    in >> id;
  if (id != code || !(in >> token) ||
      !std::regex_match(token, std::regex("[0-9]{6}Z")))
    throw invalid;
  Atmosphere result;
  result.cloud = 0;
  auto &air = result.air;
  bool temperature = false, base = false;
  static const std::regex temp("(M?[0-9]{2})/(M?[0-9]{2}|//)?"),
      wind("([0-9]{3}|VRB)([0-9]{2,3})(G[0-9]{2,3})?(KT|MPS)"),
      layer("(FEW|SCT|BKN|OVC|VV)([0-9]{3}|///)(CB|TCU)?"),
      pressure("([QA])([0-9]{4})"), vis("[0-9]{4}"), miles("P?([0-9]+)SM"),
      fraction("M?([0-9]+)/([1-9][0-9]*)SM"),
      precip("[-+]?(SH|TS|FZ)?(RA|SN|DZ|PL|GR){1,3}");
  std::smatch match;
  auto degrees = [](std::string s) {
    if (s[0] == 'M')
      s[0] = '-';
    return std::stof(s);
  };
  float whole = 0;
  while (in >> token) {
    if (token.ends_with('='))
      token.pop_back();
    if (token == "RMK" || token == "TEMPO" || token == "BECMG")
      break;
    if (token.size() > 48)
      throw invalid;
    if (std::regex_match(token, match, temp)) {
      result.temperature = degrees(match[1]);
      temperature = true;
      if (match[2].length() >= 2 && match[2] != "//")
        air.dewpoint = degrees(match[2]);
    } else if (std::regex_match(token, match, wind))
      result.wind(std::stof(match[2]) * (match[4] == "KT" ? .514444f : 1.f),
                  match[1] == "VRB" ? 0.f : std::stof(match[1]));
    else if (std::regex_match(token, match, pressure))
      air.pressure = std::stof(match[2]) * (match[1] == "Q" ? 1.f : .338639f);
    else if (std::regex_match(token, match, layer)) {
      result.cloud = std::max(result.cloud, match[1] == "FEW"   ? .2f
                                            : match[1] == "SCT" ? .45f
                                            : match[1] == "BKN" ? .8f
                                                                : 1.f);
      if (!base && match[2] != "///") {
        air.cloud_height = std::min(20000.f, std::stof(match[2]) * 30.48f);
        base = true;
      }
    } else if (token == "CAVOK" || token == "9999")
      air.visibility = 10000;
    else if (std::regex_match(token, vis))
      air.visibility = std::max(5.f, std::stof(token));
    else if (std::regex_match(token, match, miles))
      air.visibility = 1609.344f * std::stof(match[1]);
    else if (std::regex_match(token, match, fraction))
      air.visibility =
          1609.344f * (whole + std::stof(match[1]) / std::stof(match[2]));
    else if (token.size() == 1 && token[0] >= '0' && token[0] <= '9')
      whole = float(token[0] - '0');
    else if (std::regex_match(token, precip)) {
      result.rain = token[0] == '-' ? .2f : token[0] == '+' ? .9f : .5f;
      air.precipitation = token.contains("SN") ? 2 : 1;
      air.wetness = result.rain;
    }
  }
  if (!temperature)
    throw invalid;
  result.validate();
  return result;
}
} // namespace openbus::app
