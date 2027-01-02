#include "start_screen.hpp"

#include "data_reader.hpp"
#include "dialog.hpp"
#include "driver_cards.hpp"
#include "situation/situation.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace openbus::app {
namespace {
using Index = std::size_t;
using dialog::Rect;
constexpr float base_width = 1000, base_height = 760;
constexpr Index map_rows = 14, situation_rows = 9;
constexpr float list_step = 32;
constexpr Rect map_box{530, 116, 438, 40}, driver_box{116, 116, 352, 40};
constexpr Rect map_list{530, 156, 438, map_rows * list_step},
    saved_list{530, 216, 438, situation_rows * list_step};
constexpr Rect audit_button{530, 168, 215, 36},
    editor_button{753, 168, 215, 36};
constexpr Rect audit_close{790, 696, 178, 44}, audit_prev{32, 696, 130, 44},
    audit_next{170, 696, 130, 44};
constexpr Index audit_rows = 20;
constexpr Rect audit_results{32, 302, 936, 374};
constexpr float audit_text_width = audit_results.w - 20;
constexpr float audit_text_size = 14;
constexpr std::array<Rect, 3> choices{
    {{32, 440, 436, 36}, {32, 482, 436, 36}, {32, 524, 436, 36}}};
constexpr std::array<Rect, 2> drivers{
    {{116, 164, 172, 36}, {296, 164, 172, 36}}};
constexpr std::array<Rect, 2> dates{{{32, 304, 436, 36}, {32, 346, 436, 36}}};
constexpr std::array<Rect, 4> bottom{{{700, 696, 268, 44},
                                      {298, 696, 128, 44},
                                      {162, 696, 128, 44},
                                      {32, 696, 122, 44}}};
constexpr Rect memo_time{32, 575, 436, 90}, memo_map{530, 534, 438, 130};
constexpr float line_height = 20;
constexpr Index line_count(Rect r) {
  return static_cast<Index>((r.h - 10) / line_height);
}
struct Layout : dialog::Layout {
  Layout(int w, int h) : dialog::Layout(w, h, base_width, base_height, 0) {}
};
Index cycle(Index current, int delta, Index count) {
  if (!count)
    return 0;
  auto n = static_cast<int>(count);
  return static_cast<Index>((static_cast<int>(current) + n + delta % n) % n);
}
Index first(Index cursor, Index count, Index rows) {
  if (count <= rows || cursor < rows / 2)
    return 0;
  return std::min(cursor - rows / 2, count - rows);
}
std::vector<std::string> wrap(std::string_view text) {
  // Approximate proportional advances while preserving UTF-8 word boundaries.
  std::vector<std::string> lines;
  std::istringstream input{std::string(text)};
  for (std::string line; std::getline(input, line);) {
    std::istringstream words(line);
    std::string row;
    float width = 0;
    for (std::string word; words >> word;) {
      float add = 0;
      for (const auto c : from_utf8(word))
        add +=
            std::u16string_view(u"ilsjtfr.!,:'").find(c) !=
                    std::u16string_view::npos
                ? 4.f
            : std::u16string_view(u"MW@mw").find(c) != std::u16string_view::npos
                ? 10.f
                : 7.f;
      if (width != 0.f && width + add + 4 > 350) {
        lines.push_back(std::move(row));
        row = {};
        width = 0;
      }
      if (width != 0.f) {
        row += ' ';
        width += 4;
      }
      // A single file path can exceed the entire memo. Keep UTF-8 intact.
      if (add > 350) {
        for (std::size_t i = 0; i < word.size();) {
          auto end = i + 1;
          while (end < word.size() &&
                 (static_cast<unsigned char>(word[end]) & 0xc0) == 0x80)
            ++end;
          if (width + 10 > 350) {
            lines.push_back(std::move(row));
            row.clear();
            width = 0;
          }
          row.append(word, i, end - i);
          width += 10;
          i = end;
        }
      } else {
        row += word;
        width += add;
      }
    }
    lines.push_back(std::move(row));
  }
  return lines;
}
std::string describe(const fs::path &file) {
  data::Reader input(file);
  std::string tag, value;
  while (input.tag(tag))
    if (tag == "[description]") {
      for (auto line = input.text(); key(line) != "[end]";
           line = input.text()) {
        if (!value.empty())
          value += '\n';
        value += line;
        if (value.size() > 65536)
          break;
      }
      break;
    }
  return value;
}

struct Form : dialog::Form {
  explicit Form(render::Frame &f)
      : dialog::Form(f, base_width, base_height, 0) {}

