#pragma once

#include "render/theme.hpp"
#include "ui_scale.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::app::dialog {

using render::Color;
using Align = render::Overlay::Align;

struct Rect {
  float x, y, w, h;
  bool contains(float px, float py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
  }
  Rect inset(float n) const { return {x + n, y + n, w - n * 2, h - n * 2}; }
};

// All input and painting use the same rounded edges, even on short or
// high-DPI screens. Coordinates are relative to the client below the title.
struct Layout {
  static constexpr float caption = 42;
  float x, y, scale, width, height;
  Layout(int w, int h, float cw, float ch, float header = caption)
      : width(cw), height(ch) {
    const float fw = static_cast<float>(w), fh = static_cast<float>(h);
    const float preferred = std::max(1.f, fh / 768.f);
    const float fit = std::min(fw / (width + 4), fh / (height + header + 4));
    scale = std::min(fit, std::min(fit, preferred) * interface_scale(w, h));
    x = std::floor((fw - scale * width) * .5f);
    y = std::floor((fh - scale * (height - header)) * .5f);
  }
  float left(float vx) const { return std::round(x + vx * scale); }
  float top(float vy) const { return std::round(y + vy * scale); }
  bool inside(Rect r, float px, float py) const {
    return px >= left(r.x) && py >= top(r.y) && px < left(r.x + r.w) &&
           py < top(r.y + r.h);
  }
  Rect close_box() const { return {width - caption, -caption, caption, caption}; }
};

struct Form : Layout {
  render::Overlay &ui;
  float screen_width, screen_height;
  Form(render::Frame &f, float cw, float ch, float header = caption)
      : Layout(f.width, f.height, cw, ch, header), ui(f.ui),
        screen_width(static_cast<float>(f.width)),
        screen_height(static_cast<float>(f.height)) {}

  void fill(Rect r, Color color) const {
    const auto u = left(r.x), v = top(r.y);
    ui.box(u, v, left(r.x + r.w) - u, top(r.y + r.h) - v, color);
  }
  void label(float x0, float y0, std::string value, float limit = 0,
             Color color = theme::text, float size = 15,
             Align align = Align::Left) const {
    ui.text(left(x0), top(y0), size * scale, std::move(value), color,
            limit * scale, align);
  }
  void center(Rect r, std::string value, Color color = theme::text,
              float size = 15) const {
    label(r.x + 3, r.y + (r.h - 1.14f * size) / 2, std::move(value), r.w - 6,
          color, size, Align::Center);
  }
  void frame(Rect r, Color outline, Color background) const {
    fill(r, outline);
    fill(r.inset(std::max(1.f, .8f / scale)), background);
  }
  void button(Rect r, std::string value, bool focus = false, bool enabled = true,
              float size = 15) const {
    fill(r, !enabled ? theme::row : focus ? theme::accent : theme::control);
    center(r, std::move(value), !enabled ? theme::disabled
                                : focus  ? theme::ink
                                         : theme::text, size);
  }
  void field(Rect r, std::string value, bool focus = false, float size = 15) const {
    frame(r, focus ? theme::accent : theme::line, theme::well);
    label(r.x + 7, r.y + (r.h - size * 1.14f) / 2, std::move(value), r.w - 14,
          theme::text, size);
  }
  void spinner(Rect r, std::string value, bool focus) const {
    const float half = r.h * .5f;
    frame({r.x, r.y, r.w - 21, r.h}, focus ? theme::accent : theme::line,
          theme::well);
    center({r.x, r.y, r.w - 21, r.h}, std::move(value));
    button({r.x + r.w - 20, r.y, 20, half - 1}, "+", false, true, 13);
    button({r.x + r.w - 20, r.y + half, 20, half}, "−", false, true, 13);
  }
  void window(std::string title) const {
    ui.box(0, 0, screen_width, screen_height, theme::veil);
    frame({-1, -caption - 1, width + 2, height + caption + 2}, theme::line,
          theme::surface);
    fill({0, -caption, width, caption}, theme::row);
    label(16, -33, std::move(title), width - 64, theme::text, 20);
    center(close_box(), "×", theme::text, 23);
  }
  void tabs(Rect r, std::string caption_text, bool current) const {
    if (current)
      fill({r.x, r.y + r.h - 3, r.w, 3}, theme::accent);
    center(r, std::move(caption_text), current ? theme::accent : theme::muted,
           16);
  }
};
} // namespace openbus::app::dialog
