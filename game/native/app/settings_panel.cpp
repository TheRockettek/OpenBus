#include "settings_panel.hpp"
#include "dialog.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <array>

namespace openbus::app {
namespace {
using dialog::Rect;
constexpr int width = 960, height = 582;
constexpr std::array names{"General", "Controls", "Interface", "Graphics",
                           "Mirrors", "Sound",    "Traffic",   "Effects",
                           "Post FX", "Network"};
constexpr Rect online_mode{20, 104, 448, 44}, offline_mode{492, 104, 448, 44};
constexpr Rect name_box{244, 188, 696, 42};
constexpr Rect edit_overlay{492, 385, 448, 42};
constexpr Rect edit_controls{20, 60, 448, 42};
constexpr auto tab_count = static_cast<int>(names.size());
constexpr Rect ok{772, 528, 168, 38}, cancel{644, 528, 118, 38},
    defaults{20, 528, 145, 38};
constexpr Rect preset{20, 329, 448, 36}, load_saved{492, 329, 219, 36},
    save_profile{721, 329, 219, 36};
constexpr std::size_t per_column = 11;
constexpr float arrow_width = 32;

SettingsTab tab_for(const Preference &field) {
  if (field.name == "remote-buses")
    return SettingsTab::Network;
  constexpr std::array post{
      "smaa", "smaa-threshold", "smaa-steps",     "taa",
      "ao",   "ao-radius",      "screen-wetness", "reflection-range",
      "gi",   "gi-radius",      "auto-exposure",  "exposure-speed"};
  if (std::ranges::find(post, field.name) != post.end())
    return SettingsTab::PostEffects;
  constexpr std::array effects{
      "cascades",   "cascade-extent",  "hdr",          "exposure",
      "bloom",      "bloom-threshold", "bloom-radius", "surface-wetness",
      "scattering", "height-fog",      "fog-height",   "snow-effect",
      "snow-size"};
  if (std::ranges::find(effects, field.name) != effects.end())
    return SettingsTab::Effects;
  constexpr std::array interface_fields{
      "driving-aids",      "hud-padding-x",    "hud-padding-y",
      "hud-avoid-mirrors", "ui-scale",         "minimap-3d",
      "minimap-buildings", "baked-minimap",    "panini",
      "panini-squeeze",    "route-markers",    "speed-units",
      "camera-transition", "free-camera-speed", "player-driver"};
  if (std::ranges::find(interface_fields, field.name) != interface_fields.end())
    return SettingsTab::Interface;
  if (field.name.contains("mirror"))
    return SettingsTab::Mirrors;
  // Streaming distance is a graphics control that applies on the next drive.
  if (field.page == Page::Display || field.name == "range")
    return SettingsTab::Graphics;
  if (field.page == Page::Sound)
    return SettingsTab::Sound;
  if (field.name == "collisions" || field.name == "ticket-mode" ||
      field.name == "wear" || field.name == "auto-start-bus" ||
      field.name == "auto-indicators" || field.name == "auto-heating" ||
      field.name == "auto-metar" || field.name == "auto-lights" ||
      field.name == "auto-interior-lights" || field.name == "auto-doors" ||
      field.driving_response() || field.name == "junction-grades" ||
      field.name == "auto-clearance")
    return SettingsTab::General;
  return SettingsTab::Traffic;
}
bool slider(const Preference &field) {
  return field.driving_response() || field.name == "volume" ||
         field.name == "range" || field.name == "parking" ||
         field.name == "passenger-factor" || field.name == "cars" ||
         field.name == "walkers" || field.name == "buses" ||
         field.name == "trains" || field.name == "max-fps" ||
         field.name == "mirror-fps" || field.name == "mirror-range" ||
         field.name == "particle-limit";
}
Rect tab(std::size_t index) {
  constexpr float pitch = 920.f / tab_count;
  return {20 + pitch * static_cast<float>(index), 2, pitch - 1, 42};
}
std::size_t column_rows(SettingsTab page, std::size_t count) {
  if (page == SettingsTab::General || page == SettingsTab::Effects ||
      page == SettingsTab::PostEffects)
    return (count + 1) / 2;
  return std::max(per_column, (count + 1) / 2);
}
Rect row_bounds(std::size_t index, std::size_t rows_per_column,
                SettingsTab page) {
  if (page == SettingsTab::Network)
    return {20, 248, 920, 40};
  // General also hosts the preset chooser below the preference rows.
  const float available = page == SettingsTab::General ? 222.f : 398.f;
  const float pitch =
      std::min(37.f, available / static_cast<float>(rows_per_column));
  return {index >= rows_per_column ? 492.f : 20.f,
          60 + pitch * static_cast<float>(index % rows_per_column), 448,
          pitch - 1};
}
Rect value_bounds(Rect row) { return {row.x + 224, row.y + 2, 222, row.h - 4}; }
void arrows(const dialog::Form &form, Rect r, std::string label,
            render::Color color, float fraction = -1) {
  form.fill(r, theme::well);
  if (fraction >= 0)
    form.fill({r.x + arrow_width, r.y + r.h - 3,
               fraction * (r.w - 2 * arrow_width), 3},
              theme::accent);
  form.button({r.x, r.y, arrow_width, r.h}, "−");
  form.button({r.x + r.w - arrow_width, r.y, arrow_width, r.h}, "+");
  form.center({r.x + arrow_width, r.y, r.w - 2 * arrow_width, r.h},
              std::move(label), color);
}
} // namespace

void SettingsPanel::select(SettingsTab index) {
  page = index;
  selected = 0;
  rows.clear();
  for (const auto &f : preferences())
    if (tab_for(f) == page)
      rows.push_back(&f);
}

void SettingsPanel::name_text(std::string_view text) {
  if (!editing_name())
    return;
  status.clear();
  auto &name = draft.values.player_name;
  if (text == "\b") {
    if (replace_name)
      name.clear();
    else if (!name.empty()) {
      auto end = name.size() - 1;
      while (end && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80)
        --end;
      name.resize(end);
    }
  } else {
    auto candidate = (replace_name ? std::string{} : name) + std::string(text);
    try {
      Options::validate_player_name(candidate);
    } catch (const std::exception &ex) {
      status = ex.what();
      return;
    }
    name = std::move(candidate);
  }
  replace_name = false;
}

void SettingsPanel::apply_next(Options &o) const {
  if (next)
    next->copy_page(o, Page::Simulation);
}
void SettingsPanel::show(const MenuContext &s, SettingsTab initial) {
  status.clear();
  visible = true;
  controls_requested = false;
  overlay.close();
  files.clear();
  profile = 0;
  select(initial);
  draft = Preferences::current(s.options);
  apply_next(draft.values);
  try {
    files = installed_presets(s.content);
  } catch (const std::exception &ex) {
    status = ex.what();
  }
}
void SettingsPanel::load(const MenuContext &s, int index) {
  const int count = static_cast<int>(files.size()) + 1;
  const int slot = (index + count) % count;
  if (slot == 0) {
    draft = Preferences::current(s.options);
    apply_next(draft.values);
    status = "Restored current values.";
  } else {
    auto preset_values = Preferences::preset(
        s.content, files[static_cast<std::size_t>(slot - 1)]);
    preset_values.values.online = draft.values.online;
    preset_values.values.remote_buses = draft.values.remote_buses;
    preset_values.values.player_name = draft.values.player_name;
    draft = std::move(preset_values);
    status = std::to_string(draft.imported) + " records mapped. " +
             std::to_string(draft.omitted) +
             " original settings skipped. Use --inspect-settings for details.";
  }
  profile = slot;
}

void SettingsPanel::action(const MenuContext &s, Key k) {
  if (!visible)
    return;
  if (editor()) {
    using Command = HudEditor::Command;
    if (k == Key::Cancel)
      editor_command(Command::Back);
    else if (k == Key::Confirm || k == Key::Accept)
      editor_command(Command::Confirm);
    else if (k == Key::Up || k == Key::Down)
      editor_command(k == Key::Up ? Command::Previous : Command::Next);
    else if (k == Key::Left || k == Key::Right)
      editor_move(k == Key::Left ? -1 : 1, 0);
    return;
  }
  if (page == SettingsTab::Network) {
    if (k == Key::Down || k == Key::Up) {
      selected = (selected + (k == Key::Down ? 1 : 2)) % 3;
      replace_name = true;
      status.clear();
      return;
    }
    if (k == Key::Left || k == Key::Right) {
      if (selected == 2)
        draft.values.remote_buses = !draft.values.remote_buses;
      else if (!editing_name())
        draft.values.online = k == Key::Left;
      return;
    }
  }
  const int count = static_cast<int>(rows.size());
  if (k == Key::Confirm) {
    if (page == SettingsTab::Controls) {
      controls_requested = true;
      return;
    }
    k = Key::Accept;
  }
  if (!count &&
      (k == Key::Up || k == Key::Down || k == Key::Left || k == Key::Right))
    return;
  status.clear();
  try {
    if (k == Key::Save || k == Key::Accept) {
      if (draft.values.player_name.empty() && !draft.values.online)
        draft.values.player_name = "Driver";
      Options::validate_player_name(draft.values.player_name);
    }
    switch (k) {
    case Key::EditOverlay:
      if (page == SettingsTab::Interface)
        open_editor();
      break;
    case Key::Up:
      selected = (selected + count - 1) % count;
      break;
    case Key::Down:
      selected = (selected + 1) % count;
      break;
    case Key::Left:
    case Key::Right:
      rows.at(static_cast<std::size_t>(selected))
          ->change(draft.values, k == Key::Left ? -1 : 1);
      break;
    case Key::Previous:
      select(static_cast<SettingsTab>((static_cast<int>(page) + tab_count - 1) %
                                      tab_count));
      break;
    case Key::Next:
      select(
          static_cast<SettingsTab>((static_cast<int>(page) + 1) % tab_count));
      break;
    case Key::PrevPreset:
      load(s, profile < 0 ? 0 : profile - 1);
      break;
    case Key::NextPreset:
      load(s, profile < 0 ? 0 : profile + 1);
      break;
    case Key::Defaults:
      draft = Preferences{};
      profile = -1;
      status = "Native defaults loaded for preview.";
      break;
    case Key::Load:
      draft = Preferences::read(user_folder(s.content, true, false) /
                                "preferences.omsp");
      profile = -2;
      status = "Local preferences loaded for preview.";
      break;
    case Key::Save:
      draft.save(s.content,
                 user_folder(s.content, true, true) / "preferences.omsp");
      status = "Saved preferences for the next interactive launch.";
      break;
    case Key::Confirm:
    case Key::Accept: {
      draft.save(s.content,
                 user_folder(s.content, true, true) / "preferences.omsp");
      draft.copy_page(s.edit_options(), Page::Display);
      draft.copy_page(s.edit_options(), Page::Sound);
      const bool changed = std::any_of(
          preferences().begin(), preferences().end(), [&](const auto &f) {
            return f.page == Page::Simulation &&
                   f.get(s.options) != f.get(draft.values);
          });
      if (!s.session) {
        draft.copy_page(s.edit_options(), Page::Simulation);
        next.reset();
      } else if (changed)
        next = draft;
      else
        next.reset();
      close();
      s.message(changed ? "Preferences updated   •   F10 for service changes"
                        : "Preferences updated");
      break;
    }
    case Key::Cancel:
      close();
      break;
    }
  } catch (const std::exception &ex) {
    status = ex.what();
  }
}

void SettingsPanel::pointer(const MenuContext &s, float x, float y, int w,
                            int h, bool down) {
  if (!visible)
    return;
  if (editor()) {
    overlay.pointer(draft.values, x, y, w, h, down);
    return;
  }
  if (!down)
    return;
  const dialog::Layout form(w, h, width, height);
  auto hit = [&](Rect r) { return form.inside(r, x, y); };
  if (hit(form.close_box()) || hit(cancel)) {
    action(s, Key::Cancel);
    return;
  }
  if (hit(ok)) {
    action(s, Key::Accept);
    return;
  }
  if (hit(defaults)) {
    action(s, Key::Defaults);
    return;
  }
  for (std::size_t i = 0; i < names.size(); ++i)
    if (hit(tab(i))) {
      select(static_cast<SettingsTab>(i));
      status.clear();
      return;
    }
  if (page == SettingsTab::Network) {
    if (hit(row_bounds(0, 1, page))) {
      selected = 2;
      action(s, Key::Right);
      return;
    }
    if (hit(online_mode) || hit(offline_mode))
      draft.values.online = hit(online_mode);
    selected = hit(name_box) || hit({20, 188, 224, 42}) ? 1 : 0;
    replace_name = true;
    status.clear();
    return;
  }
  if (page == SettingsTab::Interface && hit(edit_overlay)) {
    open_editor();
    return;
  }
  if (page == SettingsTab::Controls && hit(edit_controls)) {
    controls_requested = true;
    return;
  }
  if (page == SettingsTab::General) {
    if (hit(preset)) {
      action(s, x < form.left(preset.x + preset.w * .5f) ? Key::PrevPreset
                                                         : Key::NextPreset);
      return;
    }
    if (hit(load_saved)) {
      action(s, Key::Load);
      return;
    }
    if (hit(save_profile)) {
      action(s, Key::Save);
      return;
    }
  }
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto row = row_bounds(i, column_rows(page, rows.size()), page);
    if (!hit(row))
      continue;
    selected = static_cast<int>(i);
    status.clear();
    const auto &field = *rows[i];
    if (std::holds_alternative<bool Options::*>(field.member)) {
      action(s, Key::Right);
      break;
    }
    const auto r = value_bounds(row);
    if (!hit(r))
      break;
    const auto left = form.left(r.x + arrow_width);
    const auto right = form.left(r.x + r.w - arrow_width);
    if (x < left || x >= right) {
      action(s, x < left ? Key::Left : Key::Right);
    } else if (slider(field)) {
      // Endpoints may not be integer multiples of the step size.
      const double fraction = (x - left) / std::max(1.f, right - left - 1);
      double value = std::lerp(field.minimum, field.maximum, fraction);
      value = std::round(value / field.step) * field.step;
      if (fraction <= 0)
        value = field.minimum;
      if (fraction >= 1)
        value = field.maximum;
      field.set(draft.values, std::clamp(value, field.minimum, field.maximum));
    }
    break;
  }
}

