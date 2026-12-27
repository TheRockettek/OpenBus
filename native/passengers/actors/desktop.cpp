#include "render/backend.hpp"
#include "render/capture.hpp"
#include "viewer.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace openbus::actors {
namespace {
struct Video {
  Video() {
    if (!SDL_Init(SDL_INIT_VIDEO))
      throw std::runtime_error(SDL_GetError());
  }
  ~Video() { SDL_Quit(); }
};

void output(const Content &game, const fs::path &file) {
  if (file.empty())
    return;
  const auto canonical = fs::weakly_canonical(fs::absolute(file));
  const auto &root = game.root();
  if (std::mismatch(root.begin(), root.end(), canonical.begin(),
                    canonical.end())
              .first == root.end() ||
      key(file.extension().string()) != ".png" || fs::is_symlink(file) ||
      (fs::exists(file) &&
       (!fs::is_regular_file(file) || fs::hard_link_count(file) != 1)) ||
      !fs::is_directory(canonical.parent_path()))
    throw std::invalid_argument(
        "choose a regular PNG file outside the installation");
}
void keypress(Viewer &ui, SDL_Scancode key) {
  auto &view = ui.view;
  switch (key) {
  case SDL_SCANCODE_SPACE:
    view.running = !view.running;
    break;
  case SDL_SCANCODE_TAB:
    ui.page((ui.tab + 1) % 5);
    break;
  case SDL_SCANCODE_H:
    view.show_panel = !view.show_panel;
    break;
  case SDL_SCANCODE_B:
    view.show_joints = !view.show_joints;
    break;
  case SDL_SCANCODE_C:
    ui.snapshot();
    break;
  case SDL_SCANCODE_R:
    ui.pose_reset();
    break;
  case SDL_SCANCODE_L:
    view.next_livery();
    break;
  case SDL_SCANCODE_D:
    ui.detail();
    break;
  case SDL_SCANCODE_1:
    ui.choose(Activity::Stay);
    break;
  case SDL_SCANCODE_2:
    ui.choose(Activity::Walk);
    view.running = true;
    break;
  case SDL_SCANCODE_3:
    ui.choose(Activity::Sit);
    break;
  case SDL_SCANCODE_LEFT:
    view.next(-1);
    break;
  case SDL_SCANCODE_RIGHT:
    view.next(1);
    break;
  case SDL_SCANCODE_HOME:
    view.zoom = 1;
    view.pitch = 6;
    view.yaw = 18;
    break;
  default:
    return;
  }
  view.update();
}
} // namespace

void desktop(Inspector &view, const Options &cfg) {
  output(view.content, cfg.capture);
  Video video;
  const auto backend = render::desktop_backend();
  auto flags = backend.window_flags | SDL_WINDOW_RESIZABLE |
               SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (cfg.hidden)
    flags |= SDL_WINDOW_HIDDEN;
  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow("Human pose inspector", cfg.width, cfg.height, flags),
      SDL_DestroyWindow);
  if (!window)
    throw std::runtime_error(SDL_GetError());
  SDL_SetWindowMinimumSize(window.get(), 800, 540);
  auto device = backend.open(
      window.get(), [&](const auto &file) { return view.library.image(file); },
      !cfg.frames);
  std::cout << backend.name << " " << device->adapter() << '\n';
  Viewer ui(view);
  ui.page(cfg.page);
  auto last = SDL_GetTicksNS();
  for (int i = 0; !cfg.frames || i < cfg.frames; ++i) {
    int w = 0, h = 0, ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(window.get(), &w, &h);
    SDL_GetWindowSize(window.get(), &ww, &wh);
    const auto sx = static_cast<float>(w) / static_cast<float>(std::max(1, ww));
    const auto sy = static_cast<float>(h) / static_cast<float>(std::max(1, wh));
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_QUIT ||
          (event.type == SDL_EVENT_KEY_DOWN &&
           event.key.scancode == SDL_SCANCODE_ESCAPE))
        return;
      if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
        keypress(ui, event.key.scancode);
      if (event.type == SDL_EVENT_MOUSE_WHEEL)
        ui.zoom(event.wheel.y);
      if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
          event.button.button == SDL_BUTTON_LEFT)
        ui.down(event.button.x * sx, event.button.y * sy);
      if (event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
          event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
        ui.up();
      if (event.type == SDL_EVENT_MOUSE_MOTION)
        ui.move(event.motion.x * sx, event.motion.y * sy);
    }
    if (w <= 0 || h <= 0) {
      if (cfg.frames)
        throw std::runtime_error("capture window has no drawable surface");
      SDL_Delay(25);
      continue;
    }
    const auto now = SDL_GetTicksNS();
    if (i > 0 && view.running)
      view.tick(cfg.frames
                    ? .02f
                    : std::min(.1f, static_cast<float>(now - last) * 1e-9f));
    last = now;
    const auto frame = ui.draw(w, h);
    device->render(frame);
    if (i + 1 == cfg.frames && !cfg.capture.empty()) {
      output(view.content, cfg.capture);
      render::write_png(cfg.capture, device->capture());
    }
    device->present();
  }
}
} // namespace openbus::actors
