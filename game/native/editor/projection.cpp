#include "projection.hpp"

#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace openbus::editor {
namespace {
constexpr double scale = 65536.;
constexpr double pi = std::numbers::pi;
constexpr double max_latitude = 85.0511287798066;

std::pair<double, double> projected(Geographic value) {
  if (!(std::abs(value.latitude) <= max_latitude &&
        std::abs(value.longitude) <= 180 && std::abs(value.elevation) <= 1e7))
    throw std::runtime_error(
        "world coordinates outside latitude, longitude or elevation limits");
  // 007f2750 at zoom 16. Signed eastward and northward axes, zero at
  // the Greenwich meridian and the equator. There is no half-map bias.
  const double east = value.longitude * (scale / 360);
  const double north =
      std::asinh(std::tan(value.latitude * pi / 180)) * (scale / (2 * pi));
  return {east, north};
}

int owner(double value) {
  if (!(value >= std::numeric_limits<int>::min() &&
        value <= std::numeric_limits<int>::max()))
    throw std::runtime_error("projected tile index outside integer range");
  // Floating point round trips of exact edges should return those
  // edges. Keep a canonical offset in [0,width) on the negative axes.
  const auto nearest = std::round(value);
  return static_cast<int>(
      std::abs(nearest - value) < 1e-10 ? nearest : std::floor(value));
}

void check(GridPoint p) {
  if (!(std::abs(p.x) <= 1e7 && std::abs(p.z) <= 1e7 &&
        std::abs(p.height) <= 1e7))
    throw std::runtime_error("grid offsets outside supported range");
}

GridPoint split(double x, double z, double y, double fixed) {
  const int tx = owner(x), tz = owner(z);
  const double w = fixed > 0 ? fixed : TerrainMap::world_tile_width(tz);
  const auto fraction = [](double value, int i) {
    const auto f = value - i;
    return std::abs(f) < 1e-10 ? 0. : f;
  };
  GridPoint point{tx, tz, fraction(x, tx) * w, fraction(z, tz) * w, y};
  check(point);
  return point;
}
} // namespace

Projection::Projection(Geographic geo) {
  const auto [x, z] = projected(geo);
  gx_ = x;
  gz_ = z;
  width_ = TerrainMap::world_tile_width(owner(z));
  offset_ = geo.elevation;
}
double Projection::width(int row) const {
  return width_ > 0 ? width_ : TerrainMap::world_tile_width(row);
}

GridPoint Projection::project(GridPoint p) const {
  check(p);
  if (width_ == 0)
    return p;
  // FUN_00816804 accumulates metric displacement against the original
  // fractional tile origin and retains its row width throughout.
  return split(gx_ + (300. * p.tile_x + p.x) / width_,
               gz_ + (300. * p.tile_z + p.z) / width_, p.height + offset_,
               width_);
}

GridPoint Projection::unproject(GridPoint p) const {
  check(p);
  if (width_ == 0)
    return p;
  // FUN_00816720 is the opposite translation into 300 m terrain tiles.
  return split(((p.tile_x - gx_) * width_ + p.x) / 300,
               ((p.tile_z - gz_) * width_ + p.z) / 300, p.height - offset_,
               300);
}

Geographic Projection::location(GridPoint p) const {
  check(p);
  const auto w = width(p.tile_z);
  const auto x = p.tile_x + p.x / w, z = p.tile_z + p.z / w;
  if (std::abs(x) > scale / 2 + 1e-9 || std::abs(z) > scale / 2 + 1e-9)
    throw std::runtime_error("location outside the signed world grid");
  // GridLatitude at 007f26a0, expressed with a stable inverse.
  return {std::atan(std::sinh(z * 2 * pi / scale)) * 180 / pi, x * 360 / scale,
          p.height};
}

GridPoint Projection::address(Geographic value) const {
  const auto [x, z] = projected(value);
  return split(x, z, value.elevation, width_);
}
} // namespace openbus::editor
