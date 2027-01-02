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
constexpr Rect edit_overlay{20, 385, 448, 42};
constexpr Rect edit_controls{20, 60, 448, 42};
constexpr auto tab_count = static_cast<int>(names.size());
constexpr Rect ok{772, 528, 168, 38}, cancel{644, 528, 118, 38},
    defaults{20, 528, 145, 38};
constexpr Rect preset{20, 358, 448, 36}, load_saved{492, 358, 219, 36},
    save_profile{721, 358, 219, 36};
constexpr float arrow_width = 32;
constexpr Rect remote_row{20, 248, 920, 40};
constexpr float choice_height = 29;
bool toggle(const Preference &f) {
  return f.name != "fsr1" && std::holds_alternative<bool Options::*>(f.member);
}
bool menu(const Preference &f) {
  constexpr std::array modes{"ticket-mode",
                             "wear",
                             "speed-units",
                             "scenery-lod",
                             "temporal-upscaler",
                             "frame-generation",
                             "traffic-interval",
                             "mirror-interval",
                             "ai-script-interval",
                             "scenery-script-interval",
                             "anisotropy",
                             "mirror-size",
                             "max-complexity",
                             "map-theme",
                             "fsr1"};
  return std::ranges::find(modes, f.name) != modes.end();
}
Rect tab(std::size_t index) {
  constexpr float pitch = 920.f / tab_count;
  return {20 + pitch * static_cast<float>(index), 2, pitch - 1, 42};
}
Rect auto_scale_button(Rect row) {
  return {row.x + 152, row.y + 4, 57, row.h - 8};
}
Rect value_bounds(Rect row) {
  return {row.x + 218, row.y + 2, row.w - 222, row.h - 4};
}
Rect track_bounds(Rect value) {
  return {value.x + 6, value.y, value.w - 100, value.h};
}
void arrows(const dialog::Form &form, Rect r, std::string label,
            render::Color color) {
  form.fill(r, theme::well);
  form.button({r.x, r.y, arrow_width, r.h}, "−");
  form.button({r.x + r.w - arrow_width, r.y, arrow_width, r.h}, "+");
  form.center({r.x + arrow_width, r.y, r.w - 2 * arrow_width, r.h},
              std::move(label), color);
}
} // namespace

