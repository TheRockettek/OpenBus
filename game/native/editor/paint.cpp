#include "data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace openbus::editor {
namespace {
constexpr int base_resolution = 512;
constexpr std::size_t max_layers = 8;

std::set<TileId> touched(const TerrainMap &map, const detail::Stroke &stroke,
                         float width) {
  std::set<TileId> result;
  for (int dx = -1; dx <= 1; ++dx)
    for (int dz = -1; dz <= 1; ++dz) {
      const auto x = static_cast<std::int64_t>(stroke.tile.x) + dx;
      const auto z = static_cast<std::int64_t>(stroke.tile.z) + dz;
      if (!std::in_range<int>(x) || !std::in_range<int>(z))
        continue;
      const TileId tile{static_cast<int>(x), static_cast<int>(z)};
      try {
        if (!map.tiles.at(map.find(tile.x, tile.z)).available())
          continue;
      } catch (const std::out_of_range &) {
        continue;
      }
      for (auto p : stroke.points) {
        const float u = p.x - static_cast<float>(dx) * width,
                    v = p.z - static_cast<float>(dz) * width;
        if (std::hypot(u - std::clamp(u, 0.f, width),
                       v - std::clamp(v, 0.f, width)) < stroke.radius) {
          result.insert(tile);
          break;
        }
      }
    }
  return result;
}

struct Raster {
  const int resolution;
  const std::size_t pixels;
  explicit Raster(int size)
      : resolution(size), pixels(static_cast<std::size_t>(size * size)) {}
  using Weights = std::array<float, max_layers>;
  std::vector<Weights> weight = std::vector<Weights>(pixels);
  std::vector<float> mask = std::vector<float>(pixels);
  std::vector<std::size_t> covered;
  std::vector<int> layers;

  void stamp(float x, float y, float radius) {
    const int x0 = std::max(0, static_cast<int>(std::floor(x - radius)));
    const int y0 = std::max(0, static_cast<int>(std::floor(y - radius)));
    const int x1 =
        std::min(resolution - 1, static_cast<int>(std::ceil(x + radius)));
    const int y1 =
        std::min(resolution - 1, static_cast<int>(std::ceil(y + radius)));
    for (int j = y0; j <= y1; ++j)
      for (int i = x0; i <= x1; ++i) {
        const auto index = static_cast<std::size_t>(j * resolution + i);
        if (mask[index] >= 1)
          continue;
        const float dx = static_cast<float>(i) - x,
                    dy = static_cast<float>(j) - y;
        const float d = dx * dx + dy * dy;
        if (d >= radius * radius)
          continue;
        const float t = std::clamp((1 - std::sqrt(d) / radius) * 2, 0.f, 1.f);
        if (mask[index] == 0)
          covered.push_back(index);
        mask[index] = std::max(mask[index], t * t * (3 - 2 * t));
      }
  }

  void apply(const detail::Stroke &stroke, TileId tile, float width) {
    if (layers.empty() && stroke.layer < 0)
      return;
    const float dx = static_cast<float>(stroke.tile.x - tile.x);
    const float dz = static_cast<float>(stroke.tile.z - tile.z);
    const auto radius = stroke.radius / width * static_cast<float>(resolution);
    for (const auto p : stroke.points) {
      const float x = (dx + p.x / width) * static_cast<float>(resolution) - .5f;
      const float y =
          (1 - dz - p.z / width) * static_cast<float>(resolution) - .5f;
      stamp(x, y, radius);
    }
    const auto found = std::find(layers.begin(), layers.end(), stroke.layer);
    const auto index = static_cast<std::size_t>(found - layers.begin());
    if (stroke.layer >= 0 && found == layers.end()) {
      if (layers.size() >= max_layers)
        throw std::logic_error("unexpected terrain layer count");
      layers.push_back(stroke.layer);
    }
    for (const auto pixel : covered) {
      const auto a = mask[pixel] * stroke.strength;
      auto &values = weight[pixel];
      // Store absolute coverage contributions. Old colours retain their
      // relative mix when covered by another brush or by the eraser.
      for (std::size_t i = 0; i < layers.size(); ++i)
        values[i] *= 1 - a;
      if (stroke.layer >= 0)
        values[index] += a;
      mask[pixel] = 0;
    }
    covered.clear();
  }

