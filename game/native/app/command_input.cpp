#include "input.hpp"

#include <cmath>

namespace openbus::app {

void Input::command(MenuAction action) {
  using A = MenuAction;
  auto &menu = ui.commands;
  if (action == A::None || !menu.enabled(action, sim, ui))
    return;
  const auto index = menu.index();
  const auto restore = menu.from_pause();
  const auto target = menu.object() ? menu.object()->position : Point3{};
  menu.close();
  SDL_StopTextInput(window);
  auto shortcut = [&](SDL_Scancode code) { key(code, true); };
  switch (action) {
  case A::None:
  case A::Labels:
  case A::Places:
    break; // internal navigation
  case A::Close:
    ui.menu = restore;
    break;
  case A::NewService:
    shortcut(SDL_SCANCODE_F10);
    break;
  case A::RemoveBus:
    release();
    ui.remove_bus = true;
    break;
  case A::Duties:
    ui.duties.show(sim);
    break;
  case A::Drivers:
    ui.drivers.show(sim);
    break;
  case A::Save:
  case A::Load:
    ui.saves.show(sim.content, action == A::Save);
    break;
  case A::Pause:
    shortcut(SDL_SCANCODE_P);
    break;
  case A::PauseMenu:
    shortcut(SDL_SCANCODE_ESCAPE);
    break;
  case A::Timetable:
    shortcut(SDL_SCANCODE_BACKSPACE);
    break;
  case A::Destination:
    shortcut(SDL_SCANCODE_DELETE);
    break;
  case A::Terminal:
    shortcut(SDL_SCANCODE_GRAVE);
    break;
  case A::Sales:
    shortcut(SDL_SCANCODE_INSERT);
    break;
  case A::Report:
    shortcut(SDL_SCANCODE_SLASH);
    break;
  case A::Autodrive:
    shortcut(SDL_SCANCODE_O);
    break;
  case A::Lesson:
    lesson();
    break;
  case A::Doors:
  case A::Climate:
    ui.climate.show(action == A::Doors);
    break;
  case A::Workshop:
    ui.maintenance.show();
    break;
  case A::Equipment:
    ui.help = ui.equipment_help = true;
    break;
  case A::Mouse:
    toggle_mouse();
    break;
  case A::Coupling:
    ui.coupling = (ui.coupling + 1) % (sim.bus->trailers().size() + 1);
    break;
  case A::Cab:
    shortcut(SDL_SCANCODE_F2);
    break;
  case A::Passenger:
    shortcut(SDL_SCANCODE_F4);
    break;
  case A::Exterior:
    shortcut(SDL_SCANCODE_F3);
    break;
  case A::Map:
    if (scene.cameras.view == View::Map)
      shortcut(SDL_SCANCODE_C);
    else
      shortcut(SDL_SCANCODE_F5);
    break;
  case A::Free:
    shortcut(SDL_SCANCODE_F6);
    break;
  case A::PrevView:
    shortcut(SDL_SCANCODE_LEFTBRACKET);
    break;
  case A::NextView:
    shortcut(SDL_SCANCODE_RIGHTBRACKET);
    break;
  case A::Recenter:
    shortcut(SDL_SCANCODE_C);
    break;
  case A::Daytime:
    ui.atmosphere.show(sim);
    break;
  case A::Weather:
    ui.atmosphere.show(sim);
    ui.atmosphere.action(sim, WeatherPanel::Key::Next);
    break;
  case A::Shadows:
    sim.options.shadows = !sim.options.shadows;
    break;
  case A::Mirrors:
    sim.options.mirrors = !sim.options.mirrors;
    break;
  case A::RouteMarkers:
    sim.options.route_markers = !sim.options.route_markers;
    break;
  case A::Hud:
    shortcut(SDL_SCANCODE_F8);
    break;
  case A::Settings:
    ui.settings.show(sim);
    break;
  case A::Inputs:
    configure();
    break;
  case A::Help:
    shortcut(SDL_SCANCODE_F1);
    break;
  case A::Fullscreen:
    shortcut(SDL_SCANCODE_F11);
    break;
  case A::Performance:
    shortcut(SDL_SCANCODE_F9);
    break;
  case A::Chart:
    ui.timings.visible = !ui.timings.visible;
    break;
  case A::Inspector:
    ui.inspector.show();
    break;
  case A::FindObject: {
    // Approach the label from the driver's side of the world. The
    // object's placement origin need not be the sign face itself.
    const auto delta = target - sim.state().position;
    auto &cam = scene.cameras;
    cam.select(View::Free, sim);
    cam.yaw = std::atan2(delta.x, delta.z);
    cam.pitch = -.19f;
    cam.free_position =
        target + Point3{-9 * std::sin(cam.yaw), 3.75f, -9 * std::cos(cam.yaw)};
    ui.paused = true;
    break;
  }
  case A::Place:
    sim.reset(index);
    scene.cameras.select(View::Exterior, sim);
    break;
  }
}

bool Input::command_event(const SDL_Event &e) {
  using K = CommandMenu::Key;
  auto &menu = ui.commands;
  const auto type = e.type;
  if (type == SDL_EVENT_QUIT || type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
      type == SDL_EVENT_WINDOW_FOCUS_LOST) {
    alt_tap = false;
    if (menu.open())
      command(MenuAction::Close);
    return false;
  }
  if (!menu.open() &&
      (ui.setup || ui.help || ui.live_panel() || ui.settings.open() ||
       ui.drivers.open() || ui.saves.open() || ui.duties.open() ||
       ui.inspector.open() || ui.maintenance.open() || ui.atmosphere.open() ||
       ui.sheet.open() || ui.lesson.open())) {
    alt_tap = false;
    return false;
  }
  auto show = [&] {
    release();
    menu.show(sim, ui);
    ui.menu = false;
    ui.menu_pressed = -1;
    SDL_StartTextInput(window);
  };
  // A tap opens the tray. Holding Alt to switch applications should never
  // toggle a panel. Right Alt is reserved for international keyboards.
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
    alt_tap = e.key.scancode == SDL_SCANCODE_LALT &&
              !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) &&
              (menu.open() || ui.menu || !devices.assigned(SDL_SCANCODE_LALT));
    if (alt_tap)
      return true;
  } else if (type == SDL_EVENT_KEY_UP && e.key.scancode == SDL_SCANCODE_LALT &&
             alt_tap) {
    alt_tap = false;
    if (menu.open())
      command(MenuAction::Close);
    else
      show();
    return true;
  }
  if (type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
    alt_tap = false;
  const bool click =
      type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT;
  const bool up =
      type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT;
  if (!menu.open()) {
    if (click && sim.options.ui && !ui.menu && !ui.paused &&
        !ui.mouse.enabled() && !ui.manual_sale(sim)) {
      int w = 0, h = 0;
      const auto scale = SDL_GetWindowPixelDensity(window);
      if (SDL_GetWindowSizeInPixels(window, &w, &h) &&
          menu.arrow(e.button.x * scale, e.button.y * scale, w, h)) {
        show();
        return true;
      }
    }
    if (ui.menu && type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
        e.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH) {
      show();
      return true;
    }
    return false;
  }
  auto press = [&](K k) { command(menu.action(sim, k)); };
  if (type == SDL_EVENT_TEXT_INPUT && e.text.text)
    menu.text(e.text.text);
  else if (type == SDL_EVENT_MOUSE_WHEEL)
    press(e.wheel.y > 0 ? K::Up : K::Down);
  else if (click || up || type == SDL_EVENT_MOUSE_MOTION) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto scale = SDL_GetWindowPixelDensity(window);
      using P = CommandMenu::Pointer;
      command(menu.point(sim, (click || up ? e.button.x : e.motion.x) * scale,
                         (click || up ? e.button.y : e.motion.y) * scale, w, h,
                         click ? P::Press
                         : up  ? P::Release
                               : P::Move));
    }
  } else if (type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
             e.button.button == SDL_BUTTON_RIGHT)
    press(menu.grid() ? K::List : K::Back);
  else if (type == SDL_EVENT_KEY_DOWN) {
    const auto code = e.key.scancode;
    if (e.key.repeat && code != SDL_SCANCODE_UP && code != SDL_SCANCODE_DOWN &&
        code != SDL_SCANCODE_BACKSPACE && code != SDL_SCANCODE_PAGEUP &&
        code != SDL_SCANCODE_PAGEDOWN)
      return true;
    switch (code) {
    case SDL_SCANCODE_TAB:
      press(menu.grid()                  ? K::List
            : e.key.mod & SDL_KMOD_SHIFT ? K::Left
                                         : K::Right);
      break;
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_LEFT:
      press(K::Left);
      break;
    case SDL_SCANCODE_RIGHT:
      press(K::Right);
      break;
    case SDL_SCANCODE_HOME:
      press(K::First);
      break;
    case SDL_SCANCODE_END:
      press(K::Last);
      break;
    case SDL_SCANCODE_PAGEUP:
      press(K::Prev);
      break;
    case SDL_SCANCODE_PAGEDOWN:
      press(K::Next);
      break;
    case SDL_SCANCODE_BACKSPACE:
      press(e.key.mod & SDL_KMOD_CTRL ? K::Clear : K::Erase);
      break;
    case SDL_SCANCODE_ESCAPE:
      press(K::Back);
      break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Accept);
      break;
    default:
      break;
    }
  } else if (type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    switch (e.gbutton.button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
      press(K::Up);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
      press(K::Down);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
      press(K::Left);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
      press(K::Right);
      break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      press(menu.grid() ? K::List : K::Prev);
      break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      press(menu.grid() ? K::List : K::Next);
      break;
    case SDL_GAMEPAD_BUTTON_EAST:
      press(K::Back);
      break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
      press(K::Accept);
      break;
    case SDL_GAMEPAD_BUTTON_START:
      press(K::Cancel);
      break;
    default:
      break;
    }
  }
  return true;
}

} // namespace openbus::app
