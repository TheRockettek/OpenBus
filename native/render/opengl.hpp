#pragma once

#include "frame.hpp"

struct SDL_Window;
namespace openbus::render {
// Call before creating the SDL_WINDOW_OPENGL window.
void setup_gl();
std::unique_ptr<Device> opengl(SDL_Window* window, ImageLoader loader, bool vsync);
} // namespace openbus::render
