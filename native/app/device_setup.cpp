#include "device_setup.hpp"
#include "canvas.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openbus::app {
namespace {
using namespace input;
constexpr float width = 1000, height = 622;
constexpr std::size_t row_count = 8;
constexpr std::array<const char *, 4> axis_names{"Steering", "Accelerator",
                                                 "Brake", "Clutch"};
std::string decimal(float v) {
  char buffer[32]{};
  std::snprintf(buffer, sizeof buffer, "%.2f", v);
  return buffer;
}
std::string label(std::string_view text) {
  std::string value(text);
  if (!value.empty() && value[0] >= 'a' && value[0] <= 'z')
    value[0] = static_cast<char>(value[0] - 'a' + 'A');
  std::replace(value.begin(), value.end(), '-', ' ');
  return value;
}
std::string binding(const Binding &b) {
  if (!b.hat_mask)
    return "Button " + std::to_string(b.button);
  return "Hat " + std::to_string(b.button) + " " +
         (b.hat_mask == 1   ? "up"
          : b.hat_mask == 2 ? "right"
          : b.hat_mask == 4 ? "down"
                            : "left");
}
const Calibration *calibration(const Device *d, std::size_t i) {
  if (d)
    for (auto &a : d->axes)
      if (static_cast<std::size_t>(a.axis) == i)
        return &a;
  return nullptr;
}
} // namespace

DeviceSetup::DeviceSetup(const MenuContext &menu, Devices &d, bool keyboard)
    : context(menu), devices(d), draft(d.profile()), buttons(keyboard) {
  refresh_actions();
  if (!devices.warnings().empty())
    message(devices.warnings().front(), true);
}
void DeviceSetup::message(std::string text, bool error) {
  note = std::move(text);
  warning = error;
}
const Port *DeviceSetup::current() const {
  return port < devices.ports().size() ? &devices.ports().at(port) : nullptr;
}
const Device *DeviceSetup::mapping() const {
  const auto *p = current();
  if (!p)
    return nullptr;
  for (auto &d : draft.devices) {
    if (d.selector == p->guid && d.ordinal == p->ordinal)
      return &d;
    if (d.selector == "any" && static_cast<std::size_t>(d.ordinal) == port)
      return &d;
    if (d.selector == "wheel" && p->wheel) {
      int wheel = 0;
      for (std::size_t i = 0; i < port; ++i)
        if (devices.ports()[i].wheel)
          ++wheel;
      if (wheel == d.ordinal)
        return &d;
    }
  }
  return nullptr;
}
void DeviceSetup::refresh_actions() {
  action_choices.assign(actions().begin(), actions().end());
  const auto add = [&](const std::string &action) {
    if (std::ranges::find(action_choices, action) == action_choices.end())
      action_choices.push_back(action);
  };
  for (const auto &key : draft.keys)
    add(key.action);
  for (const auto &device : draft.devices)
    for (const auto &button : device.buttons)
      add(button.action);
}
std::size_t DeviceSetup::total() const {
  return buttons ? action_choices.size() : axis_names.size();
}
std::size_t DeviceSetup::top() const {
  return total() <= row_count || item < 3
             ? 0
             : std::min(item - 3, total() - row_count);
}
void DeviceSetup::select(int dir) {
  item = static_cast<std::size_t>(
      (static_cast<int>(item) + dir + static_cast<int>(total())) %
      static_cast<int>(total()));
  message("");
}
void DeviceSetup::device(int dir) {
  if (!current())
    return;
  const auto n = devices.ports().size();
  port = (port + (dir > 0 ? 1 : n - 1)) % n;
  message("");
}
void DeviceSetup::cancel() {
  step = Step::Choose;
  rest.clear();
  measured_axis = -1;
  message("");
}
void DeviceSetup::page(bool keys) {
  if (step != Step::Choose || keys == buttons)
    return;
  buttons = keys;
  item = 0;
  message("");
}
void DeviceSetup::disconnected() {
  port = 0;
  cancel();
  message("Device list changed. Select the device again.", true);
}

