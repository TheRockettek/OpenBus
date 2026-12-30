#include "save_panel.hpp"
#include "canvas.hpp"
#include "journey.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace openbus::app {
namespace {
constexpr std::size_t rows = 8;
constexpr float width = 930, height = 562, top = 102, stride = 46;
std::string distance(double metres) {
  if (metres < 1000)
    return std::to_string(std::lround(metres)) + " m";
  std::ostringstream text;
  text << std::fixed << std::setprecision(2) << metres / 1000 << " km";
  return text.str();
}
} // namespace

Options resume_from(const Options &current, const fs::path &path, View view) {
  auto options = current;
  options.resume = path;
  options.demo = options.menu = options.autodrive = false;
  options.sheet = Sheet::None;
  options.terminal = options.input_setup = false;
  options.drive.clear();
  options.trace.clear();
  options.capture.clear();
  options.scene_report.clear();
  options.coupling = 0;
  options.view = view;
  prepare_resume(options);
  return options;
}

std::size_t SavePanel::first() const {
  return cursor < rows ? 0 : cursor - rows + 1;
}

const SavePreview *SavePanel::selected() const {
  if ((writing && !cursor) || cursor >= count())
    return nullptr;
  return &slots[cursor - static_cast<std::size_t>(writing)];
}

void SavePanel::show(const Content &content, bool save) {
  active = true;
  writing = save;
  editing = confirm = commit = false;
  cursor = 0;
  name.clear();
  message.clear();
  slots.clear();
  try {
    slots = saved_journeys(content);
  } catch (const std::exception &ex) {
    error(ex.what());
  }
}

void SavePanel::close() {
  active = editing = confirm = commit = false;
  slots.clear();
}

void SavePanel::error(std::string status) {
  message = std::move(status);
  confirm = commit = false;
}

void SavePanel::begin_name() {
  writing = editing = true;
  confirm = commit = false;
  cursor = 0;
  name.clear();
  message.clear();
}

void SavePanel::text(std::string_view value) {
  if (!editing)
    return;
  message.clear();
  if (value.size() > 64 - name.size()) {
    error("Use up to 64 UTF-8 bytes.");
    return;
  }
  try {
    const auto next = name + std::string(value);
    validate_slot(next, true);
    name = next;
  } catch (const std::exception &ex) {
    error(ex.what());
  }
}

void SavePanel::action(const Content &content, Key key) {
  if (!active || commit)
    return;
  message.clear();
  if (key == Key::Cancel) {
    if (confirm)
      confirm = false;
    else if (editing)
      editing = false;
    else
      close();
    return;
  }
  if (editing) {
    if (key == Key::Backspace && !name.empty()) {
      auto at = name.size() - 1;
      while (at && (static_cast<unsigned char>(name[at]) & 0xc0) == 0x80)
        --at;
      name.resize(at);
    } else if (key == Key::Accept) {
      try {
        validate_slot(name);
      } catch (const std::exception &ex) {
        error(ex.what());
        return;
      }
      for (std::size_t i = 0; i < slots.size(); ++i)
        if (slots[i].name == name) {
          cursor = i + 1;
          editing = false;
          if (!slots[i].valid) {
            error("This slot cannot be replaced. Choose a new name.");
            return;
          }
          confirm = true;
          return;
        }
      editing = false;
      commit = true;
    }
    return;
  }
  if (key != Key::Accept)
    confirm = false;
  switch (key) {
  case Key::Refresh:
    show(content, writing);
    return;
  case Key::Switch:
    show(content, !writing);
    return;
  case Key::New:
    begin_name();
    return;
  case Key::First:
    cursor = 0;
    return;
  case Key::Last:
    cursor = count() ? count() - 1 : 0;
    return;
  case Key::Up:
    if (cursor)
      --cursor;
    return;
  case Key::Down:
    if (cursor + 1 < count())
      ++cursor;
    return;
  case Key::Next:
    if (count())
      cursor = std::min(count() - 1, cursor + rows);
    return;
  case Key::Previous:
    cursor = cursor > rows ? cursor - rows : 0;
    return;
  case Key::Accept:
    if (!selected()) {
      if (writing)
        begin_name();
      else
        error("Save a journey with Shift + F7 first.");
    } else if (!selected()->valid)
      error("Preview unavailable. Choose a different slot.");
    else if (!confirm)
      confirm = true;
    else
      commit = true;
    return;
  default:
    return;
  }
}

