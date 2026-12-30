#include "command_menu.hpp"
#include "dialog.hpp"
#include "interface.hpp"
#include "menu_icons.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace openbus::app {
namespace {
using A = MenuAction;
struct Item {
  std::size_t group;
  A command;
  const char *label;
  const char *shortcut;
  const char *help;
};
constexpr std::array<const char *, 6> groups{"Journey", "Service", "Vehicle",
                                             "Camera",  "World",   "Tools"};
constexpr Item items[]{
    {0, A::NewService, "Choose a service", "F10",
     "Change map, vehicle, trip or tutorial. Save first to keep this drive."},
    {0, A::RemoveBus, "Remove current bus", "",
     "End the journey and return to the main menu."},
    {0, A::Duties, "Find a bus", "Shift + F5",
     "Track a nearby service or take over a scheduled duty."},
    {0, A::Drivers, "Driver cards", "Shift + F4",
     "Manage profiles and select the driver for the next journey."},
    {0, A::Save, "Save journey", "Shift + F7",
     "Name a save or choose a slot to update."},
    {0, A::Load, "Load journey", "Shift + F12",
     "Check a saved journey and restore its recorded inputs."},
    {0, A::Pause, "Pause driving", "{pause}",
     "Toggle the simulation clock. You can still change the view while "
     "paused."},
    {0, A::PauseMenu, "Main menu", "Esc",
     "Continue, start a new journey, save, open options or quit."},
    {1, A::Timetable, "Timetable", "{timetable}",
     "Review the stop sequence and planned times."},
    {1, A::Destination, "Destination sign", "{destination}",
     "Enter a line and destination or choose one from the depot."},
    {1, A::Terminal, "Onboard terminal", "{terminal}",
     "Use the IBIS keypad, printer and change dispenser in real time."},
    {1, A::Sales, "Ticket machine", "{tickets}",
     "Open the onboard terminal for ticket sales."},
    {1, A::Report, "Driving report", "{report}",
     "View progress, passenger activity, fares and driving assessment."},
    {1, A::Autodrive, "Automatic driver", "{automatic}",
     "Let the route driver operate the bus or return to manual driving."},
    {1, A::Lesson, "Return to lesson", "Shift + F1",
     "Read a tutorial page and switch back to practice."},
    {2, A::Doors, "Doors and body", "{doors}",
     "Operate individual doors and supported body controls in real time."},
    {2, A::Climate, "Heating and wipers", "{climate}",
     "Operate climate and visibility controls in real time."},
    {2, A::Workshop, "Maintenance", "{workshop}",
     "Check fuel, wear and faults. Some actions require a workshop."},
    {2, A::Equipment, "Equipment guide", "{help} then Tab",
     "Check the fitted gear selector, retarder and kneeling system."},
    {2, A::Coupling, "Articulated joints", "{coupling}",
     "Cycle through the forces and angles at each linked unit."},
    {2, A::Mouse, "Mouse driving", "{mouse-drive}",
     "Steer horizontally. Move up for power and down to brake. Right click to "
     "stop."},
    {3, A::Cab, "Driver seat", "{cab}",
     "Use the cab camera and interactive controls."},
    {3, A::Passenger, "Passenger seat", "{passenger}",
     "Move to a passenger camera inside the bus."},
    {3, A::Exterior, "Outside view", "{exterior}",
     "Return to the player bus and reset the orbit."},
    {3, A::Map, "Overhead map", "{map}",
     "Look down on the route, vehicles and surroundings."},
    {3, A::Free, "Free camera", "{free-camera}",
     "Move independently of the bus. Look around with the right mouse button."},
    {3, A::PrevView, "Previous viewpoint", "{camera-previous}",
     "Step back one camera position."},
    {3, A::NextView, "Next viewpoint", "{camera-next}",
     "Step forward one camera position."},
    {3, A::Recenter, "Reset direction", "{look-center}",
     "Restore the current camera's default angle and zoom."},
    {4, A::Weather, "Date and weather", "{weather}",
     "Set the time, season, visibility, temperature and precipitation."},
    {4, A::Labels, "Map text list", "",
     "Find a label on a loaded tile and visit the object with the free "
     "camera."},
    {4, A::Places, "Entry points", "",
     "Choose a starting location. Confirm twice to reset the service."},
    {4, A::Shadows, "Shadows", "",
     "Toggle scene shadows where the renderer supports them."},
    {4, A::Mirrors, "Live mirrors", "",
     "Enable or disable the cab reflection cameras."},
    {4, A::RouteMarkers, "Route markers", "",
     "Show or hide the map's directional arrows and labels."},
    {4, A::Hud, "Driving information", "{aids}",
     "Show or hide the driving gauges and mini map."},
    {5, A::Settings, "Preferences", "{settings}",
     "Adjust graphics, traffic, weather, sound and passenger settings."},
    {5, A::Inputs, "Input devices", "Ctrl + F1",
     "Calibrate a controller and remap keys, pedals, buttons or axes."},
    {5, A::Help, "Driving controls", "{help}",
     "Look up the keyboard and gamepad controls."},
    {5, A::Fullscreen, "Full screen", "{fullscreen}",
     "Switch between a window and the full display."},
    {5, A::Performance, "Frame statistics", "{stats}",
     "Toggle the draw counts and simulation statistics."},
    {5, A::Chart, "Frame chart", "{chart}",
     "View recent frame intervals and vehicle instruments."},
    {5, A::Inspector, "Scene inspector", "Ctrl + F9",
     "Review live actors, sound, materials and render layers."}};
constexpr std::size_t visible = 8;
constexpr float width = 634, height = 374, top = 85, row_height = 26,
                tab_width = 102;
std::string folded(std::string_view s) {
  // Preserve the original spelling and accents. Match ASCII and Latin-1
  // case independently of the host process locale.
  auto text = from_utf8(s);
  for (auto &c : text)
    if ((c >= u'A' && c <= u'Z') || (c >= 0xc0 && c <= 0xd6) ||
        (c >= 0xd8 && c <= 0xde))
      c = static_cast<char16_t>(c + 0x20);
  return to_utf8(text);
}
std::string unavailable(A a, const Session &s, const Interface &ui) {
  const bool live =
      a == A::Doors || a == A::Climate || a == A::Terminal || a == A::Sales;
  if (ui.paused && live)
    return "Resume with P before using a live panel.";
  if (a == A::Mouse && (ui.autodrive || s.scripted_drive()))
    return "Return to manual driving before enabling the mouse.";
  if (a == A::Coupling && s.bus->trailers().empty())
    return "This bus has no articulated joint.";
  if (a == A::Lesson && !ui.lesson.available())
    return "Start a tutorial with F10 to read a lesson.";
  if (a == A::Sales && !s.desk)
    return "Ticket sales are unavailable on this service.";
  if (a == A::Autodrive && s.scripted_drive())
    return "The command file controls this drive.";
  return {};
}
std::string status(A a, const Session &s, const Interface &ui) {
  if (!unavailable(a, s, ui).empty())
    return "Unavailable";
  switch (a) {
  case A::Mouse:
    return ui.mouse.enabled() ? "On" : "Off";
  case A::Pause:
    return ui.paused ? "Paused" : "Running";
  case A::Sales:
    return s.desk->mode() == ticketing::Mode::None   ? "Off"
           : s.desk->mode() == ticketing::Mode::Easy ? "Easy"
                                                     : "Advanced";
  case A::Autodrive:
    return ui.autodrive ? "On" : "Off";
  case A::Coupling:
    return ui.coupling ? "Joint " + std::to_string(ui.coupling) : "Off";
  case A::Shadows:
    return s.options.shadows ? "On" : "Off";
  case A::Mirrors:
    return s.options.mirrors ? "On" : "Off";
  case A::RouteMarkers:
    return s.options.route_markers ? "On" : "Off";
  case A::Hud:
    return ui.aids && s.options.ui ? "On" : "Off";
  case A::Performance:
    return ui.stats ? "On" : "Off";
  case A::Chart:
    return ui.timings.visible ? "On" : "Off";
  case A::Places:
    return std::to_string(s.landscape.map.spawns.size()) + " starts";
  case A::Labels:
    return std::to_string(s.landscape.loaded.size()) + " tiles";
  default:
    return {};
  }
}
std::string location(int x, int z) {
  return "Tile   " + std::to_string(x) + " / " + std::to_string(z);
}
std::string sequence(std::size_t pos, std::size_t count) {
  return std::to_string(count ? pos + 1 : 0) + " / " + std::to_string(count);
}
} // namespace