void DeviceSetup::confirm() {
  const auto *p = current();
  if (!p && buttons) {
    step = Step::Key;
    message("");
    return;
  }
  if (!p) {
    message("Connect a controller or select Buttons and keyboard", true);
    return;
  }
  if (buttons) {
    step = Step::Button;
    message("");
    return;
  }
  if (p->axes == 0) {
    message("No axes reported by this device", true);
    return;
  }
  const auto axis = static_cast<Axis>(item);
  if (step == Step::Choose) {
    rest.clear();
    for (int i = 0; i < p->axes; ++i)
      rest.push_back(p->axis(i));
    step = Step::First;
    message("");
    return;
  }
  if (step == Step::First) {
    int best = 0;
    for (int i = 0; i < p->axes; ++i) {
      const auto delta =
          std::abs(p->axis(i) - rest.at(static_cast<std::size_t>(i)));
      if (delta > best) {
        measured_axis = i;
        best = delta;
      }
    }
    if (best < 512) {
      message("Travel is too short. Move the control farther and press Enter.",
              true);
      return;
    }
    if (axis == Axis::Steering) {
      left = p->axis(measured_axis);
      step = Step::Right;
      message("");
      return;
    }
  }
  Calibration cal{axis,
                  measured_axis,
                  axis == Axis::Steering ? left : -32768,
                  rest.at(static_cast<std::size_t>(measured_axis)),
                  p->axis(measured_axis),
                  .025f,
                  1};
  if (!cal.valid()) {
    message("Check the opposite endpoint or press Esc to start over", true);
    return;
  }
  auto &d = draft.devices.at(devices.edit_device(port, draft));
  std::erase_if(d.axes, [&](const auto &a) { return a.axis == axis; });
  d.axes.push_back(cal);
  modified = true;
  cancel();
  message(std::string(axis_names[item]) + " measured on axis " +
          std::to_string(cal.index) + ". Release the control.");
}
void DeviceSetup::bind(Binding b) {
  auto &d = draft.devices.at(devices.edit_device(port, draft));
  std::erase_if(d.buttons, [&](const auto &x) {
    return (x.button == b.button && x.hat_mask == b.hat_mask) ||
           x.action == b.action;
  });
  d.buttons.push_back(b);
  modified = true;
  cancel();
  message(binding(b) + " now controls " + label(b.action));
}
void DeviceSetup::bind(SDL_Scancode keycode, int modifiers) {
  std::string key = SDL_GetScancodeName(keycode);
  if (reserved(keycode, modifiers) || key.empty()) {
    message("This key is reserved for the host. Choose another key.", true);
    return;
  }
  const auto action = action_choices[item];
  std::erase_if(draft.keys, [&](const auto &k) {
    return SDL_GetScancodeFromName(k.scancode.c_str()) == keycode &&
           k.modifiers == modifiers;
  });
  draft.keys.push_back({key, std::string(action), modifiers});
  modified = true;
  cancel();
  message("Keyboard " + key + " now controls " + label(action));
}
void DeviceSetup::clear() {
  if (buttons)
    std::erase_if(draft.keys, [&](const auto &k) {
      return k.action == action_choices[item];
    });
  if (mapping()) {
    auto index = devices.edit_device(port, draft);
    auto &d = draft.devices[index];
    if (buttons)
      std::erase_if(d.buttons, [&](const auto &b) {
        return b.action == action_choices[item];
      });
    else
      std::erase_if(d.axes, [&](const auto &c) {
        return c.axis == static_cast<Axis>(item);
      });
    if (d.axes.empty() && d.buttons.empty())
      draft.devices.erase(draft.devices.begin() +
                          static_cast<std::ptrdiff_t>(index));
  }
  modified = true;
  message("Custom binding cleared. Keyboard defaults apply where no override "
          "remains.");
}
void DeviceSetup::adjust(bool curve, int direction) {
  if (buttons || !calibration(mapping(), item))
    return;
  const auto index = devices.edit_device(port, draft);
  for (auto &a : draft.devices[index].axes)
    if (a.axis == static_cast<Axis>(item)) {
      if (curve)
        a.exponent = std::clamp(
            a.exponent + static_cast<float>(direction) * .05f, .25f, 4.f);
      else
        a.deadzone = std::clamp(
            a.deadzone + static_cast<float>(direction) * .005f, 0.f, .8f);
      modified = true;
    }
}

