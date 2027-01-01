#include "weather_panel.hpp"
#include "canvas.hpp"
#include "metar.hpp"
#include "platform/metar.hpp"
#include "platform/platform.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace openbus::app {
namespace {
constexpr float width = 964, height = 602, top = 126, step = 43;
constexpr std::array pages{"Date and time", "Sky and air", "Precipitation",
                           "METAR"};
constexpr std::array tabs{30.f, 242.f, 426.f, 606.f};
constexpr std::array labels{
    std::array{"Local preset", "Year", "Month", "Day", "Hour", "Minute",
               "Second", "Quarter hour"},
    std::array{"Temperature", "Dew point", "Pressure", "Wind speed",
               "Wind from", "Cloud type", "Cloud base", "Cloud cover"},
    std::array{"Precipitation", "Intensity", "Visibility", "Lightness",
               "Road wetness", "Snow cover", "Surface moisture",
               "Surface coverage"}};
std::string fixed(float value, int digits = 1) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(digits) << value;
  return out.str();
}
std::string percent(float n) { return fixed(n * 100, 0) + " %"; }
std::string two(int n) { return (n < 10 ? "0" : "") + std::to_string(n); }
std::size_t cycle(std::size_t id, int direction, std::size_t n) {
  return (id + (direction > 0 ? 1 : n - 1)) % n;
}
std::string layer_name(std::string_view name) {
  return name.empty()   ? "Generated"
         : name == "-1" ? "No layer"
                        : std::string(name);
}
std::string type_name(int code) {
  if (!code)
    return "By temperature";
  if (code == 1)
    return "Rain";
  if (code == 2)
    return "Snow";
  return "Other (" + std::to_string(code) + ")";
}
void date_delta(std::chrono::year_month_day &date, int index, int direction) {
  using namespace std::chrono;
  auto d = date;
  if (index == 1)
    d += years{direction};
  if (index == 2)
    d += months{direction};
  if (index == 3)
    d = year_month_day{sys_days{d} + days{direction}};
  if (int(d.year()) < 1 || int(d.year()) > 9999)
    return;
  if (!d.ok())
    d = d.year() / d.month() / last;
  date = d;
}
} // namespace

void WeatherPanel::show(const Session &s, bool metar) {
  feedback.clear();
  discard = pending.valid();
  expanded = false;
  prefix.clear();
  nearest = station = nearest_station(s);
  original = working = Atmosphere::current(s.options);
  date = s.state().date;
  clock = s.state().time;
  wind_from = working.bearing();
  page = metar ? 3 : 0;
  row = 0;
  preset = 0;
  visible = true;
  try {
    presets = weather_files(s.content);
  } catch (const std::exception &ex) {
    presets.clear();
    feedback = ex.what();
  }
}
bool WeatherPanel::search(char letter) {
  if (page != 3 || loading())
    return false;
  if (prefix.size() == 4)
    prefix.clear();
  prefix += letter;
  auto list = stations();
  auto it = std::ranges::find_if(list, [&](const auto &entry) {
    return std::string_view(entry.code).starts_with(prefix);
  });
  if (it == list.end()) {
    prefix.clear();
    feedback = "Unknown station. Type the station code again.";
  } else {
    station = static_cast<std::size_t>(it - list.begin());
    expanded = true;
    feedback = "Station code   " + prefix;
  }
  return true;
}

void WeatherPanel::fetch() {
  if (loading())
    return;
  expanded = false;
  prefix.clear();
  discard = false;
  std::string code = stations()[station].code;
  feedback = "Fetching " + code + " from NOAA...";
  pending = std::async(std::launch::async, [code] {
    const auto text = platform::metar_report(code);
    return decode_metar(code, text, std::chrono::system_clock::now());
  });
}

