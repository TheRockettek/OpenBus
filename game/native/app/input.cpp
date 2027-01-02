#include "input.hpp"
#include "user_files.hpp"

#include <iostream>

#include <algorithm>
#include <cmath>

namespace openbus::app {
namespace {
using Action = vehicle::Action;
using Gear = vehicle::Gear;
constexpr std::array flight_keys{SDL_SCANCODE_W, SDL_SCANCODE_A,
                                 SDL_SCANCODE_S, SDL_SCANCODE_D,
                                 SDL_SCANCODE_T, SDL_SCANCODE_Y};
float deadzone(float raw) {
  const auto value = std::clamp((std::abs(raw) - .1f) / .9f, 0.f, 1.f);
  return std::copysign(value, raw);
}
} // namespace

input::Profile load_profile(const Content &content, const Options &options) {
  if (options.controls == "none")
    return {};
  if (!options.controls.empty() && options.controls != "omsi")
    return input::Profile::load(options.controls);
  auto path = default_config_file("controls.conf");
  if (options.controls.empty() && !options.hidden && !path.empty() &&
      fs::is_regular_file(path))
    return input::Profile::load(path);
  auto profile = input::Profile::defaults();
  if (options.controls == "omsi" ||
      (!options.hidden && !options.frames && !options.benchmark.samples &&
       !options.benchmark.sweep_seconds)) {
    const auto file = content.find("Inputs/keyboard.cfg");
    try {
      auto imported = input::desktop_omsi_keyboard(file);
      profile.keys = std::move(imported.keys);
      std::cerr << "Controls: imported " << profile.keys.size()
                << " OMSI keyboard bindings; " << imported.skipped.size()
                << " unsupported or conflicting entries skipped\n";
    } catch (const std::exception &ex) {
      if (options.controls == "omsi")
        throw;
      std::cerr << "Controls: OMSI keyboard unavailable: " << ex.what() << '\n';
    }
  }
  return profile;
}

Input::Input(Session &s, Presentation &p, Interface &h, SDL_Window *w)
    : sim(s), scene(p), ui(h), window(w),
      devices(load_profile(s.content, s.options)) {
  refresh_hints();
  if (ui.commands.open())
    ui.commands.show(s, ui, s.options.sheet == Sheet::Labels);
  match_gamepad();
  if (ui.commands.open())
    SDL_StartTextInput(window);
  if (ui.configuring)
    configure();
}
void Input::refresh_hints() {
  // Resolve exact chords before legacy any-modifier keys, just like dispatch.
  for (const auto &shortcut : ControlHints::defaults()) {
    const auto action = shortcut.action;
    auto &label = ui.hints.labels.at(action);
    label.clear();
    for (const auto &key : devices.profile().keys) {
      const std::string_view a = key.action;
      if (a != action && !(a.starts_with("auto-") && a.substr(5) == action) &&
          !(action.starts_with("select-") && action.substr(7) == a) &&
          !(action == "select-gear0" && a == "neutral") &&
          !(action == "select-gearR" && a == "reverse") &&
          !(action == "select-gear1" && a == "drive"))
        continue;
      const auto code = SDL_GetScancodeFromName(key.scancode.c_str());
      const int own =
          code == SDL_SCANCODE_LSHIFT || code == SDL_SCANCODE_RSHIFT ? 1
          : code == SDL_SCANCODE_LCTRL || code == SDL_SCANCODE_RCTRL ? 2
          : code == SDL_SCANCODE_LALT || code == SDL_SCANCODE_RALT   ? 4
                                                                     : 0;
      const int bits = std::max(0, key.modifiers) & ~own;
      const auto mods =
          static_cast<SDL_Keymod>(((bits | own) & 1 ? SDL_KMOD_SHIFT : 0) |
                                  ((bits | own) & 2 ? SDL_KMOD_CTRL : 0) |
                                  ((bits | own) & 4 ? SDL_KMOD_ALT : 0));
      if (devices.keyboard_action(code, mods) != a)
        continue;
      label = bits & 1 ? "Shift+" : "";
      if (bits & 2)
        label += "Ctrl+";
      if (bits & 4)
        label += "Alt+";
      label += code == SDL_SCANCODE_PERIOD  ? "Period"
               : code == SDL_SCANCODE_COMMA ? "Comma"
                                            : SDL_GetScancodeName(code);
      break;
    }
    if (!label.empty())
      continue;
    const SDL_Keymod mod = shortcut.shift ? SDL_KMOD_SHIFT : SDL_KMOD_NONE;
    for (const auto key :
         {shortcut.primary, shortcut.alternate, shortcut.third}) {
      if (key.empty())
        continue;
      const auto code = SDL_GetScancodeFromName(key.data());
      // Continuous controls poll only unassigned physical keys.
      if (input::continuous(action)
              ? devices.assigned(code)
              : !devices.keyboard_action(code, mod).empty())
        continue;
      label = shortcut.shift ? "Shift+" : "";
      label += key;
      break;
    }
    if (label.empty())
      label = "Unbound";
  }
}

Input::~Input() {
  if (driving_cursor) {
    SDL_SetCursor(SDL_GetDefaultCursor());
    SDL_DestroyCursor(driving_cursor);
  }
  if (ui.commands.open() || ui.settings.entering_text())
    SDL_StopTextInput(window);
  if (gamepad)
    SDL_CloseGamepad(gamepad);
}
void Input::update_cursor() {
  const bool driving = ui.mouse.enabled() && !ui.frozen() && !ui.live_panel() &&
                       !ui.manual_sale(sim);
  if (driving == cursor_driving)
    return;
  if (driving && !driving_cursor)
    driving_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
  SDL_SetCursor(driving && driving_cursor ? driving_cursor
                                          : SDL_GetDefaultCursor());
  cursor_driving = driving;
}
void Input::open_pad(SDL_JoystickID id) {
  if (!gamepad && !devices.claimed(id))
    gamepad = SDL_OpenGamepad(id);
}
void Input::match_gamepad() {
  if (gamepad && (!SDL_GamepadConnected(gamepad) ||
                  devices.claimed(SDL_GetGamepadID(gamepad)))) {
    SDL_CloseGamepad(gamepad);
    gamepad = nullptr;
  }
  for (auto &p : devices.ports())
    if (p.gamepad)
      open_pad(p.id);
  for (auto &warning : devices.warnings())
    std::cerr << "Controls: " << warning << '\n';
}
void Input::lesson() {
  if (!ui.lesson.available() || ui.menu || ui.help || ui.live_panel() ||
      ui.sheet.open())
    return;
  release();
  ui.lesson.action(sim, LessonPanel::Key::Practise);
}
void Input::configure(bool keyboard) {
  release();
  ui.configuring = true;
  setup = std::make_unique<DeviceSetup>(sim, devices, keyboard);
}
void Input::settings_controls() {
  ui.aids = sim.options.driving_aids;
  if (ui.settings.take_controls_request())
    configure(true);
}
void Input::draw_setup(render::Frame &frame) {
  if (!setup)
    configure();
  setup->draw(frame);
}
void Input::mapped(std::string_view action, bool down) {
  if (input::continuous(action) || action == "none")
    return;
  auto &count = held_actions[std::string(action)];
  if (down) {
    if (++count > 1)
      return;
  } else if (!count || --count)
    return;
  if (action.starts_with("trigger:")) {
    std::string target(action.substr(8));
    if (!down)
      target += "_off";
    if (!sim.trigger(target) && down)
      sim.message("Unavailable   •   " + target);
    return;
  }
  if (action.starts_with("gear") && sim.state().manual) {
    const int position = action.back() == 'R' ? -1 : action.back() - '0';
    if (down)
      lever = position;
    else {
      if (lever == position)
        lever.reset();
      if (sim.state().manual_gear == position)
        shift(0);
    }
    return;
  }
  if (action == "horn") {
    key(SDL_SCANCODE_H, down);
    return;
  }
  if (!down)
    return;
  if (action.starts_with("range") && sim.state().manual)
    return;
  if (action.starts_with("select-gear")) {
    if (sim.state().manual)
      shift(action.back() == 'R' ? -1 : action.back() - '0');
    return;
  }
  if (action == "auto-drive" || action == "auto-neutral" ||
      action == "auto-reverse") {
    if (!sim.state().manual)
      gear(action == "auto-drive"     ? Gear::Drive
           : action == "auto-neutral" ? Gear::Neutral
                                      : Gear::Reverse);
    return;
  }
  if (action == "aids") {
    key(SDL_SCANCODE_F8, true);
    return;
  }
  if (action == "fare-issue" || action == "fare-complete") {
    ui.fare_control(sim, action == "fare-issue" ? 0 : 2);
    return;
  }
  if (action == "steer-center") {
    steer = 0;
    return;
  }
  if (action == "pause") {
    key(SDL_SCANCODE_PAUSE, true);
    return;
  }
  if (action == "camera-next" || action == "camera-previous") {
    scene.cameras.cycle(action == "camera-next" ? 1 : -1, sim);
    return;
  }
  if (action == "free-camera") {
    key(SDL_SCANCODE_F6, true);
    return;
  }
  if (action == "mouse-drive") {
    toggle_mouse();
    return;
  }
  if (action == "lesson") {
    lesson();
    return;
  }
  if (action == "doors") {
    release();
    ui.climate.show(true);
    return;
  }
  if (ClimatePanel::shortcut(sim, action))
    return;
  if (action == "range1" || action == "range2" || action == "range3") {
    equipment("range_" + std::string(1, action.back()));
    return;
  }
  static const std::map<std::string_view, SDL_Scancode> shortcuts{
      {"kneel-down", SDL_SCANCODE_SEMICOLON},
      {"kneel-up", SDL_SCANCODE_APOSTROPHE},
      {"retarder", SDL_SCANCODE_BACKSLASH},
      {"retarder-more", SDL_SCANCODE_EQUALS},
      {"retarder-less", SDL_SCANCODE_MINUS},
      {"range-next", SDL_SCANCODE_0},
      {"parking", SDL_SCANCODE_SPACE},
      {"engine", SDL_SCANCODE_I},
      {"front", SDL_SCANCODE_F},
      {"rear", SDL_SCANCODE_G},
      {"request", SDL_SCANCODE_B},
      {"left", SDL_SCANCODE_Q},
      {"right", SDL_SCANCODE_E},
      {"off", SDL_SCANCODE_X},
      {"hazards", SDL_SCANCODE_Z},
      {"headlights", SDL_SCANCODE_L},
      {"high", SDL_SCANCODE_K},
      {"cab-light", SDL_SCANCODE_J},
      {"lights", SDL_SCANCODE_U},
      {"wiper", SDL_SCANCODE_V},
      {"previous", SDL_SCANCODE_PAGEUP},
      {"next", SDL_SCANCODE_PAGEDOWN},
      {"drive", SDL_SCANCODE_1},
      {"neutral", SDL_SCANCODE_N},
      {"reverse", SDL_SCANCODE_R},
      {"view", SDL_SCANCODE_TAB},
      {"map", SDL_SCANCODE_M},
      {"cab", SDL_SCANCODE_F2},
      {"passenger", SDL_SCANCODE_F4},
      {"exterior", SDL_SCANCODE_F3},
      {"look-center", SDL_SCANCODE_C},
      {"terminal", SDL_SCANCODE_GRAVE},
      {"automatic", SDL_SCANCODE_O},
      {"report", SDL_SCANCODE_SLASH},
      {"climate", SDL_SCANCODE_KP_PERIOD},
      {"tickets", SDL_SCANCODE_INSERT},
      {"timetable", SDL_SCANCODE_BACKSPACE},
      {"destination", SDL_SCANCODE_DELETE},
      {"hello", SDL_SCANCODE_7},
      {"thanks", SDL_SCANCODE_8},
      {"pardon", SDL_SCANCODE_9}};
  if (auto k = shortcuts.find(action); k != shortcuts.end())
    key(k->second, true);
  else if (action == "zoom-in" || action == "zoom-out")
    scene.cameras.zoom(action == "zoom-in" ? 1.f : -1.f);
  else if (sim.state().manual &&
           (action == "shift-up" || action == "shift-down")) {
    const int gear = sim.state().manual_gear;
    shift(action == "shift-up" ? std::clamp(gear + 1, 1, 6)
                               : std::max(0, gear - 1));
  }
}

void Input::release() {
  ui.mouse.suspend();
  devices.release([&](auto action, bool down) { mapped(action, down); });
  lever.reset();
  ui.hover.clear();
  if (horn) {
    sim.action(Action::HornOff);
    horn = false;
  }
  if (!held.empty()) {
    sim.trigger(held + "_off");
    held.clear();
  }
}
void Input::gear(vehicle::Gear g) {
  if (!sim.gear(g))
    sim.message("Gear unavailable   •   Stop and check engine");
}
void Input::shift(int target) {
  if (!sim.shift(target))
    sim.message(sim.state().clutch <= .8f
                    ? ui.hints.format("Hold {clutch} to depress the clutch")
                    : "Gear unavailable   •   Check speed and engine");
}
void Input::equipment(std::string_view control) {
  const bool accepted = sim.trigger("vehicle_" + std::string(control));
  const auto e = sim.bus->equipment();
  if (control.starts_with("kneel")) {
    if (!e.kneeling)
      sim.message("Kneeling unavailable");
    else if (!accepted)
      sim.message("Kneeling declined   •   Stop and check interlocks");
    else
      sim.message(e.kneeling_requested ? "Kneeling requested"
                                       : "Return to normal height requested");
  } else if (control.starts_with("range")) {
    if (!e.ranges)
      sim.message("No automatic range selector");
    else if (!accepted)
      sim.message("Range unavailable   •   Check engine and gear");
    else
      sim.message("Automatic range   " + std::to_string(e.range) +
                  "     •     1  Full drive");
  } else if (!e.retarder)
    sim.message("Retarder lever unavailable");
  else
    sim.message("Retarder   " + std::to_string(e.retarder_level) + " / " +
                std::to_string(e.retarder_levels) +
                (accepted ? "" : "     •     At limit"));
}
void Input::key(SDL_Scancode code, bool down) {
  if (!down) {
    if (code == SDL_SCANCODE_H && horn) {
      sim.action(Action::HornOff);
      horn = false;
    }
    return;
  }
  if (code == SDL_SCANCODE_F10 && !ui.settings.open()) {
    release();
    ui.new_game = false;
    ui.setup = true;
    return;
  }
  if (ui.settings.open()) {
    using K = SettingsPanel::Key;
    auto press = [&](K k) { ui.settings.action(sim, k); };
    switch (code) {
    case SDL_SCANCODE_ESCAPE:
      press(K::Cancel);
      break;
    case SDL_SCANCODE_LEFT:
      press(K::Left);
      break;
    case SDL_SCANCODE_RIGHT:
      press(K::Right);
      break;
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_HOME:
      press(K::Defaults);
      break;
    case SDL_SCANCODE_LEFTBRACKET:
      press(K::PrevPreset);
      break;
    case SDL_SCANCODE_RIGHTBRACKET:
      press(K::NextPreset);
      break;
    case SDL_SCANCODE_PAGEUP:
      press(K::Previous);
      break;
    case SDL_SCANCODE_PAGEDOWN:
    case SDL_SCANCODE_TAB:
      press(K::Next);
      break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Confirm);
      break;
    default:
      break;
    }
    return;
  }
  if (ui.maintenance.open()) {
    using K = MaintenancePanel::Key;
    auto press = [&](K k) { ui.maintenance.action(sim, k); };
    switch (code) {
    case SDL_SCANCODE_ESCAPE:
      press(K::Cancel);
      break;
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_TAB:
    case SDL_SCANCODE_PAGEUP:
    case SDL_SCANCODE_PAGEDOWN:
      press(K::Tab);
      break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Accept);
      break;
    default:
      break;
    }
    return;
  }
  if (ui.atmosphere.open()) {
    using K = WeatherPanel::Key;
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z &&
        ui.atmosphere.search(static_cast<char>('A' + code - SDL_SCANCODE_A)))
      return;
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0 &&
        ui.atmosphere.search(
            static_cast<char>('0' + (code - SDL_SCANCODE_1 + 1) % 10)))
      return;
    if (code == SDL_SCANCODE_F5) {
      ui.atmosphere.action(sim, K::Fetch);
      return;
    }
    auto press = [&](K k) { ui.atmosphere.action(sim, k); };
    switch (code) {
    case SDL_SCANCODE_ESCAPE:
      press(K::Cancel);
      break;
    case SDL_SCANCODE_LEFT:
      press(K::Left);
      break;
    case SDL_SCANCODE_RIGHT:
      press(K::Right);
      break;
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_PAGEUP:
      press(K::Previous);
      break;
    case SDL_SCANCODE_PAGEDOWN:
    case SDL_SCANCODE_TAB:
      press(K::Next);
      break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Apply);
      break;
    default:
      break;
    }
    return;
  }
  if (ui.lesson.open()) {
    using K = LessonPanel::Key;
    auto press = [&](K k) { ui.lesson.action(sim, k); };
    switch (code) {
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_PAGEUP:
      press(K::Previous);
      break;
    case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_PAGEDOWN:
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Next);
      break;
    case SDL_SCANCODE_HOME:
      press(K::First);
      break;
    case SDL_SCANCODE_END:
      press(K::Last);
      break;
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_SPACE:
    case SDL_SCANCODE_ESCAPE:
      press(K::Practise);
      break;
    case SDL_SCANCODE_TAB:
      press(K::Picture);
      break;
    default:
      break;
    }
    return;
  }
  if (ui.climate.open()) {
    auto &panel = ui.climate;
    switch (code) {
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_KP_PERIOD:
    case SDL_SCANCODE_Y:
      panel.close();
      break;
    case SDL_SCANCODE_PAGEUP:
    case SDL_SCANCODE_PAGEDOWN:
      panel.change_page();
      break;
    case SDL_SCANCODE_LEFT:
      panel.move(0, -1);
      break;
    case SDL_SCANCODE_RIGHT:
      panel.move(0, 1);
      break;
    case SDL_SCANCODE_UP:
      panel.move(-1, 0);
      break;
    case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_TAB:
      panel.move(1, 0);
      break;
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_SPACE:
      panel.apply(sim);
      break;
    case SDL_SCANCODE_V:
      sim.action(Action::WiperNext);
      break;
    default:
      break;
    }
    return;
  }
  if (ui.terminal.open()) {
    auto &panel = ui.terminal;
    auto press = [&](std::string_view name) { panel.key(sim, name); };
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9)
      panel.digit(sim, static_cast<unsigned>(code - SDL_SCANCODE_1 + 1));
    else if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_9)
      panel.digit(sim, static_cast<unsigned>(code - SDL_SCANCODE_KP_1 + 1));
    else
      switch (code) {
      case SDL_SCANCODE_0:
      case SDL_SCANCODE_KP_0:
        panel.digit(sim, 0);
        break;
      case SDL_SCANCODE_ESCAPE:
      case SDL_SCANCODE_GRAVE:
      case SDL_SCANCODE_KP_DIVIDE:
        panel.close();
        break;
      case SDL_SCANCODE_L:
        press("line");
        break;
      case SDL_SCANCODE_R:
        press("route");
        break;
      case SDL_SCANCODE_Z:
        press("destination");
        break;
      case SDL_SCANCODE_PAGEUP:
        press(panel.fares() ? "fare_prev" : "previous");
        break;
      case SDL_SCANCODE_PAGEDOWN:
        press(panel.fares() ? "fare_next" : "next");
        break;
      case SDL_SCANCODE_V:
        press("silent");
        break;
      case SDL_SCANCODE_BACKSPACE:
      case SDL_SCANCODE_DELETE:
        press("clear");
        break;
      case SDL_SCANCODE_LEFTBRACKET:
        press("code_prev");
        break;
      case SDL_SCANCODE_RIGHTBRACKET:
        press("code_next");
        break;
      case SDL_SCANCODE_P:
        press("print");
        break;
      case SDL_SCANCODE_K:
        press("take");
        break;
      case SDL_SCANCODE_C:
        press("cancel");
        break;
      case SDL_SCANCODE_TAB:
        panel.switch_side();
        break;
      case SDL_SCANCODE_COMMA:
        press("coin_left");
        break;
      case SDL_SCANCODE_PERIOD:
        press("coin_right");
        break;
      case SDL_SCANCODE_END:
        ui.fare_control(sim, 2);
        break;
      case SDL_SCANCODE_RETURN:
      case SDL_SCANCODE_KP_ENTER:
        if (!panel.fares())
          press("enter");
        else if (ui.manual_sale(sim) && sim.desk->sale()->issued)
          press("coin");
        else
          press("print");
        break;
      case SDL_SCANCODE_LEFT:
        panel.move(-1, 0);
        break;
      case SDL_SCANCODE_RIGHT:
        panel.move(1, 0);
        break;
      case SDL_SCANCODE_UP:
        panel.move(0, -1);
        break;
      case SDL_SCANCODE_DOWN:
        panel.move(0, 1);
        break;
      case SDL_SCANCODE_SPACE:
        panel.apply(sim);
        break;
      default:
        break;
      }
    return;
  }
  if (ui.sheet.open()) {
    using K = ServiceSheet::Key;
    auto action = [&](K k) { ui.sheet.action(sim, k); };
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9)
      ui.sheet.digit(static_cast<unsigned>(code - SDL_SCANCODE_1 + 1));
    else if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_9)
      ui.sheet.digit(static_cast<unsigned>(code - SDL_SCANCODE_KP_1 + 1));
    else
      switch (code) {
      case SDL_SCANCODE_0:
      case SDL_SCANCODE_KP_0:
        ui.sheet.digit(0);
        break;
      case SDL_SCANCODE_UP:
      case SDL_SCANCODE_W:
        action(K::Prev);
        break;
      case SDL_SCANCODE_DOWN:
      case SDL_SCANCODE_S:
        action(K::Next);
        break;
      case SDL_SCANCODE_PAGEUP:
        action(K::PageUp);
        break;
      case SDL_SCANCODE_PAGEDOWN:
        action(K::PageDown);
        break;
      case SDL_SCANCODE_HOME:
        action(K::First);
        break;
      case SDL_SCANCODE_END:
        action(K::Last);
        break;
      case SDL_SCANCODE_LEFT:
      case SDL_SCANCODE_A:
        action(K::Less);
        break;
      case SDL_SCANCODE_RIGHT:
      case SDL_SCANCODE_D:
        action(K::More);
        break;
      case SDL_SCANCODE_TAB:
        action(K::Switch);
        break;
      case SDL_SCANCODE_RETURN:
      case SDL_SCANCODE_KP_ENTER:
        action(K::Apply);
        break;
      case SDL_SCANCODE_BACKSPACE:
        if (ui.sheet.page() == Sheet::Destination)
          action(K::Clear);
        else
          ui.sheet.close();
        break;
      case SDL_SCANCODE_SLASH:
        if (ui.sheet.page() != Sheet::Report)
          ui.sheet.show(sim, Sheet::Report);
        else
          ui.sheet.close();
        break;
      case SDL_SCANCODE_DELETE:
        if (ui.sheet.page() != Sheet::Destination)
          ui.sheet.show(sim, Sheet::Destination);
        else
          ui.sheet.close();
        break;
      case SDL_SCANCODE_ESCAPE:
        ui.sheet.close();
        break;
      default:
        break;
      }
    return;
  }
  if (code == SDL_SCANCODE_F1) {
    release();
    ui.help = !ui.help;
    ui.equipment_help = false;
    return;
  }
  if (code == SDL_SCANCODE_ESCAPE) {
    release();
    if (ui.help)
      ui.help = false;
    else {
      ui.menu = !ui.menu;
      ui.selected = ui.menu_pressed = -1;
      ui.paused = false;
    }
    return;
  }
  if (ui.help) {
    if (code == SDL_SCANCODE_TAB || code == SDL_SCANCODE_LEFT ||
        code == SDL_SCANCODE_RIGHT || code == SDL_SCANCODE_PAGEDOWN ||
        code == SDL_SCANCODE_PAGEUP)
      ui.equipment_help = !ui.equipment_help;
    return;
  }
  if (ui.menu) {
    switch (code) {
    case SDL_SCANCODE_UP:
    case SDL_SCANCODE_W:
      ui.move(-1);
      break;
    case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_S:
    case SDL_SCANCODE_TAB:
      ui.move(1);
      break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      ui.activate_menu(sim);
      break;
    default:
      break;
    }
    return;
  }
  auto &cams = scene.cameras;
  if (ui.lesson.available()) {
    using E = LessonPanel::Exercise;
    auto used = [&](E exercise) { ui.lesson.record(exercise); };
    switch (code) {
    case SDL_SCANCODE_P:
    case SDL_SCANCODE_PAUSE:
      used(E::Pause);
      break;
    case SDL_SCANCODE_F2:
      used(E::Cab);
      break;
    case SDL_SCANCODE_F3:
      used(E::Exterior);
      break;
    case SDL_SCANCODE_F4:
      used(E::Passenger);
      break;
    case SDL_SCANCODE_F5:
    case SDL_SCANCODE_M:
      if (cams.view != View::Map)
        used(E::Map);
      break;
    case SDL_SCANCODE_F8:
      used(E::HUD);
      break;
    case SDL_SCANCODE_LEFTBRACKET:
      if (cams.inside())
        used(E::Previous);
      break;
    case SDL_SCANCODE_RIGHTBRACKET:
      if (cams.inside())
        used(E::Next);
      break;
    case SDL_SCANCODE_C:
      used(E::Centre);
      break;
    case SDL_SCANCODE_BACKSPACE:
      used(E::Schedule);
      break;
    case SDL_SCANCODE_DELETE:
      used(E::Destination);
      break;
    case SDL_SCANCODE_GRAVE:
    case SDL_SCANCODE_KP_DIVIDE:
      if (!ui.paused)
        used(E::Ticket);
      break;
    case SDL_SCANCODE_F:
      if (!ui.paused)
        used(E::Front);
      break;
    case SDL_SCANCODE_V:
      if (!ui.paused)
        used(E::Wiper);
      break;
    case SDL_SCANCODE_L:
      if (!ui.paused)
        used(E::Lights);
      break;
    default:
      break;
    }
  }
  switch (code) {
  case SDL_SCANCODE_SLASH:
    release();
    ui.sheet.show(sim, Sheet::Report);
    return;
  case SDL_SCANCODE_BACKSPACE:
  case SDL_SCANCODE_DELETE:
    release();
    ui.sheet.show(sim, code == SDL_SCANCODE_BACKSPACE ? Sheet::Timetable
                                                      : Sheet::Destination);
    return;
  case SDL_SCANCODE_P:
  case SDL_SCANCODE_PAUSE:
    release();
    ui.paused = !ui.paused;
    return;
  case SDL_SCANCODE_F2:
    cams.select(View::Cab, sim);
    return;
  case SDL_SCANCODE_F3:
    cams.select(View::Exterior, sim);
    return;
  case SDL_SCANCODE_F4:
    cams.select(View::Passenger, sim);
    return;
  case SDL_SCANCODE_F5:
  case SDL_SCANCODE_M:
    cams.select(cams.view == View::Map ? View::Exterior : View::Map, sim);
    return;
  case SDL_SCANCODE_F6:
    ui.mouse.enable(false);
    cams.toggle_free(sim);
    return;
  case SDL_SCANCODE_O:
    if (!sim.scripted_drive()) {
      ui.mouse.enable(false);
      ui.autodrive = !ui.autodrive;
      if (!ui.autodrive)
        sim.message("Manual driving");
    }
    return;
  case SDL_SCANCODE_F8:
    ui.aids = !ui.aids;
    sim.options.driving_aids = ui.aids;
    if (ui.aids)
      sim.options.ui = true;
    return;
  case SDL_SCANCODE_F9:
    ui.stats = !ui.stats;
    return;
  case SDL_SCANCODE_F11:
    SDL_SetWindowFullscreen(
        window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
    return;
  case SDL_SCANCODE_LEFTBRACKET:
    cams.cycle(-1, sim);
    return;
  case SDL_SCANCODE_RIGHTBRACKET:
    cams.cycle(1, sim);
    return;
  case SDL_SCANCODE_TAB:
    cams.select(cams.view == View::Cab ? View::Exterior : View::Cab, sim);
    return;
  case SDL_SCANCODE_C:
    cams.select(cams.view, sim);
    return;
  default:
    break;
  }
  if (ui.paused)
    return;
  if (code == SDL_SCANCODE_KP_PERIOD ||
      (code == SDL_SCANCODE_Y && cams.view != View::Free)) {
    release();
    ui.climate.show();
    return;
  }
  if (code == SDL_SCANCODE_GRAVE || code == SDL_SCANCODE_KP_DIVIDE) {
    release();
    ui.terminal.show();
    return;
  }
  if (code == SDL_SCANCODE_INSERT ||
      (code == SDL_SCANCODE_T && cams.view != View::Free)) {
    ui.terminal.show();
    return;
  }
  if (ui.manual_sale(sim)) {
    switch (code) {
    case SDL_SCANCODE_COMMA:
      ui.fare_control(sim, -1);
      return;
    case SDL_SCANCODE_PERIOD:
      ui.fare_control(sim, 1);
      return;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      ui.fare_control(sim, 0);
      return;
    case SDL_SCANCODE_END:
      ui.fare_control(sim, 2);
      return;
    default:
      break;
    }
  }
  if (sim.state().manual) {
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_6) {
      shift(code - SDL_SCANCODE_1 + 1);
      return;
    }
    if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_6) {
      shift(code - SDL_SCANCODE_KP_1 + 1);
      return;
    }
    if (code == SDL_SCANCODE_N || code == SDL_SCANCODE_0 ||
        code == SDL_SCANCODE_KP_0) {
      shift(0);
      return;
    }
    if (code == SDL_SCANCODE_R) {
      shift(-1);
      return;
    }
  }
  switch (code) {
  case SDL_SCANCODE_SEMICOLON:
    equipment("kneel_down");
    break;
  case SDL_SCANCODE_APOSTROPHE:
    equipment("kneel_up");
    break;
  case SDL_SCANCODE_MINUS:
  case SDL_SCANCODE_KP_MINUS:
    equipment("retarder_less");
    break;
  case SDL_SCANCODE_EQUALS:
  case SDL_SCANCODE_KP_PLUS:
    equipment("retarder_more");
    break;
  case SDL_SCANCODE_BACKSLASH:
    equipment("retarder");
    break;
  case SDL_SCANCODE_0:
  case SDL_SCANCODE_KP_0: {
    const auto e = sim.bus->equipment();
    if (!e.ranges)
      sim.message("No automatic range selector");
    else if (e.range >= e.ranges)
      gear(Gear::Drive);
    else
      equipment("range_" + std::to_string(e.range + 1));
    break;
  }
  case SDL_SCANCODE_1:
  case SDL_SCANCODE_KP_1:
    gear(Gear::Drive);
    break;
  case SDL_SCANCODE_2:
  case SDL_SCANCODE_N:
  case SDL_SCANCODE_KP_2:
    gear(Gear::Neutral);
    break;
  case SDL_SCANCODE_3:
  case SDL_SCANCODE_R:
  case SDL_SCANCODE_KP_3:
    gear(Gear::Reverse);
    break;
  case SDL_SCANCODE_4:
  case SDL_SCANCODE_7:
    sim.trigger("driver_hello");
    break;
  case SDL_SCANCODE_5:
  case SDL_SCANCODE_8:
    sim.trigger("driver_thanks");
    break;
  case SDL_SCANCODE_6:
  case SDL_SCANCODE_9:
    sim.trigger("driver_pardon");
    break;
  case SDL_SCANCODE_SPACE:
    sim.action(Action::ToggleParkingBrake);
    break;
  case SDL_SCANCODE_I:
    sim.action(sim.state().traction_ready ? Action::StopEngine
                                          : Action::StartEngine);
    break;
  case SDL_SCANCODE_F:
    sim.action(Action::ToggleDoorFront);
    break;
  case SDL_SCANCODE_G:
    sim.action(Action::ToggleDoorRear);
    break;
  case SDL_SCANCODE_B:
    sim.action(Action::DoorRequest);
    break;
  case SDL_SCANCODE_H:
    if (!horn)
      horn = sim.action(Action::HornOn);
    break;
  case SDL_SCANCODE_L:
    sim.action(Action::ToggleHeadlights);
    break;
  case SDL_SCANCODE_K:
    sim.action(Action::ToggleHighBeam);
    break;
  case SDL_SCANCODE_J:
    sim.action(Action::ToggleCabLight);
    break;
  case SDL_SCANCODE_U:
    sim.action(Action::ToggleInteriorLights);
    break;
  case SDL_SCANCODE_V:
    sim.action(Action::WiperNext);
    break;
  case SDL_SCANCODE_Q:
    sim.action(Action::IndicatorLeft);
    break;
  case SDL_SCANCODE_E:
    sim.action(Action::IndicatorRight);
    break;
  case SDL_SCANCODE_X:
    sim.action(Action::IndicatorsOff);
    break;
  case SDL_SCANCODE_Z:
    sim.action(Action::ToggleHazards);
    break;
  case SDL_SCANCODE_PAGEDOWN:
    sim.action(Action::NextStop);
    break;
  case SDL_SCANCODE_PAGEUP:
    sim.action(Action::PreviousStop);
    break;
  case SDL_SCANCODE_HOME:
    sim.reset(sim.landscape.start);
    break;
  default:
    break;
  }
}
void Input::gamepad_button(int button, bool down) {
  SDL_Scancode code = SDL_SCANCODE_UNKNOWN;
  if ((ui.settings.open() || ui.atmosphere.open() || ui.maintenance.open()) &&
      (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ||
       button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {
    key(button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ? SDL_SCANCODE_PAGEUP
                                                   : SDL_SCANCODE_PAGEDOWN,
        down);
    return;
  }
  const bool selecting = ui.menu || ui.settings.open() ||
                         ui.maintenance.open() || ui.atmosphere.open() ||
                         ui.sheet.open() || ui.live_panel() || ui.lesson.open();
  if (button == SDL_GAMEPAD_BUTTON_LEFT_STICK && ui.lesson.available() &&
      !ui.settings.open() && !ui.maintenance.open() && !ui.atmosphere.open()) {
    if (down)
      lesson();
    return;
  }
  if (button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
    key(SDL_SCANCODE_GRAVE, down);
    return;
  }
  if (ui.climate.open() && (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ||
                            button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {
    if (down)
      ui.climate.change_page();
    return;
  }
  if (ui.terminal.open()) {
    const bool scroll = ui.terminal.fares() &&
                        !(ui.manual_sale(sim) && sim.desk->sale()->issued);
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
      key(SDL_SCANCODE_SPACE, down);
      return;
    case SDL_GAMEPAD_BUTTON_WEST:
      key(SDL_SCANCODE_BACKSPACE, down);
      return;
    case SDL_GAMEPAD_BUTTON_NORTH:
      key(SDL_SCANCODE_RETURN, down);
      return;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      key(scroll ? SDL_SCANCODE_PAGEUP : SDL_SCANCODE_COMMA, down);
      return;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      key(scroll ? SDL_SCANCODE_PAGEDOWN : SDL_SCANCODE_PERIOD, down);
      return;
    default:
      break;
    }
  }
  if (!selecting && down && !ui.frozen() && sim.state().manual) {
    const int current = sim.state().manual_gear;
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
      shift(std::clamp(current + 1, 1, 6));
      return;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
      shift(std::max(0, current - 1));
      return;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
      shift(0);
      return;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
      shift(-1);
      return;
    default:
      break;
    }
  }
  switch (button) {
  case SDL_GAMEPAD_BUTTON_START:
    code = SDL_SCANCODE_ESCAPE;
    break;
  case SDL_GAMEPAD_BUTTON_BACK:
    code = SDL_SCANCODE_TAB;
    break;
  case SDL_GAMEPAD_BUTTON_SOUTH:
    code = selecting ? SDL_SCANCODE_RETURN : SDL_SCANCODE_SPACE;
    break;
  case SDL_GAMEPAD_BUTTON_EAST:
    code = selecting ? SDL_SCANCODE_ESCAPE : SDL_SCANCODE_H;
    break;
  case SDL_GAMEPAD_BUTTON_WEST:
    code = SDL_SCANCODE_F;
    break;
  case SDL_GAMEPAD_BUTTON_NORTH:
    code = SDL_SCANCODE_G;
    break;
  case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
    code = SDL_SCANCODE_E;
    break;
  case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
    code = SDL_SCANCODE_Q;
    break;
  case SDL_GAMEPAD_BUTTON_DPAD_UP:
    code = selecting ? SDL_SCANCODE_UP : SDL_SCANCODE_1;
    break;
  case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
    code = selecting ? SDL_SCANCODE_DOWN : SDL_SCANCODE_3;
    break;
  case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
    code = selecting ? SDL_SCANCODE_LEFT : SDL_SCANCODE_2;
    break;
  case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
    code = selecting ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_X;
    break;
  default:
    return;
  }
  key(code, down);
}

void Input::toggle_mouse() {
  if (sim.scripted_drive() || ui.autodrive) {
    sim.message("Mouse driving requires manual control");
    return;
  }
  if (!ui.mouse.enabled() && scene.cameras.view == View::Free) {
    sim.message("Choose a bus camera for mouse driving");
    return;
  }
  ui.hover.clear();
  if (!held.empty()) {
    sim.trigger(held + "_off");
    held.clear();
  }
  ui.mouse.enable(!ui.mouse.enabled());
}

bool Input::mouse_event(const SDL_Event &e) {
  auto &mouse = ui.mouse;
  if (!mouse.enabled())
    return false;
  const auto type = e.type;
  if (type == SDL_EVENT_WINDOW_FOCUS_LOST || ui.autodrive ||
      scene.cameras.view == View::Free) {
    mouse.enable(false);
    return false;
  }
  if (type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
    mouse.suspend();
  if (ui.live_panel() || ui.frozen() || ui.manual_sale(sim)) {
    mouse.suspend();
    return false;
  }
  if (type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
      e.button.button == SDL_BUTTON_RIGHT) {
    mouse.enable(false);
    return true;
  }
  if (type != SDL_EVENT_MOUSE_BUTTON_DOWN && type != SDL_EVENT_MOUSE_MOTION)
    return false;
  int w = 0, h = 0;
  if (!SDL_GetWindowSize(window, &w, &h))
    return true;
  if (type == SDL_EVENT_MOUSE_MOTION)
    mouse.point(e.motion.x, e.motion.y, w, h);
  else if (e.button.button == SDL_BUTTON_LEFT)
    mouse.engage(e.button.x, e.button.y, w, h, sim.state());
  return true;
}

bool hud_editor_event(SettingsPanel &panel, const MenuContext &context,
                      SDL_Window *window, const SDL_Event &e) {
  using Key = SettingsPanel::Key;
  if (panel.editing_name()) {
    if (e.type == SDL_EVENT_TEXT_INPUT && e.text.text) {
      panel.name_text(e.text.text);
      return true;
    }
    if (e.type == SDL_EVENT_KEY_DOWN) {
      const auto code = e.key.scancode;
      const bool ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0;
      if (code == SDL_SCANCODE_BACKSPACE)
        panel.name_text("\b");
      else if (ctrl && code == SDL_SCANCODE_A)
        panel.select_name();
      else if (ctrl && code == SDL_SCANCODE_V) {
        if (auto *clipboard = SDL_GetClipboardText()) {
          panel.name_text(clipboard);
          SDL_free(clipboard);
        }
      } else if (code == SDL_SCANCODE_ESCAPE)
        panel.action(context, Key::Cancel);
      else if (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER)
        panel.action(context, Key::Confirm);
      else if (code == SDL_SCANCODE_UP || code == SDL_SCANCODE_DOWN)
        panel.action(context, code == SDL_SCANCODE_UP ? Key::Up : Key::Down);
      else if (code == SDL_SCANCODE_TAB)
        panel.action(context, Key::Next);
      else if (ctrl && (code == SDL_SCANCODE_S || code == SDL_SCANCODE_L))
        return false;
      return true;
    }
    return false;
  }
  if (!panel.editor()) {
    if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
         e.button.button == SDL_BUTTON_LEFT))
      panel.release();
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
      if (!(e.motion.state & SDL_BUTTON_LMASK))
        panel.release();
      int w = 0, h = 0;
      const float scale = SDL_GetWindowPixelDensity(window);
      if (SDL_GetWindowSizeInPixels(window, &w, &h) && w > 0 && h > 0)
        panel.motion(e.motion.x * scale, e.motion.y * scale, w, h);
      return true;
    }
    if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_E &&
        !e.key.repeat)
      panel.action(context, Key::EditOverlay);
    return panel.editor();
  }
  const bool text = panel.entering_text();
  if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_MOTION) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    const float scale = SDL_GetWindowPixelDensity(window);
    if (w <= 0 || h <= 0)
      return true;
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
      if (e.motion.state & SDL_BUTTON_LMASK)
        panel.editor_motion(e.motion.x * scale, e.motion.y * scale, w, h);
    } else if (e.button.button == SDL_BUTTON_LEFT)
      panel.pointer(context, e.button.x * scale, e.button.y * scale, w, h,
                    e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
  } else if (e.type == SDL_EVENT_TEXT_INPUT && e.text.text)
    panel.editor_text(e.text.text);
  else if (e.type == SDL_EVENT_MOUSE_WHEEL)
    panel.action(context, e.wheel.y > 0 ? Key::Up : Key::Down);
  else if (e.type == SDL_EVENT_KEY_DOWN) {
    const auto code = e.key.scancode;
    using Command = HudEditor::Command;
    const bool ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0;
    const bool shift = (e.key.mod & SDL_KMOD_SHIFT) != 0;
    const int step = (e.key.mod & SDL_KMOD_SHIFT) ? 10 : 1;
    if (ctrl && code == SDL_SCANCODE_Z)
      panel.editor_command(shift ? Command::Redo : Command::Undo);
    else if (ctrl && code == SDL_SCANCODE_Y)
      panel.editor_command(Command::Redo);
    else if (code == SDL_SCANCODE_ESCAPE && !e.key.repeat)
      panel.action(context, Key::Cancel);
    else if ((code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER) &&
             !e.key.repeat)
      panel.action(context, Key::Confirm);
    else if (text) {
      if (code == SDL_SCANCODE_BACKSPACE)
        panel.editor_text("\b");
      else if (code == SDL_SCANCODE_LEFT)
        panel.editor_command(Command::Left);
      else if (code == SDL_SCANCODE_RIGHT)
        panel.editor_command(Command::Right);
      else if (code == SDL_SCANCODE_HOME)
        panel.editor_command(Command::Home);
      else if (code == SDL_SCANCODE_END)
        panel.editor_command(Command::End);
      else if (code == SDL_SCANCODE_DELETE)
        panel.editor_command(Command::Delete);
      else if (ctrl && code == SDL_SCANCODE_A)
        panel.editor_command(Command::SelectAll);
      else if (code == SDL_SCANCODE_V && ctrl) {
        if (auto *clipboard = SDL_GetClipboardText()) {
          panel.editor_text(clipboard);
          SDL_free(clipboard);
        }
      }
    } else if (code == SDL_SCANCODE_SPACE && !e.key.repeat)
      panel.editor_command(Command::Preview);
    else if (code == SDL_SCANCODE_DELETE && !e.key.repeat)
      panel.editor_command(Command::Remove);
    else if (ctrl && code == SDL_SCANCODE_D && !e.key.repeat)
      panel.editor_command(Command::Duplicate);
    else if (code == SDL_SCANCODE_TAB)
      panel.editor_command(shift ? Command::Previous : Command::Next);
    else if (code == SDL_SCANCODE_UP)
      panel.editor_move(0, -step);
    else if (code == SDL_SCANCODE_DOWN)
      panel.editor_move(0, step);
    else if (code == SDL_SCANCODE_LEFT)
      panel.editor_move(-step, 0);
    else if (code == SDL_SCANCODE_RIGHT)
      panel.editor_move(step, 0);
  } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
    panel.action(context, Key::Cancel);
  else
    return false;
  if (text != panel.entering_text()) {
    if (text)
      SDL_StopTextInput(window);
    else
      SDL_StartTextInput(window);
  }
  return true;
}

