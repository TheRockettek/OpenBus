#pragma once

#include "frame.hpp"

#include <SDL3/SDL.h>

namespace openbus::render {
// Called after SDL video initialization and before window creation. A provider
// may set graphics attributes here. The host owns the window and destroys the
// device before closing the window. Exactly one provider defines this symbol.
struct Backend {
    std::string_view name;
    SDL_WindowFlags window_flags;
    std::unique_ptr<Device> (*open)(SDL_Window*,ImageLoader,bool vsync);
};
Backend desktop_backend();
} // namespace openbus::render
