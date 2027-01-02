#include "interface.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace openbus::editor {
namespace {
// Forward the complete transcript to stdout and retain only a bounded
// window for the interactive list, plus the aggregate line at the end.
class Transcript final : public std::streambuf {
  std::string pending;
  std::size_t bytes{};
  void commit() {
    std::cout << pending << '\n';
    if (pending.starts_with("survey=") ||
        pending.starts_with("coverage tiles=")) {
      summary = std::move(pending);
    } else if (rows.size() < 8192 &&
               bytes + pending.size() <= 2u * 1024 * 1024) {
      bytes += pending.size();
      rows.push_back(std::move(pending));
    } else
      ++omitted;
    pending.clear();
  }

public:
  std::vector<std::string> rows;
  std::string summary;
  std::size_t omitted{};
  int_type overflow(int_type c) override {
    if (traits_type::eq_int_type(c, traits_type::eof()))
      return traits_type::not_eof(c);
    const auto ch = traits_type::to_char_type(c);
    if (ch == '\n')
      commit();
    else
      pending += ch;
    return c;
  }
};

std::string word(std::string_view value) {
  std::istringstream in{std::string(value)};
  std::string text;
  in >> std::quoted(text);
  return key(text);
}
} // namespace

bool Interface::reporting(std::string_view command) {
  const auto action = word(command);
  return action == "optimise" || action == "lanes" || action == "roads" ||
         action == "validate" || action == "links" || action == "tracks" ||
         action == "seams" || action == "dependencies" || action == "find" ||
         action == "lightmaps" || action == "atlas" || action == "coverage" ||
         action == "profile" || action == "geo";
}

void Interface::show_report(std::string_view command) {
  if (!reporting(command))
    throw std::runtime_error(
        "choose validate, tracks, links, seams, dependencies, find, lightmaps, "
        "atlas, coverage, profile or geo");
  cancel_drag();
  Transcript data;
  std::ostream out(&data);
  out.exceptions(std::ios::badbit);
  ctl.execute(command, out);
  action = std::string(command);
  records = std::move(data.rows);
  summary = std::move(data.summary);
  omitted = data.omitted;
  input.clear();
  dialog = Dialog::Report;
  filter();
  notify({});
}

void Interface::choose_record() {
  if (matches.empty()) {
    escape();
    return;
  }
  const auto &row = records.at(matches.at(choice));
  if (key(action) == "lanes") {
    world::LaneId k{work.index(ctl.tile)};
    std::istringstream input_row(row);
    std::string dir;
    char slash{};
    if (!(input_row >> k.object >> slash >> k.path >> dir) || slash != '/' ||
        (dir != "fwd" && dir != "rev")) {
      escape();
      return;
    }
    k.reverse = dir == "rev";
    const auto &network = work.motor_graph(ctl.tile);
    auto it = network.find(k);
    if (it == network.end())
      throw std::runtime_error("Lane no longer available");
    const auto end = it->second.points.back();
    const float width = work.map().tiles.at(k.tile).width;
    ctl.centre(ctl.tile,
               {std::clamp(end.x, 0.f, width), std::clamp(end.z, 0.f, width)});
    dialog = Dialog::None;
    open_lanes();
    graph = network;
    graph_tile = ctl.tile;
    graph_revision = work.geometry_revision();
    incoming = k;
    view.distance = std::min(65.f, view.distance);
    return;
  }
  if (row.starts_with("target world=")) {
    std::istringstream field(row.substr(13));
    TileId id;
    char comma{};
    if (!(field >> id.x >> comma >> id.z) || comma != ',')
      throw std::runtime_error("invalid world record");
    show_report("atlas " + std::to_string(id.x) + " " + std::to_string(id.z));
    return;
  }
  const auto pos = row.find("tile=");
  if (row.starts_with("kind=scenery ")) {
    const auto filename = row.find(" file=");
    if (filename != row.npos) {
      std::istringstream in(row.substr(filename + 6));
      std::string path;
      if (in >> std::quoted(path)) {
        dialog_open(Dialog::Assets);
        text(path);
        return;
      }
    }
  }
  if (pos == row.npos || row.starts_with("kind=") ||
      (row.starts_with("track ") && !row.starts_with("track tile="))) {
    escape();
    return;
  }
  std::istringstream in(row.substr(pos + 5));
  in.imbue(std::locale::classic());
  TileId id;
  char comma{};
  if (!(in >> id.x >> comma >> id.z) || comma != ',')
    throw std::runtime_error("No tile for this result");
  const auto i = work.index(id);
  const auto width = work.map().tiles.at(i).width;
  Centre focus{width * .5f, width * .5f};
  const bool mapped = row.starts_with("mapped tile=");
  bool placement = row.starts_with("object tile=");
  const auto spline = row.starts_with("spline tile=") ||
                      row.starts_with("track tile=") ||
                      row.starts_with("link tile=");
  Site site{id, 0, 0};
  if (placement || spline || mapped) {
    // Only parse the fixed numeric prefix emitted by the survey. Free
    // text such as labels and file paths never becomes a command.
    std::string prefix;
    auto field = [&](const char *expected, auto &value) {
      std::getline(in >> std::ws, prefix, '=');
      if (prefix != expected || !(in >> value))
        throw std::runtime_error("Invalid selection record");
    };
    field("id", site.id);
    if (placement)
      field("repetition", site.repetition);
    field("x", focus.x);
    field("z", focus.z);
    if (mapped) {
      std::string kind;
      field("kind", kind);
      field("slot", site.repetition);
      placement = kind == "object";
      ctl.projected = true;
    }
    focus.x = std::clamp(focus.x, 0.f, width);
    focus.z = std::clamp(focus.z, 0.f, width);
  } else if (row.starts_with("seam tile=")) {
    const auto neighbour = row.find(" neighbour="),
               vertex = row.find(" vertex="), grid = row.find(" grid=");
    if (grid != row.npos) {
      std::istringstream cell(row.substr(grid + 6));
      int col{}, r{};
      if ((cell >> col >> comma >> r) && comma == ',' && col >= 0 &&
          col <= 60 && r >= 0 && r <= 60)
        focus = {width * static_cast<float>(col) / 60,
                 width * static_cast<float>(r) / 60};
    } else if (neighbour != row.npos && vertex != row.npos) {
      TileId other;
      int col{};
      std::istringstream side(row.substr(neighbour + 11)),
          v(row.substr(vertex + 8));
      if ((side >> other.x >> comma >> other.z) && (v >> col) && col >= 0 &&
          col <= 60) {
        const auto along = width * static_cast<float>(col) / 60;
        focus = {other.x == id.x  ? along
                 : other.x > id.x ? width
                                  : 0.f,
                 other.z == id.z  ? along
                 : other.z > id.z ? width
                                  : 0.f};
      }
    }
  }
  ctl.centre(id, focus);
  pick_tool(Tool::Select);
  if (placement) {
    try {
      ctl.choose(site);
    } catch (const std::runtime_error &) {
      notify("Centred on linked or read-only scenery");
    }
  }
  dialog = Dialog::None;
  inspect();
}

} // namespace openbus::editor
