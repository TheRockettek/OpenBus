#include "settings_panel.hpp"
#include "dialog.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <array>

namespace openbus::app {
namespace {
using dialog::Rect;
constexpr int width = 609, height = 584;
constexpr std::array names{"General", "Graphics", "Sound", "AI Traffic"};
constexpr std::array<Rect, 4> tabs{
    {{9, 10, 75, 22}, {84, 10, 78, 22}, {162, 10, 66, 22}, {228, 10, 78, 22}}};
constexpr Rect ok{8, 551, 75, 25}, cancel{88, 551, 75, 25},
    defaults{168, 551, 75, 25};
constexpr Rect preset{260, 104, 185, 22}, load_saved{452, 104, 97, 25},
    save_profile{452, 136, 97, 25};
enum class Type { Check, Slider, Spin };
struct Widget {
  int tab;
  std::string_view field;
  Type type;
  Rect bounds;
};
// Presentation groups follow Tform_options. Live and next-service application
// remain a property of the preference, independently of the tab it appears on.
constexpr Widget widgets[]{
    {0, "auto-start-bus", Type::Check, {28, 505, 369, 19}},
    {1, "minimap-3d", Type::Check, {20, 330, 260, 21}},
    {1, "minimap-buildings", Type::Check, {292, 330, 260, 21}},
    {0, "ticket-mode", Type::Spin, {156, 192, 135, 22}},
    {0, "wear", Type::Spin, {375, 256, 132, 22}},
    {0, "collisions", Type::Check, {28, 473, 369, 19}},
    {1, "max-fps", Type::Slider, {116, 56, 161, 25}},
    {1, "mirrors", Type::Check, {20, 240, 207, 21}},
    {1, "mirror-size", Type::Spin, {390, 238, 151, 22}},
    {1, "mirror-interval", Type::Spin, {188, 270, 156, 22}},
    {1, "mirror-fps", Type::Spin, {431, 270, 110, 22}},
    {1, "dynamic-mirrors", Type::Check, {20, 306, 260, 21}},
    {1, "stagger-mirrors", Type::Check, {292, 306, 260, 21}},
    {1, "mipmaps", Type::Check, {20, 470, 254, 21}},
    {1, "batch-opaque-scenery", Type::Spin, {413, 470, 151, 22}},
    {1, "shadows", Type::Check, {316, 400, 178, 20}},
    {1, "particle-limit", Type::Spin, {188, 376, 74, 22}},
    {1, "range", Type::Slider, {116, 168, 161, 25}},
    {1, "max-complexity", Type::Spin, {190, 204, 94, 22}},
    {1, "mirror-min-pixels", Type::Spin, {472, 204, 94, 22}},
    {1, "min-object-size", Type::Spin, {190, 112, 94, 22}},
    {1, "min-mirror-object-size", Type::Spin, {472, 112, 94, 22}},
    {2, "volume", Type::Slider, {180, 40, 161, 25}},
    {2, "traffic-audio", Type::Check, {20, 240, 249, 20}},
    {2, "scenery-audio", Type::Check, {20, 264, 249, 20}},
    {2, "ai-script-interval", Type::Spin, {292, 310, 215, 22}},
    {2, "ai-script-near", Type::Spin, {292, 344, 215, 22}},
    {2, "scenery-script-interval", Type::Spin, {292, 378, 215, 22}},
    {2, "scenery-script-near", Type::Spin, {292, 412, 215, 22}},
    {3, "cars", Type::Slider, {148, 56, 161, 25}},
    {3, "walkers", Type::Slider, {148, 304, 161, 25}},
    {3, "buses", Type::Slider, {372, 56, 161, 25}},
    {3, "trains", Type::Slider, {372, 124, 161, 25}},
    {3, "traffic-interval", Type::Spin, {372, 218, 161, 22}},
    {3, "parking", Type::Slider, {148, 184, 161, 25}},
    {3, "map-demand", Type::Check, {20, 454, 280, 20}},
    {3, "passenger-factor", Type::Slider, {148, 384, 161, 25}}};
const Widget &widget(const Preference &field) {
  auto found = std::find_if(std::begin(widgets), std::end(widgets),
                            [&](auto &w) { return w.field == field.name; });
  if (found == std::end(widgets))
    throw std::logic_error("missing preference control");
  return *found;
}
} // namespace

void SettingsPanel::select(int index) {
  page = index;
  selected = 0;
  rows.clear();
  for (const auto &f : preferences())
    if (widget(f).tab == page)
      rows.push_back(&f);
}

void SettingsPanel::apply_next(Options &o) const {
  if (next)
    next->copy_page(o, Page::Simulation);
}
void SettingsPanel::show(const MenuContext &s) {
  status.clear();
  visible = true;
  files.clear();
  profile = 0;
  select(1);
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
    draft = Preferences::preset(s.content,
                                files[static_cast<std::size_t>(slot - 1)]);
    status = std::to_string(draft.imported) + " records mapped. " +
             std::to_string(draft.omitted) +
             " original settings skipped. Use --inspect-settings for details.";
  }
  profile = slot;
}

