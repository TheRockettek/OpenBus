#include "input.hpp"

namespace openbus::app {
bool Input::inspector_event(const SDL_Event &e) {
  const auto type = e.type;
  if (type == SDL_EVENT_QUIT || type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
      type == SDL_EVENT_WINDOW_FOCUS_LOST)
    return false;
  auto &panel = ui.inspector;
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
      (e.key.mod & SDL_KMOD_CTRL) && e.key.scancode == SDL_SCANCODE_F9) {
    release();
    if (panel.open())
      panel.close();
    else
      panel.show();
    return true;
  }
  if (!panel.open())
    return false;
  using K = InspectorPanel::Key;
  auto press = [&](K k) { panel.action(sim, k); };
  if (type == SDL_EVENT_MOUSE_WHEEL)
    press(e.wheel.y > 0 ? K::Up : K::Down);
  else if (type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
           e.button.button == SDL_BUTTON_LEFT) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto factor = SDL_GetWindowPixelDensity(window);
      panel.point(sim, e.button.x * factor, e.button.y * factor, w, h);
    }
  } else if (type == SDL_EVENT_KEY_DOWN) {
    const auto code = e.key.scancode;
    if (e.key.repeat && code != SDL_SCANCODE_UP && code != SDL_SCANCODE_DOWN &&
        code != SDL_SCANCODE_PAGEUP && code != SDL_SCANCODE_PAGEDOWN)
      return true;
    switch (code) {
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_LEFT:
      press(K::PrevTab);
      break;
    case SDL_SCANCODE_RIGHT:
      press(K::NextTab);
      break;
    case SDL_SCANCODE_TAB:
      press(e.key.mod & SDL_KMOD_SHIFT ? K::PrevTab : K::NextTab);
      break;
    case SDL_SCANCODE_HOME:
      press(K::First);
      break;
    case SDL_SCANCODE_END:
      press(K::Last);
      break;
    case SDL_SCANCODE_PAGEUP:
      press(K::PrevPage);
      break;
    case SDL_SCANCODE_PAGEDOWN:
      press(K::NextPage);
      break;
    case SDL_SCANCODE_LEFTBRACKET:
      press(K::Left);
      break;
    case SDL_SCANCODE_RIGHTBRACKET:
      press(K::Right);
      break;
    case SDL_SCANCODE_F5:
      press(K::Refresh);
      break;
    case SDL_SCANCODE_R:
      press(K::Reset);
      break;
    case SDL_SCANCODE_ESCAPE:
      press(K::Close);
      break;
    case SDL_SCANCODE_SPACE:
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Toggle);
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
      press(K::PrevTab);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
      press(K::NextTab);
      break;
    case SDL_GAMEPAD_BUTTON_EAST:
      press(K::Close);
      break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
      press(K::Toggle);
      break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      press(K::Left);
      break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      press(K::Right);
      break;
    case SDL_GAMEPAD_BUTTON_NORTH:
      press(K::Reset);
      break;
    default:
      break;
    }
  }
  return true;
}
} // namespace openbus::app