void WeatherPanel::poll() {
  if (!loading() ||
      pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return;
  try {
    auto result = pending.get();
    if (!discard) {
      working = std::move(result);
      preset = 0;
      wind_from = working.bearing();
      feedback = std::string(stations()[station].code) +
                 " loaded. Review the preview and press Apply.";
    }
  } catch (const std::exception &e) {
    if (!discard)
      feedback = e.what();
  }
}

void WeatherPanel::adjust(const Session &s, int direction) {
  auto &a = working.air;
  const float delta = static_cast<float>(direction);
  auto add = [&](float &x, float amount, float low, float high) {
    x = std::clamp(x + delta * amount, low, high);
  };
  if (page == 0) {
    if (row == 0) {
      const auto next = cycle(preset, direction, presets.size() + 1);
      if (next)
        working = Atmosphere::preset(situation::load_weather(
            s.content, presets[next - 1], s.options.language));
      else
        working = original;
      wind_from = working.bearing();
      preset = next;
    } else if (row <= 3)
      date_delta(date, row, direction);
    else {
      const auto seconds =
          std::array{3600, 60, 1, 900}[static_cast<std::size_t>(row - 4)];
      auto t = clock + static_cast<float>(seconds * direction);
      if (t >= 86400)
        t -= 86400;
      if (t < 0)
        t += 86400;
      clock = t;
    }
  } else if (page == 1) {
    switch (row) {
    case 0:
      add(working.temperature, 1, -60, 65);
      break;
    case 1: {
      auto dew = a.dewpoint.value_or(working.temperature - 10);
      add(dew, 1, -100, 65);
      a.dewpoint = std::min(working.temperature, dew);
      break;
    }
    case 2:
      add(a.pressure, 1, 400, 1200);
      break;
    case 3:
      working.wind(std::clamp(working.speed() + delta * .5f, 0.f, 80.f),
                   wind_from);
      break;
    case 4:
      wind_from = std::fmod(360.f + wind_from + delta * 5, 360.f);
      working.wind(working.speed(), wind_from);
      break;
    case 5: {
      const auto *layer = cloud_type(s.clouds, a.cloud_type);
      const auto position =
          layer ? static_cast<std::size_t>(layer - s.clouds.data()) + 2
                : static_cast<std::size_t>(a.cloud_type == "-1");
      const auto next = cycle(position, direction, s.clouds.size() + 2);
      a.cloud_type = next >= 2 ? s.clouds[next - 2].name : next ? "-1" : "";
      working.cloud = next ? situation::cloud_amount(a.cloud_type) : .39f;
      break;
    }
    case 6:
      add(a.cloud_height, 50, 0, 20000);
      break;
    case 7:
      add(working.cloud, .05f, 0, 1);
      break;
    }
  } else {
    switch (row) {
    case 0:
      a.precipitation = (a.precipitation + 3 + direction) % 3;
      break;
    case 1:
      add(working.rain, .05f, 0, 1);
      break;
    case 2: {
      constexpr std::array ranges{0.f,     5.f,     25.f,   50.f,    75.f,
                                  100.f,   150.f,   250.f,  500.f,   750.f,
                                  1000.f,  2000.f,  5000.f, 10000.f, 25000.f,
                                  50000.f, 100000.f};
      auto it = std::lower_bound(ranges.begin(), ranges.end(), a.visibility);
      if (direction < 0 && it != ranges.begin())
        --it;
      else if (direction > 0 && it != ranges.end() && *it <= a.visibility)
        ++it;
      if (it != ranges.end())
        a.visibility = *it;
      break;
    }
    case 3:
      add(a.lightness, .05f, 0, 2);
      break;
    case 4:
      add(a.wetness, .05f, 0, 1);
      break;
    case 5: {
      const int next = ((a.snowy_road ? 2
                         : a.snow     ? 1
                                      : 0) +
                        3 + direction) %
                       3;
      a.snow = next != 0;
      a.snowy_road = next == 2;
      break;
    }
    case 6:
      add(a.ground_moisture, 5, 0, 255);
      break;
    case 7:
      add(a.ground_coverage, 5, 0, 255);
      break;
    }
  }
}
void WeatherPanel::action(Session &s, Key key) {
  if (!visible)
    return;
  feedback.clear();
  try {
    if (loading() && key != Key::Cancel)
      return;
    if (page == 3) {
      if (key == Key::Up || key == Key::Down || key == Key::Left ||
          key == Key::Right) {
        prefix.clear();
        expanded = true;
        station = cycle(station, key == Key::Up || key == Key::Left ? -1 : 1,
                        stations().size());
        return;
      }
      if (expanded && (key == Key::Apply || key == Key::Cancel)) {
        expanded = false;
        return;
      }
    }
    switch (key) {
    case Key::Fetch:
      if (page == 3)
        fetch();
      break;
    case Key::Up:
      row = (row + 7) % 8;
      break;
    case Key::Down:
      row = (row + 1) % 8;
      break;
    case Key::Left:
    case Key::Right:
      adjust(s, key == Key::Left ? -1 : 1);
      break;
    case Key::Previous:
    case Key::Next:
      page = (page + (key == Key::Previous ? 3 : 1)) % 4;
      row = 0;
      break;
    case Key::Apply:
      working.validate();
      if (date != s.state().date || clock != s.state().time)
        s.calendar(date, clock);
      if (working.encode() != original.encode())
        s.conditions(working);
      s.message("Local time and weather applied");
      close();
      break;
    case Key::Cancel:
      close();
      break;
    case Key::Save: {
      const auto path = user_folder(s.content, true, true) / "weather.owt";
      working.save(s.content, path);
      feedback = "Saved   " + platform::utf8(path);
      break;
    }
    case Key::Recall: {
      working = Atmosphere::user_file(user_folder(s.content, true, false) /
                                      "weather.owt");
      wind_from = working.bearing();
      preset = 0;
      feedback = "Recalled local preset. Press Enter to apply.";
      break;
    }
    }
  } catch (const std::exception &ex) {
    feedback = ex.what();
  }
}

void WeatherPanel::pointer(Session &s, float x, float y, bool down) {
  if (!visible)
    return;
  x += width / 2;
  y += height / 2;
  if (page == 3 && x >= 24 && x <= 565 && y >= top && y < top + 8 * step) {
    if (!down || loading())
      return;
    const auto item = static_cast<std::size_t>((y - top) / step);
    if (!item) {
      expanded = !expanded;
      prefix.clear();
    } else if (expanded) {
      station = (station + stations().size() + item - 4) % stations().size();
      expanded = false;
      prefix.clear();
    } else if (item == 2)
      station = nearest;
    else if (item == 4)
      fetch();
    return;
  }
  if (x >= 24 && x <= 565 && y >= top && y < top + 8 * step) {
    row = static_cast<int>((y - top) / step);
    if (down)
      action(s, x < 267 ? Key::Left : Key::Right);
  } else if (down && y >= 62 && y < 109 && x >= 20 && x < 745 && !loading()) {
    page = x < 224 ? 0 : x < 409 ? 1 : x < 596 ? 2 : 3;
    row = 0;
  } else if (down && y >= 525 && y <= 573) {
    if (x >= 25 && x < 220)
      action(s, Key::Cancel);
    if (x >= 233 && x < 419)
      action(s, Key::Recall);
    if (x >= 430 && x < 616)
      action(s, Key::Save);
    if (x >= 735 && x <= 940)
      action(s, Key::Apply);
  }
}

void WeatherPanel::draw(render::Frame &f, const Session &s) {
  poll();
  if (!visible)
    return;
  Canvas c(f);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  const auto &a = working.air;
  c.window(x, y, width, height);
  c.text(x + 30, y + 22, 14, "LOCAL CONDITIONS    /    PREVIEW", theme::accent);
  c.text(x + 651, y + 20, 17,
         display_date(date) + "      " + clock_string(clock), theme::text, 285);
  for (std::size_t i = 0; i < pages.size(); ++i) {
    const bool active = static_cast<int>(i) == page;
    c.text(x + tabs[i], y + 67, 21, pages[i],
           active ? theme::accent : theme::muted, 174);
    if (active)
      c.line(x + tabs[i], y + 102, x + tabs[i] + 145, y + 102, theme::accent,
             3);
  }
  c.text(x + 765, y + 71, 14, "PgUp / PgDn   Tabs", theme::muted, 174);
  c.line(x + 24, y + 106, x + 940, y + 106, theme::hover);
  if (page == 3) {
    auto entry = [&](std::size_t index) {
      const auto &item = stations()[index];
      return std::string(item.code) + "    " + item.name;
    };
    auto option = [&](int slot, const std::string &label, bool active = false) {
      const float r = y + top + static_cast<float>(slot) * step;
      c.box(x + 24, r, 541, step - 3, active ? theme::accent : theme::control);
      c.text(x + 40, r + 9, 17, label, active ? theme::surface : theme::text,
             500);
    };
    option(0, entry(station));
    c.text(x + 530, y + top + 9, 16, expanded ? "^" : "v", theme::accent);
    if (expanded) {
      for (int i = 1; i <= 7; ++i)
        option(i,
               entry((station + stations().size() +
                      static_cast<std::size_t>(i) - 4) %
                     stations().size()),
               i == 4);
    } else {
      option(2, "Nearest    " + entry(nearest));
      option(4, loading() ? "Fetching..." : "F5    Fetch NOAA observation",
             true);
      c.text(x + 32, y + top + 6 * step, 15,
             "Type a station code or use the arrow keys.", theme::text, 520);
      c.text(x + 32, y + top + 7 * step, 15,
             "Fetch updates the preview. Apply sets the weather.", theme::muted,
             520);
    }
  } else {
    std::array<std::string, 8> values;
    const auto time = static_cast<int>(clock);
    if (page == 0) {
      values = {preset ? platform::utf8(presets.at(preset - 1).stem())
                : working.encode() == original.encode() ? "Current weather"
                                                        : "Custom",
                std::to_string(int(date.year())),
                two(static_cast<int>(unsigned(date.month()))),
                two(static_cast<int>(unsigned(date.day()))),
                two(time / 3600),
                two((time / 60) % 60),
                two(time % 60),
                clock_string(clock, false)};
    } else if (page == 1) {
      values = {fixed(working.temperature) + " °C",
                a.dewpoint ? fixed(*a.dewpoint) + " °C" : "Auto",
                fixed(a.pressure, 0) + " hPa",
                fixed(working.speed()) + " m/s",
                fixed(wind_from, 0) + "°",
                layer_name(a.cloud_type),
                fixed(a.cloud_height, 0) + " m",
                percent(working.cloud)};
    } else {
      values = {type_name(a.precipitation),
                percent(working.rain),
                a.visibility > 0 ? fixed(a.visibility, 0) + " m" : "Auto",
                percent(a.lightness),
                percent(a.wetness),
                a.snowy_road ? "Ground and road"
                : a.snow     ? "Ground"
                             : "Off",
                fixed(a.ground_moisture, 0) + " / 255",
                fixed(a.ground_coverage, 0) + " / 255"};
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
      auto r = y + top + step * static_cast<float>(i);
      bool focus = static_cast<int>(i) == row;
      if (focus || i % 2 == 1)
        c.box(x + 24, r, 541, step - 3, focus ? theme::accent : theme::control);
      c.text(x + 40, r + 9, 17, labels[static_cast<std::size_t>(page)][i],
             focus ? theme::surface : theme::text, 195);
      c.text(x + 287, r + 9, 17, values[i],
             focus ? theme::surface : theme::text, 235);
      if (focus) {
        c.text(x + 244, r + 6, 22, "‹", theme::surface);
        c.text(x + 536, r + 6, 22, "›", theme::surface);
      }
    }
  }
  c.box(x + 586, y + top, 354, 340, theme::control);
  const float angle = s.sky.altitude(date, clock);
  c.text(x + 606, y + 142, 14, "SOLAR ELEVATION", theme::muted);
  c.text(x + 855, y + 139, 18, fixed(angle) + "°",
         angle > 0 ? theme::warning : theme::muted, 64);
  const float sx = x + 608, sy = y + 240;
  c.box(sx, sy - 63, 308, 126, theme::surface);
  c.line(sx, sy, sx + 308, sy, theme::hover, 1);
  float last = 0;
  for (int i = 0; i <= 48; ++i) {
    const auto a1 = s.sky.altitude(date, static_cast<float>(i) * 1800);
    const auto end = sx + 308.f * static_cast<float>(i) / 48;
    if (i)
      c.line(end - 308.f / 48, sy - last * .64f, end, sy - a1 * .64f,
             a1 > 0 ? theme::warning : theme::muted, 2);
    last = a1;
  }
  const auto marker = sx + 308.f * clock / 86400;
  c.line(marker, sy - 63, marker, sy + 63, theme::accent, 1);
  c.box(marker - 4, sy - angle * .64f - 4, 8, 8, theme::accent);
  c.text(sx, sy + 68, 13, "00", theme::muted);
  c.text(sx + 146, sy + 68, 13, "12", theme::muted);
  c.text(sx + 293, sy + 68, 13, "24", theme::muted);
  const auto visible_range = working.visible_range();
  c.text(x + 607, y + 341, 17,
         working.rain > 0 ? (working.snow() ? "Snow" : "Rain") : "Dry",
         theme::text);
  c.text(x + 760, y + 340, 18, fixed(working.temperature) + " °C",
         theme::accent, 150);
  c.text(x + 607, y + 375, 15, "Visibility", theme::muted);
  c.text(x + 760, y + 375, 15,
         visible_range > 0 ? fixed(visible_range, 0) + " m" : "Auto",
         theme::text, 151);
  c.text(x + 607, y + 405, 15, "Wind", theme::muted);
  c.text(x + 760, y + 405, 15,
         fixed(working.speed()) + " m/s   " + fixed(wind_from, 0) + "°",
         theme::text, 150);
  c.text(x + 607, y + 435, 15, "Clouds", theme::muted);
  c.text(x + 760, y + 435, 15, layer_name(a.cloud_type), theme::text, 154);
  const auto note =
      page == 3
          ? "NOAA METAR observations use UTC. The journey clock stays local."
      : page == 0 ? "Time changes update the sky and traffic. Start a new "
                    "service for date-specific map changes."
      : page == 1 ? "Wind direction is the bearing the air comes from. The "
                    "vehicle clamps dew point to air temperature."
                  : "Rain and snow can shorten the effective visibility. "
                    "Choose an intensity above zero to see them.";
  c.text(x + 30, y + 485, 15, feedback.empty() ? note : feedback,
         feedback.empty() ? theme::muted : theme::warning, 904);
  auto button = [&](float left, float w, const std::string &label,
                    bool main = false) {
    c.box(x + left, y + 525, w, 47, main ? theme::accent : theme::control);
    c.text(x + left + 16, y + 537, 16, label,
           main ? theme::surface : theme::text, w - 30);
  };
  button(24, 196, "Esc   Cancel");
  button(233, 186, "Ctrl + L   Recall");
  button(430, 186, "Ctrl + S   Save");
  button(735, 205, "Enter   Apply", true);
}
} // namespace openbus::app
