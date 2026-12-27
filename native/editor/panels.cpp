#include "interface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <sstream>

namespace openbus::editor {
namespace {
using render::rgb;
constexpr auto bg = rgb(0x0f1b22, .97f), panel = rgb(0x13232d, .975f),
               line = rgb(0x30434e);
constexpr auto tile = rgb(0x213642), hover = rgb(0x325366),
               text_color = rgb(0xf1f7f9);
constexpr auto muted = rgb(0xa3bac6), accent = rgb(0x6de7ca),
               ink = rgb(0x0a2825), warn = rgb(0xffb99a);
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
  if (row.starts_with("object tile=") || row.starts_with("spline tile="))
    return "#" + field("id") + "    " +
           fs::path(field("file")).filename().string() + "     ·     " + place +
           "     ·     X  " + field("x") + "    Z  " + field("z");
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
                                            : tile,
           5);
    ui.text(x + 10, y + (height - 16) * .5f, 15, label,
            active    ? ink
            : enabled ? text_color
                      : rgb(0x64808d),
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
                            ? work.history().folder.filename().string()
                            : work.map().friendly_name;
  button(195, 11, std::max(150.f, narrow ? w - 475 : w - 682), 33,
         "Map   ·   " + map_name + (work.dirty() ? "  *" : ""),
         [this] { dialog_open(Dialog::Map); });
  if (!narrow) {
    const auto project = options.save_path.empty()
                             ? std::string("New project")
                             : options.save_path.filename().string();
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
  buttons.push_back({14, top, 232, body - top + 42, {}});
  ui.box(14, top, 232, body - top + 42, panel, 10);
  ui.text(x, top + 10, 13, "TOOLS", muted);
  ui.text(183, top + 10, 13, "1  –  8", muted);
  for (std::size_t i = 0; i < tools.size(); ++i) {
    const auto role = static_cast<Tool>(i);
    const auto bx = x + 107 * static_cast<float>(i % 2);
    const auto by = top + 32 + step * static_cast<float>(i / 2);
    button(
        bx, by, 101, step - 6, std::string(tools[i]),
        [this, role] { pick_tool(role); }, tool == role);
    ui.text(bx + 81, by + (step - 20) * .5f, 12, std::to_string(i + 1),
            tool == role ? ink : muted, 13);
  }
  button(
      x, body, 65, 31, "Grid", [this] { view.grid = !view.grid; }, view.grid);
  button(x + 71, body, 65, 31, "Top", [this] { this->top(); }, view.pitch > 89);
  button(
      x + 142, body, 66, 31, "Night",
      [this] { execute(ctl.night ? "preview day" : "preview night"); },
      ctl.night);
  const auto frame_y = body + 51;
  const auto frame_h = std::min(h - (short_view ? 42 : 94) - frame_y, 208.f);
  if (frame_h > 84) {
    buttons.push_back({14, frame_y, 232, frame_h, {}});
    ui.box(14, frame_y, 232, frame_h, panel, 10);
    auto heading = [&](std::string title) {
      ui.text(x, frame_y + 11, 13, std::move(title), muted, 198);
    };
    auto adjust = [&](float y, std::string value,
                      std::function<void(int)> apply) {
      ui.text(x, y + 5, 15, std::move(value), text_color, 124);
      button(x + 134, y, 34, 28, "−", [apply] { apply(-1); });
      button(x + 174, y, 34, 28, "+", [apply] { apply(1); });
    };
    if (tool == Tool::Select && selection) {
      const auto &s = *selection;
      heading("OBJECT   " + std::to_string(inspected->id) +
              (s.hidden ? "   ·   HIDDEN" : ""));
      ui.text(x, frame_y + 32, 17, s.file.stem().string(), text_color, 203);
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
      ui.text(x, frame_y + 33, 16, "Select an object", text_color, 204);
      if (frame_h >= 126)
        ui.text(x, frame_y + 60, 14, "Drag to move it on this tile.", muted,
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
                                  : ctl.palette.stem().string(),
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
        if (static_cast<std::size_t>(layer) < layers.size() && frame_h > 188) {
          const auto &path = layers[static_cast<std::size_t>(layer)].texture;
          if (!path.empty()) {
            ui.picture(x, frame_y + 139, 50, 50, path);
            ui.text(x + 61, frame_y + 143, 15, path.filename().string(),
                    text_color, 143);
            ui.text(x + 61, frame_y + 168, 13, "Q / E   Cycle", muted, 143);
          } else
            ui.text(x, frame_y + 140, 14, "Layer unavailable", warn, 204);
        }
      } else if (tool == Tool::Erase && frame_h >= 155) {
        ui.text(x, frame_y + 108, 14, "Reveal the original ground", muted, 205);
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
        ui.text(x, frame_y + 120, 14, "Drag to shape the ground.", muted, 205);
        ui.text(x, frame_y + 141, 14, "Shift + wheel   Radius", muted, 205);
        ui.text(x, frame_y + 162, 14, "Shift + click   Sample level", muted,
                205);
      }
    }
  }
  if (!short_view) {
    const auto y = h - 83;
    buttons.push_back({14, y, 232, 40, {}});
    ui.box(14, y, 232, 40, panel, 8);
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
    ui.box(w - width - 16, h - 80, width, 34, panel, 7);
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
            "S   Save",
            muted, w - 470);
  button(w - 137, h - 30, 121, 26, "Command  /",
         [this] { dialog_open(Dialog::Command); });
}

render::Frame &Interface::gallery(int width, int height) {
  const float w = static_cast<float>(width), h = static_cast<float>(height);
  const float left = options.ui ? std::clamp(w * .365f, 265.f, 470.f) : 0.f;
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
                                          : tile,
           6);
    ui.text(x + 11, y + 7, 15, text,
            !b.run ? muted
            : main ? ink
                   : text_color,
            bw - 18);
  };
  ui.box(0, 0, left, h, panel);
  ui.box(left - 1, 0, 1, h, line);
  ui.text(18, 15, 20, "Scenery library", text_color, left - 92);
  ui.box(15, 53, left - 30, 38, bg, 6);
  ui.text(27, 62, 15, input.empty() ? "Search a name or folder" : input + "|",
          input.empty() ? muted : text_color, left - 48);
  ui.box(15, 90, left - 30, 2, accent);
  const auto rows = static_cast<std::size_t>(std::max(1.f, (h - 146) / 48));
  const auto first = choice < rows ? 0 : choice - rows + 1;
  for (std::size_t i = 0; i < rows && i + first < matches.size(); ++i) {
    const auto n = i + first;
    const auto &file = files.at(matches[n]);
    const float by = 103 + 48 * static_cast<float>(i);
    const auto &b =
        buttons.emplace_back(Button{12, by, left - 24, 45, [this, n] {
                                      choice = n;
                                      notify({});
                                    }});
    if (n == choice || b.contains(pointer))
      ui.box(b.x, b.y, b.w, b.h, n == choice ? hover : tile, 6);
    if (n == choice)
      ui.box(12, by + 5, 3, 35, accent);
    ui.text(24, by + 4, 15, file.filename().string(),
            n == choice ? accent : text_color, left - 44);
    ui.text(24, by + 24, 12, file.parent_path().generic_string(), muted,
            left - 44);
  }
  ui.text(18, h - 29, 14,
          std::to_string(matches.size()) + " files   ·   Arrows to browse",
          muted, left - 30);
  ui.box(left, 0, w - left, 80, bg);
  ui.text(left + 18, 13, 19, preview.title, text_color, w - left - 90);
  ui.text(left + 18, 42, 14,
          preview.kind + (preview.allowed ? "" : "   ·   View only"),
          preview.allowed ? accent : warn, w - left - 90);
  button(w - 52, 17, 35, "×", [this] { escape(); });
  ui.box(left, h - 112, w - left, 112, bg);
  ui.text(left + 17, h - 101, 14, preview.dimensions, text_color,
          w - left - 35);
  ui.text(left + 17, h - 79, 13, failure ? message : preview.description,
          failure || !preview.allowed ? warn : muted, w - left - 35);
  button(left + 15, h - 49, 37, "↶", [this] { orbit(-30, 0); });
  button(left + 58, h - 49, 37, "↷", [this] { orbit(30, 0); });
  button(left + 101, h - 49, 68, ctl.night ? "Day" : "Night",
         [this] { ctl.night = !ctl.night; });
  if (w - left >= 634)
    ui.text(left + 185, h - 42, 13,
            "Right drag   Orbit      Shift + wheel   Zoom", muted,
            w - left - 339);
  if (preview.allowed)
    button(w - 147, h - 49, 129, "Use model   ↵", [this] { accept(); }, true);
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
                                 : tile,
           5);
    ui.text(bx + 10, by + 6, 15, label, active ? ink : text_color, bw - 17);
  };
  ui.box(0, 0, w, h, rgb(0x030d16, .67f));
  ui.box(x, y, width, height, panel, 12);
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
  ui.box(x + 19, y + 99, width - 38, 35, bg, 4);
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
      ui.box(b.x, b.y, b.w, b.h, n == choice ? hover : tile, 4);
    ui.text(b.x + 10, by + 5, 14, report_text(result),
            issue         ? warn
            : n == choice ? accent
                          : text_color,
            b.w - 20);
  }
  if (matches.empty())
    ui.text(x + 30, y + 151, 15,
            records.empty() &&
                    (action.starts_with("validate") ||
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
          stitch || trim ? "Filters affect the list only. Undo is available."
          : targets      ? "Enter to view a world tile and its records"
          : projected ? "Enter to focus a source on the map"
                      : "Arrows to browse   ·   Enter to inspect a result   ·  "
                        " Esc to return",
          muted,
          width - ((stitch || trim || projected || targets) ? 277 : 150));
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
              : dialog == Dialog::Map                                ? 526.f
              : (dialog == Dialog::Tile || dialog == Dialog::Origin) ? 312.f
              : form(dialog)                                         ? 435.f
                                                                     : 210.f);
  const float x = (w - width) * .5f, y = (h - height) * .5f;
  ui.box(0, 0, w, h, rgb(0x030d16, .62f));
  ui.box(x, y, width, height, panel, 14);
  ui.text(x + 23, y + 17, 21,
          dialog == Dialog::Textures ? "Texture library"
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
                                 : tile,
           5);
    ui.text(bx + 12, by + 6, 15, label, active ? ink : text_color, bw - 23);
  };
  button(x + width - 50, y + 14, 33, "×", [this] { escape(); });
  if (typing() && !form(dialog)) {
    ui.box(x + 22, y + 57, width - 44, 39, bg, 6);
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
        49.f,
        (height - 142) /
            ((dialog == Dialog::Tile || dialog == Dialog::Origin) ? 3.f : 6.f));
    const auto rows =
        static_cast<std::size_t>(std::max(1.f, (height - 141) / spacing));
    const auto first = field < rows ? 0 : field - rows + 1;
    for (std::size_t i = first; i < fields.size() && i < first + rows; ++i) {
      const auto by = y + 55 + static_cast<float>(i - first) * spacing;
      const bool image = material && i < 2;
      const auto width_field = width - (image ? 252 : 164);
      ui.text(x + 22, by + spacing * .5f - 10, 14, fields[i].label,
              i == field ? accent : muted, 108);
      auto &b =
          buttons.emplace_back(Button{x + 139, by, width_field, spacing - 5,
                                      [this, i] { focus_field(i); }});
      ui.box(b.x, b.y, b.w, b.h, b.contains(pointer) ? hover : bg, 5);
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
          material
              ? "Mask pixels   64 / 128 / 256 / 512 / 1024. Detail is optional."
          : dialog == Dialog::Origin
              ? "Reference point at X 0, Z 0 in tile 0,0. Degrees north and "
                "east."
              : "The outer edges follow the neighbouring terrain.",
          muted, width - 45);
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
        ui.box(b.x, b.y, b.w, b.h, n == choice ? hover : tile, 5);
      constexpr float indent = 51.f;
      ui.picture(b.x + 7, by + 3, 35, 35, work.content().root() / path);
      ui.text(b.x + indent, by + 2, 16, path.filename().string(),
              choice == n ? accent : text_color, b.w - indent - 12);
      ui.text(b.x + indent, by + 21, 12, path.parent_path().generic_string(),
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
                : options.save_path.string(),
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
         {"Ctrl + arrows", "Change the active tile"},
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
    ui.box(x, y + height - 25, width, 25, bg, 5);
    ui.text(x + 19, y + height - 21, 14, message, warn, width - 38);
  }
}
} // namespace openbus::editor
