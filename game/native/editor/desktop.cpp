#include "interface.hpp"
#include "platform/platform.hpp"

#include "render/backend.hpp"
#include "render/capture.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace openbus::editor {
namespace {
struct Video {
  Video() {
    if (!SDL_Init(SDL_INIT_VIDEO))
      throw std::runtime_error(SDL_GetError());
  }
  ~Video() { SDL_Quit(); }
};

class Events {
  Interface &ui;
  SDL_Window *window;
  float sx = 1, sy = 1;
  bool orbit = false, pan = false;
  Pixel point(float x, float y) const { return {x * sx, y * sy}; }
  void key(const SDL_KeyboardEvent &event) {
    const auto code = event.scancode;
    const bool ctrl = event.mod & SDL_KMOD_CTRL,
               shift = event.mod & SDL_KMOD_SHIFT;
    if (code == SDL_SCANCODE_ESCAPE && !event.repeat) {
      ui.escape();
      return;
    }
    if (ui.dialog != Dialog::None) {
      switch (code) {
      case SDL_SCANCODE_BACKSPACE:
        ui.backspace(ctrl);
        break;
      case SDL_SCANCODE_TAB:
        ui.choose(shift ? -1 : 1);
        break;
      case SDL_SCANCODE_LEFT:
        if (ui.dialog == Dialog::Assets)
          ui.orbit(-15, 0);
        break;
      case SDL_SCANCODE_RIGHT:
        if (ui.dialog == Dialog::Assets)
          ui.orbit(15, 0);
        break;
      case SDL_SCANCODE_UP:
        ui.choose(-1);
        break;
      case SDL_SCANCODE_DOWN:
        ui.choose(1);
        break;
      case SDL_SCANCODE_PAGEUP:
        ui.choose(-8);
        break;
      case SDL_SCANCODE_PAGEDOWN:
        ui.choose(8);
        break;
      case SDL_SCANCODE_RETURN:
      case SDL_SCANCODE_KP_ENTER:
        if (!event.repeat)
          ui.accept();
        break;
      case SDL_SCANCODE_V:
        if (ctrl && !event.repeat && ui.typing()) {
          std::unique_ptr<char, decltype(&SDL_free)> s(SDL_GetClipboardText(),
                                                       SDL_free);
          if (s)
            ui.text(s.get());
        }
        break;
      default:
        break;
      }
      return;
    }
    if (ctrl) {
      if (event.repeat)
        return;
      switch (code) {
      case SDL_SCANCODE_Z:
        ui.execute(shift ? "redo" : "undo");
        break;
      case SDL_SCANCODE_Y:
        ui.execute("redo");
        break;
      case SDL_SCANCODE_S:
        ui.store();
        break;
      case SDL_SCANCODE_D:
        ui.copy();
        break;
      case SDL_SCANCODE_F:
        ui.dialog_open(Dialog::Search);
        break;
      case SDL_SCANCODE_UP:
        ui.view.neighbour(0, 1);
        break;
      case SDL_SCANCODE_DOWN:
        ui.view.neighbour(0, -1);
        break;
      case SDL_SCANCODE_LEFT:
        ui.view.neighbour(-1, 0);
        break;
      case SDL_SCANCODE_RIGHT:
        ui.view.neighbour(1, 0);
        break;
      default:
        break;
      }
      return;
    }
    if (event.repeat)
      return;
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_8) {
      ui.pick_tool(static_cast<Tool>(code - SDL_SCANCODE_1));
      return;
    }
    switch (code) {
    case SDL_SCANCODE_SLASH:
    case SDL_SCANCODE_RETURN:
      ui.dialog_open(Dialog::Command);
      break;
    case SDL_SCANCODE_F1:
      ui.dialog_open(Dialog::Help);
      break;
    case SDL_SCANCODE_M:
      ui.dialog_open(Dialog::Map);
      break;
    case SDL_SCANCODE_O:
      if (shift)
        ui.execute("atlas");
      else
        ui.dialog_open(Dialog::Origin);
      break;
    case SDL_SCANCODE_V:
      ui.execute(shift ? "dependencies map" : "validate map");
      break;
    case SDL_SCANCODE_N:
      ui.dialog_open(Dialog::Tile);
      break;
    case SDL_SCANCODE_H:
      ui.dialog_open(shift ? Dialog::NewLayer : Dialog::Layer);
      break;
    case SDL_SCANCODE_B:
      ui.dialog_open(Dialog::Assets);
      break;
    case SDL_SCANCODE_L:
      ui.dialog_open(Dialog::Text);
      break;
    case SDL_SCANCODE_F:
      ui.focus();
      break;
    case SDL_SCANCODE_Y:
      ui.execute(ui.night() ? "preview day" : "preview night");
      break;
    case SDL_SCANCODE_G:
      if (shift)
        ui.toggle_projected();
      else
        ui.view.grid = !ui.view.grid;
      break;
    case SDL_SCANCODE_T:
      ui.top();
      break;
    case SDL_SCANCODE_E:
      ui.turn(shift ? 1.f : 15.f);
      break;
    case SDL_SCANCODE_Q:
      ui.turn(shift ? -1.f : -15.f);
      break;
    case SDL_SCANCODE_PAGEUP:
      ui.elevate(shift ? .05f : .25f);
      break;
    case SDL_SCANCODE_PAGEDOWN:
      ui.elevate(shift ? -.05f : -.25f);
      break;
    case SDL_SCANCODE_DELETE:
      ui.execute("hide");
      break;
    default:
      break;
    }
  }

public:
  Events(Interface &control, SDL_Window *w) : ui(control), window(w) {}
  void scale(int width, int height) {
    int x{}, y{};
    SDL_GetWindowSize(window, &x, &y);
    sx = static_cast<float>(width) / static_cast<float>(std::max(1, x));
    sy = static_cast<float>(height) / static_cast<float>(std::max(1, y));
  }
  void dispatch(const SDL_Event &e) {
    const bool shift = SDL_GetModState() & SDL_KMOD_SHIFT;
    switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      ui.request_exit();
      break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      ui.cancel_scroll();
      orbit = false;
      pan = false;
      break;
    case SDL_EVENT_KEY_DOWN:
      key(e.key);
      break;
    case SDL_EVENT_TEXT_INPUT:
      if (e.text.text)
        ui.text(e.text.text);
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (e.button.button == SDL_BUTTON_LEFT)
        ui.press(point(e.button.x, e.button.y), shift,
                 SDL_GetModState() & SDL_KMOD_CTRL);
      if ((ui.dialog == Dialog::None || ui.dialog == Dialog::Assets) &&
          e.button.button == SDL_BUTTON_RIGHT)
        orbit = true;
      if (ui.dialog == Dialog::None && e.button.button == SDL_BUTTON_MIDDLE)
        pan = true;
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (e.button.button == SDL_BUTTON_LEFT)
        ui.release(point(e.button.x, e.button.y));
      if (e.button.button == SDL_BUTTON_RIGHT)
        orbit = false;
      if (e.button.button == SDL_BUTTON_MIDDLE)
        pan = false;
      break;
    case SDL_EVENT_MOUSE_MOTION:
      if (orbit)
        ui.orbit(e.motion.xrel * .36f, e.motion.yrel * .28f);
      if (pan && ui.dialog == Dialog::None) {
        const float k = ui.view.distance * .0015f;
        ui.view.pan(-e.motion.xrel * k, e.motion.yrel * k);
      }
      ui.move(point(e.motion.x, e.motion.y));
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      ui.wheel(e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y
                                                           : e.wheel.y,
               shift);
      break;
    default:
      break;
    }
  }
  void step(float dt) {
    if (ui.typing() != SDL_TextInputActive(window)) {
      if (ui.typing())
        SDL_StartTextInput(window);
      else
        SDL_StopTextInput(window);
    }
    if (ui.dialog != Dialog::None || SDL_GetModState() & SDL_KMOD_CTRL)
      return;
    const auto *state = SDL_GetKeyboardState(nullptr);
    const int x = state[SDL_SCANCODE_D] - state[SDL_SCANCODE_A];
    const int z = state[SDL_SCANCODE_W] - state[SDL_SCANCODE_S];
    if (!x && !z)
      return;
    const auto speed = dt * ui.view.distance *
                       ((SDL_GetModState() & SDL_KMOD_SHIFT) ? 1.6f : .55f);
    ui.view.pan(static_cast<float>(x) * speed, static_cast<float>(z) * speed);
  }
};
} // namespace

