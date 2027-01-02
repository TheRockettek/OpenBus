#include "platform/platform.hpp"
#include "workspace.hpp"
#include "world/detail.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <ostream>
#include <tuple>

namespace openbus::editor {
// An unmarked asphalt square under independent one-way lane splines.
// All dimensions refer to the centre lines of the stock Marcel profiles.
void Workspace::crossing(TileId tile, Point3 centre, float heading, int arms,
                         float approach, bool level) {
  if ((arms != 3 && arms != 4) || !(approach >= 3 && approach <= 100) ||
      !std::isfinite(heading))
    throw std::runtime_error(
        "Choose 3 or 4 arms with approaches of 3 to 100 m");
  const auto width = map().tiles.at(index(tile)).width;
  const fs::path deck = "Splines/Marcel/str_0spur_4m.sli";
  const fs::path lane = "Splines/Marcel/invis_street.sli";
  const auto surface =
      world::detail::read_spline(content_, content_.require(deck));
  const auto path =
      world::detail::read_spline(content_, content_.require(lane));
  if (surface.heights.size() != 1 || !surface.paths.empty() ||
      surface.editor_only || !path.editor_only || path.paths.size() != 1 ||
      path.paths.front().kind != 0 || path.paths.front().direction != 0 ||
      path.paths.front().x != 0 || surface.heights.front().left != 0 ||
      surface.heights.front().right != 4 ||
      surface.heights.front().y_left != path.paths.front().y ||
      surface.heights.front().y_right != path.paths.front().y)
    throw std::runtime_error(
        "Expected stock Marcel asphalt and invisible street profiles");
  if (!next_road_)
    next_road_ = detail::next_road_id(content_, history().folder, map());
  if (next_road_ >= detail::first_added - 40)
    throw std::runtime_error("road ID range exhausted");
  detail::Step step;
  step.title = arms == 3 ? "Generate T-junction" : "Generate crossroads";
  auto add = [&](const fs::path &profile, float x, float z, float angle,
                 float length, float radius = 0.f) {
    auto offset = world::detail::pose(heading + angle, 0, 0).vector({x, 0, z});
    auto &r = step.roads.emplace_back();
    r.tile = tile;
    r.id = next_road_ + static_cast<uint32_t>(step.roads.size() - 1);
    r.file = profile;
    r.start = {centre.x + offset.x, centre.y, centre.z + offset.z};
    r.heading = heading + angle;
    r.length = length;
    r.radius = radius;
    const auto inside = [&](Point3 p) {
      return p.x >= 0 && p.z >= 0 && p.x <= width && p.z <= width;
    };
    const auto rotation = world::detail::pose(r.heading, 0, 0);
    if (!inside(r.start) ||
        (profile == deck &&
         (!inside(r.start + rotation.vector({4, 0, 0})) ||
          !inside(r.start + rotation.vector({0, 0, length})) ||
          !inside(r.start + rotation.vector({4, 0, length})))))
      throw std::runtime_error(
          "Move the junction further inside the active tile");
    if (level && profile == deck)
      level_deck(step, r);
  };
  for (int n = -2; n < 2; ++n)
    add(deck, 4.f * static_cast<float>(n), -8, 0, 16);
  const float offset = map().left_hand_traffic ? -2.f : 2.f;
  for (int i = 0; i < 4; ++i) {
    // Heading 0 enters from the south. A T omits the north arm.
    if (arms == 3 && i == 2)
      continue;
    float h = 90.f * static_cast<float>(i);
    for (float x : {-4.f, 0.f})
      add(deck, x, -8 - approach, h, approach);
    add(lane, offset, -8 - approach, h, approach);
    add(lane, offset, 8, h + 180, approach);
    for (int turn = -1; turn <= 1; ++turn) {
      if (arms == 3 && (i + turn + 4) % 4 == 0)
        continue;
      const float radius =
          turn == 0 ? 0.f : 8.f * static_cast<float>(turn) - offset;
      add(lane, offset, -8, h,
          turn == 0 ? 16.f : std::abs(radius) * std::numbers::pi_v<float> / 2,
          radius);
    }
  }
  const auto count = static_cast<uint32_t>(step.roads.size());
  commit(std::move(step));
  next_road_ += count;
}

std::size_t Workspace::optimise(std::optional<TileId> only, bool apply,
                                std::ostream &out) {
  detail::Step step;
  step.title = "Hide duplicate static scenery";
  std::size_t tiles = 0, skipped = 0;
  std::map<fs::path, bool> allowed;
  for (std::size_t i = 0; i < map().tiles.size(); ++i) {
    const auto id = tile_id(i);
    if (only && *only != id)
      continue;
    if (!map().tiles[i].available() || map().find(id.x, id.z) != i) {
      ++skipped;
      continue;
    }
    world::Tile t;
    try {
      t = load(i);
    } catch (const std::runtime_error &) {
      ++skipped;
      continue;
    }
    if (!t.warnings.empty() || !t.chrono_files.empty()) {
      ++skipped;
      continue;
    }
    ++tiles;
    std::map<uint32_t, int> counts;
    for (const auto &o : t.objects)
      ++counts[o.id];
    using Key = std::tuple<fs::path, std::array<float, 16>, int>;
    std::map<Key, const world::Instance *> first;
    for (const auto &o : t.objects) {
      Site site{id, o.id, o.repetition};
      if (o.surface || o.depot || o.petrolstation || o.carpark_p ||
          o.help_arrow || o.editor_only || !o.fixed || o.tree || o.sound ||
          o.breakaway || o.repetition || counts[o.id] != 1 ||
          !o.labels.empty() || o.file.empty() ||
          history().active.scenery.contains(site) ||
          !std::ranges::all_of(o.transform.m,
                               [](float f) { return std::isfinite(f); }))
        continue;
      auto [it, unique] =
          first.emplace(Key{o.file, o.transform.m, o.complexity}, &o);
      if (unique || !detail::independent(t, o) ||
          !detail::independent(t, *it->second))
        continue;
      auto [policy, fresh] = allowed.emplace(o.file, false);
      if (fresh) {
        const auto text = key(read_text(o.file));
        const auto def = detail::definition(content_, o.file);
        policy->second = !def.prop && !def.map_lamp &&
                         text.find("[script") == text.npos &&
                         text.find("[newanim]") == text.npos &&
                         text.find("[light") == text.npos &&
                         text.find("[animation]") == text.npos;
      }
      if (!policy->second)
        continue;
      auto p = o.transform.point({});
      auto width = map().tiles[i].width;
      if (p.x < 0 || p.z < 0 || p.x > width || p.z > width)
        continue;
      detail::Scenery edit;
      edit.file = o.file.lexically_relative(content_.root());
      edit.hidden = true;
      edit.x = edit.source_x = p.x;
      edit.z = edit.source_z = p.z;
      step.scenery.emplace(site, edit);
      out << "object tile=" << id.x << ',' << id.z << " id=" << o.id
          << " repetition=0 x=" << p.x << " z=" << p.z
          << " keep=" << it->second->id
          << " file=" << std::quoted(platform::utf8(edit.file)) << '\n';
    }
  }
  auto count = step.scenery.size();
  if (apply && count)
    commit(std::move(step));
  out << "survey=optimise scope=" << (only ? "tile" : "map")
      << " tiles=" << tiles << " skipped=" << skipped << " duplicates=" << count
      << '\n';
  return count;
}
} // namespace openbus::editor