std::optional<Options> SavePanel::apply(Journey &journey, View view) {
  if (!commit)
    return {};
  commit = false;
  confirm = false;
  auto &sim = journey.sim;
  try {
    const auto *slot = selected();
    const auto label = slot ? slot->name : name;
    const auto path = slot_path(sim.content, label, writing);
    if (slot) {
      if (!fs::exists(path) || fs::file_size(path) != slot->bytes ||
          fs::last_write_time(path) != slot->modified)
        throw std::runtime_error("Slot changed. Refresh the list with F5.");
    } else if (fs::exists(path))
      throw std::runtime_error("Slot exists. Refresh the list with F5.");
    if (writing) {
      journey.save(path);
      close();
      sim.message("Saved   " + label);
      return {};
    }
    auto options = resume_from(sim.options, path, view);
    // Changing journeys from the browser must not redirect the new
    // run's final save into the previous journey's output file.
    options.save.clear();
    return options;
  } catch (const std::exception &ex) {
    error(ex.what());
    return {};
  }
}

void SavePanel::point(const Content &content, float px, float py, int w,
                      int h) {
  const float factor = Canvas::factor(w, h);
  const float x = (px - static_cast<float>(w) / 2) / factor + width / 2;
  const float y = (py - static_cast<float>(h) / 2) / factor + height / 2;
  if (x < 0 || x > width || y < 0 || y > height)
    return;
  if (y >= 486 && y < 536) {
    if (x >= 705 && x <= 905)
      action(content, Key::Accept);
    else if (x >= 575 && x < 697)
      action(content, Key::Cancel);
  }
  if (editing)
    return;
  if (y >= 24 && y < 70 && x >= 625 && x < 903) {
    if (writing != (x >= 764))
      action(content, Key::Switch);
    return;
  }
  if (x >= 24 && x <= 428 && y >= top && y < top + rows * stride) {
    const auto index = first() + static_cast<std::size_t>((y - top) / stride);
    if (index < count()) {
      cursor = index;
      confirm = false;
      message.clear();
      if (!index && writing)
        begin_name();
    }
  }
}

