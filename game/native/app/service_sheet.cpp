#include "service_sheet.hpp"
#include "canvas.hpp"

#include <charconv>
#include <cstdio>

namespace openbus::app {
namespace {
constexpr float width = 832, height = 578, top = 151, stride = 36;
constexpr std::size_t visible(Sheet page) {
  return page == Sheet::Report ? 6 : 9;
}
constexpr float list_top(Sheet page) {
  return page == Sheet::Report ? 256.f : top;
}

std::string kilometres(double distance) {
  char buf[48];
  std::snprintf(buf, sizeof buf, "%.2f km", distance / 1000);
  return buf;
}
std::string delay_text(float seconds) {
  const auto n = std::lround(seconds);
  return (n > 0 ? "+" : "") + std::to_string(n) + " s";
}
void report_summary(Canvas c, const Session &s, float x, float y) {
  const auto &r = s.report;
  const auto &d = r.drive;
  c.text(x + 31, y + 72, 19, r.display_name, theme::text, 257);
  auto prior = r.previous_count
                   ? std::to_string(r.previous_count) + " other journeys   " +
                         kilometres(r.previous.metres)
               : s.options.logbook.empty() ? "Session only"
                                           : "New logbook";
  if (r.original)
    prior += "      Original   " + kilometres(r.original->hectometres * 100.);
  c.text(x + 297, y + 76, 14, prior, theme::muted, 503);
  auto box = [&](float left, std::string title, std::string value,
                 std::string note, bool warn = false) {
    c.box(x + left, y + 108, 188, 91, theme::control);
    c.text(x + left + 14, y + 117, 13, title, theme::muted, 163);
    c.text(x + left + 14, y + 136, 21, value,
           warn ? theme::warning : theme::accent, 163);
    c.text(x + left + 14, y + 168, 13, note, theme::text, 163);
  };
  auto n = [](auto v) { return std::to_string(v); };
  box(28, "DISTANCE", kilometres(d.metres),
      service_time(static_cast<float>(s.state().elapsed)) + "   elapsed");
  box(224, "CALLS", n(d.stops) + " served",
      n(d.early) + " early   " + n(d.late) + " late", d.early || d.late);
  box(420, "PASSENGERS", n(d.boarded) + " boarded",
      n(d.alighted) + " off   " + n(d.sold) + " sales");
  box(616, "ROAD", n(d.red) + " red entries",
      n(d.overspeed) + " speed   " + n(d.impacts) + " impacts",
      d.red || d.impacts || d.overspeed);
  c.text(x + 33, y + 205, 14,
         "Comfort     " + n(d.braking) + " hard brakes     " + n(d.turns) +
             " hard turns     " + n(d.unsafe_doors) + " moving with doors open",
         theme::muted, 579);
  c.text(x + 628, y + 205, 14,
         "Auto    " + service_time(static_cast<float>(d.automatic) * tick),
         theme::muted, 170);
  c.text(x + 39, y + 234, 13, "STOP", theme::muted);
  c.text(x + 318, y + 234, 13, "DUE", theme::muted);
  c.text(x + 430, y + 234, 13, "READY", theme::muted);
  c.text(x + 538, y + 234, 13, "OFFSET", theme::muted);
  c.text(x + 640, y + 234, 13, "STATUS", theme::muted);
  c.text(x + 740, y + 234, 13, "IN / OUT", theme::muted);
}
std::string departure_time(float difference) {
  if (!std::isfinite(difference))
    return "—";
  if (std::abs(difference) < 1)
    return "Departure now";
  return difference > 0 ? "Past departure   " + service_time(difference)
                        : "To departure   " + service_time(-difference);
}
std::string stop_label(const Session &s, std::size_t index) {
  if (index >= s.route.stands.size() || !s.route.stands[index].located)
    return "Not loaded";
  if (s.route.waypoint(index)) {
    if (s.route.complete || index < s.route.index)
      return "Passed";
    return s.route.waypoint_halt(index) ? "Timing halt" : "Pass through";
  }
  if (s.route.complete || index < s.route.index)
    return "Previous";
  if (index == s.route.index && s.route.layover > 0)
    return "Layover";
  for (const auto &leg : s.route.services)
    if (leg.first == index)
      return "Trip " + std::to_string(leg.trip);
  if (index != s.route.index)
    return "";
  if (s.route.served)
    return "Served";
  return s.route.at_stop ? "At stop" : "Next";
}
} // namespace

std::size_t ServiceSheet::first() const {
  const auto rows = visible(mode);
  if (count <= rows || cursor < rows / 2)
    return 0;
  return std::min(count - rows, cursor - rows / 2);
}
void ServiceSheet::show(const Session &s, Sheet sheet) {
  const auto &host = s.bus->host();
  mode = sheet;
  cursor = count = 0;
  typing = false;
  line = s.state().line;
  if (sheet == Sheet::Timetable && host.schedule) {
    count = host.schedule->stops.size();
    if (count)
      cursor = std::min(host.next_stop, count - 1);
  }
  if (sheet == Sheet::Report) {
    count = s.report.visits.size();
    if (count)
      cursor = count - 1;
  }
  if (sheet == Sheet::Destination && host.depot) {
    const auto &terms = host.depot->termini;
    count = terms.size();
    for (std::size_t i = 0; i < count; ++i)
      if (to_utf8(terms[i].name) == s.state().destination) {
        cursor = i;
        break;
      }
  }
}
void ServiceSheet::digit(unsigned n) {
  if (mode != Sheet::Destination || n > 9)
    return;
  if (!typing)
    line.clear();
  typing = true;
  if (line.size() < 4)
    line.push_back(static_cast<char>('0' + n));
}
void ServiceSheet::adjust_line(int change) {
  if (mode != Sheet::Destination)
    return;
  typing = false;
  int number = 0;
  const auto [end, error] =
      std::from_chars(line.data(), line.data() + line.size(), number);
  if (error != std::errc{} || end != line.data() + line.size() || number < 0 ||
      number > 9999)
    number = 0;
  line = std::to_string((number + change + 10000) % 10000);
}
void ServiceSheet::confirm(Session &s) {
  if (mode == Sheet::Destination && count) {
    const auto code = s.bus->host().depot->termini.at(cursor).code;
    if (!s.sign(line, code))
      s.message("Sign unavailable");
  }
  close();
}
void ServiceSheet::action(Session &s, Key key) {
  if (!open())
    return;
  if (key == Key::Apply) {
    confirm(s);
    return;
  }
  const auto rows = visible(mode);
  if (key == Key::Switch) {
    show(s, mode == Sheet::Timetable     ? Sheet::Destination
            : mode == Sheet::Destination ? Sheet::Report
                                         : Sheet::Timetable);
    return;
  }
  if (!count)
    return;
  switch (key) {
  case Key::Prev:
    if (cursor)
      --cursor;
    break;
  case Key::Next:
    cursor = std::min(count - 1, cursor + 1);
    break;
  case Key::PageUp:
    cursor = cursor >= rows ? cursor - rows : 0;
    break;
  case Key::PageDown:
    cursor = std::min(count - 1, cursor + rows);
    break;
  case Key::First:
    cursor = 0;
    break;
  case Key::Last:
    cursor = count - 1;
    break;
  case Key::Less:
    adjust_line(-1);
    break;
  case Key::More:
    adjust_line(1);
    break;
  case Key::Clear:
    if (!line.empty())
      line.pop_back();
    typing = true;
    break;
  default:
    break;
  }
}
void ServiceSheet::pointer(Session &s, float x, float y, bool click) {
  if (!click)
    return;
  x += width / 2;
  y += height / 2;
  if (x < 0 || y < 0 || x >= width || y >= height) {
    close();
    return;
  }
  const auto origin = list_top(mode);
  if (y < 64) {
    if (x > width - 70) {
      close();
      return;
    }
    if (x < 540)
      show(s, x < 185   ? Sheet::Timetable
              : x < 390 ? Sheet::Destination
                        : Sheet::Report);
  } else if (y < 115 && mode == Sheet::Destination && x < 212)
    adjust_line(x < 115 ? -1 : 1);
  else if (y >= origin &&
           y < origin + stride * static_cast<float>(visible(mode))) {
    const auto row = first() + static_cast<std::size_t>((y - origin) / stride);
    if (row < count)
      cursor = row;
  } else if (y > 500 && x >= width - 238)
    confirm(s);
}
void ServiceSheet::draw(render::Frame &f, const Session &s) const {
  Canvas c(f);
  const bool sign = mode == Sheet::Destination, report = mode == Sheet::Report;
  const auto rows = visible(mode);
  const auto &host = s.bus->host();
  const auto &state = s.state();
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  c.window(x, y, width, height);
  c.text(x + 30, y + 18, 21, "Timetable",
         sign || report ? theme::muted : theme::accent);
  c.text(x + 202, y + 18, 21, "Destination sign",
         sign ? theme::accent : theme::muted);
  c.text(x + 410, y + 18, 21, "Report", report ? theme::accent : theme::muted);
  c.text(x + 546, y + 24, 14,
         display_date(state.date) + "    " + clock_string(state.time),
         theme::muted, 198);
  c.text(x + 785, y + 13, 27, "×", theme::text);
  c.line(x + 26, y + 57, x + 806, y + 57, theme::control);
  c.line(x + (report ? 410
              : sign ? 201
                     : 30),
         y + 57,
         x + (report ? 484
              : sign ? 374
                     : 133),
         y + 57, theme::accent, 3);
  if (report)
    report_summary(c, s, x, y);
  else if (sign) {
    c.box(x + 28, y + 69, 168, 41, theme::control);
    c.text(x + 41, y + 70, 24, "‹", theme::accent);
    c.text(x + 86, y + 75, 18, line.empty() ? "—" : line, theme::text, 74);
    c.text(x + 172, y + 70, 24, "›", theme::accent);
    if (host.depot)
      c.text(x + 215, y + 78, 17, to_utf8(host.depot->name), theme::text, 300);
    c.text(x + 535, y + 79, 15,
           "On bus    " + state.line + "  " + state.destination, theme::muted,
           263);
    c.text(x + 39, y + 123, 13, "CODE", theme::muted);
    c.text(x + 144, y + 123, 13, "DESTINATION", theme::muted);
    c.text(x + 590, y + 123, 13, "PASSENGERS", theme::muted);
  } else if (host.schedule) {
    const auto &trip = *host.schedule;
    c.text(x + 31, y + 77, 20,
           to_utf8(trip.line) + "   " + to_utf8(trip.target), theme::text, 327);
    c.text(x + 368, y + 81, 14, to_utf8(trip.profile), theme::muted, 176);
    c.text(x + 556, y + 80, 15, departure_time(host.delay_seconds),
           host.delay_seconds > 0 ? theme::warning : theme::accent, 245);
    c.text(x + 39, y + 123, 13, "STOP", theme::muted);
    c.text(x + 397, y + 123, 13, "ARRIVE", theme::muted);
    c.text(x + 514, y + 123, 13, "DEPART", theme::muted);
    c.text(x + 644, y + 123, 13, "STATUS", theme::muted);
  }
  if (!count && report) {
    c.text(x + 32, y + 294, 21, "No completed calls", theme::text);
    c.text(x + 32, y + 333, 16,
           "Completed stops and timing points will appear here.", theme::muted);
  } else if (!count) {
    c.text(x + 32, y + 195, 24, sign ? "No destination codes" : "Free drive",
           theme::text);
    c.text(x + 32, y + 240, 17,
           sign ? "Select a depot with --hof FILE."
                : "Press F10 to choose a scheduled trip.",
           theme::muted);
  }
  const auto start = first();
  for (std::size_t i = start; i < std::min(start + rows, count); ++i) {
    const float r = y + list_top(mode) + static_cast<float>(i - start) * stride;
    const bool chosen = i == cursor;
    if (chosen)
      c.box(x + 23, r, 786, stride - 2, theme::accent);
    else if (i % 2)
      c.box(x + 23, r, 786, stride - 2, theme::row);
    const auto color = chosen ? theme::surface : theme::text,
               muted = chosen ? theme::surface : theme::muted;
    if (report) {
      const auto &v = s.report.visits.at(i);
      const auto attention = v.status == driver::Punctuality::Early ||
                             v.status == driver::Punctuality::Late;
      c.text(x + 39, r + 7, 15, std::to_string(v.index + 1) + "    " + v.stop,
             color, 266);
      c.text(x + 318, r + 7, 15, service_time(v.scheduled), muted, 101);
      c.text(x + 430, r + 7, 15, service_time(v.ready), color, 99);
      c.text(x + 538, r + 7, 15, delay_text(v.delay),
             attention && !chosen ? theme::warning : color, 98);
      c.text(x + 640, r + 7, 15, std::string(driver::label(v.status)), muted,
             95);
      c.text(x + 740, r + 7, 15,
             std::to_string(v.boarded) + " / " + std::to_string(v.alighted),
             color, 65);
    } else if (sign) {
      const auto &term = host.depot->termini.at(i);
      c.text(x + 39, r + 6, 16, std::to_string(term.code), color, 90);
      c.text(x + 144, r + 6, 16, to_utf8(term.name), color, 418);
      c.text(x + 590, r + 7, 14, term.all_exit ? "All exit" : "Regular", muted,
             194);
    } else {
      const auto &stop = host.schedule->stops[i];
      c.text(x + 39, r + 6, 16, std::to_string(i + 1), muted, 47);
      c.text(x + 90, r + 6, 16, to_utf8(stop.name), color, 293);
      c.text(x + 397, r + 6, 16, service_time(stop.arrival), color, 106);
      c.text(x + 514, r + 6, 16, service_time(stop.departure), color, 106);
      c.text(x + 644, r + 7, 14, stop_label(s, i), muted, 149);
    }
  }
  c.line(x + 28, y + 485, x + 804, y + 485, theme::control);
  c.text(x + 29, y + 506, 15,
         (count ? std::to_string(cursor + 1) + " / " + std::to_string(count) +
                      "     "
                : "") +
             (report ? "↑ ↓   Calls     Pg Up / Down   Page     Tab   Timetable"
              : sign ? "Type a line or use ← →    •    Choose a sign with ↑ ↓"
                     : "↑ ↓   Stops     Pg Up / Down   Page     Tab   Sign"),
         theme::text, 537);
  c.text(x + 29, y + 536, 13,
         report ? "Ready after boarding. Early below −60 s, late above +180 s."
         : sign ? "Backspace   Erase digit      Tab   Report      Esc   Cancel"
                : "Times are local to the service day.     Esc   Return",
         theme::muted, 530);
  c.box(x + 602, y + 502, 201, 52, theme::accent);
  c.text(x + 625, y + 517, 16,
         sign && count ? "Enter    Set sign" : "Enter    Return",
         theme::surface, 165);
}

} // namespace openbus::app
