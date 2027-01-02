#include "interface.hpp"
#include "platform/platform.hpp"
#include "render/theme.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <sstream>

namespace openbus::editor {
namespace {
constexpr auto bg = theme::well, panel = theme::surface, line = theme::line;
constexpr auto tile = theme::control, hover = theme::hover,
               text_color = theme::text;
constexpr auto muted = theme::muted, accent = theme::accent, ink = theme::ink,
               warn = theme::warning;
std::string num(float x, int places = 1) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(places) << x;
  return out.str();
}
std::string report_text(const std::string &row) {
  // Keep the complete transcript and filter matching in the command's
  // stable notation. Compact only the text displayed in this small pane.
  const auto field = [&](std::string token) {
    token += '=';
    const auto pos = row.find(token);
    if (pos == row.npos)
      return std::string{};
    const auto start = pos + token.size();
    if (start < row.size() && row[start] == '"') {
      std::istringstream input(row.substr(start));
      std::string result;
      input >> std::quoted(result);
      return result;
    }
    return row.substr(start, row.find(' ', start) - start);
  };
  const auto count = [&](std::string token, std::string noun) {
    const auto value = field(token);
    return value + " " + noun + (value == "1" ? "" : "s");
  };
  if (row.starts_with("survey=") || row.starts_with("coverage tiles=")) {
    auto text = count("tiles", "tile");
    const auto action = field("survey");
    if (action == "lightmaps")
      text += "   ·   " + count("lamps", "lamp") + "   ·   " + field("exact") +
              " / " + field("components") + " matching channels";
    if (action == "atlas")
      text += "   ·   " + count("sources", "source") + "   ·   " +
              count("entries", "record") + "   ·   " +
              count("warnings", "warning");
    if (action == "target")
      text = "World  " + field("world") + "   ·   " +
             count("entries", "record") + "   ·   " +
             count("samples", "sample") + "   ·   " + count("gaps", "gap");
    if (action == "optimise")
      return text + "   " + field("duplicates") + " duplicate copies   " +
             field("skipped") + " tiles skipped";
    if (action == "links")
      text += "   ·   " + count("splines", "spline") + "   ·   " +
              field("invalid") + " invalid   ·   " + field("protected") +
              " protected";
    if (action == "tracks")
      text += "   ·   " + count("tracks", "track") + "   ·   " +
              count("links", "link") + "   ·   " + field("invalid") +
              " invalid   ·   " + field("disconnected") + " disconnected";
    if (action == "seams")
      text += "   ·   " + count("samples", "sample") + " above 1 mm   ·   " +
              field("maximum") + " m maximum";
    if (action == "find")
      text += "   ·   " + count("matches", "result");
    if (action == "dependencies")
      text += "   ·   " + count("resources", "resource") + "   ·   " +
              field("missing") + " missing   ·   " + field("unreadable") +
              " unreadable";
    if (action == "validate")
      text += "   ·   " + count("objects", "object") + "   ·   " +
              count("splines", "spline") + "   ·   " +
              count("duplicates", "duplicate") + "   ·   " +
              count("seams", "seam");
    if (action.empty())
      text += "   ·   " + count("targets", "world tile");
    if (field("unavailable") != "0")
      text += "   ·   " + field("unavailable") + " unavailable";
    if (field("failed") != "0")
      text += "   ·   " + field("failed") + " failed";
    return text;
  }
  const auto place = "Tile  " + field("tile");
  if (row.starts_with("lightmap tile=")) {
    const auto state = field("lit") == "1" ? "illuminated" : "dark";
    const auto original = field("source");
    const auto delta = field("changed");
    return place + "     ·     " + count("lamps", "lamp") + "     ·     " +
           state + "     ·     " +
           (!original.empty() ? "source " + original
            : delta == "0"    ? "exact match"
                              : delta + " changed channels");
  }
  if (row.starts_with("coverage tile="))
    return place + "     ·     World  " + field("min_world") + "  to  " +
           field("max_world") + "     ·     Elevation  " + field("low") +
           " – " + field("high") + " m";
  if (row.starts_with("target world="))
    return "World  " + field("world") + "    ·    " +
           count("objects", "object") + "    ·    " +
           count("splines", "spline") + "    ·    " + count("paths", "path") +
           "    ·    " + count("stops", "stop") + "    ·    " +
           count("spawns", "spawn");
  if (row.starts_with("mapped tile=")) {
    if (field("kind") == "terrain")
      return place + "    ·    Ground source " + field("source");
    return field("kind") + "  #" + field("id") + " / " + field("slot") +
           "    ·    " + place + "    ·    East " + field("east") +
           "   North " + field("north") + "   Height " + field("elevation");
  }
  if (row.starts_with("link tile="))
    return place + "    ·    Spline #" + field("id") + "    ·    Missing " +
           field("field") + " spline #" + field("target");
  if (row.starts_with("track ")) {
    const auto source = field("source");
    if (field("issue") == "no_entries")
      return source + "    ·    No entries";
    return source + "    ·    Entry  " + field("entry") + "    ·    #" +
           field("id") + " / " + field("slot") + "    ·    " +
           (field("tile").empty() ? "Index  " + field("index") : place) +
           "    ·    " +
           (field("issue") == "invalid_path"
                ? "Missing path"
                : "Disconnected, gap " + field("gap") + " m");
  }
  if (row.starts_with("object tile=") && !field("keep").empty())
    return place + "    Hide #" + field("id") + "    Keep #" + field("keep") +
           "    " + platform::utf8(platform::path(field("file")).filename());
  if (row.starts_with("object tile=") || row.starts_with("spline tile="))
    return "#" + field("id") + "    " +
           platform::utf8(platform::path(field("file")).filename()) +
           "     ·     " + place + "     ·     X  " + field("x") + "    Z  " +
           field("z");
  if (row.starts_with("kind="))
    return field("kind") + "    × " + field("references") + "    ·    " +
           field("state") + "    ·    " + field("file");
  if (row.starts_with("unavailable tile="))
    return place + "    ·    Terrain unavailable";
  if (row.starts_with("seam tile="))
    return place + "    ·    Neighbour  " + field("neighbour") +
           "    ·    Vertex  " +
           (field("grid").empty() ? field("vertex") : field("grid")) +
           "    ·    " + field("metres") + " m apart" +
           (field("samples").empty() ? ""
                                     : "   ·   " + count("samples", "sample"));
  return row;
}
constexpr std::array<std::string_view, 8> tools{
    "Select", "Place", "Raise", "Lower", "Level", "Smooth", "Paint", "Erase"};
} // namespace