std::vector<MapText> map_text(const Session &sim) {
  std::vector<MapText> result;
  std::map<std::string, std::size_t> indices;
  for (const auto &[index, region] : sim.landscape.loaded) {
    const auto &tile = sim.landscape.map.tiles.at(index);
    for (const auto &obj : region.tile.objects) {
      // Two faces of one physical sign may use the same text.
      std::set<std::string_view> seen;
      for (const auto &label : obj.labels) {
        if (label.empty() || !seen.insert(label).second)
          continue;
        const auto [it, added] = indices.try_emplace(label, result.size());
        if (added)
          result.push_back({label, {}});
        result[it->second].matches.push_back(
            {region.origin + obj.transform.point({}),
             platform::utf8(obj.file.filename()), tile.x, tile.z, obj.id});
      }
    }
  }
  return result;
}

bool CommandMenu::enabled(Action a, const Session &s,
                          const Interface &ui) const {
  return unavailable(a, s, ui).empty();
}
void CommandMenu::show(const Session &s, const Interface &ui, bool label_page) {
  active = true;
  original_menu = ui.menu;
  shortcut_labels.clear();
  for (const auto &entry : items)
    shortcut_labels.push_back(ui.hints.format(entry.shortcut));
  collapsed = false;
  if (!artwork)
    artwork = std::make_shared<MenuIcons>(s.content);
  rebuild(s, label_page ? Page::Labels : Page::Commands);
  quick = !label_page;
  icon = 0;
  highlight_icon = false;
  pressed = -1;
}
void CommandMenu::close() {
  active = false;
  confirm = false;
  texts.clear();
  keys.clear();
  rows.clear();
  search.clear();
}
void CommandMenu::rebuild(const Session &s, Page next) {
  quick = false;
  page = next;
  search.clear();
  keys.clear();
  texts.clear();
  if (labels()) {
    texts = map_text(s);
    for (const auto &entry : texts)
      keys.push_back(folded(entry.text));
  } else if (places()) {
    for (const auto &entry : s.landscape.map.spawns)
      keys.push_back(folded(entry.name));
  } else {
    for (const auto &entry : items) {
      auto key = std::string(entry.label) + " " + shortcut_labels[keys.size()] +
                 " " + groups[entry.group];
      if (entry.command == A::Coupling)
        key += " coupling trailer";
      if (entry.command == A::Terminal)
        key += " IBIS printer";
      if (entry.command == A::Workshop)
        key += " wash fuel repair";
      if (entry.command == A::Places)
        key += " reset spawn";
      if (entry.command == A::Weather)
        key += " time";
      if (entry.command == A::Inputs)
        key += " wheel joystick keyboard";
      keys.push_back(folded(key));
    }
  }
  filter();
  if (places())
    select(s.landscape.start);
}
void CommandMenu::filter() {
  rows.clear();
  scroll = 0;
  const auto value = folded(search);
  for (std::size_t i = 0; i < keys.size(); ++i) {
    if (page == Page::Commands && search.empty() && items[i].group != group)
      continue;
    if (keys[i].find(value) != std::string::npos)
      rows.push_back(i);
  }
  select(page == Page::Commands && search.empty() ? remembered[group] : 0);
}
void CommandMenu::select(std::size_t i) {
  confirm = false;
  cursor = rows.empty() ? 0 : std::min(i, rows.size() - 1);
  match = 0;
  if (cursor < scroll)
    scroll = cursor;
  else if (cursor >= scroll + visible)
    scroll = cursor - visible + 1;
  if (page == Page::Commands && search.empty())
    remembered[group] = cursor;
}
void CommandMenu::category(std::size_t next) {
  group = next;
  search.clear();
  filter();
}
void CommandMenu::text(std::string_view added) {
  if (!active || added.empty() || search.size() + added.size() > 128)
    return;
  for (char raw : added) {
    const auto c = static_cast<unsigned char>(raw);
    if (c < 0x20 || c == 0x7f)
      return;
  }
  if (search.empty() && added == " ")
    return;
  quick = false;
  pressed = -1;
  search.append(added);
  filter();
}
const MapText::Match *CommandMenu::object() const {
  if (!labels() || rows.empty() || match >= texts[index()].matches.size())
    return nullptr;
  return &texts[index()].matches[match];
}
MenuAction CommandMenu::selected() const {
  if (grid())
    return quick_command();
  if (rows.empty())
    return A::None;
  if (labels())
    return A::FindObject;
  if (places())
    return A::Place;
  return items[index()].command;
}
MenuAction CommandMenu::action(const Session &s, Key key) {
  if (!active)
    return A::None;
  if (quick)
    return grid_action(s, key);
  const auto count = rows.size();
  if (key != Key::Accept)
    confirm = false;
  switch (key) {
  case Key::List:
  case Key::Cancel:
    return A::Close;
  case Key::Back:
    if (!search.empty()) {
      search.clear();
      filter();
    } else if (page != Page::Commands)
      rebuild(s, Page::Commands);
    else
      return A::Close;
    break;
  case Key::Clear:
    search.clear();
    filter();
    break;
  case Key::Erase:
    if (!search.empty()) {
      auto i = search.size() - 1;
      while (i && (static_cast<unsigned char>(search[i]) & 0xc0) == 0x80)
        --i;
      search.resize(i);
      filter();
    }
    break;
  case Key::Up:
    if (count)
      select(cursor ? cursor - 1 : count - 1);
    break;
  case Key::Down:
    if (count)
      select((cursor + 1) % count);
    break;
  case Key::First:
    select(0);
    break;
  case Key::Last:
    if (count)
      select(count - 1);
    break;
  case Key::Prev:
    select(cursor >= visible ? cursor - visible : 0);
    break;
  case Key::Next:
    select(cursor + visible);
    break;
  case Key::Left:
  case Key::Right: {
    const bool next = key == Key::Right;
    if (page == Page::Commands)
      category((group + (next ? 1 : groups.size() - 1)) % groups.size());
    else if (labels() && object()) {
      const auto n = texts[index()].matches.size();
      match = (match + (next ? 1 : n - 1)) % n;
    } else if (places())
      return action(s, next ? Key::Next : Key::Prev);
    break;
  }
  case Key::Accept: {
    const auto command = selected();
    if (command == A::Labels || command == A::Places) {
      group = items[index()].group;
      rebuild(s, command == A::Labels ? Page::Labels : Page::Places);
    } else if (command == A::Place && !confirm)
      confirm = true;
    else
      return command;
    break;
  }
  }
  return A::None;
}

