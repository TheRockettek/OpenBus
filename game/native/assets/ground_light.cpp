#include "ground_light.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::assets {

void append_ground_lamps(std::vector<GroundLamp> &lamps, const Model &model,
                         const Mat4 &pose) {
  if (!model.info().has_lights)
    return;
  for (const auto &lamp : model.lights()) {
    if (lamp.kind != LightKind::Map || !(lamp.radius > 0))
      continue;
    auto p = pose.point(lamp.position);
    // TMap.CreateLightMap transforms X and Z with the instance and then
    // restores the original lamp Y. Terrain elevation is absent here.
    p.y = lamp.position.y;
    lamps.push_back({p, lamp.color, lamp.radius});
  }
}

std::shared_ptr<const Image>
bake_ground_light(std::span<const GroundLamp> lamps, Point3 origin,
                  float width) {
  if (!(width > 0 && std::isfinite(width) && std::isfinite(origin.x) &&
        std::isfinite(origin.z)))
    throw std::runtime_error("invalid lightmap region");
  if (lamps.empty() || lamps.size() > 65536)
    return {};
  constexpr int n = ground_light_size;
  constexpr double cutoff = 15.96; // 80-bit constant at 00790f30
  const double step = 3. * width / n;
  std::vector<Point3> field(static_cast<std::size_t>(n * n));
  std::size_t budget = 32u * 1024 * 1024;
  for (const auto &lamp : lamps) {
    const auto p = lamp.position;
    const auto c = lamp.color;
    const double r = lamp.radius;
    if (!(r > 0 && std::isfinite(r) && std::isfinite(p.x) &&
          std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(c.x) &&
          std::isfinite(c.y) && std::isfinite(c.z)))
      continue;
    // Invert the original integer texel coordinates. The emitter supports
    // a square axial cutoff, then inverse-square falloff in three axes.
    const double u = (double(p.x) - origin.x + width) / step;
    const double v = (2. * width - (double(p.z) - origin.z)) / step;
    const double reach = cutoff * r / step;
    const auto bounds = [&](double centre) {
      const auto lo = std::clamp(std::ceil(centre - reach), 0., double(n));
      const auto hi = std::clamp(std::floor(centre + reach) + 1, 0., double(n));
      return std::pair{static_cast<int>(lo), static_cast<int>(hi)};
    };
    const auto [x0, x1] = bounds(u);
    const auto [y0, y1] = bounds(v);
    const auto work = static_cast<std::size_t>((x1 - x0) * (y1 - y0));
    if (work > budget)
      return {};
    budget -= work;
    const auto r2 = r * r;
    for (int y = y0; y < y1; ++y) {
      const double dz = (y - v) * step;
      const double yz = dz * dz + double(p.y) * p.y;
      for (int x = x0; x < x1; ++x) {
        const double dx = (x - u) * step;
        const auto strength =
            static_cast<float>(r2 / std::max(r2, dx * dx + yz));
        auto &pixel = field[static_cast<std::size_t>(y * n + x)];
        pixel.x = std::clamp(pixel.x + c.x * strength, 0.f, 1.f);
        pixel.y = std::clamp(pixel.y + c.y * strength, 0.f, 1.f);
        pixel.z = std::clamp(pixel.z + c.z * strength, 0.f, 1.f);
      }
    }
  }
  auto image = std::make_shared<Image>();
  image->width = image->height = n;
  image->rgba.reserve(4 * field.size());
  bool visible = false;
  for (auto color : field) {
    for (float value : {color.x, color.y, color.z}) {
      const auto byte = static_cast<std::uint8_t>(value * 255);
      visible |= byte != 0;
      image->rgba.push_back(byte);
    }
    image->rgba.push_back(255);
  }
  if (!visible)
    return {};
  return image;
}

} // namespace openbus::assets
