#pragma once

#include "frame.hpp"

namespace openbus::theme {
// Desktop surfaces share the same focus, selection and contrast conventions.
// Keep authored instruments, maps and signal colors independent of the UI.
inline constexpr auto canvas = render::rgb(0x101418);
inline constexpr auto surface = render::rgb(0x1b2026);
inline constexpr auto well = render::rgb(0x13181d);
inline constexpr auto row = render::rgb(0x232a31);
inline constexpr auto control = render::rgb(0x303a44);
inline constexpr auto hover = render::rgb(0x404e5b);
inline constexpr auto line = render::rgb(0x46525e);
inline constexpr auto text = render::rgb(0xf3f5f7);
inline constexpr auto muted = render::rgb(0xb6c1cb);
inline constexpr auto disabled = render::rgb(0x8f9da8);
inline constexpr auto accent = render::rgb(0x91caff);
inline constexpr auto ink = render::rgb(0x101b26);
inline constexpr auto pressed = render::rgb(0x68abeb);
inline constexpr auto active = render::rgb(0x253f56);
inline constexpr auto warning = render::rgb(0xffc472);
inline constexpr auto alert = render::rgb(0xff867c);
inline constexpr auto veil = render::rgb(0x05090d, .56f);
inline constexpr auto hud = render::rgb(0x12181f, .93f);

inline void driver_placeholder(render::Overlay &ui, float x, float y, float size) {
  ui.box(x + .34f * size, y + .19f * size, .32f * size, .32f * size, muted,
         .16f * size);
  ui.box(x + .2f * size, y + .55f * size, .6f * size, .29f * size, muted,
         .14f * size);
}
} // namespace openbus::theme
