#include "workspace.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace openbus::editor {
namespace {
using Index = std::int64_t;
constexpr auto cells = TerrainGrid::cells;
struct VertexCoord {
  Index x, z;
  auto operator<=>(const VertexCoord &) const = default;
};
struct Address {
  detail::VertexKey key;
  std::size_t tile;
};

Index floor_cell(Index v) { return v / cells - (v % cells < 0 ? 1 : 0); }

// Neighbouring map tiles own distinct copies of a shared vertex. Integer grid
// coordinates avoid a floating-point equality test across projected rows.
std::vector<Address> owners(const TerrainMap &map, TileId preferred,
                            VertexCoord p) {
  std::vector<Address> result;
  for (Index tx = floor_cell(p.x); tx * cells >= p.x - cells; --tx) {
    for (Index tz = floor_cell(p.z); tz * cells >= p.z - cells; --tz) {
      if (!std::in_range<int>(tx) || !std::in_range<int>(tz))
        continue;
      const TileId id{static_cast<int>(tx), static_cast<int>(tz)};
      std::size_t index{};
      try {
        index = map.find(id.x, id.z);
      } catch (const std::out_of_range &) {
        continue;
      }
      if (!map.tiles[index].available())
        continue;
      result.push_back({{id, static_cast<int>(p.x - tx * cells),
                         static_cast<int>(p.z - tz * cells)},
                        index});
      if (id == preferred)
        std::swap(result.back(), result.front());
    }
  }
  return result;
}

float height(const TerrainMap &map, const Address &at) {
  return map.grid(at.tile).vertex(at.key.x, at.key.z);
}
} // namespace

// Flatten precisely the cells touched by each rotated 4 m asphalt strip.
// Project both rectangles onto the grid and strip axes before editing their
// vertices. Adjacent grids own independent copies of boundary heights.
void Workspace::level_deck(detail::Step &step, const detail::Road &r) const {
  const float spacing = live_.tiles.at(index(r.tile)).width / cells;
  const float angle = r.heading * std::numbers::pi_v<float> / 180;
  const float c = std::cos(angle), s = std::sin(angle), half = r.length * .5f;
  const float cx = r.start.x + 2 * c + half * s,
              cz = r.start.z - 2 * s + half * c;
  const float reach = spacing * .5f * (std::abs(c) + std::abs(s));
  const float extent_x = 2 * std::abs(c) + half * std::abs(s) + spacing * .5f;
  const float extent_z = 2 * std::abs(s) + half * std::abs(c) + spacing * .5f;
  for (int z = 0; z < cells; ++z)
    for (int x = 0; x < cells; ++x) {
      const float dx = (static_cast<float>(x) + .5f) * spacing - cx;
      const float dz = (static_cast<float>(z) + .5f) * spacing - cz;
      if (std::abs(dx) >= extent_x || std::abs(dz) >= extent_z ||
          std::abs(dx * c - dz * s) >= 2 + reach ||
          std::abs(dx * s + dz * c) >= half + reach)
        continue;
      for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
          const VertexCoord point{Index(r.tile.x) * cells + x + i,
                                  Index(r.tile.z) * cells + z + j};
          for (const auto &a : owners(live_, r.tile, point)) {
            if (height(live_, a) == r.start.y)
              continue;
            auto source =
                live_.tiles.at(a.tile).generated
                    ? state_->generated.at(a.key.tile).vertex(a.key.x, a.key.z)
                    : height(base_, a);
            step.terrain[a.key] = {source, r.start.y};
          }
        }
    }
}

void Workspace::sculpt(TileId id, std::span<const Centre> centres, float radius,
                       Brush mode, float amount) {
  const float width = live_.tiles.at(index(id)).width;
  if (centres.empty() || centres.size() > 512 || !std::isfinite(amount) ||
      !(radius >= 0 && radius <= std::min(80.f, width)) ||
      (mode == Brush::Smooth && !(amount > 0 && amount <= 1)))
    throw std::runtime_error("invalid stroke, radius or smoothing strength");
  const float spacing = width / cells;
  const Index origin_x = static_cast<Index>(id.x) * cells,
              origin_z = static_cast<Index>(id.z) * cells;
  std::map<VertexCoord, float> weights;
  for (auto centre : centres) {
    if (!(centre.x >= 0 && centre.x <= width && centre.z >= 0 &&
          centre.z <= width))
      throw std::runtime_error("brush centre outside selected tile");
    const float u = centre.x / spacing, v = centre.z / spacing;
    const auto reach = static_cast<int>(std::ceil(radius / spacing));
    const auto col = static_cast<int>(std::round(u)),
               row = static_cast<int>(std::round(v));
    bool touched = false;
    for (int x = col - reach; x <= col + reach; ++x) {
      for (int z = row - reach; z <= row + reach; ++z) {
        const auto d = spacing * std::hypot(static_cast<float>(x) - u,
                                            static_cast<float>(z) - v);
        if (d >= radius)
          continue;
        const float t = 1 - d / radius;
        auto &weight = weights[{origin_x + x, origin_z + z}];
        weight = std::max(weight, t * t * (3 - 2 * t));
        touched = true;
      }
    }
    if (!touched)
      weights[{origin_x + col, origin_z + row}] = 1;
  }
  detail::Step step;
  step.title = mode == Brush::Smooth  ? "Smooth terrain"
               : mode == Brush::Level ? "Level terrain"
               : amount < 0           ? "Lower terrain"
                                      : "Raise terrain";
  for (const auto &[p, weight] : weights) {
    const auto addresses = owners(live_, id, p);
    if (addresses.empty())
      continue;
    const auto current = height(live_, addresses.front());
    float target = current + weight * amount;
    if (mode == Brush::Level)
      target = std::lerp(current, amount, weight);
    if (mode == Brush::Smooth) {
      double sum = 0;
      int count = 0;
      for (int dx = -1; dx <= 1; ++dx)
        for (int dz = -1; dz <= 1; ++dz) {
          const auto adjacent = owners(live_, id, {p.x + dx, p.z + dz});
          if (adjacent.empty())
            continue;
          sum += height(live_, adjacent.front());
          ++count;
        }
      target =
          std::lerp(current, static_cast<float>(sum / count), weight * amount);
    }
    for (const auto &a : addresses)
      if (height(live_, a) != target)
        step.terrain[a.key] = {
            live_.tiles.at(a.tile).generated
                ? state_->generated.at(a.key.tile).vertex(a.key.x, a.key.z)
                : height(base_, a),
            target};
  }
  commit(std::move(step));
}
void Workspace::paint(TileId tile, std::span<const Centre> centres,
                      float radius, int layer, float strength) {
  detail::Step step;
  step.title = layer < 0 ? "Erase ground paint" : "Paint ground";
  auto &stroke = step.paint.emplace_back();
  stroke.tile = tile;
  stroke.layer = layer;
  stroke.radius = radius;
  stroke.strength = strength;
  stroke.points.assign(centres.begin(), centres.end());
  if (layer >= 0) {
    if (static_cast<std::size_t>(layer) >= state_->layers.size())
      throw std::runtime_error("ground layer index out of range");
    const auto &path = state_->layers[static_cast<std::size_t>(layer)].texture;
    if (path.empty())
      throw std::runtime_error("unresolved ground texture on this map");
    stroke.texture = path.lexically_relative(content_.root());
  }
  commit(std::move(step));
}
} // namespace openbus::editor