void SettingsPanel::select(SettingsTab index) {
  page = index;
  selected = 0;
  hovered.reset();
  dragging.reset();
  choice.reset();
  rows.clear();
  // Declare each group in keyboard order. Store one layout for input and
  // drawing.
  const auto group = [&](bool right, std::string_view title,
                         std::initializer_list<std::string_view> keys) {
    for (auto key : keys) {
      const auto fields = preferences();
      auto it = std::ranges::find(fields, key, &Preference::name);
      if (it == fields.end())
        throw std::logic_error("Unknown setting: " + std::string(key));
      rows.push_back({&*it, {right ? 492.f : 20.f, 0, 448, 0}, title});
      title = {};
    }
  };
  switch (page) {
  case SettingsTab::General:
    group(false, "Driving and tickets",
          {"auto-start-bus", "ticket-mode", "collisions", "wear"});
    group(false, "Vehicle handling",
          {"tyre-response", "suspension-response", "passenger-balance",
           "junction-grades"});
    group(true, "Driver assistance",
          {"auto-indicators", "auto-doors", "auto-clearance", "auto-lights",
           "auto-interior-lights"});
    group(true, "Weather and comfort", {"auto-metar", "auto-heating"});
    break;
  case SettingsTab::Interface:
    group(false, "Overlay and units",
          {"ui-scale", "driving-aids", "speed-units", "hud-avoid-mirrors",
           "hud-padding-x", "hud-padding-y"});
    group(true, "Navigation",
          {"map-theme", "minimap-3d", "minimap-buildings", "baked-minimap",
           "route-markers"});
    group(true, "Camera",
          {"player-driver", "camera-transition", "free-camera-speed", "panini",
           "panini-squeeze"});
    break;
  case SettingsTab::Graphics:
    group(false, "Display and scaling",
          {"max-fps", "vsync", "render-scale", "temporal-upscaler",
           "frame-generation", "fsr1"});
    group(true, "World detail",
          {"range", "max-complexity", "scenery-lod", "shadows", "anisotropy"});
    break;
  case SettingsTab::Mirrors:
    group(false, "Mirror quality",
          {"mirrors", "mirror-size", "dynamic-mirrors", "mirror-min-pixels",
           "min-mirror-object-size", "mirror-range"});
    group(true, "Refresh rate",
          {"mirror-fps", "mirror-interval", "stagger-mirrors"});
    break;
  case SettingsTab::Sound:
    group(false, "Mix",
          {"volume", "sound-doppler", "traffic-audio", "scenery-audio"});
    group(true, "Vehicle audio", {"ai-script-near", "ai-script-interval"});
    group(true, "Scenery audio",
          {"scenery-script-near", "scenery-script-interval"});
    break;
  case SettingsTab::Traffic:
    group(false, "Vehicles and pedestrians",
          {"cars", "buses", "parking", "walkers"});
    group(true, "Road behaviour",
          {"traffic-model", "traffic-interval", "seamless-traffic"});
    group(true, "Passenger arrivals", {"map-demand", "passenger-factor"});
    break;
  case SettingsTab::Effects:
    group(false, "Lighting and contrast",
          {"hdr", "exposure", "cascades", "cascade-extent"});
    group(false, "Bloom", {"bloom", "bloom-threshold", "bloom-radius"});
    group(true, "Atmosphere", {"scattering", "height-fog", "fog-height"});
    group(true, "Rain and snow",
          {"surface-wetness", "snow-effect", "snow-size"});
    break;
  case SettingsTab::PostEffects:
    group(false, "Anti-aliasing",
          {"smaa", "smaa-threshold", "smaa-steps", "taa"});
    group(false, "Automatic exposure", {"auto-exposure", "exposure-speed"});
    group(true, "Contact shadows", {"ao", "ao-radius"});
    group(true, "Reflections", {"screen-wetness", "reflection-range"});
    group(true, "Indirect lighting", {"gi", "gi-radius"});
    break;
  case SettingsTab::Network:
    group(false, {}, {"remote-buses"});
    rows.front().bounds = remote_row;
    return;
  case SettingsTab::Controls:
    return;
  }

  const bool graphics = page == SettingsTab::Graphics;
  const float bottom = page == SettingsTab::General ? 318.f
                       : graphics                   ? (expanded ? 221.f : 416.f)
                                                    : 458.f;
  const float heading = graphics && expanded ? 22.f : 26.f;
  float pitch = 43;
  for (float x : {20.f, 492.f}) {
    float space = bottom - 53;
    int count = 0;
    for (const auto &row : rows)
      if (row.bounds.x == x) {
        ++count;
        if (!row.heading.empty())
          space -= heading;
      }
    if (count)
      pitch = std::min(pitch, space / static_cast<float>(count));
  }
  float y = 53;
  bool right_column = false;
  for (auto &row : rows) {
    if (row.bounds.x == 492 && !right_column) {
      y = 53;
      right_column = true;
    }
    if (!row.heading.empty())
      y += heading;
    row.bounds.y = y;
    row.bounds.h = pitch - 1;
    y += pitch;
  }
  if (graphics) {
    advanced_row = rows.size();
    rows.push_back({nullptr, {20, bottom + 3, 920, 32}, {}});
    if (expanded) {
      group(false, {},
            {"batch-opaque-scenery", "persistent-commands", "ordered-instances",
             "gpu-commands", "static-occlusion"});
      group(false, "Texture and edge quality",
            {"mipmaps", "supersampling", "edge-aa"});
      group(true, {},
            {"spatial-culling", "mirror-hierarchy", "tile-lookahead",
             "terrain-cache", "traffic-bounds"});
      group(true, "Visibility and diagnostics",
            {"min-object-size", "particle-limit", "motion-vectors"});
      float top = bottom + 39;
      for (auto i = advanced_row + 1; i < rows.size(); ++i) {
        auto &row = rows[i];
        if (row.bounds.x != rows[i - 1].bounds.x)
          top = bottom + 39;
        if (!row.heading.empty())
          top += 22;
        row.bounds.y = top;
        row.bounds.h = 21;
        top += 22;
      }
    }
  }
}

