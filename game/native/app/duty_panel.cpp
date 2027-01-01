#include "duty_panel.hpp"
#include "canvas.hpp"
#include "platform/platform.hpp"
#include "presentation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openbus::app {
namespace {
constexpr float width = 1030, height = 610, top = 134, stride = 58;
constexpr std::size_t count = 6;
std::string speed(const Session &sim, float mps) {
  char out[64];
  std::snprintf(out, sizeof out, "%.1f %s",
                static_cast<double>(sim.display_speed(mps)), sim.speed_unit());
  return out;
}
fs::path live_bus(const Presentation &scene, const Duty *row) {
  if (!row)
    return {};
  const auto file = scene.road_source(row->id, true);
  if (key(file.extension().string()) != ".bus")
    return {};
  return file;
}
} // namespace

void DutyPanel::close() {
  active = commit = watch = confirm = false;
  rows.clear();
  message.clear();
  stop.reset();
}
void DutyPanel::error(std::string text) {
  message = std::move(text);
  confirm = commit = watch = false;
}
void DutyPanel::select(std::size_t index) {
  cursor = rows.empty() ? 0 : std::min(index, rows.size() - 1);
  confirm = commit = watch = source = false;
  stop.reset();
}
std::size_t DutyPanel::first() const {
  return cursor < count ? 0 : cursor - count + 1;
}

Options DutyPanel::search(const Session &sim) const {
  auto o = sim.options;
  o.date = sim.state().date;
  o.time = time;
  if (o.selection.service_date)
    o.selection.service_date = o.date;
  o.duty.reset();
  o.expected_load.reset();
  o.estimate_load = estimate;
  o.selection.timetable.reset();
  return o;
}

void DutyPanel::refresh(const Session &sim, bool next) {
  rows.clear();
  message.clear();
  select(0);
  try {
    if (live)
      rows = sim.scheduled.duties(sim.landscape, *sim.bus);
    else {
      auto o = search(sim);
      if (next) {
        const auto arrival = next_duty_time(sim.content, o);
        if (!arrival)
          throw std::invalid_argument(
              "No playable road departure found on this date.");
        time = o.time = *arrival;
      }
      rows = find_duties(sim.content, o);
    }
    if (rows.empty())
      message =
          live ? "No buses nearby. Tab switches to timetable search."
               : "No service at this time. Press T to find the next departure.";
  } catch (const std::exception &ex) {
    error(ex.what());
  }
}
void DutyPanel::show(const Session &s) {
  close();
  active = live = true;
  automatic = false;
  estimate = false;
  time = s.state().time;
  refresh(s);
  if (rows.empty()) {
    live = false;
    refresh(s);
  }
}
void DutyPanel::move_call(int direction) {
  const auto *d = selected();
  if (!d)
    return;
  if (direction > 0) {
    for (auto i = stop ? *stop + 1 : d->stop; i < d->platforms.size(); ++i)
      if (!d->platforms[i].waypoint) {
        stop = i;
        return;
      }
    return;
  }
  if (stop)
    for (auto i = *stop; i > d->stop;) {
      --i;
      if (!d->platforms[i].waypoint) {
        stop = i;
        return;
      }
    }
  stop.reset();
}

void DutyPanel::action(const Session &s, Key k) {
  if (!active || commit || watch)
    return;
  if (k == Key::Cancel) {
    if (confirm) {
      confirm = false;
      message.clear();
    } else
      close();
    return;
  }
  if (k != Key::Accept)
    confirm = false;
  if (!rows.empty())
    message.clear();
  const auto *d = selected();
  switch (k) {
  case Key::Tab:
    live = !live;
    refresh(s);
    break;
  case Key::Refresh:
    time = s.state().time;
    refresh(s);
    break;
  case Key::NextTrip:
    live = false;
    refresh(s, true);
    break;
  case Key::Earlier:
  case Key::Later:
    live = false;
    time = std::fmod(time + 86400.f + (k == Key::Earlier ? -300.f : 300.f),
                     86400.f);
    refresh(s);
    break;
  case Key::Up:
    if (d)
      select(cursor ? cursor - 1 : rows.size() - 1);
    break;
  case Key::Down:
    if (d)
      select((cursor + 1) % rows.size());
    break;
  case Key::Prev:
    select(cursor >= count ? cursor - count : 0);
    break;
  case Key::Next:
    select(cursor + count);
    break;
  case Key::Home:
    stop.reset();
    break;
  case Key::End:
    if (d)
      for (auto i = d->platforms.size(); i > d->stop;)
        if (!d->platforms[--i].waypoint) {
          stop = i;
          break;
        }
    break;
  case Key::Left:
    move_call(-1);
    break;
  case Key::Right:
    move_call(1);
    break;
  case Key::Automatic:
    automatic = !automatic;
    break;
  case Key::Load:
    estimate = !estimate;
    break;
  case Key::Vehicle:
    if (!live || !d)
      error("Select a nearby bus to use its model.");
    else
      source = !source;
    break;
  case Key::Watch:
    if (!live || !d)
      error("Camera tracking requires a nearby running bus.");
    else
      watch = true;
    break;
  case Key::Accept:
    if (!d) {
      error("Choose a bus before starting a new drive.");
      break;
    }
    if (!confirm) {
      confirm = true;
      message = "Replace this journey? Use F7 before switching if you need a "
                "checkpoint.";
    } else
      commit = true;
    break;
  case Key::Cancel:
    break;
  }
}