  void picture(Rect r, const fs::path &asset) const {
    if (!asset.empty())
      ui.picture(left(r.x), top(r.y), left(r.x + r.w) - left(r.x),
                 top(r.y + r.h) - top(r.y), asset);
  }
  void combo(Rect r, const std::string &value, bool active) const {
    frame(r, active ? theme::accent : theme::line, theme::well);
    label(r.x + 12, r.y + 9, value, r.w - 56, theme::text, 18);
    // A geometric chevron also works with fonts that lack the symbol.
    const float cx = left(r.x + r.w - 20), cy = top(r.y + r.h * .5f);
    const float stroke = std::max(1.f, scale * 1.75f);
    for (float side : {-1.f, 1.f})
      ui.line(cx + side * 6 * scale, cy - 3 * scale, cx, cy + 3 * scale,
              theme::muted, stroke);
  }
  void choice(Rect r, std::string title, bool hot, bool chosen,
              bool enabled = true) const {
    fill(r, chosen ? theme::active : hot ? theme::hover : theme::row);
    if (hot && enabled)
      fill({r.x, r.y, 3, r.h}, theme::accent);
    // Use a filled centre as well as color to distinguish the selected choice.
    const float cx = left(r.x + 20), cy = top(r.y + r.h * .5f);
    const auto dot = [&](float radius, render::Color color) {
      const float size = radius * scale;
      ui.box(cx - size, cy - size, size * 2, size * 2, color, size);
    };
    dot(8, chosen ? theme::accent : theme::disabled);
    dot(6.5f, theme::well);
    if (chosen)
      dot(4, theme::accent);
    label(r.x + 42, r.y + 8, std::move(title), r.w - 52,
          enabled ? theme::text : theme::disabled, 16);
  }
  void memo(Rect r, std::string_view value, Index row,
            render::Color color = theme::muted) const {
    const auto lines = wrap(value);
    const auto visible = line_count(r);
    if (lines.size() > visible) {
      row = std::min(row, lines.size() - visible);
      const auto step = r.h / static_cast<float>(lines.size());
      fill({r.x + r.w - 6, r.y, 6, r.h}, theme::control);
      fill({r.x + r.w - 6, r.y + step * static_cast<float>(row), 6,
            step * static_cast<float>(visible)},
           theme::muted);
    } else
      row = 0;
    for (Index i = row; i < std::min(row + visible, lines.size()); ++i)
      label(r.x, r.y + 4 + line_height * static_cast<float>(i - row), lines[i],
            r.w - 22, color);
  }
};
} // namespace

