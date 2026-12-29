#include "start_screen.hpp"

#include "data_reader.hpp"
#include "driver_cards.hpp"
#include "situation/situation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openbus::app {
namespace {
using render::rgb;
using Color = render::Color;
using Index = std::size_t;
constexpr auto face = rgb(0xffaa00), divider = rgb(0xff7e15),
               rust = rgb(0x962a03);
constexpr auto ink = rgb(0x612105), text_color = rgb(0x772904),
               white = rgb(0xffffff);
constexpr auto blue = rgb(0x3399ff), steel = rgb(0x808080),
               black = rgb(0x101010);
constexpr float base_width = 1000, base_height = 768;
constexpr Index map_rows = 15, situation_rows = 12;
struct Rect {
  float x, y, w, h;
  bool contains(float px, float py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
  }
};
constexpr Rect map_box{711, 19, 227, 22}, driver_box{320, 176, 146, 22};
constexpr Rect map_list{711, 41, 227, map_rows * 22 + 2},
    saved_list{568, 209, 370, 280};
constexpr std::array<Rect, 3> choices{
    {{568, 60, 370, 28}, {568, 98, 370, 28}, {568, 135, 370, 28}}};
constexpr std::array<Rect, 2> drivers{
    {{168, 216, 298, 28}, {168, 261, 298, 28}}};
constexpr std::array<Rect, 2> dates{{{64, 368, 370, 28}, {64, 414, 370, 28}}};
constexpr std::array<Rect, 4> bottom{{{0, 735, 246, 33},
                                      {249, 735, 246, 33},
                                      {505, 735, 245, 33},
                                      {753, 735, 247, 33}}};
constexpr Rect memo_time{64, 552, 370, 161}, memo_map{568, 552, 370, 161};
struct Layout {
  float scale, x, y;
  Layout(int w, int h) {
    const auto fw = static_cast<float>(w), fh = static_cast<float>(h);
    scale = std::max(.01f, std::min(fw / base_width, fh / base_height));
    x = (fw - scale * base_width) * .5f;
    y = (fh - scale * base_height) * .5f;
  }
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
  // The original memo uses a 13-pixel proportional face. Keep whitespace
  // delimiters and UTF-8 code points separate from the approximate advances.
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
      if (width != 0.f && width + add + 4 > 344) {
        lines.push_back(std::move(row));
        row = {};
        width = 0;
      }
      if (width != 0.f) {
        row += ' ';
        width += 4;
      }
      row += word;
      width += add;
    }
    lines.push_back(std::move(row));
  }
  return lines;
}
std::string english_date(std::chrono::year_month_day date) {
  return std::to_string(unsigned(date.month())) + "/" +
         std::to_string(unsigned(date.day())) + "/" +
         std::to_string(int(date.year()));
}
std::string english_time(float seconds) {
  const int t = static_cast<int>(std::lround(seconds)) % 86400;
  const int h = t / 3600;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%d:%02d:%02d %s", h % 12 == 0 ? 12 : h % 12,
                t / 60 % 60, t % 60, h >= 12 ? "PM" : "AM");
  return buf;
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

