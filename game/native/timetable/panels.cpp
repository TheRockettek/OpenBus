#include "view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>

namespace openbus::timetable {
namespace {
using render::rgb;
constexpr auto bg = rgb(0xeff3f7), paper = rgb(0xffffff), ink = rgb(0x183343),
               dim = rgb(0x557082);
constexpr auto navy = rgb(0x112e40), muted = rgb(0x9fb9c9),
               button_dark = rgb(0x25475d);
constexpr auto accent = rgb(0x087767), mint = rgb(0x78e5c8),
               line_color = rgb(0xd6e1e9), ghost = rgb(0xe5edf3);
constexpr auto warning = rgb(0xa75b19), danger = rgb(0xaf3743);
constexpr float rail = 246, left = 272;
using Index = std::size_t;

std::string quoted_name(std::string_view text) {
  std::ostringstream out;
  out << std::quoted(std::string(text));
  return out.str();
}

std::string date_label(std::optional<Date> date) {
  if (!date)
    return "Base timetable";
  std::ostringstream out;
  out << std::setfill('0') << int(date->year()) << '-' << std::setw(2)
      << unsigned(date->month()) << '-' << std::setw(2)
      << unsigned(date->day());
  return out.str();
}

std::string timing(const std::optional<float> &time) {
  if (!time)
    return "-";
  std::ostringstream out;
  out << std::setprecision(9) << *time;
  return out.str();
}

std::string label(unsigned stopping) {
  static const std::array<std::string, 4> names{"Stop", "Request", "Pass",
                                                "Mode 3"};
  return stopping < names.size() ? names[stopping] : "?";
}

void clamp_scroll(Index &first, int &count, float space, float height,
                  Index size) {
  count = std::max(1, static_cast<int>(space / height));
  first = std::min(first, size - std::min(size, static_cast<Index>(count)));
}

} // namespace

void Workbench::button(float x, float y, float width, float height,
                       std::string caption, std::function<void()> action,
                       bool active, bool dark) {
  auto &ui = display.ui;
  const auto &b =
      buttons.emplace_back(Button{x, y, width, height, std::move(action)});
  const bool hover = dialog == Dialog::None && b.run && b.contains(px, py);
  const auto fill = active  ? dark ? mint : accent
                    : dark  ? hover ? rgb(0x356179) : button_dark
                    : hover ? rgb(0xd2e2ea)
                            : ghost;
  const auto text = active  ? dark ? navy : paper
                    : dark  ? b.run ? paper : muted
                    : b.run ? ink
                            : rgb(0x8599aa);
  ui.box(x, y, width, height, fill, 6);
  ui.text(x + 10, y + (height - 16) / 2, 14, std::move(caption), text,
          width - 18);
}

void Workbench::side() {
  auto &ui = display.ui;
  const auto h = static_cast<float>(display.height);
  ui.box(0, 0, rail, h, navy);
  // A minimal route diagram identifies the workbench in the sidebar.
  ui.line(25, 22, 43, 40, mint, 2);
  ui.line(43, 40, 43, 22, mint, 2);
  for (auto point :
       std::array<std::pair<float, float>, 3>{{{25, 22}, {43, 40}, {43, 22}}})
    ui.box(point.first - 4, point.second - 4, 8, 8, mint, 4);
  ui.text(62, 15, 21, "Timetable", paper);
  ui.text(63, 40, 12, "SERVICE PLANNING", muted);
  ui.box(18, 72, 210, 1, button_dark);
  ui.text(18, 90, 13, "LINE", muted);
  const bool has_line = !draft.lines.empty();
  const auto current = has_line ? draft.lines[line].name : "No line yet";
  ui.text(18, 112, 20, current, paper, 131);
  button(158, 106, 32, 34, "‹", [this] { slide(-1); }, false, true);
  button(196, 106, 32, 34, "›", [this] { slide(1); }, false, true);
  button(
      18, 152, 99, 32, "+ Line",
      [this] { command("line \"New line\" player 1"); }, false, true);
  button(
      124, 152, 104, 32, "Import line",
      [this] {
        const auto &choices = draft.base().lines;
        command("import-line " +
                quoted_name(choices.empty() ? ""
                                            : choices.front().stem().string()));
      },
      false, true);
  const bool patterns = options.page == Page::Trips;
  const bool chart = options.page == Page::Diagram;
  const bool tracks = options.page == Page::Tracks;
  const bool fleet = options.page == Page::Fleet;
  std::vector<std::string> refs;
  if (chart && has_line) {
    std::set<std::string> names;
    for (const auto &t : draft.lines[line].tours)
      for (const auto &d : t.trips)
        if (names.insert(key(d.trip)).second)
          refs.push_back(d.trip);
  }
  const auto count = tracks     ? draft.tracks.size()
                     : fleet    ? draft.ai.groups.size()
                     : patterns ? draft.trips.size()
                     : chart    ? refs.size() + 1
                     : has_line ? draft.lines[line].tours.size()
                                : 0;
  ui.text(18, 211, 13,
          tracks     ? "TRACKS"
          : fleet    ? "FLEET GROUPS"
          : patterns ? "EDITED TRIPS"
          : chart    ? "DIAGRAM ROUTE"
                     : "TOURS",
          muted);
  ui.text(180, 211, 13, std::to_string(count), mint, 46);
  const float y0 = 239, step = 51;
  clamp_scroll(side_first, panel_rows, h - y0 - 120, step, count);
  for (Index i = side_first;
       i < count && i < side_first + static_cast<Index>(panel_rows); ++i) {
    const auto y = y0 + step * static_cast<float>(i - side_first);
    const bool selected = tracks     ? i == track
                          : fleet    ? i == group
                          : patterns ? i == trip
                          : chart    ? (i ? options.reference == refs[i - 1]
                                          : options.reference.empty())
                                     : i == tour;
    std::string name, description;
    if (tracks) {
      name = draft.tracks[i].name;
      description =
          std::to_string(draft.tracks[i].paths.size()) + " motor lanes";
    } else if (fleet) {
      const auto &item = draft.ai.groups[i];
      name = item.name;
      description = std::to_string(item.members.size()) +
                    (item.depot ? " depot entries" : " weighted entries");
    } else if (patterns) {
      const auto &service = draft.trips[i];
      name = service.name;
      description = std::to_string(service.stops.size()) + " stops   ·   " +
                    std::to_string(service.profiles.size()) + " profiles";
    } else if (chart) {
      name = i ? refs[i - 1] : "Automatic";
      description = i ? "Reference trip" : "Most stops";
    } else {
      const auto &item = draft.lines[line].tours[i];
      name = item.name;
      description =
          std::to_string(item.trips.size()) + " departures   ·   " + item.group;
    }
    const auto reference = chart && i ? refs[i - 1] : std::string{};
    auto &b = buttons.emplace_back(Button{
        13, y, 220, 46, [this, i, patterns, chart, tracks, fleet, reference] {
          first = 0;
          if (tracks) {
            track = i;
            reset_plot();
          } else if (fleet)
            group = i;
          else if (patterns) {
            trip = i;
            profile = 0;
          } else if (chart) {
            options.reference = reference;
            reset_plot();
          } else {
            tour = i;
            options.page = Page::Tours;
          }
        }});
    if (selected || b.contains(px, py))
      ui.box(13, y, 220, 46, selected ? rgb(0x155759) : button_dark, 6);
    if (selected)
      ui.box(13, y + 5, 3, 36, mint, 2);
    ui.text(25, y + 4, 15, name, selected ? mint : paper, 193);
    ui.text(25, y + 25, 12, description, muted, 193);
  }
  if (tracks) {
    button(
        18, h - 106, 99, 33, "+ Track",
        [this] { command("track \"New track\""); }, false, true);
    button(
        124, h - 106, 104, 33, "Import",
        [this] {
          const auto files = draft.base().definitions(".ttr");
          command(
              "import-track " +
              quoted_name(files.empty() ? "" : files.front().stem().string()) +
              " \"Local track\"");
        },
        false, true);
  } else if (fleet) {
    button(
        18, h - 106, 99, 33, "+ Group",
        [this] { command("group Local depot"); }, false, true);
    button(
        124, h - 106, 104, 33, "Import",
        [this] { command("import-group \"NormalCars\""); }, false, true);
  } else if (patterns) {
    button(
        18, h - 106, 99, 33, "+ Trip",
        [this] { command("trip \"New trip\" 1 \"Destination\" 1"); }, false,
        true);
    button(
        124, h - 106, 104, 33, "Import trip",
        [this] {
          std::string name;
          if (!draft.lines.empty() && !draft.lines[line].tours.empty()) {
            const auto &deps = draft.lines[line].tours[tour].trips;
            if (!deps.empty())
              name = deps.front().trip;
          }
          command("import-trip " + quoted_name(name));
        },
        false, true);
  } else if (!chart && has_line) {
    button(
        18, h - 106, 210, 33, "+ New tour",
        [this, current] {
          command("tour " + quoted_name(current) +
                  " \"New tour\" \"Busses\" weekdays");
        },
        false, true);
  }
  button(
      18, h - 58, 210, 36, "Edit command      Ctrl K", [this] { command(); },
      true, true);
}

void Workbench::tours() {
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  if (draft.lines.empty()) {
    ui.text(left, 161, 26, "Start a service", ink);
    ui.text(left, 209, 16,
            "Import an installed line to edit its tours, or create a line and "
            "add a tour.",
            dim, w - left - 28);
    ui.text(left, 242, 16,
            "Trips can use installed definitions or new stop sequences in this "
            "project.",
            dim, w - left - 28);
    ui.text(left, 306, 14, "INSTALLED LINES", accent);
    clamp_scroll(first, body_rows, h - 406, 38, draft.base().lines.size());
    for (Index i = first; i < draft.base().lines.size() &&
                          i < first + static_cast<Index>(body_rows);
         ++i) {
      const auto name = draft.base().lines[i].stem().string();
      button(left, 336 + 38 * static_cast<float>(i - first), w - left - 28, 34,
             "+   " + name,
             [this, name] { execute("import-line " + quoted_name(name)); });
    }
    return;
  }
  const auto &service = draft.lines[line];
  const auto name = quoted_name(service.name);
  button(w - 139, 143, 112, 34, "Line settings", [this, name] {
    const auto &item = draft.lines[line];
    command("set-line " + name + " " + name +
            (item.player ? " player " : " ai ") +
            std::to_string(item.priority));
  });
  if (service.tours.empty()) {
    ui.text(left, 148, 23, "Add the first tour", ink);
    button(
        left, 205, 162, 38, "+ Create tour",
        [this, name] { command("tour " + name + " 1 \"Busses\" weekdays"); },
        true);
    return;
  }
  const auto &selected = service.tours[tour];
  const auto selector = name + " " + std::to_string(tour);
  ui.text(left, 143, 22, "Tour " + selected.name, ink, w - left - 337);
  ui.text(left, 176, 14,
          selected.group + "   ·   " + std::to_string(selected.trips.size()) +
              " departures",
          dim, w - left - 262);
  button(w - 263, 143, 116, 34, "Tour settings", [this, selector] {
    const auto &t = draft.lines[line].tours[tour];
    command("set-tour " + selector + " " + quoted_name(t.name) + " " +
            quoted_name(t.group) + " " + std::to_string(t.days));
  });
  static constexpr std::array<std::string_view, 10> labels{
      "Mon", "Tue", "Wed",     "Thu",  "Fri",
      "Sat", "Sun", "Holiday", "Term", "Break"};
  const float scale = std::min(1.f, (w - left - 27) / 650);
  float x = left;
  for (unsigned i = 0; i < labels.size(); ++i) {
    const float width = (i == 7 ? 82.f : i >= 8 ? 66.f : 55.f) * scale;
    const auto mask = selected.days ^ (1u << i);
    button(
        x, 211, width, 32, std::string(labels[i]),
        [this, selector, mask] {
          execute("days " + selector + " " + std::to_string(mask));
        },
        (selected.days & (1u << i)) != 0);
    x += width + 5;
  }
  ui.text(left, 266, 13, "DEPARTURES", dim);
  const auto add = selected.trips.empty()
                       ? std::string(" \"Trip\" 0 08:00")
                       : " " + quoted_name(selected.trips.back().trip) + " " +
                             std::to_string(selected.trips.back().profile) +
                             " " +
                             clock_label(selected.trips.back().start + 900);
  button(w - 362, 255, 102, 33, "Shift time",
         [this, selector] { command("shift " + selector + " 60"); });
  button(w - 253, 255, 108, 33, "Repeat…", [this, selector] {
    const auto &t = draft.lines[line].tours[tour].trips;
    const auto trip_name = t.empty() ? "Trip" : t.back().trip;
    command("repeat " + selector + " 08:00 00:30 4 " + quoted_name(trip_name) +
            " 0 0");
  });
  button(
      w - 138, 255, 111, 33, "+ Departure",
      [this, selector, add] { command("append " + selector + add); }, true);
  ui.box(left, 303, w - left - 27, 37, ghost, 5);
  ui.text(left + 14, 313, 13, "INDEX", dim);
  ui.text(left + 85, 313, 13, "START", dim);
  ui.text(left + 207, 313, 13, "TRIP", dim);
  ui.text(w - 226, 313, 13, "PROFILE", dim);
  clamp_scroll(first, body_rows, h - 407, 38, selected.trips.size());
  for (Index i = first;
       i < selected.trips.size() && i < first + static_cast<Index>(body_rows);
       ++i) {
    const auto &departure = selected.trips[i];
    const auto at = selector + " " + std::to_string(i);
    const auto value = " " + quoted_name(departure.trip) + " " +
                       std::to_string(departure.profile) + " " +
                       clock_label(departure.start);
    const auto y = 341 + 38 * static_cast<float>(i - first);
    const auto &b = buttons.emplace_back(
        Button{left, y, w - left - 27, 37,
               [this, at, value] { command("replace " + at + value); }});
    ui.box(left, y, w - left - 27, 37,
           b.contains(px, py) ? rgb(0xd6ebe8) : paper);
    ui.text(left + 14, y + 9, 14, std::to_string(i), dim);
    ui.text(left + 85, y + 9, 15, clock_label(departure.start), accent);
    ui.text(left + 207, y + 9, 15, departure.trip, ink, w - left - 452);
    ui.text(w - 226, y + 9, 14, std::to_string(departure.profile), ink);
    button(w - 153, y + 4, 66, 29, "Insert",
           [this, at, value] { command("insert " + at + value); });
    button(w - 81, y + 4, 45, 29, "−",
           [this, at] { execute("remove-entry " + at); });
  }
  if (selected.trips.empty())
    ui.text(left + 14, 363, 15, "Choose + Departure to schedule a trip.", dim);
  ui.text(left, h - 68, 13,
          "Select a row to change its trip, profile or start. Use the wheel to "
          "scroll.",
          dim, w - left - 27);
}

void Workbench::trips() {
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  if (draft.trips.empty()) {
    ui.text(left, 154, 23, "Choose a trip definition", ink);
    button(
        w - 212, 146, 185, 35, "Route from markers",
        [this] {
          dialog_open(Dialog::Command, "Create a trip and track",
                      "Supply a trip, track, line, destination and at least "
                      "two tile and marker pairs.",
                      "route-trip Trip Route 1 \"Destination\" ");
        },
        true);
    ui.text(left, 198, 15,
            "Import a trip used by the current line or start a new sequence of "
            "station IDs.",
            dim, w - left - 26);
    if (!draft.lines.empty()) {
      std::set<std::string> names;
      for (const auto &service : draft.lines[line].tours)
        for (const auto &dep : service.trips)
          names.insert(dep.trip);
      clamp_scroll(first, body_rows, h - 315, 38, names.size());
      Index i = 0;
      for (const auto &name : names) {
        if (i++ < first)
          continue;
        if (i > first + static_cast<Index>(body_rows))
          break;
        button(left, 245 + 38 * static_cast<float>(i - first - 1),
               w - left - 28, 34, "+   " + name,
               [this, name] { execute("import-trip " + quoted_name(name)); });
      }
    }
    return;
  }
  const auto &service = draft.trips[trip];
  const auto name = quoted_name(service.name);
  ui.text(left, 146, 22, service.name, ink, w - left - 315);
  ui.text(left, 177, 15, service.line + "   →   " + service.destination, dim,
          w - left - 296);
  button(w - 283, 144, 117, 34, "Trip settings", [this, name] {
    const auto &t = draft.trips[trip];
    command("set-trip " + name + " " + name + " " + quoted_name(t.line) + " " +
            quoted_name(t.destination));
  });
  button(
      w - 158, 144, 131, 34, "Auto timing",
      [this, name] { command("auto-profile " + name + " Normal 24 15"); },
      true);
  const auto ident = name + " " + std::to_string(profile);
  std::optional<Schedule> rows;
  if (!service.profiles.empty()) {
    const auto &p = service.profiles[profile];
    const auto title = std::to_string(profile) + "   " + p.name + "   ·   " +
                       clock_label(p.duration);
    button(left, 210, 30, 33, "‹", [this] {
      if (profile)
        --profile;
    });
    button(left + 36, 210, 226, 33, title, [this, ident] {
      const auto &item = draft.trips[trip].profiles[profile];
      command("set-profile " + ident + " " + quoted_name(item.name) + " " +
              timing(item.duration));
    });
    button(left + 268, 210, 30, 33, "›", [this] {
      if (profile + 1 < draft.trips[trip].profiles.size())
        ++profile;
    });
    button(left + 305, 210, 76, 33, "Clone",
           [this, ident] { command("copy-profile " + ident + " New"); });
    button(left + 388, 210, 96, 33, "Copy span", [this, ident] {
      const auto &service = draft.trips[trip];
      dialog_open(Dialog::Command, "Copy parallel timings",
                  "Enter target trip, profile and row, source trip, profile "
                  "and row, then the row count.",
                  "copy-span " + ident + " 0 " + quoted_name(service.name) +
                      " 0 0 " + std::to_string(service.stops.size()));
    });
    try {
      rows = draft.schedule({service.name, profile, 0});
    } catch (const std::exception &e) {
      ui.text(left, 252, 13, e.what(), danger, w - left - 26);
    }
  } else
    ui.text(left, 216, 15, "Add a profile to edit arrival and departure times.",
            dim, w - left - 266);
  button(w - 155, 210, 128, 33, "+ Profile",
         [this, name] { command("profile " + name + " \"Standard\" 600"); });
  ui.box(left, 281, w - left - 27, 35, ghost, 5);
  ui.text(left + 12, 290, 13, "ROW", dim);
  ui.text(left + 66, 290, 13, "ID", dim);
  ui.text(left + 153, 290, 13, "STOP", dim);
  ui.text(w - 350, 290, 13, "ARRIVAL", dim);
  ui.text(w - 255, 290, 13, "DEPART", dim);
  ui.text(w - 161, 290, 13, "MODE", dim);
  clamp_scroll(first, body_rows, h - 471, 35, service.stops.size());
  for (Index i = first;
       i < service.stops.size() && i < first + static_cast<Index>(body_rows);
       ++i) {
    const auto y = 317 + 35 * static_cast<float>(i - first);
    const auto index = std::to_string(i);
    const auto cmd = ident + " " + index;
    const auto &stop = service.stops[i];
    const auto &b = buttons.emplace_back(
        Button{left, y, w - left - 27, 34, [this, i, cmd] {
                 const auto &current = draft.trips[trip];
                 if (current.profiles.empty())
                   return;
                 const auto &overrides = current.profiles[profile].overrides;
                 const auto pos = overrides.find(i);
                 const auto rule =
                     pos == overrides.end() ? Schedule::Timing{} : pos->second;
                 dialog_open(Dialog::Command,
                             "Row " + std::to_string(i) + "   ·   Timing",
                             "Arrival and departure use seconds from the trip "
                             "start. A dash restores interpolation.",
                             "timing " + cmd + " " + timing(rule.arrival) +
                                 " " + timing(rule.departure) + " " +
                                 std::to_string(rule.stopping));
               }});
    ui.box(left, y, w - left - 27, 34,
           b.contains(px, py) ? rgb(0xd6ebe8) : paper);
    ui.text(left + 12, y + 8, 14, index, dim);
    ui.text(left + 66, y + 8, 14, std::to_string(stop.id), dim, 80);
    auto label_name = stop.name;
    if (rows)
      label_name = to_utf8(rows->stops[i].name);
    else if (label_name.empty()) {
      const auto &names = draft.base().station_names();
      if (auto pos = names.find(stop.id); pos != names.end())
        label_name = to_utf8(pos->second);
    }
    ui.text(left + 153, y + 8, 14, label_name, ink, w - left - 514);
    if (rows) {
      const auto &info = rows->stops[i];
      const bool edited = service.profiles[profile].overrides.contains(i);
      ui.text(w - 350, y + 8, 14, clock_label(info.arrival),
              edited ? accent : ink);
      ui.text(w - 255, y + 8, 14, clock_label(info.departure),
              edited ? accent : ink);
      ui.text(w - 161, y + 8, 14, label(info.stopping),
              info.stopping == 2 ? warning : ink);
    }
    if (service.track.empty())
      button(w - 83, y + 3, 44, 28, "−", [this, name, index] {
        execute("remove-stop " + name + " " + index);
      });
    else
      button(w - 83, y + 3, 44, 28, "−", [this, name, index] {
        execute("remove-track-stop " + name + " " + index);
      });
  }
  if (!service.track.empty()) {
    ui.text(left, h - 124, 14, "TRACK   /   " + service.track, accent,
            w - left - 294);
    if (draft.find_track(service.track)) {
      button(w - 286, h - 132, 119, 33, "+ Marker", [this, name] {
        dialog_open(
            Dialog::Command, "Add track stop",
            "Use the map tile index, marker ID and optional lane entry.",
            "track-stop " + name + " ");
      });
      if (service.stops.empty())
        button(
            w - 159, h - 132, 132, 33, "Collect stops",
            [this, name] { execute("collect-stops " + name); }, true);
      else
        button(w - 159, h - 132, 132, 33, "Realign", [this, name] {
          execute("assign-track " + name + " " +
                  quoted_name(draft.trips[trip].track));
        });
      ui.text(left, h - 77, 13,
              "The Tracks tab lists nearby platform IDs and entry positions.",
              dim, w - left - 27);
    } else {
      button(w - 159, h - 132, 132, 33, "Import track", [this] {
        command("import-track " + quoted_name(draft.trips[trip].track));
      });
      ui.text(left, h - 77, 13,
              "Import a motor track to locate additional markers.", dim,
              w - left - 27);
    }
    return;
  }
  ui.text(left, h - 137, 13, "NEXT STATION", dim);
  button(w - 300, h - 145, 124, 30, "+ By ID",
         [this, name] { command("append-stop " + name + " "); });
  button(w - 167, h - 145, 140, 30, "Find route…", [this, name] {
    dialog_open(Dialog::Command, "Connect stations",
                "Enter a target ID. The assistant follows the shortest "
                "directed station links.",
                "connect " + name + " ");
  });
  if (!service.stops.empty())
    try {
      const auto items = draft.next(service.stops.back().id);
      if (items.empty())
        ui.text(left, h - 99, 14, "No outgoing links at this station", dim);
      const int count = std::max(1, static_cast<int>((w - left - 27) / 178));
      const auto bw = (w - left - 27) / static_cast<float>(count);
      for (Index i = 0; i < std::min(items.size(), static_cast<Index>(count));
           ++i) {
        const auto id = std::to_string(items[i].id);
        button(left + static_cast<float>(i) * bw, h - 105, bw - 6, 33,
               id + "   " + items[i].name,
               [this, name, id] { execute("append-stop " + name + " " + id); });
      }
    } catch (const std::exception &e) {
      ui.text(left, h - 99, 14, e.what(), danger, w - left - 27);
    }
}

void Workbench::map_preview(float x, float y, float width, float height,
                            std::optional<Index> highlight) {
  auto &ui = display.ui;
  ui.box(x, y, width, height, navy, 7);
  ui.text(x + 14, y + 10, 12, "TRACK PLAN", muted, width - 55);
  ui.text(x + width - 27, y + 10, 12, "N", mint);
  if (!preview || preview->lanes.empty()) {
    ui.text(x + 15, y + 50, 14, "Add connected paths", muted, width - 30);
    ui.text(x + 15, y + 71, 14, "to see the route.", muted, width - 30);
    return;
  }
  const auto &view = *preview;
  auto lo = view.lanes.front().front(), hi = lo;
  const auto bounds = [&](Point3 point) {
    lo.x = std::min(lo.x, point.x);
    lo.z = std::min(lo.z, point.z);
    hi.x = std::max(hi.x, point.x);
    hi.z = std::max(hi.z, point.z);
  };
  for (const auto &lane : view.lanes)
    for (auto point : lane)
      bounds(point);
  for (auto point : view.positions)
    bounds(point);
  const auto scale = std::min((width - 46) / std::max(1.f, hi.x - lo.x),
                              (height - 94) / std::max(1.f, hi.z - lo.z));
  const auto px = [&](Point3 p) {
    return x + width * .5f + (p.x - .5f * (hi.x + lo.x)) * scale;
  };
  const auto py = [&](Point3 p) {
    return y + height * .5f - (p.z - .5f * (hi.z + lo.z)) * scale;
  };
  for (Index i = 0; i < view.lanes.size(); ++i) {
    const auto &line = view.lanes[i];
    const auto color = highlight == i ? paper : mint;
    for (Index j = 1; j < line.size(); ++j)
      ui.line(px(line[j - 1]), py(line[j - 1]), px(line[j]), py(line[j]), color,
              highlight == i ? 5.f : 2.5f);
  }
  for (Index j = 0; j < view.positions.size(); ++j) {
    const auto p = view.positions[j];
    const bool selected = highlight == view.stops[j].entry;
    const auto r = selected ? 6.f : 3.5f;
    ui.box(px(p) - r - 1, py(p) - r - 1, 2 * r + 2, 2 * r + 2, navy, r + 1);
    ui.box(px(p) - r, py(p) - r, 2 * r, 2 * r, selected ? rgb(0xf7ce68) : paper,
           r);
  }
  const auto first = view.lanes.front().front();
  ui.box(px(first) - 5, py(first) - 5, 10, 10, rgb(0xf7ce68), 2);
  ui.text(x + 14, y + height - 27, 12,
          std::to_string(view.stops.size()) + " aligned markers", muted,
          width - 25);
}

void Workbench::tracks() {
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  const auto derive = [this] {
    const auto source = draft.trips.empty() ? "" : draft.trips[trip].name;
    dialog_open(Dialog::Command, "Derive a motor track",
                "Supply an edited linked trip and a new track name.",
                "derive-track " + quoted_name(source) + " \"New track\"");
  };
  const auto trace = [this] {
    dialog_open(
        Dialog::Command, "Route between markers",
        "Give a track name and pairs of tile and stop IDs in travel order.",
        "route-track \"New track\" ");
  };
  if (draft.tracks.empty()) {
    ui.text(left, 149, 23, "Plan a motor track", ink);
    button(w - 333, 143, 144, 35, "Derive from trip", derive);
    button(w - 181, 143, 154, 35, "Find route", trace, true);
    ui.text(left, 199, 15,
            "Import a road sequence or create one from the linked stations of "
            "a trip.",
            dim, w - left - 26);
    ui.text(left, 242, 13, "INSTALLED TRACK FILES", accent);
    const auto files = draft.base().definitions(".ttr");
    clamp_scroll(first, body_rows, h - 350, 38, files.size());
    for (Index i = first;
         i < files.size() && i < first + static_cast<Index>(body_rows); ++i) {
      const auto name = files[i].stem().string();
      button(left, 269 + 38 * static_cast<float>(i - first), w - left - 27, 34,
             "+   " + name, [this, name] {
               command("import-track " + quoted_name(name) + " " +
                       quoted_name(name + " Local"));
             });
    }
    if (files.empty())
      ui.text(
          left, 277, 15,
          "No installed tracks. Choose + Track to begin with an empty route.",
          dim, w - left - 26);
    ui.text(
        left, h - 68, 13,
        "Rail movements and train reversals require the rail timetable reader.",
        dim, w - left - 26);
    return;
  }
  const auto &selected = draft.tracks[track];
  const auto name = quoted_name(selected.name);
  if (!preview && preview_error.empty() && !selected.paths.empty()) {
    try {
      preview = draft.preview(selected);
    } catch (const std::exception &e) {
      preview_error = e.what();
    }
  }
  ui.text(left, 144, 23, selected.name, ink, w - left - 457);
  button(w - 451, 142, 87, 34, "Rename",
         [this, name] { command("set-track " + name + " " + name); });
  button(w - 357, 142, 75, 34, "Derive", derive);
  button(w - 275, 142, 107, 34, "Find route", trace);
  button(
      w - 161, 142, 134, 34, "+ Track trip",
      [this, name] {
        command("track-trip \"Track trip\" 1 \"Destination\" " + name);
      },
      true);
  button(
      left, 192, 100, 31, "Paths",
      [this] {
        show_stops = false;
        first = 0;
      },
      !show_stops);
  button(
      left + 108, 192, 105, 31, "Markers",
      [this] {
        show_stops = true;
        first = 0;
      },
      show_stops);
  float distance = 0;
  for (const auto &p : selected.paths)
    distance += p.lane.length;
  ui.text(left + 233, 199, 14,
          std::to_string(selected.paths.size()) + " paths   ·   " +
              std::to_string(std::lround(distance)) + " m",
          dim, w - left - 381);
  button(w - 161, 192, 134, 31, "+ Path by ID", [this, name] {
    dialog_open(Dialog::Command, "Append motor lane",
                "Enter the tile index, object ID and path slot. Use --paths "
                "TILE to list lanes.",
                "append-path " + name + " ");
  });
  const float width = std::clamp(.33f * (w - left - 27), 190.f, 374.f);
  const auto split = w - 43 - width;
  const float panel = h - 385;
  const auto count = show_stops ? (preview ? preview->stops.size() : 0)
                                : selected.paths.size();
  ui.box(left, 240, split - left, 32, ghost, 5);
  ui.text(left + 9, 248, 12, "ENTRY", dim);
  ui.text(left + 76, 248, 12, "TILE", dim);
  ui.text(left + 122, 248, 12, show_stops ? "MARKER" : "OBJECT", dim);
  ui.text(left + 201, 248, 12, show_stops ? "STOP" : "SLOT", dim);
  ui.text(split - 120, 248, 12, show_stops ? "ALONG" : "LENGTH", dim);
  clamp_scroll(first, body_rows, panel - 33, 32, count);
  std::optional<Index> highlighted;
  for (Index i = first; i < count && i < first + static_cast<Index>(body_rows);
       ++i) {
    const auto y = 273 + 32 * static_cast<float>(i - first);
    const auto entry = show_stops ? preview->stops[i].entry : i;
    const auto &lane = selected.paths[entry].lane;
    const auto stop = show_stops ? preview->stops[i] : Station{};
    const auto index = std::to_string(entry);
    const auto tile = std::to_string(show_stops ? stop.tile : lane.tile);
    const auto object = std::to_string(show_stops ? stop.id : lane.object);
    const auto slot = std::to_string(lane.slot);
    const auto &b = buttons.emplace_back(Button{
        left, y, split - left, 31, [this, index, tile, object, slot, name] {
          if (!show_stops)
            command("replace-path " + name + " " + index + " " + tile + " " +
                    object + " " + slot);
          else {
            const auto service =
                draft.trips.empty() ? "" : draft.trips[trip].name;
            dialog_open(Dialog::Command, "Append a platform",
                        "Choose a trip assigned to this track, then the tile, "
                        "marker and path entry.",
                        "track-stop " + quoted_name(service) + " " + tile +
                            " " + object + " " + index);
          }
        }});
    if (b.contains(px, py))
      highlighted = entry;
    ui.box(left, y, split - left, 31,
           b.contains(px, py) ? rgb(0xd6ebe8) : paper);
    ui.text(left + 9, y + 7, 14, index, dim);
    ui.text(left + 76, y + 7, 14, tile, dim, 42);
    ui.text(left + 122, y + 7, 14, object, ink, 74);
    ui.text(left + 201, y + 7, 14, show_stops ? stop.name : slot, ink,
            split - left - 329);
    std::ostringstream metres;
    metres << std::fixed << std::setprecision(1)
           << (show_stops ? stop.along : lane.length) << " m";
    ui.text(split - 120, y + 7, 14, metres.str(), accent, 77);
    if (!show_stops)
      button(split - 42, y + 3, 34, 25, "−", [this, name, index] {
        execute("remove-path " + name + " " + index);
      });
  }
  if (!count)
    ui.text(left + 10, 287, 14,
            show_stops ? "No aligned markers" : "Choose a lane to begin.", dim,
            split - left - 25);
  map_preview(split + 16, 240, width, panel, highlighted);
  if (!preview_error.empty())
    ui.text(left, h - 114, 14, preview_error, danger, w - left - 27);
  else if (show_stops)
    ui.text(left, h - 107, 14,
            "Select a marker to append it to a trip, or use Collect stops in "
            "Trips.",
            dim, w - left - 27);
  else if (preview && !preview->next.empty()) {
    ui.text(left, h - 128, 12,
            "CONTINUING LANES    /    TILE   ·   OBJECT   ·   SLOT", dim);
    const auto columns = std::max(1, static_cast<int>((w - left - 27) / 142));
    const float space = (w - left - 27) / static_cast<float>(columns);
    for (Index i = 0;
         i < std::min(preview->next.size(), static_cast<Index>(columns)); ++i) {
      const auto &p = preview->next[i].lane;
      const auto values = std::to_string(p.tile) + " " +
                          std::to_string(p.object) + " " +
                          std::to_string(p.slot);
      button(left + space * static_cast<float>(i), h - 105, space - 6, 33,
             "+   " + values, [this, name, values] {
               execute("append-path " + name + " " + values);
             });
    }
  } else
    ui.text(left, h - 107, 14,
            "Use + Path by ID or derive a track from a linked trip.", dim,
            w - left - 27);
}

void Workbench::fleet() {
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  if (draft.ai.groups.empty()) {
    ui.text(left, 149, 23, "Edit vehicle groups", ink);
    ui.text(left, 196, 15,
            "Replace one depot or weighted list. Untouched groups keep their "
            "installed stock.",
            dim, w - left - 26);
    ui.text(left, 234, 13, "INSTALLED GROUPS", accent);
    if (!available)
      try {
        available = draft.installed_groups();
      } catch (const std::exception &e) {
        ui.text(left, 270, 14, e.what(), danger, w - left - 26);
        return;
      }
    const auto &groups = available->groups;
    clamp_scroll(first, body_rows, h - 337, 38, groups.size());
    for (Index i = first;
         i < groups.size() && i < first + static_cast<Index>(body_rows); ++i) {
      const auto &g = groups[i];
      const auto label =
          g.name +
          (g.depot ? "    /    Depot    /    " : "    /    Weighted    /    ") +
          std::to_string(g.members.size());
      button(left, 261 + 38 * static_cast<float>(i - first), w - left - 27, 34,
             "+   " + label, [this, name = g.name] {
               execute("import-group " + quoted_name(name));
             });
    }
    if (groups.empty())
      ui.text(left, 266, 15,
              "No supported groups found. Choose + Group to create one.", dim,
              w - left - 26);
    return;
  }
  const auto &g = draft.ai.groups[group];
  const auto name = quoted_name(g.name);
  ui.text(left, 143, 23, g.name, ink, w - left - 319);
  ui.text(left, 178, 14,
          (g.depot ? "Depot   /   " : "Weighted   /   ") +
              (g.hof.empty() ? "No HOF" : g.hof),
          dim, w - left - 26);
  button(w - 309, 144, 132, 33, "Group settings", [this, name] {
    command("set-group " + name + " " + name + " " +
            quoted_name(draft.ai.groups[group].hof));
  });
  button(
      w - 169, 144, 142, 33, "+ Vehicle",
      [this, name] {
        const auto &selected = draft.ai.groups[group];
        if (selected.depot)
          command("depot-bus " + name +
                  " Vehicles/MAN_SD202/MAN_D92.bus 7001 \"\" \"\" - -");
        else
          command("member " + name + " Vehicles/Citr_BX/BX.ovh 1");
      },
      true);
  ui.box(left, 219, w - left - 27, 34, ghost, 5);
  ui.text(left + 10, 228, 13, "ROW", dim);
  ui.text(left + 63, 228, 13, "MODEL", dim);
  if (g.depot) {
    ui.text(w - 444, 228, 13, "NUMBER", dim);
    ui.text(w - 341, 228, 13, "REGISTRATION", dim);
    ui.text(w - 207, 228, 13, "IN SERVICE", dim);
  } else
    ui.text(w - 207, 228, 13, "WEIGHT", dim);
  clamp_scroll(first, body_rows, h - 348, 55, g.members.size());
  for (Index i = first;
       i < g.members.size() && i < first + static_cast<Index>(body_rows); ++i) {
    const auto y = 254 + 55 * static_cast<float>(i - first);
    const auto index = std::to_string(i);
    const auto &member = g.members[i];
    const auto &b = buttons.emplace_back(Button{
        left, y, w - left - 27, 54, [this, i, index, name] {
          const auto &g = draft.ai.groups[group];
          const auto &m = g.members[i];
          auto value = name + " " + index + " " + quoted_name(m.file) + " ";
          if (g.depot) {
            value += quoted_name(m.number) + " " + quoted_name(m.plate) + " " +
                     quoted_name(m.paint) + " " +
                     (m.first ? std::to_string(m.first) : "-") + " " +
                     (m.last ? std::to_string(m.last) : "-");
            dialog_open(Dialog::Command, "Edit depot vehicle",
                        "Use a model, number, plate, paint and inclusive "
                        "availability dates.",
                        "replace-bus " + value);
          } else
            dialog_open(
                Dialog::Command, "Edit weighted vehicle",
                "Enter the model path and selection weight from 1 to 10,000.",
                "replace-member " + value + std::to_string(m.weight));
        }});
    ui.box(left, y, w - left - 27, 54,
           b.contains(px, py) ? rgb(0xd6ebe8) : paper);
    ui.text(left + 10, y + 17, 14, index, dim, 47);
    const auto model = member.file.substr(member.file.find_last_of("/\\") + 1);
    ui.text(left + 63, y + 6, 15, model, ink, w - left - (g.depot ? 512 : 280));
    ui.text(left + 63, y + 29, 13, member.file, dim,
            w - left - (g.depot ? 416 : 282));
    if (g.depot) {
      ui.text(w - 444, y + 6, 14, member.number, ink, 100);
      ui.text(w - 341, y + 6, 14, member.plate.empty() ? "—" : member.plate,
              ink, 126);
      ui.text(w - 341, y + 29, 13,
              member.paint.empty() ? "Default paint" : member.paint, dim, 126);
      ui.text(w - 207, y + 6, 13,
              member.first ? std::to_string(member.first) : "Any start", accent,
              120);
      ui.text(w - 207, y + 29, 13,
              member.last ? std::to_string(member.last) : "Any end", dim, 120);
    } else
      ui.text(w - 207, y + 17, 15, std::to_string(member.weight), accent);
    button(w - 79, y + 11, 40, 31, "−", [this, name, index] {
      execute("remove-member " + name + " " + index);
    });
  }
  if (g.members.empty())
    ui.text(left, 268, 15, "Choose + Vehicle to populate this group.", dim,
            w - left - 26);
  ui.text(left, h - 68, 13,
          "Select a row to change its model or availability. Use YYYYMMDD for "
          "dates.",
          dim, w - left - 27);
}

void Workbench::diagnostics() {
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  const auto errors = std::count_if(issues.begin(), issues.end(),
                                    [](const auto &x) { return x.error; });
  ui.text(left, 149, 23, errors ? "Review required" : "Ready to publish",
          errors ? danger : accent);
  ui.text(left, 183, 15,
          std::to_string(errors) + " errors   ·   " +
              std::to_string(issues.size() - static_cast<Index>(errors)) +
              " warnings",
          dim);
  button(w - 243, 144, 216, 34, "Export definitions…", [this] {
    dialog_open(Dialog::Export, "Export timetable",
                "Choose a new folder outside the installation.", "TTData");
  });
  clamp_scroll(first, body_rows, h - 322, 67, issues.size());
  for (Index i = first;
       i < issues.size() && i < first + static_cast<Index>(body_rows); ++i) {
    const auto &item = issues[i];
    const auto y = 228 + 67 * static_cast<float>(i - first);
    ui.box(left, y, w - left - 27, 61, paper, 5);
    ui.box(left, y + 6, 4, 49, item.error ? danger : warning, 2);
    ui.text(left + 16, y + 8, 15, item.source, item.error ? danger : warning,
            w - left - 54);
    ui.text(left + 16, y + 33, 14, item.message, ink, w - left - 54);
  }
  if (issues.empty()) {
    ui.box(left, 227, w - left - 27, 145, paper, 8);
    ui.text(left + 20, 246, 17, "All definitions passed timetable checks.",
            ink);
    ui.text(left + 20, 281, 15,
            "Try the service in the simulator to verify lane continuity and "
            "vehicle clearance.",
            dim, w - left - 68);
    if (!options.file.empty() && !draft.lines.empty()) {
      const auto launch = "--timetable-project " +
                          quoted_name(options.file.string()) + " --schedule " +
                          quoted_name(draft.lines[line].name + ".ttl") +
                          " --match-trip";
      ui.text(left + 20, 323, 14, launch, accent, w - left - 68);
    }
  }
}

void Workbench::plot() {
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  ensure_plot();
  if (!diagram) {
    ui.text(left, 166, 23, "No space-time diagram", ink);
    ui.text(left, 215, 15,
            plot_error.empty() ? "Create a line with at least one departure."
                               : plot_error,
            dim, w - left - 27);
    return;
  }
  const auto &view = *diagram;
  ui.text(left, 142, 20, view.title, ink, w - left - 309);
  ui.text(left, 177, 14,
          std::to_string(view.runs.size()) + " departures   ·   " +
              std::to_string(view.rows.size()) + " stations   ·   " +
              std::to_string(view.omitted) + " omitted trips   ·   " +
              std::to_string(view.unmatched) + " unmatched stops",
          dim, w - left - 39);
  button(w - 289, 140, 43, 33, "−", [this] {
    zoom = std::max(1.f, zoom / 2);
    offset = std::min(offset, 1.f - 1.f / zoom);
  });
  button(w - 239, 140, 45, 33, "+",
         [this] { zoom = std::min(32.f, zoom * 2); });
  button(
      w - 187, 140, 160, 33, "Save diagram…",
      [this] {
        dialog_open(Dialog::Diagram, "Export space-time diagram",
                    "Choose a fresh .svg path outside the installation.",
                    "service.svg");
      },
      true);
  float start = std::numeric_limits<float>::max(), end = 0;
  for (const auto &run : view.runs)
    for (const auto &call : run.calls) {
      start = std::min(start, call.arrival);
      end = std::max(end, call.departure);
    }
  const float frame_start = 300 * std::floor(start / 300),
              frame_end = 300 * std::ceil(end / 300);
  const float span = std::max(300.f, frame_end - frame_start);
  start = frame_start + offset * span;
  end = start + span / zoom;
  const float x0 = left + 201, x1 = w - 68, y0 = 272;
  clamp_scroll(first, body_rows, h - y0 - 98, 24, view.rows.size());
  const auto last =
      std::min(first + static_cast<Index>(body_rows), view.rows.size()) - 1;
  const float y1 = h - 106;
  const auto x = [&](float t) {
    return x0 + (t - start) * (x1 - x0) / (end - start);
  };
  const auto y = [&](Index i) {
    const auto count = static_cast<float>(std::max<Index>(1, last - first));
    const auto distance =
        std::max(1.f, view.rows[last].metres - view.rows[first].metres);
    const auto u = (view.rows[i].metres - view.rows[first].metres) / distance;
    return y0 + static_cast<float>(i - first) * 21 + u * (y1 - y0 - 21 * count);
  };
  const auto cell = [&] {
    for (float d : {60.f, 120.f, 300.f, 600.f, 900.f, 1800.f, 3600.f, 7200.f,
                    10800.f, 21600.f})
      if ((x1 - x0) * d / (end - start) > 68)
        return d;
    return 43200.f;
  }();
  ui.box(left, 209, w - left - 27, h - 274, paper, 8);
  ui.text(left + 16, 227, 13, "SERVICE DAY", dim);
  for (float t = cell * std::ceil(start / cell); t <= end; t += cell) {
    ui.line(x(t), y0, x(t), y1, line_color);
    ui.text(x(t) - 18, 227, 13, clock_label(t).substr(0, 5), dim);
    ui.text(x(t) - 18, y1 + 10, 13, clock_label(t).substr(0, 5), dim);
  }
  for (Index i = first; i <= last; ++i) {
    ui.text(left + 16, y(i) - 8, 13, view.rows[i].name, ink, 162);
    ui.line(x0, y(i), x1, y(i), line_color);
  }
  static constexpr std::array colors{rgb(0x087767), rgb(0xcb5c18),
                                     rgb(0x4756aa), rgb(0x25516d),
                                     rgb(0x9c3b74)};
  std::string hover;
  for (const auto &run : view.runs) {
    const auto color = colors[run.tour % colors.size()];
    for (Index i = 0; i < run.calls.size(); ++i) {
      const auto &point = run.calls[i];
      if (point.row < first || point.row > last)
        continue;
      const auto v = y(point.row);
      if (i) {
        const auto &prior = run.calls[i - 1];
        if (prior.row >= first && prior.row <= last && point.arrival >= start &&
            prior.departure <= end) {
          const auto before = prior.departure, now = point.arrival;
          const auto dt = now - before;
          const auto a =
              dt > .01f ? std::clamp((start - before) / dt, 0.f, 1.f) : 0;
          const auto b =
              dt > .01f ? std::clamp((end - before) / dt, 0.f, 1.f) : 1;
          const auto u = y(prior.row);
          const auto from = [&](float f) {
            return x(std::lerp(before, now, f));
          };
          if (point.sequence == prior.sequence + 1)
            ui.line(from(a), std::lerp(u, v, a), from(b), std::lerp(u, v, b),
                    color, 1.65f);
          else
            for (float k = 0; k < 1; k += .2f) {
              const auto lo = std::lerp(a, b, k), hi = std::lerp(a, b, k + .1f);
              ui.line(from(lo), std::lerp(u, v, lo), from(hi),
                      std::lerp(u, v, hi), color, 1.4f);
            }
        }
      }
      if (point.departure < start || point.arrival > end)
        continue;
      const auto a = x(std::max(start, point.arrival)),
                 b = x(std::min(end, point.departure));
      if (b - a > 1)
        ui.line(a, v, b, v, color, 4);
      ui.box(a - 3, v - 3, 6, 6, color, 3);
      if (point.stopping == 2)
        ui.box(a - 1.5f, v - 1.5f, 3, 3, paper, 1.5f);
      if (px >= a - 5 && px <= b + 5 && std::abs(py - v) < 6)
        hover = run.name + "   ·   " + view.rows[point.row].name + "   ·   " +
                clock_label(point.arrival) + " – " +
                clock_label(point.departure);
    }
  }
  ui.text(left, h - 57, 13,
          hover.empty() ? "Wheel scrolls stations   ·   Shift + wheel pans "
                          "time   ·   Hover a stop for details"
                        : hover,
          hover.empty() ? dim : accent, w - left - 27);
}

void Workbench::modal() {
  buttons.clear();
  auto &ui = display.ui;
  const auto w = static_cast<float>(display.width),
             h = static_cast<float>(display.height);
  const auto width = std::min(w - 90, 795.f),
             height = dialog == Dialog::Help      ? 437.f
                      : dialog == Dialog::Confirm ? 184.f
                                                  : 245.f;
  const auto x = (w - width) / 2, y = (h - height) / 2;
  ui.box(0, 0, w, h, rgb(0x071d2b, .65f));
  ui.box(x, y, width, height, paper, 11);
  ui.text(x + 25, y + 22, 22, title, ink, width - 52);
  ui.text(x + 25, y + 61, 15, hint, dim, width - 52);
  if (typing()) {
    ui.box(x + 25, y + 99, width - 50, 47, ghost, 6);
    ui.box(x + 25, y + 144, width - 50, 2, accent);
    const auto previous = input.substr(0, caret);
    const auto text = from_utf8(previous);
    const auto count = static_cast<Index>((width - 81) / 12);
    auto cut = text.size() > count ? text.size() - count : 0;
    if (cut && text[cut] >= 0xdc00 && text[cut] <= 0xdfff)
      ++cut;
    std::string body = to_utf8(std::u16string_view(text).substr(cut));
    body += "│";
    body += input.substr(caret);
    ui.text(x + 36, y + 111, 17, body, ink, width - 73);
    if (failed)
      ui.text(x + 26, y + 156, 13, status, danger, width - 53);
  }
  if (dialog == Dialog::Help) {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 10>
        help{{{"1  2  3  4  5  6",
               "Tours, Trips, Diagram, Checks, Tracks and Fleet"},
              {"Ctrl K", "Open a new edit command"},
              {"Ctrl Z / Ctrl Y", "Undo or redo an edit"},
              {"Ctrl S", "Save the current project"},
              {"Wheel", "Scroll tours or rows under the pointer"},
              {"Shift + wheel", "Pan the diagram after zooming in"},
              {"Enter / Esc", "Apply or cancel a command"},
              {"Left / Right", "Move through the edit field"},
              {"Ctrl A / Ctrl V", "Clear the field or paste one line"},
              {"Edit example", "timing Express 0 2 180 195 stop"}}};
    for (Index i = 0; i < help.size(); ++i) {
      const auto top = y + 69 + 29 * static_cast<float>(i);
      ui.text(x + 26, top, 15, std::string(help[i].first), accent);
      ui.text(x + 225, top, 15, std::string(help[i].second), ink, width - 247);
    }
  }
  const auto bottom = y + height - 55;
  if (dialog == Dialog::Confirm) {
    button(
        x + width - 300, bottom, 123, 35, "Keep editing", [this] { escape(); },
        true);
    button(x + width - 168, bottom, 140, 35, "Discard edits",
           [this] { running = false; });
  } else {
    if (dialog != Dialog::Help)
      button(x + width - 210, bottom, 84, 35, "Cancel", [this] { escape(); });
    button(
        x + width - 119, bottom, 94, 35,
        dialog == Dialog::Help      ? "Back"
        : dialog == Dialog::Command ? "Apply"
                                    : "Save",
        [this] { accept(); }, true);
  }
}

render::Frame &Workbench::frame(int width, int height) {
  display = {};
  display.width = width;
  display.height = height;
  buttons.clear();
  auto &ui = display.ui;
  const auto w = static_cast<float>(width), h = static_cast<float>(height);
  ui.box(0, 0, w, h, bg);
  if (width < 936 || height < 585) {
    ui.text(18, 18, 15, "Enlarge this window to edit the timetable.", ink,
            w - 36);
    if (dialog != Dialog::None)
      modal();
    return display;
  }
  side();
  ui.box(rail, 0, w - rail, 119, paper);
  ui.text(left, 16, 20, draft.base().map_folder.filename().string(), ink,
          w - left - 354);
  const auto project =
      options.file.empty() ? "New project" : options.file.filename().string();
  ui.text(left, 44, 14,
          project + (dirty() ? "   •   Unsaved" : "") + "   /   " +
              date_label(draft.service_date()),
          dim, w - left - 354);
  button(
      w - 353, 20, 74, 34, "Undo",
      past.empty() ? std::function<void()>{} : [this] { undo(); });
  button(
      w - 272, 20, 74, 34, "Redo",
      future.empty() ? std::function<void()>{} : [this] { undo(true); });
  button(w - 191, 20, 92, 34, "Save", [this] { save(); }, true);
  button(w - 92, 20, 65, 34, "Help", [this] { help(); });
  constexpr std::array<std::string_view, 6> tabs{"Tours",  "Trips",  "Diagram",
                                                 "Checks", "Tracks", "Fleet"};
  const float tab_width = std::min(116.f, (w - left - 18) / 6);
  for (Index i = 0; i < tabs.size(); ++i) {
    const auto which = static_cast<Page>(i);
    const auto x = left + tab_width * static_cast<float>(i);
    auto &b = buttons.emplace_back(
        Button{x, 72, tab_width - 5, 46, [this, which] { page(which); }});
    const bool active = which == options.page;
    const auto label =
        std::string(tabs[i]) +
        (which == Page::Checks ? "   " + std::to_string(issues.size()) : "");
    ui.text(x, 82, 17, label, active ? accent : ink, tab_width - 6);
    if (active || b.contains(px, py))
      ui.box(x, 115, 94, 3, active ? accent : ghost);
  }
  switch (options.page) {
  case Page::Tours:
    tours();
    break;
  case Page::Trips:
    trips();
    break;
  case Page::Diagram:
    plot();
    break;
  case Page::Checks:
    diagnostics();
    break;
  case Page::Tracks:
    tracks();
    break;
  case Page::Fleet:
    fleet();
    break;
  }
  ui.box(rail, h - 38, w - rail, 38, paper);
  ui.text(left, h - 28, 14, status, failed ? danger : dim, w - left - 22);
  if (dialog != Dialog::None)
    modal();
  return display;
}

} // namespace openbus::timetable
