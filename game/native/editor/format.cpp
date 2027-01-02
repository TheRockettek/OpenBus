#include "data.hpp"
#include "platform/platform.hpp"
#include "world/detail.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace openbus::editor::detail {
void check_text(std::string_view text, std::size_t limit) {
  if (text.size() > limit ||
      std::any_of(text.begin(), text.end(),
                  [](unsigned char c) { return c < 32 || c == 127; }))
    throw std::runtime_error(
        "invalid project text length or control character");
  (void)from_utf8(text);
}

std::string read_project(const Content &content, const fs::path &path) {
  const auto file = fs::canonical(path);
  const auto &root = content.root();
  if (platform::within(root, file))
    throw std::runtime_error("open a project outside the installed content");
  if (fs::is_symlink(path) || !fs::is_regular_file(file) ||
      fs::hard_link_count(file) != 1)
    throw std::runtime_error("open a regular, unlinked project file");
  const auto size = fs::file_size(file);
  if (!size || size > map_bytes)
    throw std::runtime_error("empty or oversized project");
  std::ifstream in(file, std::ios::binary);
  std::string bytes(static_cast<std::size_t>(size), '\0');
  if (!in.read(bytes.data(), static_cast<std::streamsize>(size)) ||
      in.peek() != EOF)
    throw std::runtime_error("unable to read project consistently");
  return bytes;
}

namespace {
void finish(std::istream &row) {
  if (!row)
    throw std::runtime_error("missing or invalid project argument");
  row >> std::ws;
  if (!row.eof())
    throw std::runtime_error("unexpected trailing project data");
}
std::string quoted(std::istream &row, std::size_t max) {
  std::string s;
  row >> std::ws;
  if (row.peek() != '"' || !(row >> std::quoted(s)))
    throw std::runtime_error("expected quoted text");
  check_text(s, max);
  return s;
}
void read_scenery(std::istream &row, Step &step, std::string_view command) {
  Site k;
  Scenery item;
  item.added = command != "set";
  item.prop = command == "prop";
  int hidden = 0, count = 0;
  std::int64_t id{};
  row >> k.tile.x >> k.tile.z >> id >> k.repetition >> item.source_x >>
      item.source_z >> item.x >> item.z >> item.lift >> item.yaw >> hidden;
  if (id < 1 || id > std::numeric_limits<std::uint32_t>::max() ||
      (hidden != 0 && hidden != 1))
    throw std::runtime_error("invalid scenery key or hidden flag");
  k.id = static_cast<std::uint32_t>(id);
  item.hidden = hidden != 0;
  item.file = platform::path(quoted(row, 1024));
  if (!(row >> count) || count < 0 || count > 64)
    throw std::runtime_error("invalid label count");
  for (int i = 0; i < count; ++i) {
    int slot{};
    row >> slot;
    if (!item.labels.emplace(slot, quoted(row, 512)).second)
      throw std::runtime_error("duplicate label slot");
  }
  if (!step.scenery.emplace(k, std::move(item)).second)
    throw std::runtime_error("duplicate object in edit");
}
} // namespace