void DutyPanel::follow(Session &sim, Presentation &scene) {
  if (!watch)
    return;
  const auto *d = selected();
  if (!live || !d || !scene.cameras.follow(sim, d->id)) {
    error("This bus has left the local traffic area.");
    return;
  }
  sim.message("Camera follows " + d->line +
              "   •   Controls still operate your own bus");
  close();
}

std::optional<Options> DutyPanel::apply(const Session &sim,
                                        const Presentation &scene) {
  if (!commit)
    return {};
  commit = confirm = false;
  try {
    const auto *d = selected();
    if (!d)
      throw std::invalid_argument("select a service");
    auto o = search(sim);
    // Keep the selected content, current climate, recording identity and
    // display preferences. No history, outputs or scripts from the old run.
    o.demo = o.menu = o.terminal = o.input_setup = o.verify_trip = false;
    o.sheet = Sheet::None;
    o.view = View::Cab;
    o.coupling = 0;
    o.autodrive = automatic;
    o.trip_count = 1;
    o.drive.clear();
    o.trace.clear();
    o.capture.clear();
    o.scene_report.clear();
    o.resume.clear();
    o.checkpoint.reset();
    o.save.clear();
    o.save_slot.clear();
    o.load_slot.clear();
    o.specified.clear();
    o.situation.clear();
    o.situation_vehicle.reset();
    o.instruments = {};
    o.tutorial = 0;
    o.lesson.reset();
    o.course.reset();
    o.reading_lesson = false;
    o.export_weather.clear();
    o.export_settings.clear();
    o.weather_file.clear();
    o.user_weather.clear();
    o.settings_file.clear();
    o.preset.clear();
    o.fuel.reset();
    o.wind_speed.reset();
    o.wind_from.reset();
    if (source) {
      const auto file = live_bus(scene, d);
      if (!live || file.empty())
        throw std::invalid_argument(
            "No playable model for this bus. Press B to use your own.");
      const auto record = scene.fleet_assignment(d->id);
      if (!record || record->bus != file)
        throw std::invalid_argument("This fleet assignment has changed.");
      o.bus = platform::utf8(
          sim.content.require(file).lexically_relative(sim.content.root()));
      o.number = record->number;
      o.plate = record->registration;
      o.livery = record->paint;
      o.parent.clear();
      o.hof.clear();
      o.manual = false;
    }
    take_duty(sim.content, o, *d, stop);
    return o;
  } catch (const std::exception &ex) {
    error(ex.what());
    return {};
  }
}

void DutyPanel::point(const Session &sim, float px, float py, int w, int h) {
  const auto unit = Canvas::factor(w, h);
  const auto x = (px - static_cast<float>(w) / 2) / unit + width / 2;
  const auto y = (py - static_cast<float>(h) / 2) / unit + height / 2;
  auto press = [&](Key k) { action(sim, k); };
  auto hit = [&](float left, float at, float size, float tall = 40.f) {
    return x >= left && x < left + size && y >= at && y < at + tall;
  };
  if (hit(615, 23, 170) || hit(795, 23, 205)) {
    if (live != (x < 790))
      press(Key::Tab);
  } else if (hit(615, 74, 64))
    press(Key::Earlier);
  else if (hit(690, 74, 64))
    press(Key::Later);
  else if (hit(765, 74, 235))
    press(Key::NextTrip);
  else if (hit(27, top, 419, stride * count)) {
    const auto i = first() + static_cast<std::size_t>((y - top) / stride);
    if (i < rows.size()) {
      select(i);
      message.clear();
    }
  } else if (hit(487, 321, 53))
    press(Key::Left);
  else if (hit(921, 321, 53))
    press(Key::Right);
  else if (hit(548, 321, 364))
    press(Key::Home);
  else if (hit(487, 427, 282))
    press(Key::Vehicle);
  else if (hit(779, 427, 195))
    press(Key::Automatic);
  else if (hit(27, 541, 184))
    press(Key::Watch);
  else if (hit(221, 541, 409))
    press(Key::Load);
  else if (hit(652, 541, 147))
    press(Key::Cancel);
  else if (hit(809, 541, 191))
    press(Key::Accept);
}

