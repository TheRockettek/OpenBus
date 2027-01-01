#include "input.hpp"

namespace openbus::app {
bool Input::duty_event(const SDL_Event &e) {
  const auto type = e.type;
  if (type == SDL_EVENT_QUIT || type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
      type == SDL_EVENT_WINDOW_FOCUS_LOST)
    return false;
  auto &panel = ui.duties;
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
      (e.key.mod & SDL_KMOD_SHIFT) && e.key.scancode == SDL_SCANCODE_F5) {
    release();
    if (panel.open())
      panel.close();
    else
      panel.show(sim);
    return true;
  }
  if (!panel.open())
    return false;
  using K = DutyPanel::Key;
  auto press = [&](K k) { panel.action(sim, k); };
  if (type == SDL_EVENT_MOUSE_WHEEL)
    press(e.wheel.y > 0 ? K::Up : K::Down);
  else if (type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
           e.button.button == SDL_BUTTON_LEFT) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto ratio = SDL_GetWindowPixelDensity(window);
      panel.point(sim, e.button.x * ratio, e.button.y * ratio, w, h);
    }
  } else if (type == SDL_EVENT_KEY_DOWN) {
    const auto code = e.key.scancode;
    if (e.key.repeat && code != SDL_SCANCODE_UP && code != SDL_SCANCODE_DOWN &&
        code != SDL_SCANCODE_LEFT && code != SDL_SCANCODE_RIGHT)
      return true;
    switch (code) {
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
      press(K::Home);
      break;
    case SDL_SCANCODE_END:
      press(K::End);
      break;
    case SDL_SCANCODE_PAGEUP:
      press(K::Prev);
      break;
    case SDL_SCANCODE_PAGEDOWN:
      press(K::Next);
      break;
    case SDL_SCANCODE_TAB:
      press(K::Tab);
      break;
    case SDL_SCANCODE_LEFTBRACKET:
      press(K::Earlier);
      break;
    case SDL_SCANCODE_RIGHTBRACKET:
      press(K::Later);
      break;
    case SDL_SCANCODE_T:
      press(K::NextTrip);
      break;
    case SDL_SCANCODE_F5:
      press(K::Refresh);
      break;
    case SDL_SCANCODE_B:
      press(K::Vehicle);
      break;
    case SDL_SCANCODE_L:
      press(K::Load);
      break;
    case SDL_SCANCODE_O:
      press(K::Automatic);
      break;
    case SDL_SCANCODE_V:
      press(K::Watch);
      break;
    case SDL_SCANCODE_ESCAPE:
      press(K::Cancel);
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
    case SDL_GAMEPAD_BUTTON_EAST:
      press(K::Cancel);
      break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
      press(K::Accept);
      break;
    case SDL_GAMEPAD_BUTTON_WEST:
      press(K::Tab);
      break;
    case SDL_GAMEPAD_BUTTON_NORTH:
      press(K::Watch);
      break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      press(K::Automatic);
      break;
    case SDL_GAMEPAD_BUTTON_BACK:
      press(K::Load);
      break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      press(K::NextTrip);
      break;
    default:
      break;
    }
  }
  if (panel.watching())
    panel.follow(sim, scene);
  return true;
}
} // namespace openbus::app