void DeviceSetup::import_keyboard() {
  try {
    auto imported = input::desktop_omsi_keyboard(
        context.content.find("Inputs/keyboard.cfg"));
    draft.keys = std::move(imported.keys);
    refresh_actions();
    item = 0;
    modified = true;
    page(true);
    message("Imported " + std::to_string(draft.keys.size()) +
            " OMSI bindings. Skipped " +
            std::to_string(imported.skipped.size()) +
            " unsupported or conflicting entries. Apply or save to use them.");
  } catch (const std::exception &ex) {
    message(ex.what(), true);
  }
}
bool DeviceSetup::apply(bool save) {
  if (!save && !context.session) {
    message("Save the profile to use it in your next journey.", true);
    return false;
  }
  try {
    const auto bytes = draft.encode();
    auto checked = Profile::parse(bytes);
    auto previous = devices.profile();
    devices.configure(std::move(checked));
    if (save) {
      try {
        auto path = context.options.controls;
        if (path.empty() || path == "none" || path == "omsi")
          path = user_folder(context.content, true, true) / "controls.conf";
        write_user_file(
            context.content, path, bytes,
            [](std::string_view first) { return first == input::magic; });
        context.edit_options().controls = path;
      } catch (...) {
        devices.configure(std::move(previous));
        throw;
      }
    }
    context.message(save ? "Controls saved" : "Controls active for this drive");
    return true;
  } catch (const std::exception &ex) {
    message(ex.what(), true);
    return false;
  }
}
bool DeviceSetup::key(SDL_Scancode k) {
  if (k == SDL_SCANCODE_ESCAPE) {
    if (step == Step::Choose)
      return true;
    cancel();
  } else if (step == Step::Key)
    bind(k, 0);
  else if (step == Step::Button) {
    if (k == SDL_SCANCODE_K) {
      step = Step::Key;
      message("");
    }
  } else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER)
    confirm();
  else if (step == Step::Choose)
    switch (k) {
    case SDL_SCANCODE_TAB:
      page(!buttons);
      break;
    case SDL_SCANCODE_UP:
      select(-1);
      break;
    case SDL_SCANCODE_DOWN:
      select(1);
      break;
    case SDL_SCANCODE_PAGEUP:
      device(-1);
      break;
    case SDL_SCANCODE_PAGEDOWN:
      device(1);
      break;
    case SDL_SCANCODE_LEFT:
      adjust(false, -1);
      break;
    case SDL_SCANCODE_RIGHT:
      adjust(false, 1);
      break;
    case SDL_SCANCODE_LEFTBRACKET:
      adjust(true, -1);
      break;
    case SDL_SCANCODE_RIGHTBRACKET:
      adjust(true, 1);
      break;
    case SDL_SCANCODE_K:
      if (buttons) {
        message("");
        step = Step::Key;
      }
      break;
    case SDL_SCANCODE_DELETE:
      clear();
      break;
    case SDL_SCANCODE_HOME:
      item = 0;
      break;
    case SDL_SCANCODE_END:
      item = total() - 1;
      break;
    case SDL_SCANCODE_I:
      import_keyboard();
      break;
    case SDL_SCANCODE_S:
      return apply(true);
    case SDL_SCANCODE_A:
      return apply(false);
    case SDL_SCANCODE_KP_MULTIPLY:
      return true;
    default:
      break;
    }
  return false;
}
bool DeviceSetup::click(float x, float y) {
  x += width / 2;
  y += height / 2;
  if (x < 0 || x > width || y < 0 || y > height)
    return false;
  if (x > 885 && y <= 66)
    return key(SDL_SCANCODE_ESCAPE);
  if (step != Step::Choose) {
    if (y >= 496 && y < 552 && (step == Step::First || step == Step::Right))
      confirm();
    return false;
  }
  if (y >= 554 && y < 602) {
    if (x >= 814 && x <= 973)
      return apply(true);
    if (context.session && x >= 628 && x <= 808)
      return apply(false);
    if (x >= 467 && x <= 616)
      return key(SDL_SCANCODE_RETURN);
    if (buttons && x >= 265 && x <= 453)
      return key(SDL_SCANCODE_K);
    if (x >= 27 && x <= 256) {
      import_keyboard();
      return false;
    }
  }
  if (y >= 83 && y < 125) {
    if (x < 160)
      page(false);
    else if (x < 420)
      page(true);
    else
      device(x < 487 ? -1 : 1);
  }
  if (x >= 27 && x < 497 && y >= 144 && y < 480) {
    auto i = top() + static_cast<std::size_t>((y - 144) / 42);
    if (i < total()) {
      item = i;
      message("");
    }
  }
  return false;
}
bool DeviceSetup::event(const SDL_Event &e, SDL_Window *w) {
  if (step == Step::Key &&
      (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) &&
      e.key.scancode != SDL_SCANCODE_ESCAPE && !e.key.repeat) {
    const auto code = e.key.scancode;
    const bool modifier =
        code == SDL_SCANCODE_LSHIFT || code == SDL_SCANCODE_RSHIFT ||
        code == SDL_SCANCODE_LCTRL || code == SDL_SCANCODE_RCTRL ||
        code == SDL_SCANCODE_LALT || code == SDL_SCANCODE_RALT;
    if (modifier ? e.type == SDL_EVENT_KEY_UP : e.type == SDL_EVENT_KEY_DOWN) {
      const auto mod = e.key.mod;
      const int chord = (mod & SDL_KMOD_SHIFT ? 1 : 0) |
                        (mod & SDL_KMOD_CTRL ? 2 : 0) |
                        (mod & SDL_KMOD_ALT ? 4 : 0);
      bind(code, chord);
    }
    return false;
  }
  if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat)
    return key(e.key.scancode);
  if (e.type == SDL_EVENT_MOUSE_WHEEL && step == Step::Choose)
    select(e.wheel.y > 0 ? -1 : 1);
  if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
      e.button.button == SDL_BUTTON_LEFT) {
    int width_px = 0, height_px = 0;
    if (SDL_GetWindowSize(w, &width_px, &height_px) && width_px > 0 &&
        height_px > 0) {
      const float scale = Canvas::factor(width_px, height_px);
      return click((e.button.x - static_cast<float>(width_px) / 2) / scale,
                   (e.button.y - static_cast<float>(height_px) / 2) / scale);
    }
  }
  if (step == Step::Button && current()) {
    const auto id = current()->id;
    if (e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN && e.jbutton.which == id)
      bind({e.jbutton.button, 0, action_choices[item]});
    else if (e.type == SDL_EVENT_JOYSTICK_HAT_MOTION && e.jhat.which == id) {
      const int bit = e.jhat.value;
      if (bit && !(bit & (bit - 1)))
        bind({e.jhat.hat, bit, action_choices[item]});
    }
  }
  return false;
}