void Interface::chrome(render::Frame &f) {
  auto &ui = f.ui;
  const auto w = static_cast<float>(f.width), h = static_cast<float>(f.height);
  const bool narrow = w < 900, short_view = h < 580;
  auto button = [&](float x, float y, float width, float height,
                    const std::string &label, std::function<void()> action,
                    bool active = false, bool enabled = true) {
    const auto &b = buttons.emplace_back(
        Button{x, y, width, height, enabled ? std::move(action) : nullptr});
    ui.box(x, y, width, height,
           active                           ? accent
           : b.contains(pointer) && enabled ? hover
                                            : tile);
    ui.text(x + 10, y + (height - 16) * .5f, 15, label,
            active    ? ink
            : enabled ? text_color
                      : theme::disabled,
            width - 18);
  };
  const auto depth = work.history().cursor;
  const auto count = work.history().steps.size();
  // Header. The mint lines are an original topographic mark.
  buttons.push_back({0, 0, w, 55, {}});
  ui.box(0, 0, w, 55, bg);
  ui.box(0, 54, w, 1, line);
  for (int j = 0; j < 3; ++j) {
    float y = 17 + static_cast<float>(j) * 6;
    ui.line(18, y + 5, 26, y, accent, 2.5f);
    ui.line(26, y, 35, y + 4, accent, 2.5f);
    ui.line(35, y + 4, 43, y - 1, accent, 2.5f);
  }
  ui.text(57, 15, 20, "Map editor", text_color, 118);
  ui.box(181, 14, 1, 26, line);
  const auto map_name = work.map().friendly_name.empty()
                            ? platform::utf8(work.history().folder.filename())
                            : work.map().friendly_name;
  button(195, 11, std::max(150.f, narrow ? w - 475 : w - 682), 33,
         "Map   ·   " + map_name + (work.dirty() ? "  *" : ""),
         [this] { dialog_open(Dialog::Map); });
  if (!narrow) {
    const auto project = options.save_path.empty()
                             ? std::string("New project")
                             : platform::utf8(options.save_path.filename());
    ui.text(w - 477, 19, 14, project, muted, 157);
  }
  const auto left = w - (narrow ? 267.f : 299.f);
  const float a = narrow ? 53.f : 65.f;
  button(
      left, 11, a, 33, "Undo", [this] { execute("undo"); }, false, depth > 0);
  button(
      left + a + 6, 11, a, 33, "Redo", [this] { execute("redo"); }, false,
      depth < count);
  button(
      left + 2 * a + 14, 11, narrow ? 68.f : 78.f, 33, "Save",
      [this] { save(); }, true);
  button(w - 51, 11, 34, 33, "?", [this] { dialog_open(Dialog::Help); });
  // Tool palette and current tool controls.
  const auto top = short_view ? 62.f : 73.f;
  const auto step = short_view ? 32.f : 39.f;
  const auto body = top + 37 + step * 4;
  const auto x = 26.f;
  if (lane_mode)
    lane_panel(f);
  else {
    buttons.push_back({14, top, 232, body - top + 42, {}});
    ui.box(14, top, 232, body - top + 42, panel);
    ui.text(x, top + 10, 13, "TOOLS", muted);
    button(
        145, top + 3, 89, 25, "Roads",
        [this] {
          pick_tool(Tool::Select);
          ctl.selected.reset();
          roads = true;
        },
        roads);
    for (std::size_t i = 0; i < tools.size(); ++i) {
      const auto role = static_cast<Tool>(i);
      const auto bx = x + 107 * static_cast<float>(i % 2);
      const auto by = top + 32 + step * static_cast<float>(i / 2);
      button(
          bx, by, 101, step - 6, std::string(tools[i]),
          [this, role] { pick_tool(role); }, !roads && tool == role);
      ui.text(bx + 81, by + (step - 20) * .5f, 12, std::to_string(i + 1),
              !roads && tool == role ? ink : muted, 13);
    }
    button(
        x, body, 65, 31, "Grid", [this] { view.grid = !view.grid; }, view.grid);
    button(
        x + 71, body, 65, 31, "Top", [this] { this->top(); }, view.pitch > 89);
    button(
        x + 142, body, 66, 31, "Night",
        [this] { execute(ctl.night ? "preview day" : "preview night"); },
        ctl.night);
    const auto frame_y = body + 51;
    const auto frame_h = std::min(h - (short_view ? 42 : 94) - frame_y, 208.f);
    if (frame_h > 84 || (roads && frame_h >= 78)) {
      buttons.push_back({14, frame_y, 232, frame_h, {}});
      ui.box(14, frame_y, 232, frame_h, panel);
      auto heading = [&](std::string title) {
        ui.text(x, frame_y + 11, 13, std::move(title), muted, 198);
      };
      auto adjust = [&](float y, std::string value,
                        std::function<void(int)> apply) {
        ui.text(x, y + 5, 15, std::move(value), text_color, 124);
        button(x + 134, y, 34, 28, "−", [apply] { apply(-1); });
        button(x + 174, y, 34, 28, "+", [apply] { apply(1); });
      };
      if (roads) {
        const auto row = frame_y + 5;
        const auto gap = std::min(34.f, (frame_h - 8) / 4);
        auto mode = [this](bool sco, bool automatic, bool grips) {
          cancel_drag();
          junction = sco;
          generate = automatic;
          handles = grips;
        };
        button(
            x, row, 99, gap - 2, "Spline",
            [mode] { mode(false, false, false); },
            !junction && !generate && !handles);
        button(
            x + 107, row, 101, gap - 2, "Junction",
            [mode] { mode(true, false, false); }, junction);
        button(
            x, row + gap, 99, gap - 2, "Handles",
            [mode] { mode(false, false, true); }, handles);
        button(
            x + 107, row + gap, 101, gap - 2, "Generate",
            [mode] { mode(false, true, false); }, generate);
        button(x, row + 2 * gap, 99, gap - 2, "Lanes",
               [this] { open_lanes(); });
        button(x + 107, row + 2 * gap, 101, gap - 2, "Bake map",
               [this] { dialog_open(Dialog::Bake); });
        button(x, row + 3 * gap, 208, gap - 2, "Optimise map",
               [this] { show_report("optimise map"); });
        if (frame_h >= 166)
          ui.text(x, frame_y + 145, 14,
                  handles    ? "Drag ends or centre"
                  : generate ? "Click the junction centre"
                             : "Click to place",
                  text_color, 205);
        if (frame_h >= 188)
          ui.text(x, frame_y + 166, 13,
                  handles ? "Wheel changes end height"
                          : "Shift-click to edit a spline",
                  muted, 205);
      } else if (tool == Tool::Select && selection) {
        const auto &s = *selection;
        heading("OBJECT   " + std::to_string(inspected->id) +
                (s.hidden ? "   ·   HIDDEN" : ""));
        ui.text(x, frame_y + 32, 17, platform::utf8(s.file.stem()), text_color,
                203);
        ui.text(x, frame_y + 55, 14, "X  " + num(s.x) + "    Z  " + num(s.z),
                muted, 202);
        if (frame_h >= 182) {
          adjust(frame_y + 78, "Yaw   " + num(s.yaw, 0) + "°",
                 [this](int d) { turn(static_cast<float>(d) * 15); });
          adjust(frame_y + 111, "Lift   " + num(s.lift, 2) + " m",
                 [this](int d) { elevate(static_cast<float>(d) * .25f); });
        }
        if (frame_h >= 110) {
          const auto y = frame_y + frame_h - 39;
          button(x, y, 63, 29, "Copy", [this] { copy(); });
          button(x + 69, y, 64, 29, "Label",
                 [this] { dialog_open(Dialog::Text); });
          button(x + 139, y, 69, 29, s.hidden ? "Show" : "Hide",
                 [this] { execute(selection->hidden ? "show" : "hide"); });
        }
      } else if (tool == Tool::Select) {
        heading("SELECTION");
        ui.text(x, frame_y + 33, 16, "Select on the active tile", text_color,
                204);
        if (frame_h >= 126)
          ui.text(x, frame_y + 60, 14, "Ctrl + click   Switch or create", muted,
                  202);
        if (frame_h >= 148)
          ui.text(x, frame_y + 82, 14, "Q / E   Rotate", muted);
        if (frame_h >= 169)
          ui.text(x, frame_y + 103, 14, "Page up / down   Lift", muted, 202);
        if (frame_h >= 190)
          ui.text(x, frame_y + 124, 14, "F   Centre selection", muted);
        if (frame_h >= 97)
          button(x, frame_y + frame_h - 42, 208, 31, "Browse scenery    B",
                 [this] { dialog_open(Dialog::Assets); });
      } else if (tool == Tool::Place) {
        heading("PLACEMENT");
        ui.text(x, frame_y + 32, 16,
                ctl.palette.empty() ? "No model chosen"
                                    : platform::utf8(ctl.palette.stem()),
                text_color, 202);
        if (frame_h >= 170) {
          adjust(frame_y + 61, "Yaw   " + num(yaw, 0) + "°",
                 [this](int d) { turn(static_cast<float>(d) * 15); });
          adjust(frame_y + 94, "Lift   " + num(lift, 2) + " m",
                 [this](int d) { elevate(static_cast<float>(d) * .25f); });
        }
        if (frame_h >= 97)
          button(x, frame_y + frame_h - 42, 208, 31, "Browse scenery    B",
                 [this] { dialog_open(Dialog::Assets); });
      } else if (tool >= Tool::Paint) {
        heading(tool == Tool::Paint ? "GROUND PAINT" : "ERASE GROUND PAINT");
        adjust(frame_y + 31, "Radius   " + num(radius, 0) + " m",
               [this](int d) { adjust_radius(d); });
        adjust(frame_y + 64, "Opacity   " + num(opacity * 100, 0) + "%",
               [this](int d) { adjust_strength(d); });
        if (tool == Tool::Paint && frame_h > 144) {
          adjust(frame_y + 99, "Layer   " + std::to_string(layer),
                 [this](int d) { choose_layer(d); });
          const auto &layers = work.history().layers;
          if (static_cast<std::size_t>(layer) < layers.size() &&
              frame_h > 188) {
            const auto &path = layers[static_cast<std::size_t>(layer)].texture;
            if (!path.empty()) {
              ui.picture(x, frame_y + 139, 50, 50, path);
              ui.text(x + 61, frame_y + 143, 15,
                      platform::utf8(path.filename()), text_color, 143);
              ui.text(x + 61, frame_y + 168, 13, "Q / E   Cycle", muted, 143);
            } else
              ui.text(x, frame_y + 140, 14, "Layer unavailable", warn, 204);
          }
        } else if (tool == Tool::Erase && frame_h >= 155) {
          ui.text(x, frame_y + 108, 14, "Reveal the original ground", muted,
                  205);
          ui.text(x, frame_y + 129, 14, "beneath the painted layers.", muted,
                  205);
        }
      } else {
        heading("TERRAIN BRUSH");
        adjust(frame_y + 31, "Radius   " + num(radius, 0) + " m",
               [this](int d) { adjust_radius(d); });
        adjust(frame_y + 64,
               tool == Tool::Level ? "Level   " + num(level, 2) + " m"
               : tool == Tool::Smooth
                   ? "Strength   " + num(smoothing * 100, 0) + "%"
                   : "Step   " + num(strength, 1) + " m",
               [this](int d) { adjust_strength(d); });
        if (frame_h >= 188) {
          ui.box(x, frame_y + 107, 208, 1, line);
          ui.text(x, frame_y + 120, 14, "Drag to shape the ground.", muted,
                  205);
          ui.text(x, frame_y + 141, 14, "Shift + wheel   Radius", muted, 205);
          ui.text(x, frame_y + 162, 14, "Shift + click   Sample level", muted,
                  205);
        }
      }
    }
  }
  if (!short_view) {
    const auto y = h - 83;
    buttons.push_back({14, y, 232, 40, {}});
    ui.box(14, y, 232, 40, panel);
    ui.text(x, y + 12, 13,
            "TILE  " + std::to_string(ctl.tile.x) + " , " +
                std::to_string(ctl.tile.z),
            muted, 82);
    button(110, y + 6, 29, 28, "←", [this] { view.neighbour(-1, 0); });
    button(143, y + 6, 29, 28, "↑", [this] { view.neighbour(0, 1); });
    button(176, y + 6, 29, 28, "↓", [this] { view.neighbour(0, -1); });
    button(209, y + 6, 29, 28, "→", [this] { view.neighbour(1, 0); });
  }
  const auto cx = w - 58, cy = 116.f;
  ui.box(cx - 39, cy - 39, 78, 78, panel, 39);
  const float heading = view.heading * std::numbers::pi_v<float> / 180;
  const auto sx = std::sin(heading), sz = std::cos(heading);
  ui.line(cx, cy, cx - 21 * sx, cy - 21 * sz, accent, 3);
  ui.line(cx, cy, cx + 21 * sx, cy + 21 * sz, muted, 2);
  ui.box(cx - 3, cy - 3, 6, 6, accent, 3);
  ui.text(cx - 5 - 29 * sx, cy - 7 - 29 * sz, 13, "N", accent);
  buttons.push_back({cx - 39, cy - 39, 78, 78, [this] { view.heading = 0; }});
  button(w - 145, 168, 128, 31, "New tile    N",
         [this] { dialog_open(Dialog::Tile); });
  const float audit_y = tool == Tool::Paint ? 279.f : 205.f;
  button(w - 145, audit_y, 128, 31, "Survey    V",
         [this] { dialog_open(Dialog::Report); });
  if (h > audit_y + 122)
    button(w - 145, audit_y + 37, 128, 31, "Find    Ctrl F",
           [this] { dialog_open(Dialog::Search); });
  if (tool == Tool::Paint) {
    button(
        w - 145, 205, 128, 31, "Edit layer    H",
        [this] { dialog_open(Dialog::Layer); }, false,
        !work.history().layers.empty());
    button(w - 145, 242, 128, 31, "Add layer  +",
           [this] { dialog_open(Dialog::NewLayer); });
  }
  if (dialog == Dialog::None && !message.empty()) {
    const auto width = std::min(
        w - 278, std::max(144.f, static_cast<float>(message.size()) * 8 + 32));
    ui.box(w - width - 16, h - 80, width, 34, panel);
    ui.text(w - width - 3, h - 72, 14, message, failure ? warn : accent,
            width - 24);
  }
  buttons.push_back({0, h - 34, w, 34, {}});
  ui.box(0, h - 34, w, 34, bg);
  const auto pos = hit ? "X  " + num(hit->x) + "     Z  " + num(hit->z) +
                             "     Y  " + num(hit->y)
                       : "Tile  " + std::to_string(ctl.tile.x) + " , " +
                             std::to_string(ctl.tile.z) + "     ·     " +
                             num(view.distance, 0) + " m";
  ui.text(18, h - 26, 14, pos, accent, 225);
  if (!narrow && hit && work.projection()) {
    try {
      const auto coordinates = work.projection().value();
      const auto p = coordinates.location(coordinates.project(
          {ctl.tile.x, ctl.tile.z, hit->x, hit->z, hit->y}));
      ui.text(264, h - 26, 14,
              "Latitude   " + num(static_cast<float>(p.latitude), 6) +
                  "      Longitude   " +
                  num(static_cast<float>(p.longitude), 6) +
                  "      Elevation   " +
                  num(static_cast<float>(p.elevation), 2) + " m",
              muted, w - 461);
    } catch (const std::exception &) {
      ui.text(264, h - 26, 14, "Outside the signed world grid", warn, w - 460);
    }
  } else if (narrow)
    ui.text(260, h - 26, 13, "WASD   Pan     Right drag   Orbit", muted,
            w - 410);
  else
    ui.text(264, h - 26, 14,
            "WASD   Pan      Right drag   Orbit      Wheel   Zoom      Ctrl + "
            "click   Switch or create tile",
            muted, w - 470);
  button(w - 137, h - 30, 121, 26, "Command  /",
         [this] { dialog_open(Dialog::Command); });
}