void Input::event(const SDL_Event &e) {
  if (ui.camera_mode && e.type != SDL_EVENT_QUIT &&
      e.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
      e.type != SDL_EVENT_JOYSTICK_ADDED &&
      e.type != SDL_EVENT_JOYSTICK_REMOVED) {
    photo_event(e);
    return;
  }
  dispatch(e);
  if (ui.camera_mode && !scene.photo.previous) {
    release();
    scene.photo.open(sim, scene.cameras);
  }
}

void Input::photo_event(const SDL_Event &e) {
  auto &photo = scene.photo;
  const auto mods =
      e.type == SDL_EVENT_KEY_DOWN ? e.key.mod : SDL_GetModState();
  const bool shift = (mods & SDL_KMOD_SHIFT) != 0;
  const float step = shift ? 10.f : (mods & SDL_KMOD_CTRL) ? .1f : 1.f;
  const auto back = [&] {
    photo.close(scene.cameras);
    ui.camera_mode = false;
    ui.menu = true;
    ui.selected = ui.menu_pressed = -1;
  };
  if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
    release();
    photo.speed = 0;
    photo.release_pointer();
  } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
             e.button.button == SDL_BUTTON_LEFT) {
    photo.release_pointer();
  } else if (e.type == SDL_EVENT_MOUSE_MOTION &&
             (e.motion.state & SDL_BUTTON_LMASK)) {
    photo.drag(sim, e.motion.x * SDL_GetWindowPixelDensity(window), step);
  } else if (e.type == SDL_EVENT_MOUSE_MOTION &&
             (e.motion.state & SDL_BUTTON_RMASK)) {
    const float sensitivity = .004f * std::min(1.f, 35 / photo.focal);
    scene.cameras.rotate(e.motion.xrel * sensitivity,
                         e.motion.yrel * sensitivity);
  } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
             e.button.button == SDL_BUTTON_LEFT) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const float scale = SDL_GetWindowPixelDensity(window);
      photo.click(sim, e.button.x * scale, e.button.y * scale, w, h);
    }
  } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const float scale = SDL_GetWindowPixelDensity(window);
      const float delta =
          e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
      photo.wheel(sim, e.wheel.mouse_x * scale, e.wheel.mouse_y * scale, w, h,
                  delta, step);
    }
  } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    photo.release_pointer();
    switch (e.gbutton.button) {
    case SDL_GAMEPAD_BUTTON_EAST:
      back();
      break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
      photo.capture = true;
      break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      photo.move(-1, 0);
      break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      photo.move(1, 0);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
      photo.move(0, -1);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
      photo.move(0, 1);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
      photo.adjust(sim, -1);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
      photo.adjust(sim, 1);
      break;
    default:
      break;
    }
  } else if (e.type == SDL_EVENT_KEY_DOWN) {
    const auto code = e.key.scancode;
    if (code != SDL_SCANCODE_LSHIFT && code != SDL_SCANCODE_RSHIFT &&
        code != SDL_SCANCODE_LCTRL && code != SDL_SCANCODE_RCTRL)
      photo.release_pointer();
    if (code == SDL_SCANCODE_ESCAPE && !e.key.repeat) {
      if (!photo.entry.empty())
        photo.entry.clear();
      else
        back();
    } else if (code == SDL_SCANCODE_F12 && !e.key.repeat)
      photo.capture = true;
    else if (code == SDL_SCANCODE_H && !e.key.repeat)
      photo.hidden = !photo.hidden;
    else if (code == SDL_SCANCODE_F && !e.key.repeat)
      photo.focus_bus(sim, scene.cameras);
    else if (photo.hidden)
      return;
    else if (code == SDL_SCANCODE_TAB)
      photo.move(shift ? -1 : 1, 0);
    else if (code == SDL_SCANCODE_UP)
      photo.move(0, -1);
    else if (code == SDL_SCANCODE_DOWN)
      photo.move(0, 1);
    else if (code == SDL_SCANCODE_LEFT)
      photo.adjust(sim, -step);
    else if (code == SDL_SCANCODE_RIGHT)
      photo.adjust(sim, step);
    else if (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER)
      photo.commit(sim);
    else if (code == SDL_SCANCODE_BACKSPACE && !photo.entry.empty())
      photo.entry.pop_back();
    else if (photo.entry.size() < 14) {
      if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9)
        photo.entry += char('1' + code - SDL_SCANCODE_1);
      else if (code == SDL_SCANCODE_0)
        photo.entry += '0';
      else if (code == SDL_SCANCODE_MINUS && photo.entry.empty())
        photo.entry += '-';
      else if (code == SDL_SCANCODE_PERIOD &&
               photo.entry.find('.') == std::string::npos)
        photo.entry += '.';
    }
  }
}

