#include "platform.hpp"
#include "render/diligent/context.hpp"

#include <fontconfig/fontconfig.h>

#include <stdexcept>

namespace openbus::render::diligent {
// Diligent creates the presentation surface. SDL owns its window and display
// connection until after the swap chain and device have been destroyed.
dg::NativeWindow native_window(SDL_Window *window) {
  const auto properties = SDL_GetWindowProperties(window);
  dg::NativeWindow handles;
#ifdef _WIN32
  handles.hWnd = SDL_GetPointerProperty(
      properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
  if (handles.hWnd)
    return handles;
#else
  handles.pWaylandSurface = SDL_GetPointerProperty(
      properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
  if (handles.pWaylandSurface) {
    handles.pDisplay = SDL_GetPointerProperty(
        properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
  } else {
    handles.pDisplay = SDL_GetPointerProperty(
        properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    handles.WindowId = static_cast<dg::Uint32>(SDL_GetNumberProperty(
        properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
  }
  if (handles.pDisplay && (handles.pWaylandSurface || handles.WindowId))
    return handles;
#endif
  throw std::runtime_error("Diligent cannot present to this SDL window");
}

std::string ui_font_file() {
  if (auto file = platform::environment_path("OPENBUS_UI_FONT"); !file.empty())
    return platform::utf8(file);
#ifdef _WIN32
  const auto windows = platform::environment_path("WINDIR");
  for (const auto *name : {"arial.ttf", "segoeui.ttf", "tahoma.ttf"}) {
    const auto file = windows / "Fonts" / name;
    if (std::filesystem::is_regular_file(file))
      return platform::utf8(file);
  }
#endif
  using FcHandle = std::unique_ptr<FcConfig, decltype(&FcConfigDestroy)>;
  using Pattern = std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)>;
  FcHandle config(FcInitLoadConfigAndFonts(), FcConfigDestroy);
  if (!config)
    throw std::runtime_error("cannot load Fontconfig");
  Pattern pattern(
      FcNameParse(reinterpret_cast<const FcChar8 *>(
          "Arial,Liberation Sans,sans-serif:weight=regular:charset=2190 2191 "
          "2192 2193 00df 00e4 2039 203a")),
      FcPatternDestroy);
  if (!pattern ||
      !FcConfigSubstitute(config.get(), pattern.get(), FcMatchPattern))
    throw std::runtime_error("cannot select UI font");
  FcDefaultSubstitute(pattern.get());
  FcResult result;
  Pattern match(FcFontMatch(config.get(), pattern.get(), &result),
                FcPatternDestroy);
  FcChar8 *file = nullptr;
  if (!match ||
      FcPatternGetString(match.get(), FC_FILE, 0, &file) != FcResultMatch)
    throw std::runtime_error(
        "install a sans-serif font or set OPENBUS_UI_FONT to a TTF file");
  return reinterpret_cast<const char *>(file);
}
} // namespace openbus::render::diligent