std::shared_ptr<Data> parse(const Content &content, const std::string &bytes) {
  const bool ob = bytes.starts_with(obmagic);
  if (bytes.size() > (ob ? map_bytes : max_bytes) || !bytes.ends_with('\n'))
    throw std::runtime_error("oversized or incomplete edit journal");
  std::istringstream stream(bytes);
  std::string line;
  std::shared_ptr<Data> data;
  bool open = false, complete = false;
  std::size_t n = 0, edits = 0;
  try {
    while (std::getline(stream, line)) {
      ++n;
      if (line.ends_with('\r'))
        line.pop_back();
      if (complete || line.size() > 68000 ||
          line.find('\0') != std::string::npos)
        throw std::runtime_error("unexpected data in edit journal");
      if (n == 1) {
        if (line != (ob ? obmagic : magic))
          throw std::runtime_error("unrecognized editor format");
        continue;
      }
      std::istringstream row(line);
      row.imbue(std::locale::classic());
      std::string cmd;
      row >> cmd;
      if (n == 2 && cmd == "map") {
        auto name = quoted(row, 255);
        if (name.empty() || name == "." || name == ".." ||
            name.find_first_of("/\\:") != std::string::npos)
          throw std::runtime_error("expected an installed map directory name");
        data = std::make_shared<Data>(content,
                                      fs::path("maps") / platform::path(name));
        row >> data->cursor;
      } else if (!data)
        throw std::runtime_error("missing map header");
      else if (ob && cmd == "layout" && data->steps.empty() && !open) {
        TileId tile;
        std::size_t size{};
        if (!(row >> tile.x >> tile.z >> size) || size > 16u * 1024 * 1024 ||
            data->sources.size() >= 100000)
          throw std::runtime_error("invalid layout size or coordinates");
        auto text = std::make_shared<std::string>(size, '\0');
        if (!stream.read(text->data(), static_cast<std::streamsize>(size)) ||
            stream.get() != '\n' || !data->sources.emplace(tile, text).second)
          throw std::runtime_error("truncated or repeated layout");
        (void)from_utf8(*text);
      } else if (cmd == "begin" && !open) {
        if (data->steps.size() >= max_steps)
          throw std::runtime_error("too many steps");
        data->steps.emplace_back().title = quoted(row, 128);
        open = true;
      } else if (cmd == "end" && open)
        open = false;
      else if (cmd == "finish" && !open) {
        std::size_t total{}, operations{};
        row >> total >> operations;
        if (total != data->steps.size() || operations != edits)
          throw std::runtime_error("journal count mismatch");
        complete = true;
      } else if (!open)
        throw std::runtime_error("expected edit group or finish");
      else {
        if (++edits > max_edits)
          throw std::runtime_error("too many edits");
        auto &step = data->steps.back();
        if (cmd == "lane") {
          auto read_lane = [&] {
            world::LaneId id;
            if (!(row >> id.tile >> id.object >> id.path >> id.reverse))
              throw std::runtime_error("invalid directed lane");
            return id;
          };
          auto id = read_lane();
          auto [it, fresh] = step.lanes.try_emplace(id);
          auto &v = it->second;
          unsigned count = 0;
          if (!fresh || !(row >> v.speed >> v.priority >> v.closed >> count) ||
              count > 128)
            throw std::runtime_error("invalid lane settings");
          while (count--)
            v.exits.push_back(read_lane());
        } else if (cmd == "segment" || cmd == "reshape" || cmd == "junction") {
          auto &road = step.roads.emplace_back();
          road.replace = cmd == "reshape";
          road.junction = cmd == "junction";
          row >> road.tile.x >> road.tile.z >> road.id;
          road.file = platform::path(quoted(row, 1024));
          row >> road.start.x >> road.start.y >> road.start.z >> road.heading >>
              road.length >> road.radius >> road.rise >> road.grade_in >>
              road.grade_out >> road.previous >> road.next;
        } else if (cmd == "origin" || cmd == "clear-origin") {
          if (step.origin || step.clear_origin)
            throw std::runtime_error("duplicate map origin");
          if (cmd == "clear-origin")
            step.clear_origin = true;
          else {
            auto &geo = step.origin.emplace();
            row >> geo.latitude >> geo.longitude >> geo.elevation;
          }
        } else if (cmd == "title") {
          if (step.display)
            throw std::runtime_error("duplicate map title");
          step.display = quoted(row, 256);
        } else if (cmd == "description") {
          if (step.description)
            throw std::runtime_error("duplicate description");
          int count{};
          if (!(row >> count) || count < 0 || count > 128)
            throw std::runtime_error("invalid description line count");
          auto &lines = step.description.emplace();
          for (int i = 0; i < count; ++i)
            lines.push_back(quoted(row, 2048));
        } else if (cmd == "tile") {
          if (!step.tiles.empty())
            throw std::runtime_error("duplicate new tile");
          auto &fresh = step.tiles.emplace_back();
          row >> fresh.id.x >> fresh.id.z >> fresh.height;
        } else if (cmd == "layer" || cmd == "replace") {
          if (!step.ground.empty())
            throw std::runtime_error("duplicate layer change");
          auto &layer = step.ground.emplace_back();
          layer.added = cmd == "layer";
          row >> layer.index;
          if (!layer.added)
            layer.previous = platform::path(quoted(row, 1024));
          auto &v = layer.value;
          v.texture = platform::path(quoted(row, 1024));
          v.detail = platform::path(quoted(row, 1024));
          row >> v.scale >> v.detail_scale >> v.resolution;
        } else if (cmd == "detach") {
          LinkKey k;
          std::string side;
          std::int64_t id{}, expected{};
          if (!(row >> k.tile.x >> k.tile.z >> id >> side >> expected) ||
              (side != "previous" && side != "next") || id < 1 ||
              expected < 1 || id > std::numeric_limits<std::uint32_t>::max() ||
              expected > std::numeric_limits<std::uint32_t>::max())
            throw std::runtime_error("invalid spline detach fields");
          k.id = static_cast<std::uint32_t>(id);
          k.previous = side == "previous";
          if (!step.detach.emplace(k, static_cast<std::uint32_t>(expected))
                   .second)
            throw std::runtime_error("duplicate spline detach");
        } else if (cmd == "vertex") {
          VertexKey k;
          Height h;
          row >> k.tile.x >> k.tile.z >> k.x >> k.z >> h.source >> h.value;
          if (!step.terrain.emplace(k, h).second)
            throw std::runtime_error("duplicate vertex in edit");
        } else if (cmd == "paint") {
          auto &stroke = step.paint.emplace_back();
          row >> stroke.tile.x >> stroke.tile.z >> stroke.layer >>
              stroke.radius >> stroke.strength;
          stroke.texture = platform::path(quoted(row, 1024));
          int count{};
          if (!(row >> count) || count < 1 || count > 512)
            throw std::runtime_error("invalid paint sample count");
          stroke.points.resize(static_cast<std::size_t>(count));
          for (auto &p : stroke.points)
            row >> p.x >> p.z;
        } else if (cmd == "add" || cmd == "prop" || cmd == "set")
          read_scenery(row, step, cmd);
        else
          throw std::runtime_error("unknown journal record");
      }
      finish(row);
    }
    if (!complete || !data || (ob && data->sources.empty()))
      throw std::runtime_error("truncated project");
  } catch (const std::exception &error) {
    throw std::runtime_error("project line " + std::to_string(n) + ": " +
                             error.what());
  }
  const auto map = TerrainMap::load(data->folder);
  for (const auto &[id, text] : data->sources) {
    const auto &t = map.tiles.at(data->index(map, id));
    world::Tile check;
    world::detail::read_layout(data->folder / platform::path(t.filename), check,
                               text.get());
  }
  if (std::any_of(data->steps.begin() + static_cast<std::ptrdiff_t>(std::min(
                                            data->cursor, data->steps.size())),
                  data->steps.end(),
                  [](const auto &s) { return !s.roads.empty(); })) {
    auto all = *data;
    all.cursor = all.steps.size();
    all.compile(map);
  }
  data->compile(map);
  return data;
}

