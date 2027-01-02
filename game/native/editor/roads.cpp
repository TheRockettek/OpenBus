#include "data.hpp"
#include "platform/platform.hpp"
#include "world/detail.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace openbus::editor::detail {
void Data::capture(const TerrainMap &map) {
  std::size_t total = 0;
  for (std::size_t i = 0; i < map.tiles.size(); ++i) {
    const auto &t = map.tiles[i];
    if (!t.available() || t.generated || map.find(t.x, t.z) != i)
      continue;
    const auto path = content.require(folder, platform::path(t.filename));
    if (!platform::within(folder, path))
      throw std::runtime_error("map layout outside source folder");
    auto text = std::make_shared<std::string>(read_text(path));
    world::Tile check;
    world::detail::read_layout(path, check, text.get());
    total += text->size();
    if (total > map_bytes)
      throw std::runtime_error("OBMap exceeds 512 MiB");
    sources.emplace(TileId{t.x, t.z}, std::move(text));
  }
  if (sources.empty())
    throw std::runtime_error("no source layouts to convert");
}

static std::string record(const Road &r, int version, const world::Spline *old,
                          const std::string &priority) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(9);
  auto path = platform::utf8(r.file);
  std::replace(path.begin(), path.end(), '/', '\\');
  out << (r.junction ? "[object]" : "[spline_h]") << '\n'
      << priority << '\n'
      << path << '\n'
      << r.id << '\n';
  if (r.junction) {
    out << r.start.x << '\n'
        << r.start.z << '\n'
        << r.start.y << '\n'
        << r.heading << '\n';
    if (version >= 12)
      out << "0\n0\n";
    out << "0\n";
  } else {
    out << r.previous << '\n'
        << r.next << '\n'
        << r.start.x << '\n'
        << r.start.y << '\n'
        << r.start.z << '\n'
        << r.heading << '\n'
        << r.length << '\n'
        << r.radius << '\n'
        << r.grade_in << '\n'
        << r.grade_out << '\n'
        << r.rise << '\n'
        << (old ? old->cant_start * 100 : 0) << '\n'
        << (old ? old->cant_end * 100 : 0) << '\n';
    if (version >= 14)
      out << (old ? old->skew_start : 0) << '\n'
          << (old ? old->skew_end : 0) << '\n';
    out << (old ? old->start_z : 0) << '\n'
        << (old && old->mirror ? "mirror" : "") << '\n';
  }
  return out.str();
}

// Replace only parsed segment spans. Attached objects, rules and unrecognised
// map sections keep their original order, including local spline ordinals.
void Data::compile_roads(const TerrainMap &map) {
  layouts = sources;

  std::map<TileId, std::map<std::uint32_t, Road>> edits;
  for (const auto &r : active.roads) {
    check_text(platform::utf8(r.file), 1024);
    if (!r.id || r.file.is_absolute() ||
        std::ranges::find(r.file, "..") != r.file.end() ||
        platform::utf8(r.file).find_first_of("\\:") != std::string::npos ||
        key(platform::utf8(r.file.extension())) !=
            (r.junction ? ".sco" : ".sli") ||
        !platform::within(
            content.require(r.junction ? "Sceneryobjects" : "Splines"),
            content.require(r.file)))
      throw std::runtime_error("invalid road reference");
    if (!(std::abs(r.start.x) <= 100000 && std::abs(r.start.z) <= 100000 &&
          std::abs(r.start.y) <= 10000 && std::abs(r.heading) <= 100000 &&
          std::abs(r.rise) <= 10000 && std::abs(r.grade_in) <= 1000 &&
          std::abs(r.grade_out) <= 1000 && std::abs(r.radius) <= 1000000 &&
          (r.junction ||
           (r.length >= .1f && r.length <= 10000 &&
            (r.radius == 0 || std::abs(r.length / r.radius) <= 12.567f)))))
      throw std::runtime_error(
          "invalid spline length, elevation, grade or curvature");
    auto &items = edits[r.tile];
    if (auto it = items.find(r.id); it != items.end()) {
      if (!r.replace || it->second.junction)
        throw std::runtime_error("duplicate road ID");
      auto replacement = r;
      replacement.replace = it->second.replace;
      it->second = replacement;
    } else
      items.emplace(r.id, r);
  }
  for (auto &[id, items] : edits) {
    const auto &t = map.tiles.at(index(map, id));
    const auto path = t.generated
                          ? folder / platform::path(t.filename)
                          : content.require(folder, platform::path(t.filename));
    std::string text = layouts.contains(id) ? *layouts.at(id)
                       : t.generated        ? "[version]\n14\n[terrain]\n"
                                            : read_text(path);
    world::Tile tile;
    std::vector<world::detail::SegmentRange> ranges;
    auto layout = world::detail::read_layout(path, tile, &text, &ranges);
    if (!layout.version)
      throw std::runtime_error("missing tile version");
    std::map<std::uint32_t, std::size_t> seen;
    for (const auto &s : tile.splines)
      ++seen[s.id];
    for (const auto &p : layout.placements)
      ++seen[p.object.id];
    std::vector<std::size_t> offsets{0};
    for (std::size_t j = 0; j < text.size(); ++j)
      if (text[j] == '\n')
        offsets.push_back(j + 1);
    offsets.push_back(text.size());
    for (std::size_t i = ranges.size(); i--;) {
      const auto &s = tile.splines[i];
      auto it = items.find(s.id);
      if (it == items.end())
        continue;
      if (!it->second.replace || seen[s.id] != 1)
        throw std::runtime_error("ambiguous or occupied spline ID");
      const auto &span = ranges[i];
      const auto begin = offsets.at(span.first);
      auto priority = text.substr(offsets.at(span.first + 1),
                                  offsets.at(span.first + 2) -
                                      offsets.at(span.first + 1) - 1);
      if (priority.ends_with('\r'))
        priority.pop_back();
      text.replace(begin, offsets.at(span.end) - begin,
                   record(it->second, span.version, &s, priority));
      items.erase(it);
    }
    for (const auto &[number, r] : items) {
      if (r.replace || seen.contains(number))
        throw std::runtime_error("missing spline or occupied road ID");
      if (r.junction) {
        auto d = world::detail::read_object(content, content.require(r.file));
        if (!d.surface || !d.fixed || d.editor_only || d.stop ||
            d.traffic_light || d.help_arrow || d.carpark_p || d.depot ||
            d.petrolstation || !std::ranges::any_of(d.paths, [](const auto &p) {
              return p.kind == 0;
            }))
          throw std::runtime_error("choose a surface SCO with road lanes");
      }
      text += "\n" + record(r, layout.version, nullptr, "0");
    }
    if (text.size() > 16u * 1024 * 1024)
      throw std::runtime_error("edited layout exceeds 16 MiB");
    layouts[id] = std::make_shared<const std::string>(std::move(text));
  }
}
} // namespace openbus::editor::detail
