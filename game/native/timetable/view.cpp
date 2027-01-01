#include "view.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace openbus::timetable {
namespace {
constexpr std::size_t history_limit = 24;
std::size_t last(std::size_t n) { return n ? n - 1 : 0; }
std::size_t shifted(std::size_t i, int delta, std::size_t max) {
  if (delta < 0)
    return i - std::min(i, static_cast<std::size_t>(-delta));
  return std::min(max, i + static_cast<std::size_t>(delta));
}
} // namespace

Workbench::Workbench(Project project, ViewOptions prefs)
    : draft(std::move(project)), options(std::move(prefs)) {
  if (options.dirty)
    revision = ++serial;
  changed();
  notify("Select a row to edit   ·   Ctrl K opens the command editor   ·   F1 "
         "shows shortcuts");
}

void Workbench::normalize() {
  line = std::min(line, last(draft.lines.size()));
  trip = std::min(trip, last(draft.trips.size()));
  track = std::min(track, last(draft.tracks.size()));
  group = std::min(group, last(draft.ai.groups.size()));
  tour = draft.lines.empty()
             ? 0
             : std::min(tour, last(draft.lines[line].tours.size()));
  profile = draft.trips.empty()
                ? 0
                : std::min(profile, last(draft.trips[trip].profiles.size()));
}

void Workbench::reset_plot() {
  diagram.reset();
  preview.reset();
  preview_error.clear();
  plot_error.clear();
  zoom = 1;
  offset = 0;
}

void Workbench::changed() {
  normalize();
  reset_plot();
  issues = draft.validate();
}

void Workbench::ensure_plot() {
  if (diagram || !plot_error.empty() || draft.lines.empty())
    return;
  try {
    diagram =
        draft.diagram(draft.lines[line].name, options.reference, options.day);
  } catch (const std::exception &e) {
    plot_error = e.what();
  }
}

void Workbench::notify(std::string text, bool error) {
  failed = error;
  status = std::move(text);
}

void Workbench::execute(std::string_view edit) {
  auto pending = draft;
  timetable::apply(pending, edit);
  if (pending.lines.size() > draft.lines.size()) {
    line = pending.lines.size() - 1;
    tour = 0;
    side_first = first = 0;
    options.page = Page::Tours;
  } else if (line < pending.lines.size() &&
             pending.lines[line].tours.size() >
                 draft.lines[line].tours.size()) {
    tour = pending.lines[line].tours.size() - 1;
    first = 0;
    side_first = tour >= static_cast<Index>(panel_rows)
                     ? tour + 1 - static_cast<Index>(panel_rows)
                     : 0;
  }
  if (pending.trips.size() > draft.trips.size()) {
    trip = pending.trips.size() - 1;
    profile = 0;
    first = 0;
    side_first = trip >= static_cast<Index>(panel_rows)
                     ? trip + 1 - static_cast<Index>(panel_rows)
                     : 0;
    options.page = Page::Trips;
  } else if (trip < pending.trips.size() &&
             pending.trips[trip].profiles.size() >
                 draft.trips[trip].profiles.size())
    profile = pending.trips[trip].profiles.size() - 1;
  if (pending.tracks.size() > draft.tracks.size()) {
    track = pending.tracks.size() - 1;
    if (pending.trips.size() == draft.trips.size())
      page(Page::Tracks);
    show_stops = false;
  }
  if (pending.ai.groups.size() > draft.ai.groups.size()) {
    group = pending.ai.groups.size() - 1;
    page(Page::Fleet);
  }
  if (past.size() >= history_limit)
    past.pop_front();
  past.push_back({std::move(draft), revision});
  draft = std::move(pending);
  revision = ++serial;
  future.clear();
  changed();
  notify("Applied   " + std::string(edit));
}

void Workbench::undo(bool redo) {
  auto &src = redo ? future : past;
  auto &dst = redo ? past : future;
  if (src.empty())
    return;
  dst.push_back({std::move(draft), revision});
  draft = std::move(src.back().project);
  revision = src.back().revision;
  src.pop_back();
  first = side_first = 0;
  changed();
  notify(redo ? "Redid edit" : "Undid edit");
}

void Workbench::page(Page which) {
  options.page = which;
  first = side_first = 0;
  reset_plot();
}

