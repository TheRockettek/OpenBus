#include "chrono.hpp"

#include "omsi.hpp"
#include "service.hpp"

#include <algorithm>
#include <limits>

namespace openbus::world::detail {

Overlays::Overlays(const fs::path &directory,
                   std::chrono::year_month_day date) {
  for (const auto &layer : active_chrono(directory, date)) {
    for (const auto &entry : fs::directory_iterator(layer.folder)) {
      const auto &path = entry.path();
      if (key(path.extension().string()) != ".map" || entry.is_symlink() ||
          !entry.is_regular_file())
        continue;
      auto &stack = files[key(path.filename().string())];
      if (!stack.empty() && stack.back().parent_path() == layer.folder)
        throw std::runtime_error("ambiguous Chrono map filename " +
                                 path.string());
      stack.push_back(path);
    }
  }
}

void Overlays::apply(const fs::path &base, Tile &tile, Layout &layout) const {
  if (files.empty())
    return;
  const auto match = files.find(key(base.filename().string()));
  if (match == files.end())
    return;
  Changes edits;
  for (std::size_t i = 0; i < tile.splines.size(); ++i)
    edits.splines.try_emplace(tile.splines[i].id, i);
  for (std::size_t i = 0; i < layout.placements.size(); ++i)
    edits.objects.try_emplace(layout.placements[i].object.id, i);
  for (const auto &path : match->second)
    append_layout(path, tile, layout, &edits);
  edits.finish(tile, layout);
  tile.chrono_files = match->second;
}

void Changes::finish(Tile &tile, Layout &layout) const {
  if (removed_objects.empty() && removed_splines.empty())
    return;

  // Spline attachments store array slots, while [selspline] and links
  // store IDs. Removing an early segment must not shift an attachment
  // onto a different road. Compact segments and rules in lockstep.
  if (tile.splines.size() >
      static_cast<std::size_t>(std::numeric_limits<int>::max()))
    throw std::length_error("too many splines in one tile");
  std::vector<int> slots(tile.splines.size(), -1);
  std::size_t next = 0;
  for (std::size_t i = 0; i < tile.splines.size(); ++i) {
    if (removed_splines.contains(tile.splines[i].id))
      continue;
    if (i != next) {
      tile.splines[next] = std::move(tile.splines[i]);
      layout.spline_rules[next] = std::move(layout.spline_rules[i]);
    }
    slots[i] = static_cast<int>(next++);
  }
  tile.splines.resize(next);
  layout.spline_rules.resize(next);

  // Children are declared after their local parents in map files. A
  // deleted parent also suppresses attached signs, lamps and sub-parts.
  auto hidden = removed_objects;
  for (auto &placement : layout.placements) {
    if (hidden.contains(placement.object.id))
      continue;
    if (placement.type == Placement::Type::spline && placement.slot >= 0 &&
        static_cast<std::size_t>(placement.slot) < slots.size()) {
      placement.slot = slots[static_cast<std::size_t>(placement.slot)];
      if (placement.slot >= 0)
        continue;
    } else if (placement.type != Placement::Type::child ||
               !hidden.contains(placement.object.parent_id))
      continue;
    hidden.insert(placement.object.id);
  }
  std::erase_if(layout.placements, [&](const Placement &placement) {
    return hidden.contains(placement.object.id);
  });
}

} // namespace openbus::world::detail
