#include "command_menu.hpp"
#include "interface.hpp"
#include "menu_icons.hpp"

namespace openbus::app {
namespace {
using A = MenuAction;
// Tform_menu3.FormCreate allocates column-first. Each event number is
// column + 5 * row. The final button skips the controller variant at 13.
// Leave "delete bus" and "clear crash" disabled. Neither has a faithful
// operation in a driving session which must retain a player vehicle.
struct Shortcut {
  A command;
  const char *caption;
  const char *description;
};
constexpr std::array<Shortcut, 15> shortcuts{
    {{A::NewService, "New bus", "Choose a bus and service"},
     {A::Duties, "Find bus", "Find a bus"},
     {A::None, "Remove", "Remove bus (unavailable)"},
     {A::Places, "Position", "Move bus to an entry point"},
     {A::Autodrive, "AI driver", "Automatic driver"},
     {A::Timetable, "Timetable", "Timetable"},
     {A::Destination, "Line", "Set line and destination"},
     {A::None, "Accident", "Clear accident (unavailable)"},
     {A::Workshop, "Repair", "Vehicle maintenance"},
     {A::Workshop, "Fuel", "Wash and refuel"},
     {A::Hud, "Aids", "Driving information"},
     {A::Daytime, "Time", "Day and time"},
     {A::Weather, "Weather", "Weather"},
     {A::Inputs, "Controls", "Input devices"},
     {A::Report, "Report", "Driving report"}}};
} // namespace

MenuAction CommandMenu::quick_command() const {
  return shortcuts.at(static_cast<std::size_t>(icon)).command;
}

MenuAction CommandMenu::grid_action(const Session &s, Key key) {
  pressed = -1;
  highlight_icon = true;
  switch (key) {
  case Key::Up:
    icon = (icon + 10) % 15;
    break;
  case Key::Down:
    icon = (icon + 5) % 15;
    break;
  case Key::Left:
    icon = icon / 5 * 5 + (icon + 4) % 5;
    break;
  case Key::Right:
    icon = icon / 5 * 5 + (icon + 1) % 5;
    break;
  case Key::First:
    icon = 0;
    break;
  case Key::Last:
    icon = 14;
    break;
  case Key::Cancel:
  case Key::Back:
    return A::Close;
  case Key::Accept:
    if (quick_command() != A::Places)
      return quick_command();
    rebuild(s, Page::Places);
    break;
  case Key::List:
  case Key::Next:
  case Key::Prev:
    quick = false;
    break;
  case Key::Erase:
  case Key::Clear:
    break;
  }
  return A::None;
}

MenuAction CommandMenu::grid_point(const Session &s, float x, float y, int w,
                                   int h, Pointer event) {
  const IconLayout layout(w, h);
  const int hit = layout.arrow(x, y) ? 15 : layout.hit(x, y);
  highlight_icon = hit >= 0 && hit < 15;
  if (highlight_icon)
    icon = hit;
  if (event == Pointer::Press)
    pressed = hit;
  if (event == Pointer::Release) {
    const bool accept = pressed == hit;
    pressed = -1;
    if (accept && hit == 15) {
      collapsed = !original_menu;
      return A::Close;
    }
    if (accept && highlight_icon)
      return grid_action(s, Key::Accept);
  }
  return A::None;
}

bool CommandMenu::arrow(float x, float y, int w, int h) const {
  return collapsed && IconLayout(w, h).arrow(x, y);
}

void CommandMenu::draw_arrow(render::Frame &frame) const {
  if (!collapsed && !grid())
    return;
  const IconLayout layout(frame.width, frame.height);
  const auto x = layout.x + 424 * layout.scale,
             y = layout.y + 232 * layout.scale;
  frame.ui.box(x, y, 13 * layout.scale, 20 * layout.scale, render::rgb(0));
  if (!artwork || !artwork->arrow(frame, grid(), x, y, layout.scale))
    frame.ui.text(x, y, 14 * layout.scale, grid() ? "›" : "‹",
                  render::rgb(0xffffff), 13 * layout.scale,
                  render::Overlay::Align::Center);
}

void CommandMenu::draw_grid(render::Frame &frame, const Session &s,
                            const Interface &ui) const {
  const IconLayout layout(frame.width, frame.height);
  const float scale = layout.scale;
  auto &out = frame.ui;
  using render::rgb;
  out.box(layout.x, layout.y, 437 * scale, 252 * scale, rgb(0, .86f));
  for (int i = 0; i < 15; ++i) {
    const auto &item = shortcuts[static_cast<std::size_t>(i)];
    const bool focus = highlight_icon && icon == i;
    const bool blocked =
        item.command == A::None || !enabled(item.command, s, ui);
    const bool on = (item.command == A::Autodrive && ui.autodrive) ||
                    (item.command == A::Hud && ui.aids);
    const auto state = blocked                 ? MenuIcons::Disabled
                       : focus && pressed == i ? MenuIcons::Active
                       : focus                 ? MenuIcons::Hover
                       : on                    ? MenuIcons::Active
                                               : MenuIcons::Normal;
    const int image = i == 13   ? (ui.mouse.enabled() ? 15 : 14)
                      : i == 14 ? 13
                                : i;
    const auto x = layout.left(i), y = layout.top(i);
    if (artwork && artwork->picture(frame, state, image, x, y, scale))
      continue;
    // Content-only installations without the optional image lists.
    out.box(x, y, 68 * scale, 68 * scale,
            rgb(blocked ? 0x3e3e3e
                : focus ? 0x7d2100
                : on    ? 0xb54008
                        : 0x622e1b));
    out.text(x + 2 * scale, y + 26 * scale, 13 * scale, item.caption,
             rgb(blocked ? 0xc3c3c3 : 0xffffff), 64 * scale,
             render::Overlay::Align::Center);
  }
  draw_arrow(frame);
  if (highlight_icon && layout.y > 26 * scale) {
    const auto &item = shortcuts[static_cast<std::size_t>(icon)];
    const auto color = rgb(0xffffe1);
    out.box(layout.x, layout.y - 24 * scale, 437 * scale, 23 * scale, rgb(0));
    out.box(layout.x + scale, layout.y - 23 * scale, 435 * scale, 21 * scale,
            color);
    out.text(layout.x + 5 * scale, layout.y - 20 * scale, 12 * scale,
             item.description, rgb(0), 248 * scale);
    out.text(layout.x + 256 * scale, layout.y - 20 * scale, 12 * scale,
             "Tab or right click for all actions", rgb(0), 175 * scale,
             render::Overlay::Align::Right);
  }
}
} // namespace openbus::app