void SettingsPanel::action(const MenuContext &s, Key k) {
  if (!visible)
    return;
  const int count = static_cast<int>(rows.size());
  status.clear();
  try {
    switch (k) {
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
      select((page + 3) % 4);
      break;
    case Key::Next:
      select((page + 1) % 4);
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
  if (!visible || !down)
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
  for (std::size_t i = 0; i < tabs.size(); ++i)
    if (hit(tabs[i])) {
      select(static_cast<int>(i));
      status.clear();
      return;
    }
  if (!page) {
    if (hit(preset)) {
      action(s,
             x < form.left(preset.x + 25) ? Key::PrevPreset : Key::NextPreset);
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
    const auto &field = *rows[i];
    const auto &control = widget(field);
    const auto r = control.bounds;
    if (!hit(r))
      continue;
    selected = static_cast<int>(i);
    status.clear();
    if (control.type == Type::Check)
      action(s, Key::Right);
    else if (control.type == Type::Spin) {
      if (x >= form.left(r.x + r.w - 15))
        action(s, y < form.top(r.y + 11) ? Key::Right : Key::Left);
    } else {
      // Click the track at the nearest selectable tick. Use the exact
      // minimum and maximum at both ends, even for non-integral steps.
      const auto left = form.left(r.x + 8), right = form.left(r.x + r.w - 8);
      const double fraction =
          std::clamp((x - left) / std::max(1.f, right - left), 0.f, 1.f);
      double v = field.minimum + fraction * (field.maximum - field.minimum);
      v = std::round(v / field.step) * field.step;
      if (fraction <= 0)
        v = field.minimum;
      if (fraction >= 1)
        v = field.maximum;
      field.set(draft.values, std::clamp(v, field.minimum, field.maximum));
    }
    break;
  }
}

void SettingsPanel::draw(render::Frame &f, const MenuContext &s) const {
  if (!visible)
    return;
  dialog::Form form(f, width, height);
  form.window("Options");
  form.bevel({8, 32, 585, 513});
  for (std::size_t i = 0; i < tabs.size(); ++i)
    form.tabs(tabs[i], names[i], static_cast<int>(i) == page);
  switch (page) {
  case 0: {
    form.label(20, 41,
               "These settings take effect when you start the next journey.");
    form.group({20, 80, 553, 97}, "Load/Save", 74);
    form.label(28, 108, "Load preset:");
    form.label(28, 140, "Save current options:");
    const auto source =
        profile == -2   ? "Saved preferences"
        : profile == -1 ? "Native defaults"
        : profile == 0
            ? "Current drive"
            : files.at(static_cast<std::size_t>(profile - 1)).stem().string();
    form.button({260, 104, 25, 22}, "<");
    form.field({285, 104, 135, 22}, source);
    form.button({420, 104, 25, 22}, ">");
    form.button(load_saved, "Load saved");
    form.field({260, 136, 185, 22}, "preferences.omsp");
    form.button(save_profile, "Save");
    form.label(20, 196, "Ticket selling:");
    form.label(257, 260, "Wear lifespan:");
    break;
  }
  case 1:
    form.label(20, 40, "Target frame rate:");
    form.label(20, 116, "Minimum object size:");
    form.label(310, 116, "Min. reflected object:");
    form.label(20, 152, "View distance:");
    form.label(364, 155, "View distance changes on your next drive.", 205,
               dialog::muted);
    form.label(20, 208, "Scenery complexity:");
    form.label(310, 208, "Mirror pixel culling:");
    form.label(257, 242, "Maximum resolution:");
    form.label(20, 274, "Mirror update interval:");
    form.label(355, 274, "FPS cap:");
    form.group({20, 352, 254, 105}, "Smoke systems", 96);
    form.label(28, 380, "Maximum particle count:");
    form.group({292, 368, 257, 97}, "Lighting", 57);
    form.label(292, 474, "Scenery renderer:");
    break;
  case 2:
    form.label(20, 40, "Master volume:");
    form.label(20, 314, "Distant vehicle scripts:");
    form.label(20, 348, "Vehicle script near range:");
    form.label(20, 382, "Distant scenery scripts:");
    form.label(20, 416, "Scenery script near range:");
    form.label(20, 455,
               "Near sources run at 50 Hz. Distant sound scripts use the "
               "selected rate.",
               530, dialog::muted);
    if (!s.options.audio)
      form.label(20, 510, "Audio is disabled for this session.", 415,
                 dialog::warning);
    break;
  case 3:
    form.label(20, 40, "Max. road traffic:");
    form.label(164, 40, "Unscheduled (cars)");
    form.label(388, 40, "Scheduled (buses)");
    form.label(388, 103, "Train formations");
    form.label(388, 199, "Road traffic solver");
    form.label(16, 192, "Parked cars:");
    form.label(20, 288, "Maximum pedestrians:");
    form.label(20, 360, "Passenger demand at stops:");
    form.label(328, 311, "Pedestrians include people walking on the map.", 242,
               dialog::muted);
    form.label(328, 386, "The vehicle's passenger capacity still applies.", 242,
               dialog::muted);
    form.label(20, 488, "Changes take effect on the next drive.", 328,
               dialog::muted);
    break;
  }
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto &item = *rows[i];
    const auto &control = widget(item);
    const auto r = control.bounds;
    const bool active = static_cast<int>(i) == selected;
    const bool changed = item.get(s.options) != item.get(draft.values);
    auto value = item.display(draft.values);
    if (control.type == Type::Slider) {
      const auto fraction = (item.get(draft.values) - item.minimum) /
                            (item.maximum - item.minimum);
      form.slider(r, static_cast<float>(fraction), active);
      const auto space = page == 3 ? 52.f : 91.f;
      form.label(r.x - space - 3, r.y + 6, value, space,
                 changed ? dialog::link : dialog::text, 12,
                 dialog::Align::Right);
    } else if (control.type == Type::Spin) {
      form.spinner(r, value, active);
    } else {
      std::string label(item.label);
      if (item.name == "collisions")
        label = "Collisions with other vehicles and landscape";
      if (item.name == "map-demand")
        label = "Passenger demand varies by time of day";
      if (item.name == "traffic-audio")
        label = "AI vehicle sounds active";
      if (item.name == "scenery-audio")
        label = "Scenery sounds active";
      form.check(r, label, item.get(draft.values) != 0, active);
    }
  }
  const auto &item = *rows.at(static_cast<std::size_t>(selected));
  form.bevel({18, 511, 564, 23}, false);
  form.label(24, 516, status.empty() ? std::string(item.hint) : status, 551,
             status.empty() ? dialog::muted : dialog::text);
  form.button(ok, "OK", true);
  form.button(cancel, "Cancel");
  form.button(defaults, "Defaults");
  form.label(262, 557,
             "Tab changes pages. Use the arrow keys to adjust values.", 326,
             dialog::muted);
}
} // namespace openbus::app