void Workbench::slide(int delta) {
  if (draft.lines.empty())
    return;
  line = shifted(line, delta, draft.lines.size() - 1);
  first = tour = side_first = 0;
  options.reference.clear();
  reset_plot();
}

void Workbench::dialog_open(Dialog kind, std::string heading,
                            std::string prompt, std::string value) {
  dialog = kind;
  title = std::move(heading);
  hint = std::move(prompt);
  input = std::move(value);
  caret = input.size();
  failed = false;
}

bool Workbench::typing() const {
  return dialog == Dialog::Command || dialog == Dialog::Save ||
         dialog == Dialog::Export || dialog == Dialog::Diagram;
}

void Workbench::save() {
  if (options.file.empty()) {
    dialog_open(Dialog::Save, "Save timetable",
                "Choose an .omt file outside the game directory",
                "timetable.omt");
    return;
  }
  draft.save(options.file);
  saved = revision;
  notify("Saved   " + options.file.string());
}

void Workbench::command(std::string value) {
  dialog_open(Dialog::Command, "Edit command",
              "Enter applies the change   ·   Ctrl A clears this field",
              std::move(value));
}

void Workbench::help() {
  dialog_open(Dialog::Help, "Workbench shortcuts", "", "");
}

void Workbench::escape() {
  if (dialog != Dialog::None) {
    dialog = Dialog::None;
    notify("Ready");
  } else
    quit();
}

void Workbench::quit() {
  if (dirty())
    dialog_open(Dialog::Confirm, "Discard unsaved edits?",
                "Save the draft or return to editing to keep your changes.",
                "");
  else
    running = false;
}

void Workbench::text(std::string_view value) {
  if (!typing() || value.empty())
    return;
  if (input.size() + value.size() > 2048 ||
      value.find_first_of("\r\n") != value.npos ||
      value.find('\0') != value.npos)
    throw std::invalid_argument("enter one short line at a time");
  (void)from_utf8(value);
  input.insert(caret, value);
  caret += value.size();
  failed = false;
}

void Workbench::cursor(int direction) {
  if (!typing())
    return;
  if (direction < -1)
    caret = 0;
  else if (direction > 1)
    caret = input.size();
  else if (direction < 0 && caret) {
    do {
      --caret;
    } while (caret && (input[caret] & 0xc0) == 0x80);
  } else if (direction > 0 && caret < input.size()) {
    do {
      ++caret;
    } while (caret < input.size() && (input[caret] & 0xc0) == 0x80);
  }
}

void Workbench::backspace(bool clear) {
  if (!typing())
    return;
  const auto end = caret;
  if (clear) {
    input.clear();
    caret = 0;
  } else {
    cursor(-1);
    input.erase(caret, end - caret);
  }
}

void Workbench::accept() {
  switch (dialog) {
  case Dialog::None:
    command();
    return;
  case Dialog::Command:
    execute(input);
    break;
  case Dialog::Save:
    draft.save(input);
    options.file = input;
    saved = revision;
    notify("Saved   " + input);
    break;
  case Dialog::Export:
    draft.export_data(input);
    notify("Exported authored definitions to   " + input);
    break;
  case Dialog::Diagram:
    ensure_plot();
    if (!diagram)
      throw std::invalid_argument("select a valid diagram first");
    draft.save_diagram(*diagram, input);
    notify("Saved diagram   " + input);
    break;
  case Dialog::Confirm:
  case Dialog::Help:
    break;
  }
  dialog = Dialog::None;
}

void Workbench::press(float x, float y) {
  move(x, y);
  for (auto it = buttons.rbegin(); it != buttons.rend(); ++it)
    if (it->contains(x, y)) {
      const auto action = it->run;
      buttons.clear();
      if (action)
        action();
      return;
    }
}

void Workbench::wheel(int amount, bool shift) {
  if (dialog != Dialog::None || !amount)
    return;
  if (px < 246) {
    side_first = shifted(side_first, amount, 4096);
    return;
  }
  if (options.page == Page::Diagram && shift) {
    offset = std::clamp(offset + .12f * static_cast<float>(amount) / zoom, 0.f,
                        1.f - 1.f / zoom);
    return;
  }
  first = shifted(first, amount, options.page == Page::Tracks ? 100000 : 10000);
}

} // namespace openbus::timetable