std::string serialize(const Data &data, bool include_layouts) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(std::numeric_limits<float>::max_digits10);
  const auto limit = data.sources.empty() ? max_bytes : map_bytes;
  out << (data.sources.empty() ? magic : obmagic) << "\nmap "
      << std::quoted(platform::utf8(data.folder.filename())) << ' '
      << data.cursor << '\n';
  if (include_layouts)
    for (const auto &[id, text] : data.sources) {
      out << "layout " << id.x << ' ' << id.z << ' ' << text->size() << '\n'
          << *text << '\n';
      if (out.tellp() > static_cast<std::streamoff>(limit))
        throw std::runtime_error("OBMap exceeds 512 MiB");
    }
  std::size_t edits = 0;
  for (const auto &step : data.steps) {
    out << "begin " << std::quoted(step.title) << '\n';
    edits += step.size();
    for (const auto &[id, v] : step.lanes) {
      auto key = [&](world::LaneId k) {
        out << ' ' << k.tile << ' ' << k.object << ' ' << k.path << ' '
            << k.reverse;
      };
      out << "lane";
      key(id);
      out << ' ' << v.speed << ' ' << v.priority << ' ' << v.closed << ' '
          << v.exits.size();
      for (auto target : v.exits)
        key(target);
      out << '\n';
    }
    for (const auto &s : step.roads)
      out << (s.junction  ? "junction "
              : s.replace ? "reshape "
                          : "segment ")
          << s.tile.x << ' ' << s.tile.z << ' ' << s.id << ' '
          << std::quoted(platform::utf8(s.file)) << ' ' << s.start.x << ' '
          << s.start.y << ' ' << s.start.z << ' ' << s.heading << ' '
          << s.length << ' ' << s.radius << ' ' << s.rise << ' ' << s.grade_in
          << ' ' << s.grade_out << ' ' << s.previous << ' ' << s.next << '\n';
    if (step.origin) {
      const auto &geo = *step.origin;
      out << std::setprecision(std::numeric_limits<double>::max_digits10)
          << "origin " << geo.latitude << ' ' << geo.longitude << ' '
          << geo.elevation << '\n'
          << std::setprecision(std::numeric_limits<float>::max_digits10);
    } else if (step.clear_origin)
      out << "clear-origin\n";
    if (step.display)
      out << "title " << std::quoted(*step.display) << '\n';
    if (step.description) {
      out << "description " << step.description->size();
      for (const auto &line : *step.description)
        out << ' ' << std::quoted(line);
      out << '\n';
    }
    for (const auto &t : step.tiles)
      out << "tile " << t.id.x << ' ' << t.id.z << ' ' << t.height << '\n';
    for (const auto &layer : step.ground) {
      out << (layer.added ? "layer " : "replace ") << layer.index << ' ';
      if (!layer.added)
        out << std::quoted(platform::utf8(layer.previous)) << ' ';
      const auto &v = layer.value;
      out << std::quoted(platform::utf8(v.texture)) << ' '
          << std::quoted(platform::utf8(v.detail)) << ' ' << v.scale << ' '
          << v.detail_scale << ' ' << v.resolution << '\n';
    }
    for (const auto &[k, v] : step.detach)
      out << "detach " << k.tile.x << ' ' << k.tile.z << ' ' << k.id
          << (k.previous ? " previous " : " next ") << v << '\n';
    for (const auto &[k, v] : step.terrain)
      out << "vertex " << k.tile.x << ' ' << k.tile.z << ' ' << k.x << ' '
          << k.z << ' ' << v.source << ' ' << v.value << '\n';
    for (const auto &stroke : step.paint) {
      out << "paint " << stroke.tile.x << ' ' << stroke.tile.z << ' '
          << stroke.layer << ' ' << stroke.radius << ' ' << stroke.strength
          << ' ' << std::quoted(platform::utf8(stroke.texture)) << ' '
          << stroke.points.size();
      for (auto p : stroke.points)
        out << ' ' << p.x << ' ' << p.z;
      out << '\n';
    }
    for (const auto &[k, v] : step.scenery) {
      out << (v.prop    ? "prop "
              : v.added ? "add "
                        : "set ")
          << k.tile.x << ' ' << k.tile.z << ' ' << k.id << ' ' << k.repetition
          << ' ' << v.source_x << ' ' << v.source_z << ' ' << v.x << ' ' << v.z
          << ' ' << v.lift << ' ' << v.yaw << ' ' << v.hidden << ' '
          << std::quoted(platform::utf8(v.file)) << ' ' << v.labels.size();
      for (const auto &[slot, text] : v.labels)
        out << ' ' << slot << ' ' << std::quoted(text);
      out << '\n';
    }
    out << "end\n";
    if (out.tellp() > static_cast<std::streamoff>(limit))
      throw std::runtime_error("edit journal too large");
  }
  out << "finish " << data.steps.size() << ' ' << edits << '\n';
  auto result = std::move(out).str();
  if (result.size() > limit)
    throw std::runtime_error("edit journal too large");
  return result;
}
} // namespace openbus::editor::detail