void Input::dispatch(const SDL_Event &e) {
  if (ui.settings.open() && !ui.configuring &&
      hud_editor_event(ui.settings, sim, window, e))
    return;
  const auto type = e.type;
  if (type == SDL_EVENT_JOYSTICK_ADDED || type == SDL_EVENT_JOYSTICK_REMOVED) {
    const bool lost =
        type == SDL_EVENT_JOYSTICK_REMOVED &&
        (devices.claimed(e.jdevice.which) ||
         (gamepad && SDL_GetGamepadID(gamepad) == e.jdevice.which));
    release();
    devices.scan();
    match_gamepad();
    if (setup)
      setup->disconnected();
    if (lost && !ui.frozen()) {
      ui.paused = true;
      ui.close_panels();
      sim.message(
          "Controller disconnected   •   Check controls before continuing");
    }
    return;
  }
  if (ui.configuring && type != SDL_EVENT_QUIT &&
      type != SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
      type != SDL_EVENT_WINDOW_FOCUS_LOST) {
    if (!setup)
      configure();
    if (setup->event(e, window)) {
      refresh_hints();
      setup.reset();
      ui.configuring = false;
      match_gamepad();
    }
    return;
  }
  if (command_event(e) || mouse_event(e))
    return;
  if (!ui.settings.open()) {
    if (!ui.drivers.open() && !ui.saves.open() && !ui.duties.open() &&
        inspector_event(e))
      return;
    if (!ui.drivers.open() && !ui.saves.open() && duty_event(e))
      return;
    if (!ui.saves.open() && driver_event(e))
      return;
    if (save_event(e))
      return;
  }
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
      ((e.key.scancode == SDL_SCANCODE_F1 && (e.key.mod & SDL_KMOD_CTRL)) ||
       e.key.scancode == SDL_SCANCODE_KP_MULTIPLY)) {
    if (!ui.settings.open())
      configure();
    return;
  }
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat && ui.settings.open() &&
      (e.key.mod & SDL_KMOD_CTRL)) {
    if (e.key.scancode == SDL_SCANCODE_S) {
      ui.settings.action(sim, SettingsPanel::Key::Save);
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_L) {
      ui.settings.action(sim, SettingsPanel::Key::Load);
      return;
    }
  }
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat && ui.atmosphere.open() &&
      (e.key.mod & SDL_KMOD_CTRL)) {
    if (e.key.scancode == SDL_SCANCODE_S) {
      ui.atmosphere.action(sim, WeatherPanel::Key::Save);
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_L) {
      ui.atmosphere.action(sim, WeatherPanel::Key::Recall);
      return;
    }
  }
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
      (e.key.mod & SDL_KMOD_SHIFT) && e.key.scancode == SDL_SCANCODE_F1 &&
      !ui.settings.open() && !ui.maintenance.open() && !ui.atmosphere.open()) {
    lesson();
    return;
  }
  // Imported profiles can bind S to a view switch and W to wipers. Capture
  // only flight presses. Releases must still reach earlier bus actions.
  if (type == SDL_EVENT_KEY_DOWN && scene.cameras.view == View::Free &&
      !ui.modal() && !ui.live_panel() &&
      !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
      std::ranges::find(flight_keys, e.key.scancode) != flight_keys.end()) {
    const auto action = devices.keyboard_action(e.key.scancode, e.key.mod);
    if (action != "free-camera" && action != "pause")
      return;
  }
  if (ui.lesson.open()) {
    bool handled = false;
    devices.handle(e, [&](auto action, bool down) {
      if (action == "lesson") {
        handled = true;
        mapped(action, down);
      } else if (!down)
        mapped(action, false);
    });
    if (handled)
      return;
  } else if ((!ui.frozen() && !ui.live_panel()) ||
             (type == SDL_EVENT_KEY_DOWN && ui.paused && !ui.live_panel() &&
              !ui.modal() &&
              (devices.keyboard_action(e.key.scancode, e.key.mod) == "pause" ||
               devices.keyboard_action(e.key.scancode, e.key.mod) ==
                   "free-camera")) ||
             type == SDL_EVENT_KEY_UP || type == SDL_EVENT_JOYSTICK_BUTTON_UP) {
    if (devices.handle(e,
                       [&](auto action, bool down) { mapped(action, down); }))
      return;
  }
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
      (e.key.mod & SDL_KMOD_SHIFT) && !ui.frozen() && !ui.live_panel()) {
    if (e.key.scancode == SDL_SCANCODE_O) {
      toggle_mouse();
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_F3) {
      const auto count = sim.bus->trailers().size();
      if (!count)
        sim.message("This bus has no articulated joint");
      ui.coupling = (ui.coupling + 1) % (count + 1);
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_F9) {
      ui.timings.visible = !ui.timings.visible;
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_I) {
      release();
      ui.maintenance.show();
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_F2) {
      release();
      ui.settings.show(sim);
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_F6) {
      release();
      ui.atmosphere.show(sim);
      return;
    }
    if (e.key.scancode == SDL_SCANCODE_G) {
      release();
      ui.climate.show(true);
      return;
    }
    if (e.key.scancode >= SDL_SCANCODE_1 && e.key.scancode <= SDL_SCANCODE_5) {
      ClimatePanel::shortcut(
          sim, "door" + std::to_string(e.key.scancode - SDL_SCANCODE_1 + 1));
      return;
    }
  }
  switch (e.type) {
  case SDL_EVENT_QUIT:
  case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    ui.quit = true;
    break;
  case SDL_EVENT_WINDOW_FOCUS_LOST:
    release();
    ui.menu_pressed = -1;
    ui.close_panels();
    if (!ui.menu && !ui.help && !ui.autodrive)
      ui.paused = true;
    break;
  case SDL_EVENT_KEY_DOWN:
  case SDL_EVENT_KEY_UP:
    if (!e.key.repeat)
      key(e.key.scancode, e.key.down);
    break;
  case SDL_EVENT_GAMEPAD_ADDED:
    open_pad(e.gdevice.which);
    break;
  case SDL_EVENT_GAMEPAD_REMOVED:
    if (gamepad && SDL_GetGamepadID(gamepad) == e.gdevice.which) {
      release();
      SDL_CloseGamepad(gamepad);
      gamepad = nullptr;
      if (!ui.frozen()) {
        ui.paused = true;
        ui.close_panels();
      }
    }
    break;
  case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
  case SDL_EVENT_GAMEPAD_BUTTON_UP:
    if (gamepad && SDL_GetGamepadID(gamepad) == e.gbutton.which)
      gamepad_button(e.gbutton.button, e.gbutton.down);
    break;
  case SDL_EVENT_MOUSE_WHEEL:
    if (ui.settings.open())
      ui.settings.action(sim, e.wheel.y > 0 ? SettingsPanel::Key::Up
                                            : SettingsPanel::Key::Down);
    else if (ui.maintenance.open())
      ui.maintenance.action(sim, e.wheel.y > 0 ? MaintenancePanel::Key::Up
                                               : MaintenancePanel::Key::Down);
    else if (ui.atmosphere.open())
      ui.atmosphere.action(sim, e.wheel.y > 0 ? WeatherPanel::Key::Up
                                              : WeatherPanel::Key::Down);
    else if (ui.lesson.open())
      ui.lesson.action(sim, e.wheel.y > 0 ? LessonPanel::Key::Up
                                          : LessonPanel::Key::Down);
    else if (ui.climate.open())
      ui.climate.move(e.wheel.y > 0 ? -1 : 1, 0);
    else if (ui.terminal.open())
      ui.terminal.move(0, e.wheel.y > 0 ? -1 : 1);
    else if (ui.sheet.open())
      ui.sheet.action(sim, e.wheel.y > 0 ? ServiceSheet::Key::Prev
                                         : ServiceSheet::Key::Next);
    else if (ui.menu)
      ui.move(e.wheel.y > 0 ? -1 : 1);
    else {
      scene.cameras.zoom(e.wheel.y);
      ui.lesson.record(LessonPanel::Exercise::Zoom);
    }
    break;
  case SDL_EVENT_MOUSE_MOTION: {
    if (!held.empty() && (e.motion.state & SDL_BUTTON_LMASK) && !ui.frozen() &&
        sim.drag(held, e.motion.xrel, e.motion.yrel))
      break;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    const auto ratio = SDL_GetWindowPixelDensity(window);
    if (w <= 0 || h <= 0 ||
        ui.pointer(sim, e.motion.x * ratio, e.motion.y * ratio, w, h, false))
      break;
    if ((e.motion.state & SDL_BUTTON_RMASK) ||
        (!scene.cameras.inside() && (e.motion.state & SDL_BUTTON_LMASK))) {
      ui.hover.clear();
      ui.lesson.record(LessonPanel::Exercise::Pan);
      scene.cameras.rotate(e.motion.xrel * .004f, e.motion.yrel * .004f);
    } else if (!ui.frozen() && SDL_GetTicks() - last_hover > 32) {
      last_hover = SDL_GetTicks();
      ui.hover = scene.pick(2 * e.motion.x * ratio / static_cast<float>(w) - 1,
                            1 - 2 * e.motion.y * ratio / static_cast<float>(h));
      if (ui.hover.starts_with("@"))
        ui.hover.erase(0, 1);
      std::replace(ui.hover.begin(), ui.hover.end(), '_', ' ');
    }
    break;
  }
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    if (e.button.button == SDL_BUTTON_LEFT) {
      int w = 0, h = 0;
      SDL_GetWindowSizeInPixels(window, &w, &h);
      const auto ratio = SDL_GetWindowPixelDensity(window);
      if (w <= 0 || h <= 0)
        break;
      if (ui.pointer(sim, e.button.x * ratio, e.button.y * ratio, w, h, true)) {
        if (ui.lesson.open())
          release();
        break;
      }
      if (ui.frozen())
        break;
      auto hit = scene.pick(2 * e.button.x * ratio / static_cast<float>(w) - 1,
                            1 - 2 * e.button.y * ratio / static_cast<float>(h));
      if (!hit.empty()) {
        if (hit == "@parking")
          sim.action(Action::ToggleParkingBrake);
        else if (hit == "@engine")
          sim.action(sim.state().traction_ready ? Action::StopEngine
                                                : Action::StartEngine);
        else if (hit == "@front")
          sim.action(Action::ToggleDoorFront);
        else if (hit == "@rear")
          sim.action(Action::ToggleDoorRear);
        else if (hit == "@lights")
          sim.action(Action::ToggleHeadlights);
        else if (hit == "@wiper")
          sim.action(Action::WiperNext);
        else if (hit == "@drive")
          gear(Gear::Drive);
        else if (hit == "@neutral")
          gear(Gear::Neutral);
        else if (hit == "@reverse")
          gear(Gear::Reverse);
        else if (sim.trigger(hit) ||
                 sim.bus->program().blocks.contains(
                     "trigger:" + openbus::key(hit) + "_drag"))
          held = hit;
        else
          sim.message("Unavailable   •   " + hit);
      }
    }
    break;
  case SDL_EVENT_MOUSE_BUTTON_UP:
    if (e.button.button == SDL_BUTTON_LEFT && ui.menu) {
      int w = 0, h = 0;
      const auto ratio = SDL_GetWindowPixelDensity(window);
      if (SDL_GetWindowSizeInPixels(window, &w, &h))
        ui.menu_release(sim, e.button.x * ratio, e.button.y * ratio, w, h);
      else
        ui.menu_pressed = -1;
    }
    if (e.button.button == SDL_BUTTON_LEFT && !held.empty()) {
      sim.trigger(held + "_off");
      held.clear();
    }
    break;
  default:
    break;
  }
}