int desktop(Controller &controller, const DesktopOptions &options) {
  Video video;
  Interface ui(controller, options);
  const auto backend = render::desktop_backend();
  auto flags = backend.window_flags | SDL_WINDOW_RESIZABLE |
               SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (options.hidden)
    flags |= SDL_WINDOW_HIDDEN;
  using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
  const auto title =
      platform::utf8(controller.workspace.history().folder.filename()) +
      "   ·   OpenBus map editor";
  Window window(
      SDL_CreateWindow(title.c_str(), options.width, options.height, flags),
      SDL_DestroyWindow);
  if (!window)
    throw std::runtime_error(SDL_GetError());
  SDL_SetWindowMinimumSize(window.get(), 640, 400);
  auto device = backend.open(
      window.get(),
      [&](const auto &path) { return controller.workspace.assets.image(path); },
      options.frames == 0);
  std::cout << backend.name << ' ' << device->adapter() << '\n';
  Events input(ui, window.get());
  std::uint64_t previous = SDL_GetTicks();
  int frames = 0;
  render::Stats stats;
  while (ui.running) {
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window.get(), &width, &height);
    input.scale(width, height);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      try {
        input.dispatch(e);
      } catch (const std::exception &error) {
        ui.notify(error.what(), true);
      }
      if (!ui.running)
        break;
    }
    if (!ui.running)
      break;
    if (width <= 0 || height <= 0) {
      SDL_Delay(20);
      continue;
    }
    const auto now = SDL_GetTicks();
    input.step(std::min(.10f, static_cast<float>(now - previous) / 1000));
    previous = now;
    stats = device->render(
        ui.frame(width, height, SDL_GetModState() & SDL_KMOD_CTRL));
    ++frames;
    const bool last = options.frames > 0 && frames >= options.frames;
    if (last && !options.capture.empty())
      render::write_png(options.capture, device->capture());
    device->present();
    if (last)
      break;
  }
  std::cout << "frames=" << frames << " visible=" << stats.visible
            << " triangles=" << stats.triangles
            << " models=" << ui.view.targets()
            << " missing_textures=" << stats.missing_textures
            << " warnings=" << ui.view.warnings().size() << '\n';
  return 0;
}
} // namespace openbus::editor