void SavePanel::draw(render::Frame &frame, const Session &sim) const {
  Canvas c(frame);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  const auto *slot = selected();
  c.window(x, y, width, height);
  c.text(x + 29, y + 22, 25, "Saved journeys", theme::text, 358);
  c.text(x + 30, y + 60, 14,
         "Local saves    /    " + std::to_string(slots.size()) + " recorded",
         theme::muted, 485);
  auto button = [&](float bx, float by, float w, const std::string &title,
                    bool highlight) {
    c.box(x + bx, y + by, w, 42, highlight ? theme::accent : theme::control);
    c.text(x + bx + 16, y + by + 10, 16, title,
           highlight ? theme::surface : theme::text, w - 28);
  };
  button(625, 25, 132, "Load", !writing);
  button(765, 25, 138, "Save", writing);
  c.box(x + 24, y + 91, width - 48, 1, theme::control);
  if (!count()) {
    c.text(x + 42, y + 153, 19, "No journeys saved", theme::text);
    c.text(x + 42, y + 194, 15, "Use Save or press N for a new slot.",
           theme::muted);
    c.text(x + 42, y + 225, 15, "F7 writes the quick save by default.",
           theme::muted);
  }
  for (std::size_t i = first(); i < std::min(count(), first() + rows); ++i) {
    const float r = y + top + stride * static_cast<float>(i - first());
    const bool focus = cursor == i;
    if (focus || i % 2 == 0)
      c.box(x + 25, r, 403, 42, focus ? theme::accent : theme::row);
    if (writing && i == 0) {
      c.text(x + 40, r + 10, 16, "+    New save",
             focus ? theme::surface : theme::accent, 354);
      continue;
    }
    const auto &entry = slots[i - static_cast<std::size_t>(writing)];
    c.text(x + 40, r + 9, 16, entry.name, focus ? theme::surface : theme::text,
           222);
    c.text(x + 272, r + 11, 13, entry.valid ? entry.map : "Unreadable",
           focus ? theme::surface
                 : (entry.valid ? theme::muted : theme::warning),
           145);
  }
  if (count() > rows) {
    const float h = static_cast<float>(rows) * stride;
    c.box(x + 435,
          y + top +
              static_cast<float>(first()) * h / static_cast<float>(count()),
          3,
          std::max(4.f,
                   h * static_cast<float>(rows) / static_cast<float>(count())),
          theme::accent, 1);
  }
  const float a = x + 463;
  c.box(x + 448, y + 102, 455, 363, theme::well);
  const auto &state = sim.state();
  if (editing) {
    c.text(a, y + 118, 13, "NEW SAVE    /    NAME", theme::accent);
    c.box(a, y + 151, 421, 56, theme::control);
    c.text(a + 14, y + 165, 20, name.empty() ? "Type a name" : name + "_",
           name.empty() ? theme::muted : theme::text, 393);
    c.text(a, y + 222, 14,
           std::to_string(name.size()) +
               " / 64 UTF-8 bytes      No extension needed",
           theme::muted, 418);
    c.text(a, y + 273, 18, sim.landscape.map.friendly_name, theme::text, 420);
    c.text(a, y + 307, 16, platform::utf8(sim.selection.vehicle.bus.filename()),
           theme::muted, 420);
    c.text(a, y + 346, 15,
           display_date(state.date) + "      " + clock_string(state.time) +
               "      " + distance(state.distance),
           theme::text, 420);
    c.text(a, y + 407, 14, "A matching slot needs a second confirmation.",
           theme::muted, 420);
  } else if (slot && !slot->valid) {
    c.text(a, y + 122, 14, "UNAVAILABLE", theme::warning);
    c.text(a, y + 160, 20, slot->name, theme::text, 418);
    c.text(a, y + 213, 15, "The preview could not be read.", theme::muted, 417);
    c.text(a, y + 248, 15, "Choose a new name to preserve this file.",
           theme::muted, 417);
  } else {
    c.text(a, y + 117, 13,
           slot ? (confirm ? "CONFIRM SELECTION" : "SAVED JOURNEY")
                : "CURRENT JOURNEY",
           confirm ? theme::warning : theme::accent);
    c.text(a, y + 140, 23, slot ? slot->map : sim.landscape.map.friendly_name,
           theme::text, 418);
    const auto time = slot ? clock_string(static_cast<float>(slot->seconds))
                           : clock_string(state.time);
    c.text(a, y + 178, 16,
           (slot ? display_date(parse_date(slot->date))
                 : display_date(state.date)) +
               "     " + time,
           theme::muted, 418);
    const auto line = slot ? slot->line : state.line;
    const auto destination = slot ? slot->destination : state.destination;
    c.text(a, y + 218, 18,
           line.empty() && destination.empty() ? "No destination"
                                               : line + "    " + destination,
           theme::text, 418);
    c.text(a, y + 250, 15,
           slot ? slot->bus
                : platform::utf8(sim.selection.vehicle.bus.filename()),
           theme::muted, 418);
    c.box(a, y + 284, 421, 1, theme::control);
    const auto item = [&](float dx, float dy, const char *label,
                          const std::string &value) {
      c.text(a + dx, y + dy, 13, label, theme::muted, 185);
      c.text(a + dx, y + dy + 20, 18, value, theme::text, 196);
    };
    item(0, 304, "DISTANCE", distance(slot ? slot->distance : state.distance));
    item(212, 304, "STOPS SERVED",
         slot ? std::to_string(slot->served)
              : std::to_string(sim.route.served_count));
    item(0, 362, "ON BOARD",
         slot ? std::to_string(slot->onboard)
              : std::to_string(sim.route.onboard));
    item(212, 362, "SIMULATION TICK",
         std::to_string(slot ? slot->ticks : sim.frame));
    c.text(a, y + 428, 14,
           slot ? "Version " + std::to_string(slot->version) +
                      (slot->automatic ? "     Automatic" : "     Manual")
                : "Preview of the current drive",
           theme::muted, 417);
  }
  std::string hint =
      editing
          ? "Enter    Save       Backspace    Edit       Esc    Cancel"
          : "↑ ↓    Select      Tab    Mode      N    New      F5    Refresh";
  if (confirm)
    hint = writing ? "Replace the selected save?"
                   : "Leave this drive and restore the selected journey?";
  if (!message.empty())
    hint = message;
  c.text(x + 28, y + 497, 15, hint,
         confirm || !message.empty() ? theme::warning : theme::muted, 536);
  button(575, 487, 122, confirm || editing ? "Back" : "Close", false);
  button(705, 487, 198,
         writing ? (confirm           ? "Replace"
                    : editing || slot ? "Save"
                                      : "Name save")
                 : (confirm ? "Restore" : "Load"),
         true);
}

} // namespace openbus::app