Point3 Input::flight_direction() const {
  if (scene.cameras.view != View::Free || ui.modal() || ui.live_panel() ||
      SDL_GetKeyboardFocus() != window)
    return {};
  const auto mods = SDL_GetModState();
  if (mods & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))
    return {};
  const auto *keyboard = SDL_GetKeyboardState(nullptr);
  const auto held_key = [&](SDL_Scancode code) {
    const auto action = devices.keyboard_action(code, mods);
    return keyboard[code] &&
           (ui.camera_mode || (action != "free-camera" && action != "pause"));
  };
  return {float(held_key(SDL_SCANCODE_D)) - float(held_key(SDL_SCANCODE_A)),
          float(held_key(SDL_SCANCODE_T)) - float(held_key(SDL_SCANCODE_Y)),
          float(held_key(SDL_SCANCODE_W)) - float(held_key(SDL_SCANCODE_S))};
}

// Camera translation uses presentation time, including while the bus is paused.
void Input::flight(float seconds) {
  if (ui.camera_mode)
    scene.photo.fly(scene.cameras, sim, flight_direction(), seconds,
                    (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
  else if (scene.cameras.view == View::Free)
    scene.cameras.fly(flight_direction(), seconds,
                      sim.options.free_camera_speed,
                      (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
}

vehicle::Controls Input::controls(float dt) {
  const auto *keyboard = SDL_GetKeyboardState(nullptr);
  auto keys = [&](SDL_Scancode k) {
    return keyboard[k] && !devices.assigned(k);
  };
  const auto physical = devices.values(
      !ui.live_panel(), scene.cameras.view == View::Free
                            ? std::span<const SDL_Scancode>(flight_keys)
                            : std::span<const SDL_Scancode>{});
  if (lever && sim.state().clutch > .8f) {
    shift(*lever);
    lever.reset();
  }
  const auto axis = [&](SDL_GamepadAxis id) {
    return gamepad
               ? deadzone(static_cast<float>(SDL_GetGamepadAxis(gamepad, id)) /
                          32767.f)
               : 0.f;
  };
  auto &cams = scene.cameras;
  const bool free = cams.view == View::Free;
  if (gamepad && !ui.live_panel())
    cams.rotate(axis(SDL_GAMEPAD_AXIS_RIGHTX) * dt * 2,
                axis(SDL_GAMEPAD_AXIS_RIGHTY) * dt * 2);
  const bool right = physical.right ||
                     (!ui.live_panel() && keys(SDL_SCANCODE_RIGHT)) ||
                     (!free && keys(SDL_SCANCODE_D));
  const bool left = physical.left ||
                    (!ui.live_panel() && keys(SDL_SCANCODE_LEFT)) ||
                    (!free && keys(SDL_SCANCODE_A));
  const float target = static_cast<float>(right) - static_cast<float>(left);
  const float step = dt * (right || left ? 1.32f : 2.4f);
  steer += std::clamp(target - steer, -step, step);
  const float pad = axis(SDL_GAMEPAD_AXIS_LEFTX);
  const float wheel =
      std::abs(pad) > std::abs(physical.steering) ? pad : physical.steering;
  const bool gas = (!ui.live_panel() && keys(SDL_SCANCODE_UP)) ||
                   (!free && keys(SDL_SCANCODE_W));
  const bool brake = (!ui.live_panel() && keys(SDL_SCANCODE_DOWN)) ||
                     (!free && keys(SDL_SCANCODE_S));
  const bool clutch =
      keys(SDL_SCANCODE_LCTRL) ||
      (gamepad && SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_LEFT_STICK));
  const vehicle::Controls manual{
      gas ? 1.f
          : std::max(physical.throttle, axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)),
      brake ? 1.f
            : std::max(physical.brake, axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER)),
      std::abs(wheel) > std::abs(steer) ? wheel : steer,
      clutch ? 1.f : physical.clutch};
  if (free || ui.autodrive || sim.scripted_drive())
    ui.mouse.enable(false);
  if (ui.live_panel() || ui.manual_sale(sim) || ui.frozen())
    ui.mouse.suspend();
  return ui.mouse.sample(sim.state().speed, dt, manual);
}
} // namespace openbus::app