void Interface::scrollbar(render::Frame &f, Scroll &list, float x, float y,
                          float width, float row, std::size_t page,
                          std::size_t count) {
  list.x = x;
  list.y = y;
  list.width = width;
  list.height = row * static_cast<float>(page);
  list.limit = count > page ? count - page : 0;
  list.first = std::min(list.first, list.limit);
  if (!list.limit)
    return;
  list.thumb = std::max(20.f, list.height * static_cast<float>(page) /
                                  static_cast<float>(count));
  const auto top = y + (list.height - list.thumb) *
                           static_cast<float>(list.first) /
                           static_cast<float>(list.limit);
  auto &track = buttons.emplace_back(
      Button{x + width - 17, y, 17, list.height, [this, &list, top] {
               scrolling = &list;
               reveal_choice = false;
               grab = pointer.y >= top && pointer.y < top + list.thumb
                          ? pointer.y - top
                          : list.thumb * .5f;
               list.jump(pointer.y, grab);
             }});
  f.ui.box(track.x + 4, y, 9, list.height, bg, 4);
  f.ui.box(track.x + 4, top, 9, list.thumb,
           scrolling == &list || track.contains(pointer) ? accent : muted, 4);
}

render::Frame &Interface::gallery(int width, int height) {
  const float w = static_cast<float>(width), h = static_cast<float>(height);
  if (pending && usage->ready)
    filter();
  const bool split = w >= 1024;
  const float left = options.ui ? (split ? std::clamp(w * .51f, 540.f, 840.f)
                                         : std::clamp(w * .42f, 280.f, 420.f))
                                : 0.f;
  const auto path = matches.empty() ? fs::path{} : files.at(matches.at(choice));
  auto &f = preview.frame(work, path, ctl.night, width, height, left);
  if (!options.ui)
    return f;
  auto &ui = f.ui;
  buttons.clear();
  const auto button = [&](float x, float y, float bw, const std::string &text,
                          std::function<void()> action, bool main = false) {
    auto &b = buttons.emplace_back(Button{x, y, bw, 33, std::move(action)});
    ui.box(x, y, bw, 33,
           main                           ? accent
           : b.contains(pointer) && b.run ? hover
                                          : tile);
    ui.text(x + 11, y + 7, 15, text,
            !b.run ? muted
            : main ? ink
                   : text_color,
            bw - 18);
  };
  ui.box(0, 0, left, h, panel);
  ui.box(left - 1, 0, 1, h, line);
  ui.text(14, 10, 18, "Scenery library", text_color, left - 28);
  ui.box(12, 40, left - 24, 32, bg, 4);
  ui.text(22, 47, 15, input.empty() ? "Search a name or folder" : input + "|",
          input.empty() ? muted : text_color, left - 62);
  if (!input.empty())
    button(left - 46, 40, 34, "x", [this] { backspace(true); });
  const auto tab = (left - 32) / 3;
  button(
      12, 80, tab, "Library", [this] { select_scope(Scope::Library); },
      scope == Scope::Library);
  button(
      16 + tab, 80, tab, left < 350 ? "Map" : "Used on map",
      [this] { select_scope(Scope::Map); }, scope == Scope::Map);
  button(
      20 + tab * 2, 80, tab, left < 350 ? "Tile" : "Used on tile",
      [this] { select_scope(Scope::Tile); }, scope == Scope::Tile);
  const auto navigate = [this](std::string path) {
    folder = std::move(path);
    filter();
  };
  button(12, 120, 60, "Root", [navigate] { navigate({}); });
  button(76, 120, 46, "Up", [this, navigate] {
    if (folder.empty())
      return;
    auto parent = platform::path(folder).parent_path().parent_path();
    navigate(parent.has_parent_path() ? platform::utf8(parent) + "/" : "");
  });
  const auto location =
      folder.empty()
          ? "Sceneryobjects"
          : folder.substr(0, folder.size() - 1).substr(folder.find('/') + 1);
  ui.text(132, 128, 14, location, accent, left - 145);
  const auto folder_width = split ? left * .39f : left;
  const auto folder_rows =
      static_cast<std::size_t>(std::max(1.f, (h - 215) / 28));
  const auto shown =
      split
          ? folder_rows
          : std::min({folder_rows, folders.size(),
                      static_cast<std::size_t>(std::max(2.f, (h - 230) / 85))});
  if (split || shown) {
    ui.text(15, 161, 12, "FOLDERS", muted);
    scrollbar(f, folder_scroll, 10, 182, folder_width - 18, 28, shown,
              folders.size());
    for (std::size_t i = 0;
         i < shown && i + folder_scroll.first < folders.size(); ++i) {
      const auto &[child, count] = folders[i + folder_scroll.first];
      const float y = 182 + 28 * static_cast<float>(i);
      const auto &b =
          buttons.emplace_back(Button{10, y, folder_width - 36, 27,
                                      [navigate, child] { navigate(child); }});
      if (b.contains(pointer))
        ui.box(b.x, b.y, b.w, b.h, hover, 4);
      ui.text(16, y + 4, 15, ">", accent);
      ui.text(34, y + 4, 14,
              platform::utf8(platform::path(child).parent_path().filename()),
              text_color, folder_width - 114);
      ui.text(folder_width - 78, y + 5, 12, std::to_string(count), muted, 48,
              render::Overlay::Align::Right);
    }
    if (folders.empty() && !pending)
      ui.text(16, 186, 13, "No subfolders", muted, folder_width - 24);
  }
  const float mx = split ? folder_width + 5 : 10;
  const float my = split || !shown ? 182 : 208 + 28 * static_cast<float>(shown);
  if (split)
    ui.box(folder_width, 160, 1, h - 194, line);
  ui.text(mx + 5, my - 21, 12, "MODELS   " + std::to_string(matches.size()),
          muted);
  const auto rows = static_cast<std::size_t>(std::max(1.f, (h - my - 32) / 44));
  if (reveal_choice) {
    if (choice < model_scroll.first)
      model_scroll.first = choice;
    if (choice >= model_scroll.first + rows)
      model_scroll.first = choice - rows + 1;
    reveal_choice = false;
  }
  scrollbar(f, model_scroll, mx, my, left - mx - 8, 44, rows, matches.size());
  for (std::size_t i = 0; i < rows && i + model_scroll.first < matches.size();
       ++i) {
    const auto n = i + model_scroll.first, index = matches[n];
    const auto &file = files[index];
    const float by = my + 44 * static_cast<float>(i);
    const auto &b =
        buttons.emplace_back(Button{mx, by, left - mx - 26, 42, [this, n] {
                                      choice = n;
                                      notify({});
                                    }});
    if (n == choice || b.contains(pointer))
      ui.box(b.x, b.y, b.w, b.h, n == choice ? hover : tile, 4);
    if (n == choice)
      ui.box(mx, by + 4, 3, 34, accent);
    const auto &counts = scope == Scope::Map ? usage->counts : tile_counts;
    const auto found = counts.find(names[index]);
    const bool used = found != counts.end();
    ui.text(mx + 10, by + 3, 15, platform::utf8(file.filename()),
            n == choice ? accent : text_color, b.w - (used ? 84 : 16));
    if (used)
      ui.text(mx + b.w - 76, by + 5, 12,
              (scope == Scope::Map ? "Map " : "Tile ") +
                  std::to_string(found->second),
              accent, 68, render::Overlay::Align::Right);
    const auto parent = platform::utf8(file.parent_path());
    ui.text(mx + 10, by + 23, 12, parent.substr(parent.find('/') + 1), muted,
            b.w - 16);
  }
  if (matches.empty())
    ui.text(mx + 6, my + 9, 14,
            pending ? "Scanning the map..." : "No matching scenery", muted,
            left - mx - 14);
  std::string status = "Includes subfolders";
  if (pending)
    status = "Scanning tiles   " + std::to_string(usage->done.load()) + " / " +
             std::to_string(usage->total);
  else if (scope == Scope::Map && usage->skipped)
    status = std::to_string(usage->skipped) + " tiles skipped";
  else if (scope == Scope::Tile)
    status = "Active tile   " + std::to_string(ctl.tile.x) + ", " +
             std::to_string(ctl.tile.z);
  ui.text(15, h - 25, 13, status, muted, left - 24);
  ui.box(left, 0, w - left, 80, bg);
  ui.text(left + 18, 13, 19, preview.title, text_color, w - left - 90);
  ui.text(left + 18, 42, 14,
          pending ? "Reading project placements"
                  : preview.kind + (preview.allowed ? "" : "   ·   View only"),
          preview.allowed ? accent : warn, w - left - 90);
  button(w - 52, 17, 35, "×", [this] { escape(); });
  ui.box(left, h - 112, w - left, 112, bg);
  ui.text(left + 17, h - 101, 14, preview.dimensions, text_color,
          w - left - 35);
  ui.text(left + 17, h - 79, 13,
          failure   ? message
          : pending ? ""
                    : preview.description,
          failure || !preview.allowed ? warn : muted, w - left - 35);
  // Draw the turn controls directly so the buttons work with basic UI fonts.
  for (const float direction : {-1.f, 1.f}) {
    const float cx = left + 55 + direction * 21.5f, cy = h - 32;
    button(cx - 18.5f, h - 49, 37, "",
           [this, direction] { orbit(30 * direction, 0); });
    ui.line(cx - 6 * direction, cy + 5, cx - 6 * direction, cy, text_color, 2);
    ui.line(cx - 6 * direction, cy, cx + 4 * direction, cy, text_color, 2);
    ui.triangle({cx + 8 * direction, 0, cy}, {cx + 1 * direction, 0, cy - 5},
                {cx + 1 * direction, 0, cy + 5}, text_color);
  }
  button(left + 101, h - 49, 68, ctl.night ? "Day" : "Night",
         [this] { ctl.night = !ctl.night; });
  if (w - left >= 510)
    ui.text(left + 185, h - 42, 13,
            "Right drag to orbit   /   Shift + wheel to zoom", muted,
            w - left - 339);
  if (preview.allowed)
    button(
        w - 147, h - 49, 129, preview.prop ? "Use as prop" : "Use model",
        [this] { accept(); }, true);
  else
    button(w - 147, h - 49, 129, "Use model", {});
  return f;
}