void SettingsPanel::expand_graphics(bool open) {
  expanded = open;
  select(SettingsTab::Graphics);
  selected = static_cast<int>(advanced_row);
  status.clear();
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
  expanded = false;
  select(initial);
  draft = Preferences::current(s.options);
  manual_scale = draft.values.ui_scale ? draft.values.ui_scale : 100;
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

void SettingsPanel::open_choice() {
  const auto &row = rows.at(static_cast<std::size_t>(selected));
  const auto &field = *row.field;
  Choice list{};
  for (double value = field.minimum; value <= field.maximum;) {
    if (field.get(draft.values) == value)
      list.cursor = list.values.size();
    list.values.push_back(value);
    if (field.name == "mirror-size" || field.name == "anisotropy")
      value *= 2;
    else
      value += field.step;
  }
  // A saved anisotropy value can be between the common powers of two.
  if (list.values[list.cursor] != field.get(draft.values)) {
    const auto current = field.get(draft.values);
    const auto it = std::ranges::lower_bound(list.values, current);
    list.cursor = static_cast<std::size_t>(it - list.values.begin());
    list.values.insert(it, current);
  }
  auto r = value_bounds(row.bounds);
  const float size = choice_height * static_cast<float>(list.values.size());
  list.bounds = {r.x, r.y + r.h + size <= 462 ? r.y + r.h : r.y - size, r.w,
                 size};
  choice = std::move(list);
}

void SettingsPanel::set_slider(std::size_t i, float x,
                               const dialog::Layout &layout) {
  const auto &field = *rows[i].field;
  const auto track = track_bounds(value_bounds(rows[i].bounds));
  const auto left = layout.left(track.x),
             right = layout.left(track.x + track.w);
  const double fraction =
      std::clamp((x - left) / std::max(1.f, right - left - 1), 0.f, 1.f);
  const double steps =
      std::round(fraction * (field.maximum - field.minimum) / field.step);
  const double value =
      fraction == 1 ? field.maximum : field.minimum + steps * field.step;
  field.set(draft.values, std::clamp(value, field.minimum, field.maximum));
}

void SettingsPanel::motion(float x, float y, int w, int h) {
  const dialog::Layout layout(w, h, width, height);
  hovered.reset();
  if (dragging) {
    set_slider(*dragging, x, layout);
    return;
  }
  if (choice) {
    auto r = choice->bounds;
    r.h = choice_height;
    for (std::size_t i = 0; i < choice->values.size(); ++i) {
      if (layout.inside(r, x, y))
        choice->cursor = i;
      r.y += r.h;
    }
  } else if (page != SettingsTab::Network) {
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (layout.inside(rows[i].bounds, x, y))
        hovered = i;
  }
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
  dragging.reset();
  hovered.reset();
  if (choice) {
    const auto n = choice->values.size();
    if (k == Key::Down || k == Key::Right || k == Key::Up || k == Key::Left)
      choice->cursor =
          (choice->cursor + (k == Key::Down || k == Key::Right ? 1 : n - 1)) %
          n;
    else {
      if (k == Key::Confirm || k == Key::Accept)
        rows.at(static_cast<std::size_t>(selected))
            .field->set(draft.values, choice->values[choice->cursor]);
      choice.reset();
    }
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
  if (page == SettingsTab::Graphics &&
      selected == static_cast<int>(advanced_row) &&
      (k == Key::Confirm || k == Key::Left || k == Key::Right)) {
    expand_graphics(k == Key::Confirm ? !expanded : k == Key::Right);
    return;
  }
  if (k == Key::Confirm) {
    if (page == SettingsTab::Interface &&
        rows.at(static_cast<std::size_t>(selected)).field->name == "ui-scale") {
      auto &scale = draft.values.ui_scale;
      if (scale)
        manual_scale = std::exchange(scale, 0);
      else
        scale = manual_scale;
      status.clear();
      return;
    }
    if (page == SettingsTab::Controls) {
      controls_requested = true;
      return;
    }
    if (page != SettingsTab::Network && count &&
        menu(*rows.at(static_cast<std::size_t>(selected)).field)) {
      open_choice();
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
      if (page == SettingsTab::Interface && !draft.values.ui_scale &&
          rows.at(static_cast<std::size_t>(selected)).field->name == "ui-scale")
        draft.values.ui_scale = auto_scale;
      rows.at(static_cast<std::size_t>(selected))
          .field->change(draft.values, k == Key::Left ? -1 : 1);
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
  dragging.reset();
  hovered.reset();
  if (!down)
    return;
  const dialog::Layout form(w, h, width, height);
  auto hit = [&](Rect r) { return form.inside(r, x, y); };
  if (choice) {
    if (hit(ok)) {
      action(s, Key::Confirm);
      return;
    }
    auto r = choice->bounds;
    r.h = choice_height;
    for (std::size_t i = 0; i < choice->values.size(); ++i) {
      if (hit(r)) {
        choice->cursor = i;
        action(s, Key::Confirm);
        return;
      }
      r.y += choice_height;
    }
    choice.reset();
    return;
  }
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
    if (hit(remote_row)) {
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
    const auto row = rows[i].bounds;
    if (!hit(row))
      continue;
    selected = static_cast<int>(i);
    status.clear();
    if (!rows[i].field) {
      expand_graphics(!expanded);
      return;
    }
    const auto &field = *rows[i].field;
    if (field.name == "ui-scale" && hit(auto_scale_button(row)))
      action(s, Key::Confirm);
    else if (toggle(field))
      action(s, Key::Right);
    else if (menu(field))
      open_choice();
    else if (hit(track_bounds(value_bounds(row)))) {
      dragging = i;
      set_slider(i, x, form);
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
  auto_scale = automatic_interface_scale(f.width, f.height);
  form.window("Settings");
  form.fill({20, 43, 920, 1}, theme::line);
  for (std::size_t i = 0; i < names.size(); ++i)
    form.tabs(tab(i), names[i], static_cast<SettingsTab>(i) == page);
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
    const auto row = rows[i].bounds;
    if (!rows[i].heading.empty()) {
      form.label(row.x + 3, row.y - 20, std::string(rows[i].heading), 442,
                 theme::accent, 15);
    }
    if (!rows[i].field) {
      const bool focus = static_cast<int>(i) == selected;
      form.fill(row, focus ? theme::active : theme::control);
      if (focus)
        form.fill({row.x, row.y, 3, row.h}, theme::accent);
      form.label(row.x + 12, row.y + 7, expanded ? "−" : "+", 20, theme::accent,
                 17);
      form.label(row.x + 38, row.y + 8, "Advanced Graphics", 300, theme::text);
      form.label(row.x + 500, row.y + 8,
                 expanded ? "Collapse"
                          : "Performance, image quality and diagnostics",
                 405, theme::accent, 14, dialog::Align::Right);
      continue;
    }
    const auto &field = *rows[i].field;
    const auto r = value_bounds(row);
    const bool active =
        static_cast<int>(i) + (page == SettingsTab::Network ? 2 : 0) ==
        selected;
    const bool changed = field.get(s.options) != field.get(draft.values);
    if (active || hovered == i || i % 2 == 0)
      form.fill(row, active         ? theme::active
                     : hovered == i ? theme::control
                                    : theme::row);
    if (active)
      form.fill({row.x, row.y, 3, row.h}, theme::accent);
    const auto inset = (row.h - 17) / 2;
    const bool scaling = field.name == "ui-scale";
    const bool automatic = scaling && !draft.values.ui_scale;
    if (scaling)
      form.button(auto_scale_button(row), "Auto", automatic, true, 14);
    form.label(row.x + 10, row.y + inset, std::string(field.label),
               scaling ? 139 : 203);
    const auto value = automatic ? std::to_string(auto_scale) + " %"
                                 : field.display(draft.values);
    const auto color = changed ? theme::accent : theme::text;
    const float end = r.x + r.w - 6, mid = r.y + r.h / 2;
    if (toggle(field)) {
      const bool enabled = field.get(draft.values) > 0;
      const float x = end - 39;
      form.label(x - 160, row.y + inset, value, 151, color, 15,
                 dialog::Align::Right);
      const auto pill = [&](float left, float w, float h, render::Color fill) {
        form.ui.box(form.left(left), form.top(mid - h / 2), w * form.scale,
                    h * form.scale, fill, h * form.scale / 2);
      };
      pill(x, 39, 16, enabled ? theme::accent : theme::line);
      pill(x + (enabled ? 25 : 2), 12, 12, enabled ? theme::ink : theme::text);
    } else if (menu(field)) {
      form.fill(r, theme::control);
      form.label(r.x + 9, row.y + inset, value, r.w - 36, color);
      for (float offset : {-4.f, 4.f})
        form.ui.line(form.left(end - 9 + offset), form.top(mid - 2),
                     form.left(end - 9), form.top(mid + 2), theme::accent,
                     1.7f * form.scale);
    } else {
      const auto track = track_bounds(r);
      const float t = static_cast<float>(
          ((automatic ? auto_scale : field.get(draft.values)) - field.minimum) /
          (field.maximum - field.minimum));
      const float thumb = track.x + t * track.w;
      form.fill({track.x, mid - 2, track.w, 4}, theme::line);
      if (t > 0)
        form.fill({track.x, mid - 2, t * track.w, 4}, theme::accent);
      form.fill({thumb - 3, mid - 7, 6, 14},
                active ? theme::text : theme::accent);
      form.label(end - 85, row.y + inset, value, 85, color, 15,
                 dialog::Align::Right);
    }
  }

  if (page == SettingsTab::Interface)
    form.button(edit_overlay, "E    Edit driving overlay", true);
  if (page == SettingsTab::General) {
    form.label(20, 328, "Saved preferences", 250, theme::text, 19);
    form.fill({20, 321, 920, 1}, theme::line);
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
    form.label(20, 404,
               "Use [ and ] to preview installed presets. Saving a preview "
               "keeps the current drive unchanged.",
               918, theme::muted);
  }
  if (page == SettingsTab::Graphics && !expanded) {
    const auto &o = draft.values;
    const int scale = std::min(200, o.render_scale * (o.supersampling ? 2 : 1));
    const auto resolution = [](int w, int h) {
      return std::to_string(w) + " x " + std::to_string(h);
    };
    form.fill({20, 351, 920, 57}, theme::well);
    form.label(32, 359,
               "Window   " + resolution(f.width, f.height) +
                   "      /      Spatial render size   " +
                   resolution(f.width * scale / 100, f.height * scale / 100),
               890, theme::text);
    const bool native = o.hdr || o.bloom > 0 || o.auto_exposure > 0 ||
                        o.taa > 0 || o.ao > 0 || o.gi > 0 || o.smaa ||
                        o.motion_vectors;
    std::string note = "Menus and instruments stay at window resolution.";
    if (native && (o.temporal_upscaler || o.frame_generation || o.fsr1))
      note = o.auto_exposure > 0
                 ? "Turn off automatic exposure in Post FX and other native "
                   "effects to use upscaling or frame generation."
                 : "Native effects or motion diagnostics take priority over "
                   "upscaling and frame generation.";
    else if (o.temporal_upscaler)
      note = "Temporal upscaling chooses its own input size. Spatial settings "
             "are the fallback.";
    else if (o.fsr1 && scale >= 100)
      note = "AMD FSR 1 needs a spatial render size below 100%. Lower the "
             "render scale or turn off supersampling.";
    else if (o.fsr1 && o.edge_aa)
      note = "AMD FSR 1 replaces spatial edge smoothing while upscaling.";
    else if (o.supersampling)
      note = "Supersampling doubles the selected scale, up to 200%.";
    form.label(32, 382, note, 890, theme::muted, 14);
  }
  const auto inspected = hovered.value_or(static_cast<std::size_t>(selected));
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
  else if (page == SettingsTab::Graphics && inspected == advanced_row)
    form.label(
        32, 481,
        "Enter    Expand or collapse additional image quality, diagnostics and "
        "performance settings.",
        893, theme::muted);
  else {
    const auto &field = *rows.at(inspected).field;
    form.label(32, 474, std::string(field.hint), 895, theme::text, 14);
    const auto when =
        field.page == Page::Simulation ? "Next journey" : "On apply";
    form.label(32, 494,
               std::string(when) + "     /     Current   " +
                   field.display(s.options) + "     /     Default   " +
                   field.display(Options{}),
               895, theme::muted, 13);
  }
  form.button(defaults, "Home    Defaults");
  const bool scale_selected =
      page == SettingsTab::Interface &&
      rows.at(static_cast<std::size_t>(selected)).field->name == "ui-scale";
  const bool enter_opens =
      page == SettingsTab::Controls ||
      (page != SettingsTab::Network && !rows.empty() &&
       (!rows.at(static_cast<std::size_t>(selected)).field ||
        menu(*rows.at(static_cast<std::size_t>(selected)).field)));
  const auto hint =
      choice ? "Up / Down    Browse      Enter    Choose"
      : page == SettingsTab::Controls
          ? "Tab    Page      Enter    Edit controls"
      : scale_selected ? "Left / Right    Adjust      Enter    Toggle Auto"
      : enter_opens
          ? "Tab    Page      ↑ ↓    Select      Enter    Open / close"
          : "Tab    Page       ↑ ↓    Select       ← →    Adjust";
  form.label(185, 538, hint, 435, theme::muted, 14);
  form.button(cancel, choice ? "Esc    Back" : "Esc    Cancel");
  form.button(ok,
              choice                          ? "Enter    Choose"
              : enter_opens || scale_selected ? "Apply settings"
                                              : "Enter    Apply",
              true);
  if (choice) {
    const auto &field = *rows.at(static_cast<std::size_t>(selected)).field;
    auto r = choice->bounds;
    form.fill({r.x - 2, r.y - 2, r.w + 4, r.h + 4}, theme::line);
    r.h = choice_height;
    Options preview = draft.values;
    for (std::size_t i = 0; i < choice->values.size(); ++i) {
      field.set(preview, choice->values[i]);
      form.fill(r, i == choice->cursor ? theme::active : theme::well);
      if (choice->values[i] == field.get(draft.values))
        form.fill({r.x, r.y, 3, r.h}, theme::accent);
      form.label(r.x + 10, r.y + 6, field.display(preview), r.w - 18,
                 i == choice->cursor ? theme::accent : theme::text);
      r.y += r.h;
    }
  }
}
} // namespace openbus::app