void DutyPanel::draw(render::Frame &frame, const Session &sim,
                     const Presentation &scene) const {
  Canvas c(frame);
  const auto x = (c.w - width) / 2, y = (c.h - height) / 2;
  c.window(x, y, width, height);
  c.text(x + 27, y + 22, 26, "Find a bus", theme::text);
  c.text(x + 29, y + 66, 17, sim.landscape.map.friendly_name, theme::muted,
         550);
  c.text(x + 29, y + 95, 15,
         display_date(sim.state().date) + "     /     " +
             clock_string(live ? sim.state().time : time, true) +
             "      •      " + std::to_string(rows.size()) +
             (rows.size() == 1 ? " service" : " services"),
         theme::accent, 550);
  auto button = [&](float left, float at, float size, const std::string &label,
                    bool selected = false, bool enabled = true) {
    c.box(x + left, y + at, size, 40,
          selected  ? theme::accent
          : enabled ? theme::control
                    : theme::surface);
    c.text(x + left + 14, y + at + 9, 15, label,
           selected  ? theme::surface
           : enabled ? theme::text
                     : theme::muted,
           size - 24);
  };
  button(615, 23, 170, "Nearby buses", live);
  button(795, 23, 205, "Timetable", !live);
  button(615, 74, 64, "−5m");
  button(690, 74, 64, "+5m");
  button(765, 74, 235, "T   Next departure");
  for (auto i = first(); i < std::min(rows.size(), first() + count); ++i) {
    const auto &d = rows[i];
    const auto r = y + top + stride * static_cast<float>(i - first());
    const auto focus = i == cursor;
    c.box(x + 27, r, 419, 53, focus ? theme::accent : theme::row);
    c.text(x + 40, r + 13, 20, d.line.empty() ? "—" : d.line,
           focus ? theme::surface : theme::accent, 64);
    c.text(x + 109, r + 5, 16, d.destination,
           focus ? theme::surface : theme::text, 315);
    c.text(x + 109, r + 29, 13, d.next_stop,
           focus ? theme::surface : theme::muted, 220);
    c.text(x + 337, r + 29, 13, d.boarding ? "Boarding" : speed(sim, d.speed),
           focus ? theme::surface : theme::muted, 97);
  }
  if (rows.size() > count) {
    const auto ratio =
        static_cast<float>(count) / static_cast<float>(rows.size());
    c.box(x + 452, y + top + stride * static_cast<float>(first()) * ratio, 3,
          std::max(5.f, stride * count * ratio), theme::accent, 1.5f);
  }
  c.box(x + 464, y + top, 536, 347, theme::well);
  const auto *d = selected();
  if (d) {
    c.text(x + 486, y + 149, 21, d->line + "    " + d->destination, theme::text,
           490);
    c.text(x + 487, y + 184, 14,
           d->file + "     /     " + d->tour_name + "     /     Trip " +
               std::to_string(d->trip),
           theme::muted, 485);
    c.text(x + 487, y + 209, 14,
           "Service day    " + display_date(d->service_day) + "    •    " +
               d->group,
           theme::muted, 485);
    c.box(x + 487, y + 243, 487, 1, theme::control);
    c.text(x + 487, y + 258, 13, "DRIVER CHANGE", theme::accent, 234);
    c.text(x + 487, y + 282, 17,
           stop          ? "At a passenger stop"
           : d->boarding ? "Now, boarding"
                         : "Now, " + speed(sim, d->speed),
           theme::text, 483);
    button(487, 321, 53, "←");
    button(921, 321, 53, "→");
    const auto &row = d->platforms.at(stop.value_or(d->stop));
    c.text(x + 554, y + 322, 16, (stop ? "" : "Next    ") + row.name,
           theme::text, 354);
    c.text(x + 554, y + 347, 13,
           service_time(row.arrival) + "     /     " +
               service_time(row.departure) + "      •      " +
               std::to_string(stop.value_or(d->stop) + 1) + " of " +
               std::to_string(d->stops),
           theme::muted, 351);
    c.text(x + 487, y + 387, 14, "← →   Choose stop       Home   Join now",
           theme::muted, 485);
    const auto model = source ? live_bus(scene, d) : sim.selection.vehicle.bus;
    const auto vehicle = source ? scene.fleet_assignment(d->id) : std::nullopt;
    const auto number = vehicle ? vehicle->number : sim.options.number;
    button(487, 427, 282,
           "B   " + (model.empty()
                         ? "Model unavailable"
                         : number + "    " + platform::utf8(model.filename())),
           source, live);
    button(779, 427, 195, automatic ? "O   Autodrive" : "O   Take wheel",
           automatic);
  } else {
    c.text(x + 490, y + 180, 22,
           live ? "No buses in range" : "No active departure", theme::text,
           470);
    c.text(x + 490, y + 235, 16, "Press T for the next scheduled departure.",
           theme::accent, 475);
    c.text(x + 490, y + 272, 15,
           "Use [ and ] to change the clock by five minutes.", theme::muted,
           475);
    c.text(x + 490, y + 313, 15,
           "Searching leaves your current service paused.", theme::muted, 475);
  }
  c.text(x + 29, y + 500, 15,
         message.empty() ? "↑ ↓   Select      Tab   Search mode      [ ]   "
                           "Time      F5   Current time"
                         : message,
         message.empty() ? theme::muted : theme::warning, 969);
  button(27, 541, 184, "V   Follow bus", false, live && d);
  button(221, 541, 409,
         estimate ? "L   Estimate passengers from earlier stops"
                  : "L   Start with an empty cabin",
         estimate);
  button(652, 541, 147, confirm ? "Cancel" : "Close");
  button(809, 541, 191, confirm ? "Confirm switch" : "Start duty", d != nullptr,
         d != nullptr);
}
} // namespace openbus::app