void DeviceSetup::draw(render::Frame &frame) const {
  Canvas c(frame);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  const auto *p = current();
  const auto *d = mapping();
  auto button = [&](float left, float up, float w, std::string text,
                    bool selected = false) {
    c.box(x + left, y + up, w, 39, selected ? theme::accent : theme::control);
    c.text(x + left + 14, y + up + 9, 15, text,
           selected ? theme::surface : theme::text, w - 27);
  };
  c.window(x, y, width, height);
  c.text(x + 28, y + 17, 26, "Input devices");
  if (modified)
    c.text(x + 237, y + 27, 13, "Unsaved changes", theme::warning, 142);
  c.text(x + 431, y + 27, 13,
         context.session ? "SIMULATION PAUSED" : "START MENU", theme::muted);
  button(885, 17, 88, "Esc   Back");
  c.line(x + 27, y + 68, x + 973, y + 68, theme::control);
  button(27, 84, 126, "Axes", !buttons);
  button(161, 84, 259, "Buttons and keyboard", buttons);
  button(431, 84, 48, "‹");
  button(487, 84, 48, "›");
  c.text(x + 550, y + 90, 16, p ? p->name : "No controller detected",
         p ? theme::text : theme::warning, 410);
  const auto start = top();
  for (std::size_t i = start; i < total() && i < start + row_count; ++i) {
    const float top_y = y + 144 + static_cast<float>(i - start) * 42;
    const bool selected = i == item;
    c.box(x + 27, top_y, 470, 38, selected ? theme::accent : theme::row);
    const auto title =
        buttons ? label(action_choices[i]) : std::string(axis_names[i]);
    c.text(x + 40, top_y + 8, 16, title,
           selected ? theme::surface : theme::text, 164);
    std::string value;
    if (buttons) {
      if (d)
        for (const auto &b : d->buttons)
          if (b.action == action_choices[i]) {
            value = binding(b);
            break;
          }
      for (const auto &k : draft.keys)
        if (k.action == action_choices[i]) {
          if (!value.empty())
            value += "   /   ";
          if (k.modifiers >= 0) {
            if (k.modifiers & 1)
              value += "Shift+";
            if (k.modifiers & 2)
              value += "Ctrl+";
            if (k.modifiers & 4)
              value += "Alt+";
          }
          value += k.scancode;
        }
    } else if (const auto *cal = calibration(d, i)) {
      value = "Axis " + std::to_string(cal->index) + "    " +
              decimal(cal->deadzone * 100) + "%    × " + decimal(cal->exponent);
    }
    c.text(x + 223, top_y + 10, 14, value.empty() ? "—" : value,
           selected ? theme::surface : theme::muted, 256);
  }
  if (!buttons) {
    c.text(x + 30, y + 329, 13, "CALIBRATION", theme::muted);
    c.text(x + 30, y + 355, 15, "1    Center the wheel and lift all pedals.",
           theme::text, 448);
    c.text(x + 30, y + 381, 15,
           "2    Select an axis. Press Enter to store its rest position.",
           theme::text, 448);
    c.text(x + 30, y + 407, 15,
           "3    Hold each requested position and press Enter.", theme::text,
           448);
    c.text(x + 30, y + 445, 13,
           "← →   Dead zone      [ ]   Response curve      Del   Clear",
           theme::accent, 460);
  }
  c.box(x + 517, y + 144, 456, 332, theme::row);
  if (p) {
    c.text(x + 534, y + 159, 13,
           "DEVICE " + std::to_string(port + 1) + " OF " +
               std::to_string(devices.ports().size()) + "    •    " +
               std::to_string(p->axes) + " axes    " +
               std::to_string(p->buttons) + " buttons    " +
               std::to_string(p->hats) + " hats",
           theme::accent, 417);
    c.text(x + 534, y + 183, 13,
           p->guid + "   /   " + std::to_string(p->ordinal), theme::muted, 414);
    int first = 0;
    if (!buttons)
      if (const auto *cal = calibration(d, item))
        first = std::max(0, std::min(cal->index - 3, p->axes - 7));
    for (int i = first; i < std::min(p->axes, first + 7); ++i) {
      const float at = y + 216 + static_cast<float>(i - first) * 31;
      const int raw = p->axis(i);
      float fraction = static_cast<float>(raw + 32768) / 65535;
      std::string title = "Axis " + std::to_string(i),
                  reading = std::to_string(raw);
      auto color = theme::muted;
      if (d)
        for (auto &a : d->axes)
          if (a.index == i) {
            title = label(name(a.axis));
            const auto mapped = a.convert(raw);
            fraction = a.axis == Axis::Steering ? .5f + .5f * mapped : mapped;
            reading = std::to_string(raw) + "   " + decimal(mapped);
            color = theme::accent;
            if (!buttons && a.axis == static_cast<Axis>(item))
              break;
          }
      c.text(x + 534, at, 14, title, color, 80);
      c.box(x + 628, at + 6, 190, 7, theme::control, 3);
      if (fraction > .001f)
        c.box(x + 628, at + 6, 190 * fraction, 7, color, 3);
      c.text(x + 832, at, 13, reading, theme::text, 124);
    }
    std::string active;
    for (int i = 0; i < p->buttons; ++i)
      if (p->held({i, 0, {}}))
        active += " " + std::to_string(i);
    for (int i = 0; i < p->hats; ++i)
      for (int bit : {1, 2, 4, 8})
        if (p->held({i, bit, {}}))
          active += " " + binding({i, bit, {}});
    c.text(x + 534, y + 441, 14,
           active.empty() ? "No button pressed" : "Pressed  " + active,
           active.empty() ? theme::muted : theme::warning, 418);
  } else {
    c.text(x + 543, y + 180, 20, "Keyboard controls are available", theme::text,
           397);
    c.text(x + 543, y + 229, 15, "Press Tab to select Buttons and keyboard.",
           theme::muted, 399);
    c.text(x + 543, y + 258, 15,
           "Select an action and press K, then your new key.", theme::muted,
           399);
    c.text(x + 543, y + 301, 15,
           "Plug in a steering wheel or joystick to measure", theme::muted,
           399);
    c.text(x + 543, y + 328, 15,
           "steering, brake, accelerator and clutch travel.", theme::muted,
           399);
    c.text(x + 543, y + 403, 14,
           "Run --list-inputs for device IDs and axis counts.", theme::accent,
           399);
  }
  auto prompt = note;
  if (prompt.empty())
    switch (step) {
    case Step::Choose:
      prompt = buttons ? "Enter   Bind button     K   Bind keyboard     Del   "
                         "Clear action     Home / End   First / last"
                       : "Only steering is active on a new wheel. Calibrate "
                         "your own pedals before driving.";
      break;
    case Step::First:
      prompt = item == 0 ? "Turn the wheel fully left and press Enter."
                         : "Press the selected pedal fully and press Enter.";
      break;
    case Step::Right:
      prompt = "Turn the wheel fully right and press Enter.";
      break;
    case Step::Button:
      prompt = "Press a button or a single hat direction on the selected "
               "device. Esc to cancel.";
      break;
    case Step::Key:
      prompt = "Press a key or Shift/Ctrl/Alt chord. Esc cancels.";
      break;
    }
  c.box(x + 27, y + 493, 946, 49, theme::control);
  c.text(x + 43, y + 507, 16, prompt, warning ? theme::warning : theme::text,
         911);
  if (step == Step::Choose) {
    button(27, 557, 230, "I   Import OMSI keyboard");
    if (buttons)
      button(265, 557, 188, "K   Bind keyboard");
    else
      c.text(x + 265, y + 566, 14, "Tab / PgUp / PgDn", theme::muted, 188);
    button(467, 557, 150,
           buttons && current() ? "Enter   Bind button" : "Enter   Set");
    if (context.session)
      button(628, 557, 178, "A   Apply once");
    button(814, 557, 159, "S   Save profile", true);
  } else
    c.text(x + 28, y + 566, 14,
           "Esc    Cancel this binding and retain other changes", theme::muted);
}
} // namespace openbus::app