struct Form : Layout {
  render::Overlay &out;
  explicit Form(render::Frame &f) : Layout(f.width, f.height), out(f.ui) {}
  void box(Rect r, Color color) {
    const auto left = std::round(x + scale * r.x),
               top = std::round(y + scale * r.y);
    out.box(left, top, std::round(x + scale * (r.x + r.w)) - left,
            std::round(y + scale * (r.y + r.h)) - top, color);
  }
  void text(float left, float top, float size, std::string s, Color color,
            float limit = 0) {
    out.text(x + scale * left, y + scale * top, size * scale, std::move(s),
             color, limit * scale);
  }
  void picture(Rect r, const fs::path &asset) {
    if (!asset.empty())
      out.picture(x + scale * r.x, y + scale * r.y, scale * r.w, scale * r.h,
                  asset);
  }
  void rule(float x0, float y0, float x1, float y1, Color color) {
    out.line(x + x0 * scale, y + y0 * scale, x + x1 * scale, y + y1 * scale,
             color, std::max(1.f, scale));
  }
  void frame(Rect r, Color color, Color fill) {
    box(r, color);
    const float edge = std::max(1.f, 1.f / scale);
    box({r.x + edge, r.y + edge, r.w - 2 * edge, r.h - 2 * edge}, fill);
  }
  void arrow(Rect r, int direction) {
    frame(r, steel, white);
    for (int i = 0; i < 4; ++i) {
      auto n = static_cast<float>(i);
      box({r.x + r.w / 2 - 4 + n,
           r.y + r.h / 2 + (n - 1.5f) * static_cast<float>(direction),
           8 - 2 * n, 1.1f},
          ink);
    }
  }
  void combo(Rect r, const std::string &value, bool active) {
    frame(r, steel, white);
    if (active)
      box({r.x + 2, r.y + 2, r.w - 23, r.h - 4}, blue);
    text(r.x + 5, r.y + 3, 13, value, active ? white : black, r.w - 30);
    arrow({r.x + r.w - 19, r.y + 2, 17, r.h - 4}, 1);
  }
  void button(Rect r, std::string s, bool highlight, bool radio = false,
              bool chosen = false) {
    frame(r, ink, highlight ? divider : face);
    if (radio) {
      out.box(x + scale * (r.x + 10), y + scale * (r.y + 5), 18 * scale,
              18 * scale, rust, 9 * scale);
      if (chosen)
        out.box(x + scale * (r.x + 14), y + scale * (r.y + 9), 10 * scale,
                10 * scale, rgb(0xffdd00), 5 * scale);
    }
    const float pad = radio ? 40.f : 12.f;
    text(r.x + pad, r.y + 4, 16, std::move(s), ink, r.w - pad - 6);
  }
  void memo(Rect r, const std::string &text_value, Index row) {
    frame(r, white, face);
    box({r.x + r.w - 18, r.y + 1, 17, r.h - 2}, rgb(0xf5f5f5));
    arrow({r.x + r.w - 18, r.y + 1, 17, 17}, -1);
    arrow({r.x + r.w - 18, r.y + r.h - 18, 17, 17}, 1);
    auto lines = wrap(text_value);
    if (lines.size() > 9) {
      const auto size = static_cast<float>(lines.size());
      const auto n = std::min(row, lines.size() - 9);
      frame({r.x + r.w - 18, r.y + 19 + 122 * static_cast<float>(n) / size, 17,
             122 * 9 / size},
            steel, white);
      row = n;
    } else
      row = 0;
    for (Index i = row; i < std::min(row + 9, lines.size()); ++i)
      text(r.x + 6, r.y + 3 + 16 * static_cast<float>(i - row), 13, lines[i],
           text_color, r.w - 27);
  }
};
} // namespace