void SettingsPanel::draw(render::Frame &f, const MenuContext &s) const {
  if (!visible)
    return;
  if (editor()) {
    overlay.draw(f, draft.values, s);
    return;
  }
  dialog::Form form(f, width, height);
  form.window("Settings");
  form.fill({20, 43, 920, 1}, theme::line);
  for (std::size_t i = 0; i < names.size(); ++i)
    form.tabs(tab(i), names[i], static_cast<SettingsTab>(i) == page);
  const auto rows_per_column = column_rows(page, rows.size());
  const bool columns = rows.size() > rows_per_column;
  if (columns)
    form.fill({479, 60, 1, 398}, theme::line);
  if (page == SettingsTab::Network) {
    const auto &values = draft.values;
    form.label(20, 65, "Multiplayer", 920, theme::text, 20);
    form.button(online_mode, "Online Mode", values.online);
    form.button(offline_mode, "Offline Mode", !values.online);
    form.label(20, 201, "Display name", 215);
    form.frame(name_box, editing_name() ? theme::accent : theme::line,
               editing_name() && replace_name ? theme::active : theme::well);
    form.label(
        256, 201,
        values.player_name + (editing_name() && !replace_name ? "|" : ""), 670);
    form.label(20, 307, "Minimap server", 215);
    form.label(256, 307, s.options.multiplayer, 670, theme::muted);
    form.fill({20, 358, 920, 1}, theme::line);
    form.label(20, 382,
               "Online Mode shares your display name, bus, map position, "
               "speed, horn and trip details",
               920);
    form.label(20, 410,
               "including passenger count with everyone viewing the minimap.",
               920);
  }
  if (page == SettingsTab::Controls) {
    form.button(edit_controls, "Enter    Edit keybindings and controllers",
                true);
    form.label(
        20, 120,
        "Assign keyboard actions and calibrate wheel, pedals or joystick.",
        918);
    form.label(
        20, 150,
        "Import the installed OMSI keyboard or save your own controls profile.",
        918, theme::muted);
    form.label(20, 180, "Controls are applied separately in the input editor.",
               918, theme::muted);
  }

  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto &field = *rows[i];
    auto row = row_bounds(i, rows_per_column, page);
    const auto r = value_bounds(row);
    const bool active =
        static_cast<int>(i) + (page == SettingsTab::Network ? 2 : 0) ==
        selected;
    const bool changed = field.get(s.options) != field.get(draft.values);
    if (!columns)
      row.w = 920;
    if (active || i % 2 == 0)
      form.fill(row, active ? theme::active : theme::row);
    if (active)
      form.fill({row.x, row.y, 3, row.h}, theme::accent);
    const auto inset = page == SettingsTab::General ? (row.h - 17) / 2 : 10.f;
    form.label(row.x + 12, row.y + inset, std::string(field.label), 207);
    auto value = field.display(draft.values);
    const auto color = changed ? theme::accent : theme::text;
    if (std::holds_alternative<bool Options::*>(field.member)) {
      form.fill(r, theme::control);
      form.center(r, std::move(value), color);
    } else {
      const auto t =
          slider(field)
              ? static_cast<float>((field.get(draft.values) - field.minimum) /
                                   (field.maximum - field.minimum))
              : -1.f;
      arrows(form, r, std::move(value), color, t);
    }
    if (!columns)
      form.label(492, row.y + 11, std::string(field.hint), 435, theme::muted,
                 13);
  }

  if (page == SettingsTab::Interface)
    form.button(edit_overlay, "E    Edit driving overlay", true);
  if (page == SettingsTab::General) {
    form.label(20, 288, "Preferences", 250, theme::text, 19);
    form.fill({20, 315, 920, 1}, theme::line);
    const auto source =
        profile == -2   ? "Saved preferences"
        : profile == -1 ? "OpenBus defaults"
        : profile == 0
            ? "Current drive"
            : platform::utf8(
                  files.at(static_cast<std::size_t>(profile - 1)).stem());
    arrows(form, preset, source, theme::text);
    form.button(load_saved, "Ctrl + L    Load saved");
    form.button(save_profile, "Ctrl + S    Save preview");
    form.label(20, 380,
               "Use [ and ] to preview installed presets. Saving a preview "
               "keeps the current drive unchanged.",
               918, theme::muted);
  }
  form.fill({20, 469, 920, 43}, theme::well);
  if (!status.empty())
    form.label(32, 481, status, 893);
  else if (page == SettingsTab::Network && selected == 2)
    form.label(32, 481,
               "Nearby online buses are visible to you and cannot collide with "
               "local traffic.",
               893, theme::muted);
  else if (page == SettingsTab::Network)
    form.label(32, 481,
               editing_name() ? "Type to replace your name. Ctrl + A selects "
                                "all. Use up to 48 UTF-8 bytes."
                              : "Use left or right to choose a mode and down "
                                "to edit your display name.",
               893, theme::muted);
  else if (rows.empty())
    form.label(32, 481, "Open the input editor to change or import controls.",
               893, theme::muted);
  else if (columns)
    form.label(32, 481,
               std::string(rows.at(static_cast<std::size_t>(selected))->hint),
               893, theme::muted);
  else {
    const auto &field = *rows.at(static_cast<std::size_t>(selected));
    form.label(32, 481, std::string(field.label), 212);
    form.label(255, 481, "Current    " + field.display(s.options), 315,
               theme::muted);
    form.label(584, 481, "Default    " + field.display(Options{}), 340,
               theme::muted);
  }
  form.button(defaults, "Home    Defaults");
  form.label(185, 538, "Tab    Page       ↑ ↓    Select       ← →    Adjust",
             435, theme::muted, 14);
  form.button(cancel, "Esc    Cancel");
  form.button(
      ok, page == SettingsTab::Controls ? "Apply settings" : "Enter    Apply",
      true);
}
} // namespace openbus::app
