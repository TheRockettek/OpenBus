#include "input.hpp"

namespace openbus::app {
bool Input::save_event(const SDL_Event &e) {
  const auto type = e.type;
  if (type == SDL_EVENT_QUIT || type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
      type == SDL_EVENT_WINDOW_FOCUS_LOST)
    return false;
  auto &panel = ui.saves;
  if (type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
      (e.key.mod & SDL_KMOD_SHIFT) &&
      (e.key.scancode == SDL_SCANCODE_F7 ||
       e.key.scancode == SDL_SCANCODE_F12)) {
    release();
    if (panel.typing())
      SDL_StopTextInput(window);
    panel.show(sim.content, e.key.scancode == SDL_SCANCODE_F7);
    return true;
  }
  if (!panel.open())
    return false;
  const auto editing = panel.typing();
  using K = SavePanel::Key;
  auto press = [&](K key) { panel.action(sim.content, key); };
  if (type == SDL_EVENT_TEXT_INPUT && e.text.text)
    panel.text(e.text.text);
  else if (type == SDL_EVENT_MOUSE_WHEEL)
    press(e.wheel.y > 0 ? K::Up : K::Down);
  else if (type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
           e.button.button == SDL_BUTTON_LEFT) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto ratio = SDL_GetWindowPixelDensity(window);
      panel.point(sim.content, e.button.x * ratio, e.button.y * ratio, w, h);
    }
  } else if (type == SDL_EVENT_KEY_DOWN) {
    if (e.key.repeat && e.key.scancode != SDL_SCANCODE_BACKSPACE &&
        e.key.scancode != SDL_SCANCODE_UP &&
        e.key.scancode != SDL_SCANCODE_DOWN)
      return true;
    switch (e.key.scancode) {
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
      press(K::Next);
      break;
    case SDL_SCANCODE_HOME:
      press(K::First);
      break;
    case SDL_SCANCODE_END:
      press(K::Last);
      break;
    case SDL_SCANCODE_TAB:
      press(K::Switch);
      break;
    case SDL_SCANCODE_N:
      press(K::New);
      break;
    case SDL_SCANCODE_F5:
      press(K::Refresh);
      break;
    case SDL_SCANCODE_ESCAPE:
      press(K::Cancel);
      break;
    case SDL_SCANCODE_BACKSPACE:
      press(K::Backspace);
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
    case SDL_GAMEPAD_BUTTON_EAST:
      press(K::Cancel);
      break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
      press(K::Accept);
      break;
    case SDL_GAMEPAD_BUTTON_WEST:
      press(K::Switch);
      break;
    default:
      break;
    }
  }
  if (editing && !panel.typing())
    SDL_StopTextInput(window);
  if (!editing && panel.typing() && !SDL_StartTextInput(window))
    panel.error(SDL_GetError());
  return true;
}
} // namespace openbus::app