StartScreen::StartScreen(const Content &c,
                         const std::vector<std::string> &names, Index index,
                         const Options &o)
    : content(c), maps(names), language(o.language) {
  set_driver(o);
  select(index);
  if (o.explicit_time || o.specified.contains("--date"))
    date_edit = true;
  if (!o.timetable_project.empty() || !o.project_file.empty() ||
      o.explicit_trip || o.match_trip)
    choice = Mode::Service;
}
void StartScreen::set_driver(const Options &o) {
  driver = o.card ? o.card->name : o.driver;
  portrait.clear();
  personal = o.card ? o.card->portrait : nullptr;
  if (driver.empty())
    driver = "Local driver";
  else if (!o.card &&
           key(platform::utf8(platform::path(driver).extension())) == ".odr") {
    try {
      const auto data = driver::Original::load(content, platform::path(driver));
      driver = data.name;
      auto photo = data.file;
      photo.replace_extension(".bmp");
      if (auto file = content.find(photo); !file.empty())
        portrait = file;
    } catch (const std::exception &) {
      driver = platform::utf8(platform::path(driver).stem());
    }
  }
}
void StartScreen::inventory() {
  if (!scanned) {
    for (const auto &path : situation::list(content)) {
      if (key(platform::utf8(path.filename())) == "laststn.osn")
        continue;
      try {
        const auto entry = situation::load(content, path, language, {{}, true});
        files.push_back(
            {path,
             entry.name.empty() ? platform::utf8(path.stem()) : entry.name,
             entry.description, platform::utf8(entry.map.filename()),
             entry.date, entry.time});
      } catch (const std::exception &) {
      } // The full situations page reports malformed files.
    }
    scanned = true;
  }
  on_map.clear();
  for (Index i = 0; i < files.size(); ++i)
    if (key(files[i].map) == key(maps.at(map_index)))
      on_map.push_back(i);
  select_file(0);
}
void StartScreen::select(Index index) {
  map_index = index;
  cursor = index;
  const auto folder = map_folder(content, maps.at(index));
  picture = content.find(folder, "picture.jpg");
  if (picture.empty())
    picture = content.find(folder, "picture.bmp");
  description.clear();
  description_top = time_top = 0;
  for (const auto &file :
       {"global_" + language + ".dsc", std::string("global_ENG.dsc"),
        std::string("global.cfg")}) {
    if (auto path = content.find(folder, file); !path.empty()) {
      try {
        description = describe(path);
      } catch (const std::exception &) {
      }
      if (!description.empty())
        break;
    }
  }
  last.reset();
  if (auto path = content.find(folder, "laststn.osn"); !path.empty())
    try {
      const auto entry = situation::load(content, path, language);
      if (entry.vehicle && !entry.vehicle->bus.empty() && !entry.map.empty() &&
          key(maps.at(index)) == key(platform::utf8(entry.map.filename())))
        last = File{path,           entry.name, entry.description,
                    maps.at(index), entry.date, entry.time};
    } catch (const std::exception &) {
    }
  if (!last && choice == Mode::Last)
    choice = Mode::Service;
  inventory();
  if (choice == Mode::Situation && on_map.empty())
    choice = Mode::Service;
}
void StartScreen::select_file(Index i) {
  selected = i;
  time_top = 0;
}
const StartScreen::File *StartScreen::current() const {
  if (choice == Mode::Last && last)
    return &*last;
  if (choice == Mode::Situation && selected < on_map.size())
    return &files[on_map[selected]];
  return nullptr;
}
fs::path StartScreen::situation() const {
  const auto *record = current();
  return record ? record->path : fs::path{};
}
void StartScreen::set_mode(Mode next) {
  if ((next == Mode::Last && !last) ||
      (next == Mode::Situation && on_map.empty()))
    return;
  choice = next;
  time_top = 0;
}

