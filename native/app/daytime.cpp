#include "daytime.hpp"
#include "dialog.hpp"
#include "platform/platform.hpp"

#include <ctime>

namespace openbus::app {
namespace {
using namespace std::chrono;
using dialog::Rect;
constexpr int width = 412, height = 224;
constexpr std::array<Rect, 6> fields{{{64, 8, 56, 21},
                                      {136, 8, 56, 21},
                                      {208, 8, 56, 21},
                                      {64, 88, 48, 21},
                                      {128, 88, 48, 21},
                                      {192, 88, 72, 21}}};
constexpr std::array<int, 6> minimum{0, 0, 0, 1, 1, 1900};
constexpr std::array names{"Day",       "Dusk",      "Night",
                           "Dawn",      "Real Time", "Real Date",
                           "Real Year", "OK",        "Cancel"};
constexpr std::array<Rect, 9> buttons{{{8, 40, 57, 25},
                                       {72, 40, 57, 25},
                                       {136, 40, 57, 25},
                                       {200, 40, 57, 25},
                                       {308, 4, 96, 33},
                                       {308, 83, 96, 33},
                                       {308, 122, 96, 32},
                                       {6, 192, 75, 25},
                                       {86, 192, 75, 25}}};
constexpr int button_start = static_cast<int>(fields.size());
constexpr int controls = button_start + static_cast<int>(buttons.size());
} // namespace

Daytime::Daytime(Date d, float seconds, const std::filesystem::path &holidays) {
  const int t = std::clamp(static_cast<int>(std::lround(seconds)), 0, 86399);
  values = {t / 3600,
            t / 60 % 60,
            t % 60,
            static_cast<int>(unsigned(d.day())),
            static_cast<int>(unsigned(d.month())),
            int(d.year())};
  normalize();
  try {
    calendar.load(holidays);
  } catch (const std::exception &) {
    calendar_read = false;
  }
}

Daytime::Date Daytime::date() const {
  return year{values[5]} / values[4] / values[3];
}
float Daytime::time() const {
  return static_cast<float>(values[0] * 3600 + values[1] * 60 + values[2]);
}
int Daytime::maximum(int i) const {
  if (i == 3)
    return static_cast<int>(
        unsigned((year{values[5]} / values[4] / last).day()));
  return std::array{23, 59, 59, 31, 12, 2100}[static_cast<std::size_t>(i)];
}
void Daytime::normalize() {
  // Clamp the year and month before computing the last valid day.
  for (int i = 5; i >= 0; --i) {
    const auto j = static_cast<std::size_t>(i);
    values[j] = std::clamp(values[j], minimum[j], maximum(i));
  }
}
void Daytime::move(int direction) {
  digits.clear();
  selected = (selected + controls + direction % controls) % controls;
}
void Daytime::change(int direction) {
  if (selected >= button_start) {
    move(direction);
    return;
  }
  digits.clear();
  values[static_cast<std::size_t>(selected)] += direction;
  normalize();
}
void Daytime::digit(int value) {
  if (selected >= button_start || value < 0 || value > 9)
    return;
  const std::size_t length = selected == 5 ? 4 : 2;
  if (digits.size() == length)
    digits.clear();
  digits.push_back(static_cast<char>('0' + value));
  const int n = std::stoi(digits);
  const auto index = static_cast<std::size_t>(selected);
  if (n >= minimum[index] && n <= maximum(selected)) {
    values[index] = n;
    normalize();
  }
}

// The presets are hour tables in the April through August transition
// months, independent of the coordinates used for solar illumination.
int Daytime::preset(int month_number, int button) {
  constexpr std::array dusk{16, 17, 18, 19, 19, 20, 20, 19, 18, 17, 16, 15};
  constexpr std::array dawn{8, 7, 6, 5, 4, 4, 4, 5, 6, 7, 8, 8};
  const auto month_index =
      static_cast<std::size_t>(std::clamp(month_number, 1, 12) - 1);
  return std::array{12, dusk[month_index], 0, dawn[month_index]}.at(
      static_cast<std::size_t>(button));
}
Daytime::Result Daytime::enter() {
  if (selected < button_start) {
    if (!digits.empty() &&
        std::stoi(digits) != values[static_cast<std::size_t>(selected)]) {
      digits.clear();
      return Result::Continue;
    }
    return Result::Apply;
  }
  digits.clear();
  const int button = selected - button_start;
  if (button == 7)
    return Result::Apply;
  if (button == 8)
    return Result::Cancel;
  if (button < 4) {
    values[0] = preset(values[4], button);
    values[1] = values[2] = 0;
  } else {
    std::tm local{};
    const auto now = std::time(nullptr);
    if (!platform::local_time(now, local))
      return Result::Continue;
    if (button == 4) {
      values[0] = local.tm_hour;
      values[1] = local.tm_min;
      values[2] = local.tm_sec;
    } else if (button == 5) {
      values[3] = local.tm_mday;
      values[4] = local.tm_mon + 1;
    } else
      values[5] = local.tm_year + 1900;
    normalize();
  }
  selected = 0;
  return Result::Continue;
}

Daytime::Result Daytime::click(float x, float y, int w, int h) {
  const dialog::Layout form(w, h, width, height);
  if (form.inside(form.close_box(), x, y))
    return Result::Cancel;
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const auto &r = fields[i];
    if (!form.inside(r, x, y))
      continue;
    selected = static_cast<int>(i);
    digits.clear();
    if (x >= form.left(r.x + r.w - 15))
      change(y < form.top(r.y + 11) ? 1 : -1);
    return Result::Continue;
  }
  for (std::size_t i = 0; i < buttons.size(); ++i)
    if (form.inside(buttons[i], x, y)) {
      selected = static_cast<int>(i) + button_start;
      return enter();
    }
  return Result::Continue;
}

void Daytime::draw(render::Frame &f) const {
  dialog::Form form(f, width, height);
  form.window("Select Day and Time...");
  form.label(8, 8, "Time:");
  form.label(8, 96, "Date:");
  for (const float x : {120.f, 192.f})
    form.label(x + 5, 8, ":", 10, dialog::text, 16);
  for (const float x : {112.f, 176.f})
    form.label(x + 5, 88, ":", 10, dialog::text, 16);
  form.bevel({8, 72, 257, 2}, false);
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const bool active = static_cast<int>(i) == selected;
    auto s = active && !digits.empty() ? digits : std::to_string(values[i]);
    form.spinner(fields[i], std::move(s), active);
  }
  for (std::size_t i = 0; i < buttons.size(); ++i)
    form.button(buttons[i], names[i],
                selected == button_start + static_cast<int>(i) ||
                    (i == 7 && selected < button_start));
  const auto d = sys_days{date()};
  constexpr std::array weekdays{"Sunday",   "Monday", "Tuesday", "Wednesday",
                                "Thursday", "Friday", "Saturday"};
  form.label(8, 120, "Day of week:");
  form.label(136, 120, weekdays[weekday(d).c_encoding()]);
  form.label(8, 144, "Holidays:");
  form.label(136, 144,
             !calendar_read         ? "Unknown"
             : calendar.holiday(d)  ? "Public holiday"
             : calendar.vacation(d) ? "School holidays"
                                    : "None",
             155);
}
} // namespace openbus::app
