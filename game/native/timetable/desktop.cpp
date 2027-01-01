#include "desktop.hpp"
#include "files.hpp"
#include "render/backend.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <png.h>

namespace openbus::timetable {
namespace {
struct Video {
  Video() {
    if (!SDL_Init(SDL_INIT_VIDEO))
      throw std::runtime_error(SDL_GetError());
  }
  ~Video() { SDL_Quit(); }
};

void snapshot(const Content &content, const fs::path &file,
              const Image &image) {
  render::validate(image);
  png_image format{};
  format.version = PNG_IMAGE_VERSION;
  format.width = static_cast<unsigned>(image.width);
  format.height = static_cast<unsigned>(image.height);
  format.format = PNG_FORMAT_RGBA;
  png_alloc_size_t n = 0;
  if (!png_image_write_to_memory(&format, nullptr, &n, 0, image.rgba.data(), 0,
                                 nullptr))
    throw std::runtime_error("cannot size captured timetable image");
  std::string data(n, '\0');
  if (!png_image_write_to_memory(&format, data.data(), &n, 0, image.rgba.data(),
                                 0, nullptr))
    throw std::runtime_error("cannot encode captured timetable image");
  png_image_free(&format);
  data.resize(n);
  detail::write_capture(content, file, data);
}

void key_down(Workbench &ui, const SDL_KeyboardEvent &e) {
  const auto code = e.scancode;
  const bool ctrl = e.mod & SDL_KMOD_CTRL;
  if (code == SDL_SCANCODE_ESCAPE && !e.repeat) {
    ui.escape();
    return;
  }
  if (ui.dialog != Dialog::None) {
    switch (code) {
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      if (!e.repeat)
        ui.accept();
      return;
    case SDL_SCANCODE_LEFT:
      ui.cursor(-1);
      return;
    case SDL_SCANCODE_RIGHT:
      ui.cursor(1);
      return;
    case SDL_SCANCODE_HOME:
      ui.cursor(-2);
      return;
    case SDL_SCANCODE_END:
      ui.cursor(2);
      return;
    case SDL_SCANCODE_BACKSPACE:
      ui.backspace(ctrl);
      return;
    case SDL_SCANCODE_A:
      if (ctrl)
        ui.backspace(true);
      return;
    case SDL_SCANCODE_V:
      if (ctrl && ui.typing()) {
        std::unique_ptr<char, decltype(&SDL_free)> text(SDL_GetClipboardText(),
                                                        SDL_free);
        if (text)
          ui.text(text.get());
      }
      return;
    default:
      return;
    }
  }
  if (ctrl) {
    if (code == SDL_SCANCODE_K)
      ui.command();
    if (code == SDL_SCANCODE_S && !e.repeat)
      ui.save();
    if (code == SDL_SCANCODE_Z)
      ui.undo(e.mod & SDL_KMOD_SHIFT);
    if (code == SDL_SCANCODE_Y)
      ui.undo(true);
    return;
  }
  if (code == SDL_SCANCODE_F1)
    ui.help();
  else if (code == SDL_SCANCODE_RETURN && !e.repeat)
    ui.command();
  else if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_6)
    ui.page(static_cast<Page>(code - SDL_SCANCODE_1));
  else if (code == SDL_SCANCODE_PAGEUP || code == SDL_SCANCODE_PAGEDOWN)
    ui.wheel(code == SDL_SCANCODE_PAGEUP ? -8 : 8);
  else if (code == SDL_SCANCODE_UP || code == SDL_SCANCODE_DOWN)
    ui.wheel(code == SDL_SCANCODE_UP ? -1 : 1);
}
} // namespace

int desktop(const Content &content, Project project,
            const DesktopOptions &options) {
  if (options.hidden && !options.frames)
    throw std::invalid_argument("--hidden requires --frames");
  if (!options.capture.empty() && !options.frames)
    throw std::invalid_argument("--capture requires --frames");
  if (options.width < 936 || options.width > 4096 || options.height < 585 ||
      options.height > 4096)
    throw std::invalid_argument(
        "expected a window from 936 × 585 through 4096 × 4096");
  Video video;
  const auto backend = render::desktop_backend();
  auto flags = backend.window_flags | SDL_WINDOW_RESIZABLE |
               SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (options.hidden)
    flags |= SDL_WINDOW_HIDDEN;
  const std::string title =
      "Timetable   ·   " + project.base().map_folder.filename().string();
  using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
  Window window(
      SDL_CreateWindow(title.c_str(), options.width, options.height, flags),
      SDL_DestroyWindow);
  if (!window)
    throw std::runtime_error(SDL_GetError());
  SDL_SetWindowMinimumSize(window.get(), 936, 585);
  auto device = backend.open(
      window.get(),
      [](const fs::path &) { return std::shared_ptr<const Image>{}; },
      !options.frames);
  Workbench ui(std::move(project), options.view);
  unsigned frames = 0;
  std::cout << backend.name << "   " << device->adapter() << '\n';
  while (ui.running) {
    int width = 0, height = 0, w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window.get(), &width, &height);
    SDL_GetWindowSize(window.get(), &w, &h);
    const float sx =
        static_cast<float>(width) / static_cast<float>(std::max(1, w));
    const float sy =
        static_cast<float>(height) / static_cast<float>(std::max(1, h));
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      try {
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
          ui.quit();
          break;
        case SDL_EVENT_KEY_DOWN:
          key_down(ui, event.key);
          break;
        case SDL_EVENT_TEXT_INPUT:
          if (event.text.text)
            ui.text(event.text.text);
          break;
        case SDL_EVENT_MOUSE_MOTION:
          ui.move(event.motion.x * sx, event.motion.y * sy);
          break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
          if (event.button.button == SDL_BUTTON_LEFT)
            ui.press(event.button.x * sx, event.button.y * sy);
          break;
        case SDL_EVENT_MOUSE_WHEEL:
          ui.wheel(
              static_cast<int>(std::round(
                  event.wheel.y *
                  (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? 3.f
                                                                   : -3.f))),
              SDL_GetModState() & SDL_KMOD_SHIFT);
          break;
        default:
          break;
        }
      } catch (const std::exception &e) {
        ui.notify(e.what(), true);
      }
      if (!ui.running)
        break;
    }
    if (!ui.running)
      break;
    if (ui.typing() != SDL_TextInputActive(window.get())) {
      if (ui.typing())
        SDL_StartTextInput(window.get());
      else
        SDL_StopTextInput(window.get());
    }
    if (width <= 0 || height <= 0) {
      SDL_Delay(20);
      continue;
    }
    device->render(ui.frame(width, height));
    const bool last = ++frames == options.frames;
    if (last && !options.capture.empty())
      snapshot(content, options.capture, device->capture());
    device->present();
    if (last)
      break;
  }
  std::cout << "frames=" << frames << " dirty=" << ui.dirty()
            << " lines=" << ui.project().lines.size()
            << " trips=" << ui.project().trips.size() << '\n';
  return 0;
}

} // namespace openbus::timetable