void StartScreen::move(int delta) {
  if (audit_visible) {
    audit_scroll(delta);
    return;
  }
  if (drop == Drop::Map)
    cursor = cycle(cursor, delta, maps.size());
  else if (focus == Control::Situations && !on_map.empty())
    select_file(cycle(selected, delta, on_map.size()));
  else
    tab(delta);
}
void StartScreen::tab(int delta) {
  if (audit_visible) {
    audit_scroll(delta * static_cast<int>(audit_rows));
    return;
  }
  drop = Drop::None;
  focus = static_cast<Control>(cycle(static_cast<Index>(focus), delta,
                                     static_cast<Index>(Control::Count)));
  if ((focus == Control::Saved && on_map.empty()) ||
      (focus == Control::Latest && !last) ||
      (focus == Control::Situations &&
       (choice != Mode::Situation || on_map.empty())))
    tab(delta < 0 ? -1 : 1);
}
void StartScreen::change(int delta) {
  if (audit_visible) {
    audit_scroll(delta * static_cast<int>(audit_rows));
    return;
  }
  if (drop == Drop::Map) {
    move(delta);
    return;
  }
  if (focus == Control::Map)
    select(cycle(map_index, delta, maps.size()));
  else if (focus == Control::Situations) {
    if (!on_map.empty())
      select_file(cycle(selected, delta, on_map.size()));
    focus = Control::Saved;
  } else if (focus >= Control::Latest && focus <= Control::Saved) {
    auto next = static_cast<Index>(focus) - static_cast<Index>(Control::Latest);
    do {
      next = cycle(next, delta < 0 ? -1 : 1, 3);
    } while ((next == 0 && !last) || (next == 2 && on_map.empty()));
    focus = static_cast<Control>(static_cast<Index>(Control::Latest) + next);
    set_mode(static_cast<Mode>(next));
  } else if (focus == Control::Date || focus == Control::UseDate) {
    focus = focus == Control::UseDate ? Control::Date : Control::UseDate;
  } else
    focus =
        static_cast<Control>(cycle(static_cast<Index>(focus) % 4, delta, 4));
}
void StartScreen::hover(float x, float y, int w, int h) {
  Layout layout(w, h);
  mx = (x - layout.x) / layout.scale;
  my = (y - layout.y) / layout.scale;
}
bool StartScreen::click(float x, float y, int w, int h) {
  hover(x, y, w, h);
  auto hit = [&](Rect rect) { return rect.contains(mx, my); };
  if (audit_visible) {
    if (hit(audit_close))
      back();
    else if (hit(audit_prev))
      audit_scroll(-static_cast<int>(audit_rows));
    else if (hit(audit_next))
      audit_scroll(static_cast<int>(audit_rows));
    return false;
  }
  if (drop == Drop::Map) {
    const auto i = first(cursor, maps.size(), map_rows);
    if (hit(map_list)) {
      const auto next = i + static_cast<Index>((my - map_list.y) / list_step);
      if (next < maps.size() && next < i + map_rows)
        select(next);
    }
    drop = Drop::None;
    focus = Control::Start;
    return false;
  }
  if (hit(map_box)) {
    focus = Control::Map;
    cursor = map_index;
    drop = Drop::Map;
    return false;
  }
  if (hit(audit_button)) {
    focus = Control::Audit;
    return true;
  }
  if (hit(editor_button)) {
    focus = Control::MapEditor;
    return true;
  }
  for (Index i = 0; i < choices.size(); ++i)
    if (hit(choices[i])) {
      set_mode(static_cast<Mode>(i));
      focus = Control::Start;
      return false;
    }
  if (choice == Mode::Situation && hit(saved_list)) {
    const auto i = first(selected, on_map.size(), situation_rows) +
                   static_cast<Index>((my - saved_list.y) / list_step);
    if (i < on_map.size())
      select_file(i);
    focus = Control::Start;
    return false;
  }
  if (hit(driver_box) || hit(drivers[0])) {
    focus = Control::Personnel;
    return true;
  }
  if (hit(drivers[1])) {
    focus = Control::Create;
    return true;
  }
  if (hit(dates[0])) {
    focus = Control::Date;
    return true;
  }
  if (hit(dates[1])) {
    date_edit = false;
    focus = Control::Start;
    return false;
  }
  if (hit(memo_time) || hit(memo_map)) {
    const auto r = hit(memo_time) ? memo_time : memo_map;
    if (mx >= r.x + r.w - 20)
      scroll(my < r.y + r.h * .5f ? -1 : 1);
    return false;
  }
  for (Index n = 0; n < bottom.size(); ++n)
    if (hit(bottom[n])) {
      focus = static_cast<Control>(n);
      return true;
    }
  return false;
}
bool StartScreen::back() {
  if (audit_visible) {
    if (!audit_pending())
      audit_visible = false;
    return true;
  }
  if (drop == Drop::None)
    return false;
  drop = Drop::None;
  return true;
}
void StartScreen::scroll(int delta, std::string_view message) {
  if (audit_visible) {
    audit_scroll(delta);
    return;
  }
  if (drop == Drop::Map) {
    move(delta);
    return;
  }
  if (memo_map.contains(mx, my) || memo_time.contains(mx, my)) {
    auto &pos = memo_map.contains(mx, my) ? description_top : time_top;
    const bool map = memo_map.contains(mx, my);
    const auto record = current();
    const auto lines = wrap(map                ? description
                            : !message.empty() ? message
                            : record ? record->name + "\n" + record->description
                                     : "")
                           .size();
    const auto shown = line_count(map ? memo_map : memo_time);
    pos = static_cast<Index>(std::clamp(
        static_cast<int>(pos) + delta, 0,
        std::max(0, static_cast<int>(lines) - static_cast<int>(shown))));
  } else if (choice == Mode::Situation && saved_list.contains(mx, my)) {
    if (!on_map.empty())
      select_file(cycle(selected, delta, on_map.size()));
  } else
    select(cycle(map_index, delta, maps.size()));
}
StartScreen::Action StartScreen::activate() {
  if (audit_visible) {
    back();
    return Action::None;
  }
  if (drop == Drop::Map) {
    select(cursor);
    drop = Drop::None;
    focus = Control::Start;
    return Action::None;
  }
  switch (focus) {
  case Control::Options:
    return Action::Settings;
  case Control::Tutorials:
    return Action::Lessons;
  case Control::Quit:
    return Action::Quit;
  case Control::Map:
    drop = Drop::Map;
    cursor = map_index;
    return Action::None;
  case Control::MapEditor:
    return Action::MapEditor;
  case Control::Audit:
    begin_audit();
    return Action::None;
  case Control::Latest:
    set_mode(Mode::Last);
    break;
  case Control::Fresh:
    set_mode(Mode::Service);
    break;
  case Control::Saved:
    set_mode(Mode::Situation);
    break;
  case Control::Personnel:
  case Control::Driver:
    return Action::Drivers;
  case Control::Create:
    return Action::NewDriver;
  case Control::Date:
    focus = Control::Start;
    return Action::Conditions;
  case Control::UseDate:
    date_edit = false;
    break;
  case Control::Start:
  case Control::Situations:
    return current()                   ? Action::Open
           : choice == Mode::Situation ? Action::Scenarios
                                       : Action::Service;
  case Control::Count:
    break;
  }
  focus = Control::Start;
  return Action::None;
}
std::pair<std::chrono::year_month_day, float>
StartScreen::displayed_time(const Options &settings) const {
  if (const auto *record = current(); record && !date_edit)
    return {record->date, record->time};
  return {settings.date, settings.time};
}
void StartScreen::draw(render::Frame &frame, const Options &settings,
                       const std::string &message) const {
  if (audit_visible) {
    draw_audit(frame);
    return;
  }
  Form form(frame);
  frame.ui.box(0, 0, form.screen_width, form.screen_height, theme::canvas);
  form.fill({0, 0, base_width, base_height}, theme::surface);
  form.fill({0, 0, base_width, 64}, theme::row);
  form.label(32, 13, "OpenBus", 152, theme::text, 30);
  form.label(194, 22, "Start a journey", 250, theme::muted, 18);
  form.label(510, 24,
             "Tab    Move focus        ← →    Change        Enter    Select",
             458, theme::muted, 15, dialog::Align::Right);
  form.fill({499, 84, 1, 574}, theme::line);
  form.fill({32, 218, 436, 1}, theme::line);
  form.fill({32, 400, 436, 1}, theme::line);
  form.fill({32, 676, 936, 1}, theme::line);

  const auto hot = [&](Control control, Rect r) {
    return focus == control || (drop == Drop::None && r.contains(mx, my));
  };
  form.label(32, 82, "Driver", 426, theme::text, 20);
  constexpr Rect photo{32, 116, 66, 84};
  if (personal) {
    fs::path path = ":startup/portrait";
    frame.images[path] = personal;
    form.picture(photo, path);
  } else if (!portrait.empty()) {
    form.picture(photo, portrait);
  } else {
    form.fill(photo, theme::control);
    theme::driver_placeholder(frame.ui, form.left(photo.x),
                              form.top(photo.y + 9), photo.w * form.scale);
  }
  form.combo(driver_box, driver, hot(Control::Driver, driver_box));
  form.button(drivers[0], "Driver cards", hot(Control::Personnel, drivers[0]));
  form.button(drivers[1], "New driver", hot(Control::Create, drivers[1]));

  const auto *record = current();
  const auto [date, time] = displayed_time(settings);
  form.label(32, 234, "Departure", 435, theme::text, 20);
  form.label(32, 267, display_date(date), 195, theme::text, 19);
  form.label(262, 267, clock_string(time), 206, theme::text, 19,
             dialog::Align::Right);
  form.choice(dates[0], "Choose date and time", hot(Control::Date, dates[0]),
              date_edit);
  form.choice(dates[1],
              record ? "Use saved date and time" : "Use service defaults",
              hot(Control::UseDate, dates[1]), !date_edit);

  form.label(32, 410, "Journey", 436, theme::text, 20);
  const std::array names{"Resume last journey on this map",
                         "Choose vehicle and service",
                         "Load a saved situation"};
  for (Index i = 0; i < choices.size(); ++i) {
    if (i == 2 && on_map.empty())
      continue;
    const auto cmd =
        static_cast<Control>(static_cast<Index>(Control::Latest) + i);
    form.choice(choices[i], names[i], hot(cmd, choices[i]),
                static_cast<Index>(choice) == i, i != 0 || last.has_value());
  }

  form.label(530, 82, "Map", 438, theme::text, 20);
  form.combo(map_box, maps[map_index],
             hot(Control::Map, map_box) || drop == Drop::Map);
  form.button(audit_button, "Check map assets",
              hot(Control::Audit, audit_button));
  form.button(editor_button, "Map editor",
              hot(Control::MapEditor, editor_button));
  if (choice == Mode::Situation) {
    form.fill(saved_list, theme::well);
    const auto start = first(selected, on_map.size(), situation_rows);
    for (Index i = start; i < std::min(start + situation_rows, on_map.size());
         ++i) {
      const float y = saved_list.y + list_step * static_cast<float>(i - start);
      const bool active = selected == i;
      if (active || i % 2 == 0)
        form.fill({saved_list.x, y, saved_list.w, list_step},
                  active ? theme::accent : theme::row);
      form.label(540, y + 6, files[on_map[i]].name, 414,
                 active ? theme::ink : theme::text, 16);
    }
    if (on_map.empty())
      form.center(saved_list, "No saved situations for this map", theme::muted);
  } else if (!picture.empty()) {
    form.picture(saved_list, picture);
  } else {
    form.fill(saved_list, theme::well);
    form.center(saved_list, "Map preview unavailable", theme::muted);
  }
  form.label(530, 506, "About this map", 438, theme::text, 18);
  form.memo(memo_map,
            description.empty() ? "No map description available." : description,
            description_top);

  std::string details;
  if (record)
    details = record->name + "\n" + record->description;
  else if (choice == Mode::Situation)
    details = "Browse saved situations from all installed maps.";
  else
    details = "Choose your vehicle, paint scheme, route and departure point on "
              "the next screen.";
  if (!settings.timetable_project.empty())
    details = "Timetable project   " +
              platform::utf8(settings.timetable_project.filename());
  if (!message.empty())
    details = message;
  form.memo(memo_time, details, time_top,
            message.empty() ? theme::muted : theme::warning);

  const auto proceed = choice == Mode::Service ? "Choose service"
                       : choice == Mode::Last  ? "Resume journey"
                       : record                ? "Load situation"
                                               : "Browse situations";
  const std::array labels{proceed, "Tutorials", "Settings", "Quit"};
  for (Index i = 0; i < bottom.size(); ++i) {
    const auto r = bottom[i];
    form.button(r, labels[i], hot(static_cast<Control>(i), r), true, 17);
  }
  if (drop == Drop::Map) {
    const auto start = first(cursor, maps.size(), map_rows);
    const auto length = std::min(map_rows, maps.size());
    form.fill({map_list.x - 1, map_list.y, map_list.w + 2,
               list_step * static_cast<float>(length) + 1},
              theme::line);
    for (Index i = start; i < start + length; ++i) {
      const auto y = map_list.y + list_step * static_cast<float>(i - start);
      form.fill({map_list.x, y, map_list.w, list_step},
                cursor == i ? theme::accent : theme::well);
      form.label(map_list.x + 12, y + 6, maps[i], map_list.w - 26,
                 cursor == i ? theme::ink : theme::text, 16);
    }
  }
}
void StartScreen::begin_audit() {
  const auto folder = map_folder(content, maps.at(map_index));
  audit_top = 0;
  audit_result.reset();
  audit_lines.clear();
  audit_status = std::make_shared<AuditStatus>();
  audit_job = std::async(
      std::launch::async, [root = content, folder, status = audit_status] {
        try {
          return audit_map(
              root, folder, [&](AuditPhase phase, std::size_t checked) {
                status->checked.store(checked, std::memory_order_relaxed);
                status->phase.store(phase, std::memory_order_relaxed);
              });
        } catch (const std::exception &e) {
          MapAudit failed;
          failed.warnings.push_back(e.what());
          return failed;
        }
      });
  audit_visible = true;
}