void Interface::report_panel(render::Frame &f) {
  auto &ui = f.ui;
  const float w = static_cast<float>(f.width), h = static_cast<float>(f.height);
  const float width = std::min(w - 34, 1120.f),
              height = std::min(h - 34, 730.f);
  const float x = (w - width) * .5f, y = (h - height) * .5f;
  auto button = [&](float bx, float by, float bw, const std::string &label,
                    std::function<void()> run, bool active = false) {
    auto &b = buttons.emplace_back(Button{bx, by, bw, 31, std::move(run)});
    ui.box(bx, by, bw, 31,
           active                ? accent
           : b.contains(pointer) ? hover
                                 : tile);
    ui.text(bx + 10, by + 6, 15, label, active ? ink : text_color, bw - 17);
  };
  ui.box(0, 0, w, h, theme::veil);
  ui.box(x, y, width, height, panel);
  ui.text(x + 20, y + 15, 20, "Map survey", text_color);
  ui.text(x + 169, y + 19, 14, action, muted, width - 237);
  button(x + width - 50, y + 12, 33, "×", [this] { escape(); });
  const bool compact = width < 740;
  float cursor = x + 16;
  const auto tab = [&](float span, const std::string &label,
                       std::function<void()> run, bool active = false) {
    if (!compact)
      span += 8;
    button(cursor, y + 56, span, label, std::move(run), active);
    cursor += span + 4;
  };
  tab(
      63, "Check", [this] { show_report("validate map"); },
      action.starts_with("validate"));
  tab(
      53, "Files", [this] { show_report("dependencies map"); },
      action.starts_with("dependencies"));
  tab(
      compact ? 58 : 81, compact ? "Light" : "Lighting",
      [this] { show_report("lightmaps map"); },
      action.starts_with("lightmaps"));
  tab(
      compact ? 51 : 70, compact ? "Find" : "Search",
      [this] { dialog_open(Dialog::Search); }, action.starts_with("find"));
  tab(
      compact ? 62 : 91, compact ? "World" : "Coverage",
      [this] {
        if (work.projection())
          show_report("coverage map");
        else
          dialog_open(Dialog::Origin);
      },
      action.starts_with("coverage") || action.starts_with("atlas"));
  if (!work.map().world_coordinates)
    tab(64, "Origin", [this] { dialog_open(Dialog::Origin); });
  tab(
      66, "Seams", [this] { show_report("seams map"); },
      action.starts_with("seams"));
  tab(
      65, "Tracks", [this] { show_report("tracks map"); },
      action.starts_with("tracks"));
  tab(
      55, "Links", [this] { show_report("links map"); },
      action.starts_with("links"));
  ui.box(x + 19, y + 99, width - 38, 35, bg);
  ui.text(x + 30, y + 107, 15,
          input.empty() ? "Filter the results" : input + "|",
          input.empty() ? muted : text_color, width - 235);
  ui.text(x + width - 196, y + 108, 13,
          std::to_string(matches.size()) + " / " +
              std::to_string(records.size()) +
              (omitted ? "   + " + std::to_string(omitted) + " in log" : ""),
          accent, 168);
  const auto rows =
      static_cast<std::size_t>(std::max(1.f, (height - 232) / 29));
  const auto first = choice < rows ? 0 : choice - rows + 1;
  for (std::size_t i = 0; i < rows && i + first < matches.size(); ++i) {
    const auto n = i + first;
    const auto &result = records.at(matches[n]);
    const float by = y + 145 + 29 * static_cast<float>(i);
    auto &b =
        buttons.emplace_back(Button{x + 18, by, width - 36, 27, [this, n] {
                                      if (choice == n)
                                        choose_record();
                                      else {
                                        choice = n;
                                        notify({});
                                      }
                                    }});
    const bool issue =
        result.starts_with("track ") || result.starts_with("link ") ||
        result.starts_with("failure") || result.starts_with("warning") ||
        result.starts_with("unavailable") || result.starts_with("unresolved") ||
        result.find("state=missing") != std::string::npos;
    if (n == choice || b.contains(pointer))
      ui.box(b.x, b.y, b.w, b.h, n == choice ? hover : tile);
    ui.text(b.x + 10, by + 5, 14, report_text(result),
            issue         ? warn
            : n == choice ? accent
                          : text_color,
            b.w - 20);
  }
  if (matches.empty())
    ui.text(x + 30, y + 151, 15,
            records.empty() &&
                    (action.starts_with("optimise") ||
                     action.starts_with("validate") ||
                     action.starts_with("tracks") ||
                     action.starts_with("links") || action.starts_with("seams"))
                ? "No issues reported"
                : "No matching results",
            muted, width - 60);
  ui.box(x + 18, y + height - 82, width - 36, 1, line);
  ui.text(x + 22, y + height - 73, 14, failure ? message : report_text(summary),
          failure ? warn : accent, width - 44);
  const bool stitch = summary.starts_with("survey=seams ") &&
                      summary.find(" samples=0 ") == summary.npos;
  const bool optimise = summary.starts_with("survey=optimise ") &&
                        !summary.ends_with(" duplicates=0");
  const bool trim =
      summary.starts_with("survey=links ") && !summary.ends_with(" invalid=0");
  const bool projected = summary.starts_with("coverage tiles=") ||
                         summary.starts_with("survey=target ");
  const bool targets = summary.starts_with("survey=atlas ");
  if (projected || targets)
    button(x + width - 242, y + height - 49, 119,
           targets ? "Coverage" : "World tiles", [this, targets] {
             show_report(targets ? "coverage map" : "atlas");
           });
  ui.text(x + 22, y + height - 40, 13,
          stitch || trim || optimise
              ? "Filters affect the list only. Undo is available."
          : targets   ? "Enter to view a world tile and its records"
          : projected ? "Enter to focus a source on the map"
                      : "Arrows to browse   ·   Enter to inspect a result   ·  "
                        " Esc to return",
          muted,
          width - ((stitch || trim || optimise || projected || targets) ? 277
                                                                        : 150));
  if (optimise) {
    button(
        x + width - 242, y + height - 49, 119, "Hide copies",
        [this] {
          const auto command = action;
          std::ostringstream out;
          ctl.execute(command + " apply", out);
          show_report(command);
        },
        true);
  }
  if (stitch || trim) {
    const std::string scope =
        summary.find(" scope=tile ") == summary.npos ? "map" : "tile";
    button(
        x + width - 242, y + height - 49, 119,
        stitch ? "Stitch " + scope : "Clear links",
        [this, scope, stitch] {
          std::ostringstream out;
          ctl.execute((stitch ? "stitch " : "trim-links ") + scope, out);
          std::cout << out.str();
          show_report((stitch ? "seams " : "links ") + scope);
          inspect();
        },
        true);
  }
  button(x + width - 117, y + height - 49, 97, "Return", [this] { escape(); });
}