  Project::Masks emit(world::Tile &tile, const std::vector<int> &dimensions) {
    Project::Masks result;
    std::vector<world::GroundLayer> staged;
    std::vector<float> remaining(pixels, 1.f);
    // Convert premultiplied coverage to ordinary source-alpha overlays.
    // Walk from the final (topmost) layer back to the original landscape.
    for (auto n = layers.size(); n > 0; --n) {
      const auto layer = static_cast<std::size_t>(layers[n - 1]);
      auto copy = tile.layers.at(layer);
      auto image = std::make_shared<Image>();
      const int size = dimensions.at(layer), factor = resolution / size;
      image->width = image->height = size;
      image->rgba.assign(static_cast<std::size_t>(4 * size * size), 255);
      bool visible = false;
      // A coarse mask uses the ratio of integrated coverage to free
      // area. Averaging unassociated alpha would give fully covered
      // pixels the same influence as the visible ones underneath.
      for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
          float visible_area = 0, ink = 0;
          for (int dy = 0; dy < factor; ++dy)
            for (int dx = 0; dx < factor; ++dx) {
              const auto i = static_cast<std::size_t>(
                  (y * factor + dy) * resolution + x * factor + dx);
              const auto w = std::clamp(weight[i][n - 1], 0.f, remaining[i]);
              visible_area += remaining[i];
              ink += w;
              remaining[i] -= w;
            }
          const float alpha =
              visible_area > 0 ? std::min(ink / visible_area, 1.f) : 0;
          auto &a =
              image->rgba[static_cast<std::size_t>(4 * (y * size + x) + 3)];
          a = static_cast<std::uint8_t>(std::round(255 * alpha));
          visible |= a != 0;
        }
      if (!visible)
        continue;
      copy.mask = ":terrainpaint/" + std::to_string(tile.index) + "/" +
                  std::to_string(layer);
      result.emplace(copy.mask, std::move(image));
      staged.push_back(std::move(copy));
    }
    tile.layers.insert(tile.layers.end(), staged.rbegin(), staged.rend());
    return result;
  }
};
} // namespace

void detail::Data::compile_paint(const TerrainMap &base,
                                 const std::vector<int> &maximum) {
  regions.clear();
  std::map<TileId, std::set<int>> layers_used;
  std::map<TileId, std::size_t> pixel_work;
  std::size_t masks = 0, total_work = 0, samples = 0, texels = 0;
  const auto raster = static_cast<float>(
      maximum.empty()
          ? base_resolution
          : std::max(base_resolution,
                     *std::max_element(maximum.begin(), maximum.end())));
  for (std::size_t n = 0; n < steps.size(); ++n)
    for (const auto &s : steps[n].paint) {
      const float width = base.tiles.at(index(base, s.tile)).width;
      if (s.layer < -1 || s.layer >= static_cast<int>(maximum.size()) ||
          !(s.radius >= 1 && s.radius <= std::min(80.f, width)) ||
          !(s.strength > 0 && s.strength <= 1) || s.points.empty() ||
          s.points.size() > 512)
        throw std::runtime_error(
            "invalid terrain paint layer, radius, points or strength");
      for (auto p : s.points)
        if (!(p.x >= 0 && p.x <= width && p.z >= 0 && p.z <= width))
          throw std::runtime_error("paint centre outside selected tile");
      samples += s.points.size();
      if (samples > 65536)
        throw std::runtime_error("project paint point limit exceeded");
      const auto span =
          static_cast<std::size_t>(std::ceil(2 * s.radius / width * raster)) +
          3;
      const auto cost = s.points.size() * span * span;
      for (auto tile : touched(base, s, width)) {
        if (s.layer >= 0 && layers_used[tile].insert(s.layer).second) {
          ++masks;
          const auto dimension = static_cast<std::size_t>(
              maximum.at(static_cast<std::size_t>(s.layer)));
          texels += dimension * dimension;
          if (texels > 16u * 1024 * 1024)
            throw std::runtime_error("paint mask memory limit exceeded");
        }
        if (layers_used[tile].size() > max_layers || masks > 64)
          throw std::runtime_error("paint budget is eight layers per tile and "
                                   "64 tile layers per project");
        total_work += cost;
        pixel_work[tile] += cost;
        if (pixel_work[tile] > 64u * 1024 * 1024 ||
            total_work > 256u * 1024 * 1024)
          throw std::runtime_error("paint raster work limit exceeded");
        if (n < cursor)
          regions[tile].push_back(active.paint.size());
      }
      if (n < cursor)
        active.paint.push_back(s);
    }
}

Project::Masks Project::paint(world::Tile &tile, const TerrainMap &map) const {
  const auto &source = map.tiles.at(tile.index);
  const TileId id{source.x, source.z};
  const auto found = data->regions.find(id);
  if (found == data->regions.end() || map.find(id.x, id.z) != tile.index)
    return {};
  if (tile.layers.size() != data->layers.size())
    throw std::runtime_error("unexpected ground layer count");
  int size = base_resolution;
  for (const auto n : found->second) {
    const auto layer = data->active.paint.at(n).layer;
    if (layer >= 0)
      size =
          std::max(size, data->resolution.at(static_cast<std::size_t>(layer)));
  }
  Raster raster(size);
  for (const auto n : found->second) {
    const auto &stroke = data->active.paint.at(n);
    if (stroke.layer >= 0) {
      const auto layer = static_cast<std::size_t>(stroke.layer);
      if (tile.layers.at(layer).texture != data->layers.at(layer).texture)
        throw std::runtime_error("unexpected ground texture at project layer");
    }
    raster.apply(stroke, id,
                 map.tiles.at(map.find(stroke.tile.x, stroke.tile.z)).width);
  }
  return raster.emit(tile, data->resolution);
}
} // namespace openbus::editor