void StartScreen::audit_scroll(int delta) {
  const auto maximum =
      audit_lines.size() > audit_rows ? audit_lines.size() - audit_rows : 0;
  audit_top =
      static_cast<Index>(std::clamp(static_cast<long long>(audit_top) + delta,
                                    0LL, static_cast<long long>(maximum)));
}

void StartScreen::draw_audit(render::Frame &frame) const {
  Form form(frame);
  frame.ui.box(0, 0, form.screen_width, form.screen_height, theme::canvas);
  form.fill({0, 0, base_width, base_height}, theme::surface);
  form.fill({0, 0, base_width, 64}, theme::row);
  form.label(32, 13, "Map asset check", 350, theme::text, 30);
  form.label(400, 22, maps[map_index], 568, theme::muted, 18,
             dialog::Align::Right);
  if (audit_job.valid() && audit_job.wait_for(std::chrono::seconds(0)) ==
                               std::future_status::ready) {
    audit_result = audit_job.get();
    const auto append = [&](std::string value, bool warning) {
      Text chars;
      try {
        chars = from_utf8(value);
      } catch (const std::invalid_argument &) {
        for (char c : value)
          chars.push_back(static_cast<unsigned char>(c) < 128
                              ? static_cast<char16_t>(c)
                              : u'?');
      }
      // Estimate proportional glyph advances at the report's font size.
      // Preserve the entire path across rows, including surrogate pairs.
      const auto advance = [](char16_t c) {
        if (std::u16string_view(u" ilIjtfr.!,:;|'").find(c) !=
            std::u16string_view::npos)
          return 4.f;
        if (c >= 0x2e80)
          return 14.f;
        if (std::u16string_view(u"MW@mw").find(c) != std::u16string_view::npos)
          return 11.f;
        if (c >= u'A' && c <= u'Z')
          return 9.f;
        return 7.f;
      };
      std::size_t start = 0;
      float width = 0;
      for (std::size_t i = 0; i < chars.size();) {
        const auto c = chars[i];
        const std::size_t units = c >= 0xd800 && c <= 0xdbff ? 2 : 1;
        const float next = advance(c);
        if (width + next > audit_text_width && i > start) {
          audit_lines.emplace_back(
              to_utf8(std::u16string_view(chars).substr(start, i - start)),
              warning);
          start = i;
          width = 0;
        }
        width += next;
        i += units;
      }
      if (start < chars.size())
        audit_lines.emplace_back(
            to_utf8(std::u16string_view(chars).substr(start)), warning);
    };
    for (const auto &issue : audit_result->missing)
      append("Missing | " + issue, false);
    for (const auto &issue : audit_result->warnings)
      append("Warning | " + issue, true);
  }
  if (!audit_result) {
    const auto stage =
        std::min(static_cast<std::size_t>(
                     audit_status->phase.load(std::memory_order_relaxed)),
                 std::size_t{3});
    constexpr std::array labels{"Checking map tiles and dependencies",
                                "Checking vehicle and human lists",
                                "Checking Chrono layers",
                                "Preparing asset report"};
    form.center({180, 240, 640, 44}, labels[stage], theme::text, 24);
    // The recursive scan discovers dependencies as it goes, so show completed
    // phases and activity within the current phase without guessing a total.
    constexpr float left = 180, segment = 157, gap = 4;
    const auto ticks = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const float motion = static_cast<float>(ticks % 1200) / 1200.f;
    for (std::size_t i = 0; i < labels.size(); ++i) {
      const float x = left + static_cast<float>(i) * (segment + gap);
      form.fill({x, 304, segment, 12},
                i < stage ? theme::accent : theme::control);
      if (i == stage)
        form.fill({x + (segment - 42) * motion, 304, 42, 12}, theme::accent);
    }
    form.center(
        {180, 332, 640, 38},
        std::to_string(audit_status->checked.load(std::memory_order_relaxed)) +
            " unique asset references found",
        theme::muted, 18);
    return;
  }
  const auto &report = *audit_result;
  form.label(32, 82, "Asset category", 400, theme::muted, 16);
  form.label(500, 82, "Total", 150, theme::muted, 16, dialog::Align::Right);
  form.label(660, 82, "Available", 150, theme::muted, 16, dialog::Align::Right);
  form.label(820, 82, "Missing", 148, theme::muted, 16, dialog::Align::Right);
  for (Index i = 0; i < report.counts.size(); ++i) {
    const float y = 108 + static_cast<float>(i) * 25;
    const auto row = report.counts[i];
    if (i % 2 == 0)
      form.fill({32, y, 936, 25}, theme::row);
    form.label(40, y + 3, audit_labels[i], 450, theme::text, 16);
    form.label(500, y + 3, std::to_string(row.total), 150, theme::text, 16,
               dialog::Align::Right);
    form.label(660, y + 3, std::to_string(row.total - row.missing), 150,
               theme::text, 16, dialog::Align::Right);
    form.label(820, y + 3, std::to_string(row.missing), 148,
               row.missing ? theme::warning : theme::muted, 16,
               dialog::Align::Right);
  }
  form.label(32, 270,
             std::to_string(report.missing.size()) + " missing files   |   " +
                 std::to_string(report.warnings.size()) + " warnings",
             936, theme::text, 19);
  form.fill(audit_results, theme::well);
  if (audit_lines.empty())
    form.center(audit_results, "No missing references or warnings found",
                theme::muted, 18);
  for (Index i = audit_top;
       i < std::min(audit_top + audit_rows, audit_lines.size()); ++i)
    form.label(audit_results.x + 10,
               audit_results.y + 4 + static_cast<float>(i - audit_top) * 18,
               audit_lines[i].first, audit_text_width,
               audit_lines[i].second ? theme::muted : theme::warning,
               audit_text_size);
  form.button(audit_prev, "Previous", audit_prev.contains(mx, my),
              audit_top > 0);
  form.button(audit_next, "Next", audit_next.contains(mx, my),
              audit_top + audit_rows < audit_lines.size());
  form.label(316, 708, "Scroll / arrow keys    |    Esc or Enter to close", 455,
             theme::muted, 14);
  form.button(audit_close, "Close", audit_close.contains(mx, my), true, 17);
}

} // namespace openbus::app