void Interface::modal(render::Frame &f) {
  if (dialog == Dialog::Report) {
    report_panel(f);
    return;
  }
  auto &ui = f.ui;
  const auto w = static_cast<float>(f.width), h = static_cast<float>(f.height);
  const float width = std::min(w - 44, dialog == Dialog::Exit ? 444.f : 635.f);
  const float height = std::min(
      h - 44, browsing()                                             ? 568.f
              : dialog == Dialog::Help                               ? 430.f
              : dialog == Dialog::Road                               ? 720.f
              : dialog == Dialog::Map                                ? 526.f
              : (dialog == Dialog::Tile || dialog == Dialog::Origin) ? 312.f
              : form(dialog)                                         ? 435.f
                                                                     : 210.f);
  const float x = (w - width) * .5f, y = (h - height) * .5f;
  ui.box(0, 0, w, h, theme::veil);
  ui.box(x, y, width, height, panel);
  ui.text(x + 23, y + 17, 21,
          dialog == Dialog::Crossing ? "Generate junction"
          : dialog == Dialog::Road   ? (draft.junction  ? "Place junction"
                                        : draft.replace ? "Edit spline"
                                                        : "Lay spline")
          : dialog == Dialog::Bake   ? "Bake OMSI map"
          : dialog == Dialog::Textures
              ? (road_picker
                     ? (draft.junction ? "Junction models" : "Spline profiles")
                     : "Texture library")
          : dialog == Dialog::Origin ? "Geographic origin"
          : dialog == Dialog::Search ? "Find on map"
          : dialog == Dialog::Map    ? "Map properties"
          : dialog == Dialog::Tile   ? "New terrain tile"
          : dialog == Dialog::Layer
              ? "Edit ground layer   ·   " + std::to_string(layer)
          : dialog == Dialog::NewLayer ? "Add ground layer"
          : dialog == Dialog::Text
              ? "Edit label   ·   Slot " + std::to_string(label_slot)
          : dialog == Dialog::Exit ? "Unsaved changes"
          : dialog == Dialog::Help ? "Editor controls"
                                   : "Editor command",
          text_color, width - 85);
  auto button = [&](float bx, float by, float bw, const std::string &label,
                    std::function<void()> action, bool active = false) {
    const auto &b =
        buttons.emplace_back(Button{bx, by, bw, 31, std::move(action)});
    ui.box(bx, by, bw, 31,
           active                ? accent
           : b.contains(pointer) ? hover
                                 : tile);
    ui.text(bx + 12, by + 6, 15, label, active ? ink : text_color, bw - 23);
  };
  button(x + width - 50, y + 14, 33, "×", [this] { escape(); });
  if (typing() && !form(dialog)) {
    ui.box(x + 22, y + 57, width - 44, 39, bg);
    ui.box(x + 23, y + 94, width - 46, 2, accent);
    const auto hint = browsing()                 ? "Search by name or folder"
                      : dialog == Dialog::Search ? "Path, label or #ID"
                      : dialog == Dialog::Text
                          ? "Enter sign text"
                          : "Example    raise 120 95 16 0.5";
    ui.text(x + 34, y + 66, 16, input.empty() ? hint : input + "|",
            input.empty() ? muted : text_color, width - 72);
  }
  if (form(dialog)) {
    const bool material = dialog == Dialog::Layer || dialog == Dialog::NewLayer;
    const auto spacing = std::min(
        49.f, (height - 142) /
                  ((dialog == Dialog::Tile || dialog == Dialog::Origin) ? 3.f
                   : dialog == Dialog::Road
                       ? std::clamp(std::floor((height - 142) / 40), 5.f, 14.f)
                       : 6.f));
    const auto rows =
        static_cast<std::size_t>(std::max(1.f, (height - 141) / spacing));
    const auto first = field < rows ? 0 : field - rows + 1;
    for (std::size_t i = first; i < fields.size() && i < first + rows; ++i) {
      const auto by = y + 55 + static_cast<float>(i - first) * spacing;
      const bool image =
          (material && i < 2) || (dialog == Dialog::Road && i == 0);
      const auto width_field = width - (image ? 252 : 164);
      ui.text(x + 22, by + spacing * .5f - 10, 14, fields[i].label,
              i == field ? accent : muted, 108);
      auto &b =
          buttons.emplace_back(Button{x + 139, by, width_field, spacing - 5,
                                      [this, i] { focus_field(i); }});
      ui.box(b.x, b.y, b.w, b.h, b.contains(pointer) ? hover : bg);
      if (field == i)
        ui.box(b.x + 2, b.y + b.h - 2, b.w - 4, 2, accent);
      auto value = field == i ? input + "|" : fields[i].value;
      if (field == i && !value.empty()) {
        const auto length =
            static_cast<std::size_t>(std::max(8.f, (b.w - 25) / 8.f));
        if (value.size() > length) {
          auto offset = value.size() - length;
          while (offset < value.size() &&
                 (static_cast<unsigned char>(value[offset]) & 0xc0) == 0x80)
            ++offset;
          value = "…" + value.substr(offset);
        }
      }
      const auto hint = image && i == 1 ? "No detail overlay" : "";
      ui.text(b.x + 10, by + spacing * .5f - 11, 15,
              value.empty() ? hint : value, value.empty() ? muted : text_color,
              b.w - 20);
      if (image)
        button(x + width - 106, by + (spacing - 36) * .5f, 81, "Browse",
               [this, i] {
                 focus_field(i);
                 dialog_open(Dialog::Textures);
               });
    }
    if (dialog == Dialog::Map) {
      button(x + 22, y + height - 61, 92, "Add line",
             [this] { edit_line(true); });
      button(x + 121, y + height - 61, 103, "Remove",
             [this] { edit_line(false); });
      ui.text(x + 23, y + height - 85, 14,
              std::to_string(fields.size() - 1) +
                  " description lines. Tab or arrows change fields.",
              muted, width - 45);
    } else {
      ui.text(
          x + 23, y + height - 85, 14,
          dialog == Dialog::Crossing ? "3 arms for a T, 4 for crossroads. "
                                       "Approaches range from 3 to 100 m."
          : dialog == Dialog::Road
              ? (field >= fields.size() - 3
                     ? "Optional join. Enter an object ID "
                       "and zero-based lane indices."
                     : "Tab for more fields. Zero disables "
                       "snap. Radius 0 is straight.")
          : dialog == Dialog::Bake
              ? "Choose a new directory outside the installation."
          : material
              ? "Mask pixels   64 / 128 / 256 / 512 / 1024. Detail is optional."
          : dialog == Dialog::Origin
              ? "Reference point at X 0, Z 0 in tile 0,0. Degrees north and "
                "east."
              : "The outer edges follow the neighbouring terrain.",
          muted, width - 45);
      if (dialog == Dialog::Crossing)
        button(
            x + 22, y + height - 61, 177,
            level_crossing ? "Level ground: On" : "Level ground: Off",
            [this] { level_crossing = !level_crossing; }, level_crossing);
      else
        ui.text(x + 23, y + height - 55, 14, "Ctrl + Backspace clears a field",
                muted, width - 255);
    }
    button(x + width - 220, y + height - 61, 84, "Cancel",
           [this] { escape(); });
    button(
        x + width - 125, y + height - 61, 103,
        dialog == Dialog::Tile     ? "Create"
        : dialog == Dialog::Origin ? "Convert"
                                   : "Apply",
        [this] { accept(); }, true);
  } else if (browsing()) {
    const auto rows = static_cast<std::size_t>((height - 168) / 44);
    const auto first = choice < rows ? 0 : choice - rows + 1;
    for (std::size_t i = 0; i < rows && i + first < matches.size(); ++i) {
      const auto n = i + first;
      const auto &path = files[matches[n]];
      const float by = y + 109 + 44 * static_cast<float>(i);
      auto &b =
          buttons.emplace_back(Button{x + 22, by, width - 44, 41, [this, n] {
                                        choice = n;
                                        accept();
                                      }});
      if (n == choice || b.contains(pointer))
        ui.box(b.x, b.y, b.w, b.h, n == choice ? hover : tile);
      constexpr float indent = 51.f;
      if (!road_picker)
        ui.picture(b.x + 7, by + 3, 35, 35, work.content().root() / path);
      ui.text(b.x + indent, by + 2, 16, platform::utf8(path.filename()),
              choice == n ? accent : text_color, b.w - indent - 12);
      ui.text(b.x + indent, by + 21, 12, platform::utf8(path.parent_path()),
              muted, b.w - indent - 12);
    }
    if (matches.empty())
      ui.text(x + 28, y + 120, 15, "No matching files", muted);
    ui.text(x + 24, y + height - 38, 14,
            std::to_string(matches.size()) +
                " files   ·   Arrows to browse, Enter to choose",
            muted, width - 48);
  } else if (dialog == Dialog::Exit) {
    ui.text(x + 23, y + 63, 16, "Save the project before closing?", text_color,
            width - 46);
    ui.text(x + 23, y + 92, 14,
            options.save_path.empty()
                ? "A new file will be created in your user folder."
                : platform::utf8(options.save_path),
            muted, width - 46);
    button(x + 22, y + height - 57, 92, "Discard", [this] { running = false; });
    button(x + width - 264, y + height - 57, 93, "Cancel",
           [this] { escape(); });
    button(
        x + width - 161, y + height - 57, 139, "Save and exit",
        [this] { accept(); }, true);
  } else if (dialog == Dialog::Help) {
    const std::array<std::pair<std::string_view, std::string_view>, 15> help{
        {{"WASD or middle drag", "Pan across the active tile"},
         {"Right drag / wheel", "Orbit the terrain / adjust distance"},
         {"Ctrl + click", "Switch to a neighbour or create a missing tile"},
         {"M / N / O", "Map properties / new tile / world conversion"},
         {"V / Shift + V", "Check the map / inspect dependencies"},
         {"Ctrl + F", "Find a path, sign label or numeric #ID"},
         {"H / Shift + H", "Edit / add a ground layer"},
         {"G / Shift + G",
          "Ground grid / world grid   ·   Shift + O opens world tiles"},
         {"B / Shift + select", "Browse scenery / copy its model"},
         {"Q, E / Page Up, Down", "Rotate / lift selected or new scenery"},
         {"F / L / Delete", "Centre / edit a label / hide"},
         {"Shift + wheel / click", "Change radius / sample level"},
         {"Ctrl + Z / Ctrl + Y", "Undo / redo a complete edit"},
         {"Ctrl + S / Esc", "Save the journal / cancel or close"},
         {"/", "Open the command line"}}};
    const auto gap = (height - 74) / static_cast<float>(help.size());
    for (std::size_t i = 0; i < help.size(); ++i) {
      const auto by = y + 60 + gap * static_cast<float>(i);
      ui.text(x + 24, by, 15, std::string(help[i].first), accent, 188);
      ui.text(x + 232, by, 15, std::string(help[i].second), text_color,
              width - 251);
    }
  } else {
    ui.text(x + 24, y + 113, 14,
            dialog == Dialog::Text
                ? "Arrow keys change slot. Ctrl + Backspace clears the value."
            : dialog == Dialog::Search
                ? "Find text in placements and splines across all tiles."
                : "Run a batch command here. Output is also printed in the "
                  "terminal.",
            muted, width - 48);
    button(x + width - 220, y + height - 55, 84, "Cancel",
           [this] { escape(); });
    button(
        x + width - 125, y + height - 55, 103,
        dialog == Dialog::Text     ? "Apply"
        : dialog == Dialog::Search ? "Find"
                                   : "Run",
        [this] { accept(); }, true);
  }
  if (failure) {
    ui.box(x, y + height - 25, width, 25, bg);
    ui.text(x + 19, y + height - 21, 14, message, warn, width - 38);
  }
}
} // namespace openbus::editor
