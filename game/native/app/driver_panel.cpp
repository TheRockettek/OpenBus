#include "driver_panel.hpp"
#include "canvas.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <cstdio>

namespace openbus::app {
namespace {
constexpr float width = 980, height = 590, top = 116, stride = 45;
constexpr std::size_t rows = 8, per_page = 6;
std::string kilometres(double value) {
  char out[64];
  std::snprintf(out, sizeof out, "%.2f km", value / 1000);
  return out;
}
} // namespace

std::size_t DriverPanel::first() const {
  return cursor < rows ? 0 : cursor - rows + 1;
}
void DriverPanel::error(std::string message) {
  status = std::move(message);
  confirm = false;
}
void DriverPanel::close() {
  active = edit = history = confirm = false;
  entries.clear();
  current = draft = {};
  source.reset();
  book = {};
  totals = {};
}

void DriverPanel::show(const MenuContext &s) {
  close();
  active = true;
  entries.push_back({Kind::Local, "", "Local driver"});
  std::size_t focus = 0;
  std::string warning;
  try {
    for (auto &card : DriverCard::list(s.content)) {
      if (s.options.card && s.options.card->id == card.id)
        focus = entries.size();
      entries.push_back({Kind::Card, card.id, card.name, card.archived});
    }
  } catch (const std::exception &ex) {
    warning = ex.what();
  }
  try {
    for (const auto &file : driver::profiles(s.content)) {
      if (s.report.original && file == s.report.original->file.filename())
        focus = entries.size();
      const auto name = platform::utf8(file);
      entries.push_back({Kind::Original, name, name});
    }
  } catch (const std::exception &ex) {
    warning = ex.what();
  }
  select(s, focus);
  if (!warning.empty())
    error(warning);
}

void DriverPanel::select(const MenuContext &s, std::size_t index) {
  cursor = std::min(index, entries.size() - 1);
  page = 0;
  confirm = available = false;
  current = {};
  source.reset();
  book = {};
  totals = {};
  status.clear();
  const auto &entry = entries[cursor];
  try {
    if (entry.kind == Kind::Card) {
      current = DriverCard::find(s.content, entry.id);
      auto path = current.logbook(s.content);
      if (s.options.card && s.options.card->id == current.id &&
          !s.options.logbook.empty())
        path = s.options.logbook;
      if (fs::exists(path)) {
        verify_output(s.content, path);
        if (fs::file_size(path)) {
          book = driver::Book::read(path);
          if (book.profile != current.identity())
            throw std::runtime_error("Driver and logbook differ");
          totals = book.total();
        }
      }
    } else if (entry.kind == Kind::Original) {
      source = driver::Original::load(s.content, platform::path(entry.id));
      current.name = source->name;
      current.marker = source->gender;
      current.birthday = date_string(source->birthday);
      current.hired = date_string(source->hired);
      auto path = source->file;
      path.replace_extension(".bmp");
      const auto picture = s.content.find(path);
      if (!picture.empty())
        try {
          current.image(picture);
        } catch (const std::exception &ex) {
          status = ex.what();
        }
    } else
      current.name = entry.name;
    available = true;
  } catch (const std::exception &ex) {
    error(ex.what());
  }
}

void DriverPanel::begin(const MenuContext &s, bool create) {
  if (!create && (!available || entries[cursor].kind == Kind::Local)) {
    error("Select a native card to edit, or press N for a new driver.");
    return;
  }
  draft = create ? DriverCard::create("", s.date) : current;
  if (!create && source) {
    draft = DriverCard::create(current.name, source->hired);
    draft.portrait = current.portrait;
    draft.birthday = current.birthday;
    draft.marker = current.marker;
  }
  edit = replace = true;
  history = confirm = false;
  field = 0;
  status.clear();
}

void DriverPanel::adjust_marker(bool forward) {
  constexpr std::array<std::string_view, 3> values{"", "M", "F"};
  const auto n =
      std::find(values.begin(), values.end(), draft.marker) - values.begin();
  draft.marker = values[static_cast<std::size_t>((n + (forward ? 1 : 2)) % 3)];
}

void DriverPanel::text(std::string_view value) {
  if (!typing())
    return;
  status.clear();
  auto &dest = field ? draft.birthday : draft.name;
  try {
    std::string added = replace ? "" : dest;
    added += value;
    if (field) {
      if (added.size() > 10 ||
          added.find_first_not_of("0123456789-") != added.npos)
        throw std::invalid_argument(
            "Enter a date as YYYY-MM-DD or leave it blank.");
    } else
      driver::validate_name(added);
    dest = std::move(added);
    replace = false;
  } catch (const std::exception &ex) {
    error(ex.what());
  }
}

void DriverPanel::picture(const fs::path &file) {
  if (!edit) {
    error("Create or edit a native card before dropping a portrait.");
    return;
  }
  try {
    draft.image(file);
    status.clear();
  } catch (const std::exception &ex) {
    error(ex.what());
  }
}

void DriverPanel::apply_next(Options &options) const {
  if (!next)
    return;
  options.card = next->card;
  options.driver = next->driver;
  options.logbook = next->book;
}

void DriverPanel::choose(const MenuContext &s) {
  if (!available)
    return;
  auto choice = s.options;
  const auto &item = entries[cursor];
  if (item.kind == Kind::Card) {
    // Check again before selecting. Avoid a stale preview replacing
    // the display name or choosing a different revision.
    auto card = DriverCard::find(s.content, item.id);
    if (card.revision != current.revision)
      throw std::runtime_error("Card changed. Press F5 to refresh.");
    card.select(s.content, choice);
    if (s.options.card && s.options.card->id == card.id)
      choice.logbook = s.options.logbook;
  } else {
    choice.card.reset();
    choice.driver = item.id;
    choice.logbook.clear();
    if (source && s.report.original && s.report.original->file == source->file)
      choice.logbook = s.options.logbook;
  }
  const auto identity =
      choice.driver.empty() ? std::string("Local driver") : choice.driver;
  const bool future =
      !s.report.drive.id.empty() &&
      (identity != s.report.saved_profile() ||
       (!s.options.logbook.empty() && choice.logbook != s.options.logbook));
  if (!confirm) {
    confirm = true;
    status = !s.session    ? "Use this driver for the next journey?"
             : future      ? "Use this driver for the next F10 service?"
             : choice.card ? "Record this journey in the selected logbook?"
                           : "Use this driver for the current journey?";
    return;
  }
  if (future) {
    next = Selection{choice.card, choice.driver, choice.logbook};
    s.message("Next service    •    " + current.name);
  } else {
    s.identify(choice);
    next.reset();
    s.message("Driver    •    " + s.report.display_name);
  }
  remember_driver(s.content, choice);
  close();
}

void DriverPanel::action(const MenuContext &s, Key key) {
  if (!active)
    return;
  if (key == Key::Cancel) {
    if (edit) {
      edit = false;
      draft = {};
    } else if (confirm)
      confirm = false;
    else if (history)
      history = false;
    else
      close();
    status.clear();
    return;
  }
  if (key != Key::Apply || !confirm) {
    confirm = false;
    if (available || edit)
      status.clear();
  }
  if (edit) {
    if (key == Key::Up || key == Key::Down || key == Key::Tab) {
      do {
        field = (field + (key == Key::Up ? 3 : 1)) % 4;
      } while (field == 1 && !draft.revision);
      replace = true;
    } else if ((key == Key::Left || key == Key::Right) && field == 2)
      adjust_marker(key == Key::Right);
    else if (key == Key::Clear || key == Key::Backspace) {
      if (field == 3)
        draft.portrait.reset();
      else if (field == 2)
        draft.marker.clear();
      else {
        auto &dest = field ? draft.birthday : draft.name;
        if (key == Key::Clear || replace)
          dest.clear();
        else if (!dest.empty()) {
          auto i = dest.size() - 1;
          while (i && (static_cast<unsigned char>(dest[i]) & 0xc0) == 0x80)
            --i;
          dest.resize(i);
        }
      }
      replace = false;
    } else if (key == Key::Apply)
      try {
        draft.save(s.content);
        const auto id = draft.id;
        if (s.options.card && s.options.card->id == id) {
          s.rename_card(std::make_shared<DriverCard>(draft));
        }
        if (next && next->card && next->card->id == id)
          next->card = std::make_shared<DriverCard>(draft);
        show(s);
        for (std::size_t i = 0; i < entries.size(); ++i)
          if (entries[i].id == id) {
            select(s, i);
            break;
          }
        status = "Card saved. Select Use driver to activate it.";
      } catch (const std::exception &ex) {
        error(ex.what());
      }
    return;
  }
  if (key == Key::Archive || (key == Key::Apply && confirm && archive)) {
    if (!available || current.id.empty()) {
      error("Select a native driver to archive or restore.");
      return;
    }
    if (!current.archived &&
        ((s.options.card && s.options.card->id == current.id) ||
         (next && next->card && next->card->id == current.id) ||
         current.identity() == s.report.saved_profile())) {
      error("Choose a different driver for a new service before archiving this "
            "one.");
      return;
    }
    if (key == Key::Archive) {
      confirm = archive = true;
      status =
          current.archived
              ? "Restore this driver?"
              : "Archive this driver? The portrait and logbook will be kept.";
      return;
    }
    try {
      auto updated = current;
      updated.archived = !updated.archived;
      updated.save(s.content);
      show(s);
      for (std::size_t i = 0; i < entries.size(); ++i)
        if (entries[i].id == updated.id) {
          select(s, i);
          break;
        }
      status = updated.archived ? "Archived. Press A to restore this driver."
                                : "Driver restored.";
    } catch (const std::exception &ex) {
      error(ex.what());
    }
    return;
  }
  archive = false;
  const auto total = entries.size();
  switch (key) {
  case Key::New:
    begin(s, true);
    break;
  case Key::Edit:
    begin(s, false);
    break;
  case Key::Refresh:
    show(s);
    break;
  case Key::Up:
    select(s, cursor ? cursor - 1 : total - 1);
    break;
  case Key::Down:
    select(s, (cursor + 1) % total);
    break;
  case Key::Tab:
    history = !history;
    page = 0;
    break;
  case Key::Left:
  case Key::Prev:
    if (history) {
      if (page)
        --page;
    } else
      select(s, cursor >= rows ? cursor - rows : 0);
    break;
  case Key::Right:
  case Key::Next:
    if (history) {
      if ((page + 1) * per_page < book.entries.size())
        ++page;
    } else
      select(s, std::min(cursor + rows, total - 1));
    break;
  case Key::Apply:
    try {
      choose(s);
    } catch (const std::exception &ex) {
      error(ex.what());
    }
    break;
  default:
    break;
  }
}

void DriverPanel::point(const MenuContext &s, float px, float py, int w,
                        int h) {
  const auto scale = Canvas::factor(w, h);
  const float x = (px - static_cast<float>(w) / 2) / scale + width / 2;
  const float y = (py - static_cast<float>(h) / 2) / scale + height / 2;
  if (x < 0 || x > width || y < 0 || y > height)
    return;
  if (y >= 526 && y < 569) {
    if (x >= 779 && x < 951)
      action(s, Key::Apply);
    else if (x >= 650 && x < 770)
      action(s, Key::Cancel);
    else if (!edit && x >= 28 && x < 164)
      action(s, Key::New);
    else if (!edit && x >= 173 && x < 304)
      action(s, Key::Edit);
    else if (!edit && x >= 314 && x < 484 && !current.id.empty())
      action(s, Key::Archive);
    return;
  }
  if (edit) {
    if (x >= 394 && x < 934 && y >= 169 && y < (draft.revision ? 409 : 349)) {
      auto n = static_cast<std::size_t>((y - 169) / 60);
      if (n && !draft.revision)
        ++n;
      field = n;
      replace = true;
      if (n == 2)
        adjust_marker(true);
      if (n == 3 && x >= 815)
        draft.portrait.reset();
    }
    return;
  }
  if (y >= 28 && y < 71 && x >= 620 && x <= 951) {
    if (history != (x >= 790))
      action(s, Key::Tab);
    return;
  }
  if (history && y >= 430 && y < 471) {
    if (x >= 775 && x < 850)
      action(s, Key::Prev);
    else if (x >= 860 && x < 934)
      action(s, Key::Next);
  }
  if (x >= 25 && x < 365 && y >= top && y < top + stride * rows) {
    const auto at = first() + static_cast<std::size_t>((y - top) / stride);
    if (at < entries.size())
      select(s, at);
  }
}

void DriverPanel::draw(render::Frame &frame, const MenuContext &s) const {
  Canvas c(frame);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  c.window(x, y, width, height);
  c.text(x + 27, y + 23, 26, "Drivers", theme::text);
  c.text(x + 28, y + 67, 15, "Active    /    " + s.report.display_name,
         theme::muted, 556);
  auto button = [&](float left, float row, float w, const std::string &label,
                    bool active_button = false) {
    c.box(x + left, y + row, w, 42,
          active_button ? theme::accent : theme::control);
    c.text(x + left + 16, y + row + 10, 16, label,
           active_button ? theme::surface : theme::text, w - 27);
  };
  if (!edit) {
    button(620, 29, 161, "Overview", !history);
    button(790, 29, 161, "Logbook", history);
  }
  c.box(x + 26, y + 97, 928, 1, theme::control);
  for (std::size_t i = first(); i < std::min(entries.size(), first() + rows);
       ++i) {
    const auto &entry = entries[i];
    const float r = y + top + stride * static_cast<float>(i - first());
    bool focus = cursor == i && !edit;
    if (focus || i % 2 == 0)
      c.box(x + 25, r, 336, 41, focus ? theme::accent : theme::row);
    c.text(x + 39, r + 9, 15, entry.name, focus ? theme::surface : theme::text,
           213);
    c.text(x + 260, r + 11, 13,
           entry.archived                 ? "Archived"
           : entry.kind == Kind::Original ? "Installed"
           : entry.kind == Kind::Card     ? "Native"
                                          : "Guest",
           focus ? theme::surface : theme::muted, 95);
  }
  if (entries.size() > rows) {
    const auto scale =
        static_cast<float>(rows) / static_cast<float>(entries.size());
    c.box(x + 368, y + top + stride * static_cast<float>(first()) * scale, 3,
          std::max(4.f, stride * rows * scale), theme::accent, 1);
  }
  auto portrait = [&](const DriverCard &card, float left, float row,
                      float size) {
    c.box(x + left, y + row, size, size, theme::control);
    if (card.portrait) {
      const fs::path path = "@driver-card/preview";
      frame.images[path] = card.portrait;
      frame.ui.picture((x + left) * c.scale, (y + row) * c.scale,
                       size * c.scale, size * c.scale, path);
    } else {
      theme::driver_placeholder(frame.ui, (x + left) * c.scale,
                                (y + row) * c.scale, size * c.scale);
    }
  };
  c.box(x + 383, y + 116, 568, 359, theme::well);
  if (edit) {
    c.text(x + 401, y + 131, 17,
           draft.revision ? "Edit native card" : "New native card",
           theme::accent, 383);
    constexpr std::array labels{"Display name", "Birthday", "Marker",
                                "Portrait"};
    const std::array values{draft.name, draft.birthday, draft.marker,
                            std::string{}};
    for (std::size_t i = 0; i < 4; ++i) {
      if (i == 1 && !draft.revision)
        continue;
      const auto row =
          y + 169 +
          60 * static_cast<float>(i - (!draft.revision && i > 1 ? 1u : 0u));
      c.box(x + 395, row, 542, 51,
            field == i ? theme::control : theme::surface);
      c.text(x + 409, row + 14, 15, labels[i],
             field == i ? theme::accent : theme::muted, 142);
      if (i < 3) {
        auto value = values[i];
        if (i == 2)
          value = "‹    " + (value.empty() ? "Unset" : value) + "    ›";
        if (value.empty())
          value = i == 1 ? "Optional     YYYY-MM-DD" : "Type a name";
        else if (field == i && typing())
          value += replace ? "    •" : "_";
        c.text(x + 556, row + 13, 17, value, theme::text, 360);
      } else {
        portrait(draft, 556, draft.revision ? 353 : 293, 42);
        c.text(x + 610, row + 15, 14, "Drop an image here", theme::muted, 183);
        if (draft.portrait)
          c.text(x + 836, row + 15, 14, "Remove", theme::warning, 89);
      }
    }
    c.text(x + 405, y + 420, 14,
           "Tab   Next field      ← →   Marker      Delete   Clear field",
           theme::muted, 515);
    c.text(x + 405, y + 444, 13, "Name is required. Other fields are optional.",
           theme::muted, 515);
  } else if (!available) {
    c.text(x + 406, y + 144, 19, "Record unavailable", theme::warning);
  } else if (history) {
    c.text(x + 402, y + 131, 17, "RECORDED DUTIES", theme::accent);
    c.text(x + 761, y + 133, 14,
           std::to_string(book.entries.size()) + " journeys", theme::muted,
           166);
    if (book.entries.empty()) {
      c.text(x + 406, y + 222, 18, "No saved duties in this logbook.",
             theme::text);
      c.text(x + 406, y + 264, 15, "Choose a native card to record a drive.",
             theme::muted, 497);
    }
    for (std::size_t i = 0;
         i < per_page && page * per_page + i < book.entries.size(); ++i) {
      const auto &row =
          book.entries[book.entries.size() - 1 - page * per_page - i];
      const float at = y + 179 + 39 * static_cast<float>(i);
      c.text(x + 402, at, 14, display_date(parse_date(row.date)), theme::muted,
             102);
      c.text(x + 512, at, 14, row.line.empty() ? "—" : row.line, theme::text,
             52);
      c.text(x + 568, at, 14,
             platform::utf8(platform::path(row.map).filename()), theme::text,
             154);
      c.text(x + 725, at, 14, kilometres(row.metres),
             row.complete ? theme::accent : theme::text, 112);
      c.text(x + 839, at, 14, std::to_string(row.stops) + " stops",
             theme::muted, 92);
    }
    if (book.entries.size() > per_page) {
      c.text(
          x + 402, y + 439, 14,
          "Page " + std::to_string(page + 1) + " of " +
              std::to_string((book.entries.size() + per_page - 1) / per_page),
          theme::muted);
      button(775, 427, 74, "←");
      button(860, 427, 74, "→");
    }
  } else {
    portrait(current, 404, 139, 116);
    c.text(x + 540, y + 144, 22, current.name, theme::text, 386);
    c.text(x + 541, y + 187, 15,
           "Birthday     " + (current.birthday.empty()
                                  ? "—"
                                  : display_date(parse_date(current.birthday))),
           theme::muted, 236);
    c.text(x + 780, y + 187, 15,
           "Marker    " + (current.marker.empty() ? "—" : current.marker),
           theme::muted, 147);
    c.text(x + 541, y + 220, 15,
           current.hired.empty()
               ? "Session only"
               : "Hired     " + display_date(parse_date(current.hired)),
           theme::muted, 290);
    c.box(x + 403, y + 275, 524, 1, theme::control);
    auto item = [&](float left, float at, const char *label,
                    const std::string &value) {
      c.text(x + left, y + at, 12, label, theme::muted, 155);
      c.text(x + left, y + at + 21, 18, value, theme::text, 153);
    };
    item(404, 294, "DISTANCE",
         kilometres(source ? 100. * source->hectometres : totals.metres));
    item(589, 294, "STOPS",
         source ? std::to_string(source->stops) : std::to_string(totals.stops));
    item(771, 294, "PASSENGERS",
         source ? std::to_string(source->passengers)
                : std::to_string(totals.boarded));
    item(404, 360, "EARLY",
         source ? std::to_string(source->early) : std::to_string(totals.early));
    item(589, 360, "LATE",
         source ? std::to_string(source->late) : std::to_string(totals.late));
    item(771, 360, "TICKETS",
         source ? std::to_string(source->tickets)
                : std::to_string(totals.sold));
    const auto label =
        source ? "Installed record    /    Read only"
        : current.id.empty()
            ? "Guest    /    No logbook"
            : std::string(current.archived ? "Archived    /    "
                                           : "Native    /    ") +
                  std::to_string(book.entries.size()) +
                  (book.entries.size() == 1 ? " recorded journey"
                                            : " recorded journeys");
    c.text(x + 404, y + 429, 15, label, theme::accent, 515);
  }
  auto hint = status;
  if (hint.empty())
    hint = edit ? "Enter   Save card       Esc   Cancel"
                : "↑ ↓   Select      Tab   Change view      Page Up / Down   "
                  "Browse      F5   Refresh";
  c.text(x + 28, y + 488, 15, hint,
         !status.empty() ? theme::warning : theme::muted, 921);
  if (!edit) {
    button(27, 526, 137, "N   New");
    button(173, 526, 131, source ? "E   Copy" : "E   Edit");
    if (!current.id.empty())
      button(314, 526, 170, current.archived ? "A   Restore" : "A   Archive");
  }
  button(650, 526, 119, edit || confirm ? "Cancel" : "Close");
  button(779, 526, 172,
         edit      ? "Save card"
         : confirm ? "Confirm"
                   : "Use driver",
         true);
}
} // namespace openbus::app