MenuAction CommandMenu::point(const Session &s, float x, float y, int w, int h,
                              Pointer event) {
  if (quick)
    return grid_point(s, x, y, w, h, event);
  if (event == Pointer::Release)
    return A::None;
  const bool click = event == Pointer::Press;
  const dialog::Layout form(w, h, width, height);
  auto hit = [&](dialog::Rect r) { return form.inside(r, x, y); };
  if (click && (hit(form.close_box()) || hit({548, 338, 76, 26})))
    return A::Close;
  if (click && hit({548, 9, 76, 25}))
    return action(s, Key::Clear);
  if (click && page == Page::Commands) {
    for (std::size_t i = 0; i < groups.size(); ++i)
      if (hit({11 + static_cast<float>(i) * tab_width, 47, tab_width, 25})) {
        category(i);
        return A::None;
      }
  }
  if (click && page != Page::Commands && hit({11, 45, 100, 25}))
    return action(s, Key::Back);
  if (click && labels() && hit({491, 45, 132, 25}))
    return action(s, x < form.left(557) ? Key::Left : Key::Right);
  if (click && rows.size() > visible && hit({392, 338, 150, 26}))
    return action(s, x < form.left(467) ? Key::Prev : Key::Next);
  for (std::size_t i = 0; i < visible && first() + i < rows.size(); ++i) {
    const auto y0 = top + row_height * static_cast<float>(i);
    if (hit({20, y0, 594, row_height})) {
      if (first() + i != cursor)
        select(first() + i);
      if (click)
        return action(s, Key::Accept);
      break;
    }
  }
  return A::None;
}