StartScreen::StartScreen(const Content &c,
                         const std::vector<std::string> &names, Index index,
                         const Options &o)
    : content(c), maps(names), language(o.language) {
  logo = content.find("GUI/Start_BG.bmp");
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
  portrait = content.find("Drivers/nopic.bmp");
  personal = o.card ? o.card->portrait : nullptr;
  if (driver.empty())
    driver = "Local driver";
  else if (!o.card && key(fs::path(driver).extension().string()) == ".odr") {
    try {
      const auto data = driver::Original::load(content, driver);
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
      if (key(path.filename().string()) == "laststn.osn")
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
      const auto entry = situation::load(content, path, language, {{}, true});
      if (!entry.map.empty() &&
          key(maps.at(index)) == key(platform::utf8(entry.map.filename())))
        last = File{path,           entry.name, entry.description,
                    maps.at(index), entry.date, entry.time};
    } catch (const std::exception &) {
    }
  if (!last && choice == Mode::Last)
    choice = Mode::Service;
  if (choice == Mode::Situation)
    inventory();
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
  if (next == Mode::Last && !last)
    return;
  choice = next;
  time_top = 0;
  if (choice == Mode::Situation)
    inventory();
}

void StartScreen::move(int delta) {
  if (drop == Drop::Map)
    cursor = cycle(cursor, delta, maps.size());
  else if (focus == Control::Situations && !on_map.empty())
    select_file(cycle(selected, delta, on_map.size()));
  else
    tab(delta);
}
void StartScreen::tab(int delta) {
  drop = Drop::None;
  focus = static_cast<Control>(cycle(static_cast<Index>(focus), delta,
                                     static_cast<Index>(Control::Count)));
  if (focus == Control::Situations &&
      (choice != Mode::Situation || on_map.empty()))
    tab(delta < 0 ? -1 : 1);
}
void StartScreen::change(int delta) {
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
    const auto next =
        cycle(static_cast<Index>(focus) - static_cast<Index>(Control::Latest),
              delta, 3);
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
  if (drop == Drop::Map) {
    const auto i = first(cursor, maps.size(), map_rows);
    if (hit(map_list) && my >= map_list.y + 1) {
      const auto next = i + static_cast<Index>((my - map_list.y - 1) / 22);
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
  for (Index i = 0; i < choices.size(); ++i)
    if (hit(choices[i])) {
      set_mode(static_cast<Mode>(i));
      focus = Control::Start;
      return false;
    }
  if (choice == Mode::Situation && hit(saved_list) && my >= saved_list.y + 2) {
    const auto i = first(selected, on_map.size(), situation_rows) +
                   static_cast<Index>((my - saved_list.y - 2) / 23);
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
    if (mx >= (hit(memo_time) ? memo_time.x : memo_map.x) + 352)
      scroll(my < memo_time.y + 80 ? -1 : 1);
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
  if (drop == Drop::None)
    return false;
  drop = Drop::None;
  return true;
}
void StartScreen::scroll(int delta) {
  if (drop == Drop::Map) {
    move(delta);
    return;
  }
  if (memo_map.contains(mx, my) || memo_time.contains(mx, my)) {
    auto &pos = memo_map.contains(mx, my) ? description_top : time_top;
    const auto lines = wrap(memo_map.contains(mx, my) ? description
                            : current()               ? current()->description
                                                      : "")
                           .size();
    pos = static_cast<Index>(
        std::clamp(static_cast<int>(pos) + delta, 0,
                   std::max(0, static_cast<int>(lines) - 9)));
  } else if (choice == Mode::Situation && saved_list.contains(mx, my)) {
    if (!on_map.empty())
      select_file(cycle(selected, delta, on_map.size()));
  } else
    select(cycle(map_index, delta, maps.size()));
}
StartScreen::Action StartScreen::activate() {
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
  Form form(frame);
  // Reference coordinates are the client pixels in the streamed form.
  frame.ui.box(0, 0, static_cast<float>(frame.width),
               static_cast<float>(frame.height), rgb(0x1a1511));
  form.box({0, 0, base_width, base_height}, face);
  form.box({495, 0, 10, 768}, divider);
  form.box({0, 327, 505, 10}, divider);
  form.box({0, 504, 1000, 10}, divider);
  form.box({0, 725, 1000, 10}, divider);
  form.picture({0, 0, 495, 97}, logo);
  if (logo.empty())
    form.text(32, 16, 46, "OMSI 2", rust, 364);
  form.text(420, 48, 16, "Native", rust, 70);
  form.text(420, 65, 16, "Linux", rust, 70);
  form.text(42, 115, 16, "Support? Addons? Info? support.omnibussimulator.de",
            rust, 436);
  form.rule(42, 131, 461, 131, rust);
  if (personal) {
    fs::path path = ":startup/portrait";
    frame.images[path] = personal;
    form.picture({24, 153, 120, 160}, path);
  } else
    form.picture({24, 153, 120, 160}, portrait);
  form.text(168, 177, 16, "Current Driver:", ink, 145);
  form.combo(driver_box, driver, focus == Control::Driver);
  const auto hot = [&](Control c, Rect r) {
    return focus == c || (drop == Drop::None && r.contains(mx, my));
  };
  form.button(drivers[0], "Open personnel file...",
              hot(Control::Personnel, drivers[0]));
  form.button(drivers[1], "Create new driver...",
              hot(Control::Create, drivers[1]));
  form.button(dates[0], "Change date and time...", hot(Control::Date, dates[0]),
              true, date_edit);
  form.button(dates[1], "Set time of situation",
              hot(Control::UseDate, dates[1]), true, !date_edit);
  const auto *record = current();
  const auto [date, time] = displayed_time(settings);
  form.text(64, 463, 16, "Date:", ink);
  form.text(136, 463, 16, english_date(date), ink, 104);
  form.text(243, 463, 16, "Time:", ink);
  form.text(352, 463, 16, english_time(time), ink, 90);
  form.text(568, 22, 16, "Current map:", ink, 140);
  form.combo(map_box, maps[map_index],
             focus == Control::Map || focus == Control::Start ||
                 drop == Drop::Map);
  const std::array<std::string, 3> names{
      last ? "Load latest state of map" : "No saved map state",
      "Choose bus and service", "Load saved situation"};
  for (Index i = 0; i < choices.size(); ++i) {
    const auto cmd =
        static_cast<Control>(static_cast<Index>(Control::Latest) + i);
    form.button(choices[i], names[i], hot(cmd, choices[i]), true,
                static_cast<Index>(choice) == i);
  }
  if (choice == Mode::Situation) {
    form.frame(saved_list, steel, white);
    const auto top = first(selected, on_map.size(), situation_rows);
    for (Index i = top; i < std::min(top + situation_rows, on_map.size());
         ++i) {
      const float y = 211 + 23 * static_cast<float>(i - top);
      if (selected == i)
        form.box({570, y, 366, 22}, blue);
      form.text(574, y + 2, 15, files[on_map[i]].name,
                selected == i ? white : black, 355);
    }
    if (on_map.empty())
      form.text(574, 214, 15, "Start opens all saved situations.", ink, 358);
    else
      form.text(568, 176, 16, record ? record->name : "", ink, 370);
  } else {
    form.picture({568, 209, 370, 280}, picture);
    if (choice == Mode::Service)
      form.text(568, 176, 16, "Start opens vehicle and service selection.", ink,
                370);
  }
  form.text(64, 523, 16, "Information on selected time:", ink, 370);
  form.text(568, 523, 16, "Information on selected map:", ink, 370);
  std::string details;
  if (choice == Mode::Situation && record)
    details = record->description;
  if (!settings.timetable_project.empty())
    details = "Timetable project   " +
              platform::utf8(settings.timetable_project.filename());
  if (!message.empty())
    details = message;
  form.memo(memo_time, details, time_top);
  form.memo(memo_map, description, description_top);
  constexpr std::array labels{"Start!", "Tutorials", "Options", "Close Omsi"};
  for (Index i = 0; i < bottom.size(); ++i) {
    const auto r = bottom[i];
    form.box(r, rust);
    frame.ui.text(form.x + form.scale * r.x, form.y + form.scale * 738,
                  24 * form.scale, labels[i],
                  hot(static_cast<Control>(i), r) ? white : divider,
                  r.w * form.scale, render::Overlay::Align::Center);
  }
  if (drop == Drop::Map) {
    const auto top = first(cursor, maps.size(), map_rows);
    const auto length = std::min(map_rows, maps.size());
    form.frame({711, 41, 227, 2 + 22 * static_cast<float>(length)}, steel,
               white);
    for (Index i = top; i < top + length; ++i) {
      const auto y = 42 + 22 * static_cast<float>(i - top);
      if (cursor == i)
        form.box({712, y, 225, 22}, blue);
      form.text(716, y + 3, 14, maps[i], cursor == i ? white : black, 213);
    }
  }
}
} // namespace openbus::app
