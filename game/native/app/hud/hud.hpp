#pragma once

#include "app/camera.hpp"
#include "app/dialog.hpp"

namespace openbus::app {
using HudRect = dialog::Rect;
struct HudTemplate {
  const char *name, *kind, *pattern;
};
std::span<const HudTemplate> hud_templates();
std::string hud_text(std::string_view, const Session *);
std::string hud_delay(float seconds);
float hud_bar_fraction(std::string_view kind, const Session *);
HudRect hud_bounds(const Options &, const HudItem &, int w, int h,
                   std::span<const MirrorPanel> glass = {}, float width = 0,
                   float height = 0);
void place_hud(render::Frame &, const Options &, std::span<const MirrorPanel>,
               std::string_view kind, std::size_t first, HudRect original);
void draw_labels(render::Frame &, const Session &, const Options &,
                 std::span<const MirrorPanel>);
render::Color hud_color(const HudItem &);
} // namespace openbus::app