void CommandMenu::draw(render::Frame &frame, const Session &s,
                       const Interface &ui) const {
  if (quick) {
    draw_grid(frame, s, ui);
    return;
  }
  using namespace dialog;
  Form c(frame, width, height);
  c.window(labels() ? "Map text" : places() ? "Entry points" : "All actions");
  c.label(11, 12, "Find");
  c.field({49, 9, 422, 25}, search.empty() ? "Type to search..." : search + "|",
          true, 14);
  c.center({473, 9, 72, 25}, sequence(cursor, rows.size()));
  c.button({548, 9, 76, 25}, "Clear");
  c.fill({10, 72, 614, 1}, theme::line);
  if (page == Page::Commands) {
    for (std::size_t i = 0; i < groups.size(); ++i) {
      const float left = 11 + static_cast<float>(i) * tab_width;
      c.tabs({left, 47, tab_width, 25}, groups[i],
             search.empty() && group == i);
    }
  } else {
    c.button({11, 45, 100, 25}, "All actions");
    c.label(119, 51,
            labels() ? "Object labels on loaded tiles"
                     : "Move bus and restart the current service",
            367);
    if (object()) {
      c.button({491, 45, 25, 25}, "<");
      c.center({516, 45, 82, 25},
               sequence(match, texts[index()].matches.size()));
      c.button({598, 45, 25, 25}, ">");
    }
  }
  c.fill({18, 83, 598, 212}, theme::well);
  if (rows.empty())
    c.label(30, 94,
            search.empty() ? "No entries on the loaded tiles."
                           : "No matches. Use Clear to start again.",
            564, theme::muted);
  const auto offset = first();
  std::string hint;
  bool warn = false;
  for (auto row = offset; row < rows.size() && row < offset + visible; ++row) {
    const auto i = rows[row];
    const auto pos = top + static_cast<float>(row - offset) * row_height;
    const bool on = row == cursor;
    std::string label, detail, keys_display;
    bool disabled = false;
    if (labels()) {
      const auto &entry = texts[i];
      label = entry.text;
      const auto &target = entry.matches[on ? match : 0];
      detail = location(target.x, target.z);
      keys_display = std::to_string(entry.matches.size()) +
                     (entry.matches.size() == 1 ? " object" : " objects");
      if (on)
        hint = target.object + "    •    ID " + std::to_string(target.id) +
               "    •    Enter to inspect with free camera";
    } else if (places()) {
      const auto &entry = s.landscape.map.spawns[i];
      const auto &tile = s.landscape.map.tiles.at(entry.tile);
      label = entry.name;
      detail = location(tile.x, tile.z);
      if (i == s.landscape.start)
        keys_display = "Current start";
      if (on) {
        warn = confirm;
        hint = confirm
                   ? "Press Enter again to reset this journey and move the bus."
                   : "Enter to select a start. Save the current drive before "
                     "resetting.";
      }
    } else {
      const auto &entry = items[i];
      const auto reason = unavailable(entry.command, s, ui);
      disabled = !reason.empty();
      label = entry.label;
      detail = status(entry.command, s, ui);
      if (detail.empty() && !search.empty())
        detail = groups[entry.group];
      keys_display = shortcut_labels[i];
      if (on) {
        warn = disabled;
        hint = disabled ? reason : entry.help;
      }
    }
    if (on || row % 2 == 0)
      c.fill({20, pos, 594, row_height}, on ? theme::accent : theme::row);
    c.label(29, pos + 5, label, 319,
            on         ? theme::ink
            : disabled ? theme::disabled
                       : theme::text,
            14);
    c.label(351, pos + 5, detail, 131, on ? theme::ink : theme::muted, 13);
    c.label(484, pos + 6, keys_display, 121, on ? theme::ink : theme::muted, 13,
            Align::Right);
  }
  c.label(20, 305, hint, 592, warn ? theme::warning : theme::text);
  c.label(11, 344,
          labels()   ? "Arrow keys select a label and object. Enter visits."
          : places() ? "Select a position and confirm with Enter."
                     : "Tab changes category. Enter runs the selected command.",
          371, theme::muted);
  if (rows.size() > visible) {
    c.button({392, 338, 74, 26}, "Previous");
    c.button({468, 338, 74, 26}, "Next");
  }
  c.button({548, 338, 76, 26}, "Close");
}
} // namespace openbus::app
