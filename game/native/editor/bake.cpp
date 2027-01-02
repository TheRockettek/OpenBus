#include "app/options.hpp"
#include "platform/platform.hpp"
#include "workspace.hpp"
#include "world/detail.hpp"
#include <algorithm>
#include <bit>
#include <fstream>

namespace openbus::editor {
namespace {
void save_text(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary);
  out.exceptions(std::ios::failbit | std::ios::badbit);
  constexpr std::u16string_view table =
      u"\u20ac?"
      u"\u201a\u0192\u201e\u2026\u2020\u2021\u02c6\u2030\u0160\u2039\u0152?"
      u"\u017d??"
      u"\u2018\u2019\u201c\u201d\u2022\u2013\u2014\u02dc\u2122\u0161\u203a"
      u"\u0153?\u017e\u0178";
  for (char16_t c : from_utf8(text)) {
    if (c == '\r')
      continue;
    if (c == '\n')
      out.put('\r');
    if (c > 255 || (c >= 128 && c < 160)) {
      auto pos = table.find(c);
      if (pos == table.npos)
        throw std::runtime_error(
            "edited map text cannot be encoded as Windows-1252");
      c = static_cast<char16_t>(128 + pos);
    }
    out.put(static_cast<char>(c));
  }
  out.close();
}
void grid_file(const fs::path &path, const TerrainGrid &grid) {
  std::ofstream out(path, std::ios::binary);
  out.exceptions(std::ios::failbit | std::ios::badbit);
  auto word = [&](uint32_t n) {
    for (int i = 0; i < 4; ++i) {
      out.put(static_cast<char>(n & 255));
      n >>= 8;
    }
  };
  word(TerrainGrid::cells);
  for (auto v : grid.elevations)
    word(std::bit_cast<uint32_t>(v));
  out.close();
}
} // namespace
void Workspace::bake(const fs::path &destination) {
  if (destination.empty() || fs::exists(destination))
    throw std::runtime_error("choose a new export directory");
  app::verify_output(content_, destination);
  const auto dest = fs::weakly_canonical(fs::absolute(destination));
  auto stage = dest;
  stage += ".obmap-part";
  const auto &a = history().active;
  if (!a.lanes.empty())
    throw std::runtime_error("Custom lane rules require an OpenBus project. "
                             "Reset lane rules before OMSI export.");
  if (!a.paint.empty() || !a.ground.empty() || !a.detach.empty() ||
      !a.scenery.empty() || a.display || a.description || a.origin ||
      a.clear_origin)
    throw std::runtime_error("Bake supports roads, junctions, new tiles and "
                             "heights. Save other edits in an OBMap.");
  if (!fs::create_directory(stage))
    throw std::runtime_error("export staging directory already exists");
  try {
    const auto &source = history().folder;
    for (const auto &e : fs::recursive_directory_iterator(source)) {
      if (e.is_symlink() || !platform::within(source, fs::canonical(e.path())))
        throw std::runtime_error("linked map entries cannot be exported");
      auto path = stage / e.path().lexically_relative(source);
      if (e.is_directory())
        fs::create_directory(path);
      else if (e.is_regular_file())
        fs::copy_file(e.path(), path);
      else
        throw std::runtime_error("unsupported map entry");
    }
    auto cfg = stage / "global.cfg";
    auto global = read_text(cfg);
    auto original = global;
    uint32_t next = 0;
    for (auto &r : a.roads)
      if (!r.replace)
        next = std::max(next, r.id + 1);
    if (next) {
      auto pos = key(global).find("[nextidcode]");
      if (pos == std::string::npos)
        global += "\n[NextIDCode]\n" + std::to_string(next) + "\n";
      else {
        auto line = global.find('\n', pos);
        if (line == std::string::npos)
          throw std::runtime_error("invalid NextIDCode");
        ++line;
        auto len = global.find_first_of("\r\n", line) - line;
        if (std::stoul(global.substr(line, len)) < next)
          global.replace(line, len, std::to_string(next));
      }
    }
    std::set<TileId> heights;
    for (auto &[v, h] : a.terrain)
      heights.insert(v.tile);
    for (size_t i = 0; i < map().tiles.size(); ++i) {
      const auto &t = map().tiles[i];
      if (!t.available())
        continue;
      auto name = platform::path(t.filename);
      if (name.has_parent_path() || name.has_root_path() ||
          t.filename.find_first_of(":/\\\r\n") != std::string::npos ||
          key(platform::utf8(name.extension())) != ".map")
        throw std::runtime_error("expected a local tile filename");
      auto layout = stage / name;
      auto terrain = stage / platform::path(t.filename + ".terrain");
      if (t.generated) {
        if (fs::exists(layout) || fs::exists(terrain))
          throw std::runtime_error("new tile filename already in use");
        global += "\n[map]\n" + std::to_string(t.x) + "\n" +
                  std::to_string(t.z) + "\n" + t.filename + "\n";
      }
      if (auto text = map().layout(i); text || t.generated) {
        if (t.generated || read_text(layout) != *text)
          save_text(layout, text ? *text : "[version]\n14\n[terrain]\n");
        world::Tile check;
        world::detail::read_layout(layout, check);
      }
      if (t.generated || heights.contains(tile_id(i)))
        grid_file(terrain, map().grid(i));
    }
    if (original != global)
      save_text(cfg, global);
    auto check = TerrainMap::load(stage);
    if (check.tiles.size() != map().tiles.size())
      throw std::runtime_error("unexpected tile count in export");
    for (size_t i = 0; i < check.tiles.size(); ++i)
      if (map().tiles[i].generated || heights.contains(tile_id(i)))
        (void)check.grid(i);
    if (fs::exists(dest))
      throw std::runtime_error("export directory already exists");
    fs::rename(stage, dest);
  } catch (...) {
    std::error_code ec;
    fs::remove_all(stage, ec);
    throw;
  }
}
} // namespace openbus::editor
