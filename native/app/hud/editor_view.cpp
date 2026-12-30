#include "app/canvas.hpp"
#include "editor.hpp"
#include "editor_layout.hpp"

namespace openbus::app {
using namespace hud_controls;
namespace {
std::string title(const HudItem &item) {
  for (const auto &t : hud_templates())
    if (item.kind == t.kind &&
        (item.kind != "label" || item.pattern == t.pattern))
      return t.name;
  return item.pattern.empty() ? "Label" : item.pattern;
}
std::string with_caret(std::string text, std::size_t caret) {
  // Keep the insertion point in view without cutting a UTF-8 sequence.
  text.insert(caret, "|");
  if (caret <= 42)
    return text;
  auto start = caret - 36;
  while ((static_cast<unsigned char>(text[start]) & 0xc0) == 0x80)
    ++start;
  return "..." + text.substr(start);
}

std::string field_warning(std::string_view pattern) {
  while (true) {
    const auto start = pattern.find('{');
    if (start == pattern.npos)
      return {};
    pattern.remove_prefix(start + 1);
    const auto end = pattern.find('}');
    if (end == pattern.npos)
      return "Missing } after field";
    const auto key = pattern.substr(0, end);
    if (std::ranges::find(tokens, key) == tokens.end())
      return "Unknown field {" + std::string(key) + "}";
    pattern.remove_prefix(end + 1);
  }
}

// Leave room for a custom top-centre instrument. Inspect actual on-screen
// boxes as grouped panels may have moved to avoid the mirrors.
float preview_top(const render::Frame &f, const Canvas &c) {
  const float left = (c.w - 374) / 2 * c.scale;
  for (const float y : {12.f, c.h - 48, 64.f, c.h - 100, c.h / 2 - 18}) {
    if (std::ranges::none_of(f.ui.items, [&](const auto &item) {
          using enum render::Overlay::Kind;
          return (item.kind == Box || item.kind == Text ||
                  item.kind == Picture) &&
                 item.x < left + 374 * c.scale && item.x + item.w > left &&
                 item.y < (y + 36) * c.scale && item.y + item.h > y * c.scale;
        }))
      return y;
  }
  return 12;
}
} // namespace
void HudEditor::draw(render::Frame &f, const Options &o,
                     const MenuContext &s) const {
  const auto &list = o.hud;
  if (full_size) {
    // The in-journey host has already painted the real instruments. Before
    // choosing a bus, show the same physical bounds with descriptive names.
    if (!s.preview)
      for (const auto &item : list) {
        if (!item.visible)
          continue;
        const auto r = hud_bounds(o, item, f.width, f.height);
        auto background = theme::hud;
        if (!hud_group(item.kind))
          background[3] = float(item.background) / 100;
        f.ui.box(r.x, r.y, r.w, r.h, background);
        const auto size = std::min(r.h * .6f, float(item.text_size) * r.w /
                                                  float(item.width));
        using Align = render::Overlay::Align;
        const auto align = hud_group(item.kind) || item.alignment == 1
                               ? Align::Center
                           : item.alignment == 2 ? Align::Right
                                                 : Align::Left;
        const float pad = 10 * r.w / float(item.width);
        f.ui.text(r.x + pad, r.y + (r.h - 1.14f * size) / 2, size, title(item),
                  hud_color(item), r.w - 2 * pad, align);
      }
    Canvas canvas(f);
    const auto y = preview_top(f, canvas);
    canvas.box((canvas.w - 374) / 2, y, 374, 36, theme::surface, 6);
    canvas.text((canvas.w - 364) / 2, y + 9, 15,
                s.preview ? "Preview    /    Click or press Esc to edit"
                          : "Layout only    /    Click or press Esc to edit",
                theme::accent, 364, render::Overlay::Align::Center);
    return;
  }
  dialog::Form ui(f, width, height);
  ui.window(catalogue ? "Add an overlay element" : "Driving overlay");
  if (catalogue) {
    ui.label(
        40, 26,
        "Choose a ready-made instrument or start with a custom text template.",
        960, theme::muted, 17);
    for (std::size_t i = 0; i < hud_templates().size(); ++i) {
      const auto &t = hud_templates()[i];
      ui.button(tile(i), t.name, std::string_view(t.name) == "Custom text");
    }
    ui.button(done, "Back");
    return;
  }
  ui.button(preview, "Full preview    Space", false, true, 14);
  ui.button(add, "+   Add element", true, list.size() < hud_limit);
  for (std::size_t i = first; i < list.size() && i < first + layer_count; ++i) {
    const auto r = row(i - first);
    ui.fill(r, i == current ? theme::active : theme::row);
    ui.fill({r.x, r.y, 4, r.h}, i == current ? theme::accent : theme::control);
    ui.label(r.x + 10, r.y + 7,
             (list[i].visible ? "" : "Off   ") + title(list[i]), r.w - 16,
             !list[i].visible ? theme::disabled
             : i == current   ? theme::accent
                              : theme::text,
             14);
  }
  const bool selected = current < list.size(),
             custom = selected && !hud_group(list[current].kind);
  ui.button(prev, "<", false, first > 0);
  ui.button(next, ">", false, first + layer_count < list.size());
  ui.center({60, 446, 114, 30},
            list.empty() ? "0 / 48"
                         : std::to_string(first + 1) + " - " +
                               std::to_string(
                                   std::min(first + layer_count, list.size())) +
                               " / " + std::to_string(list.size()),
            theme::muted, 14);
  ui.button(undo, "Undo", false, !past.empty(), 14);
  ui.button(redo, "Redo", false, !future.empty(), 14);
  ui.button(snapping, snap ? "Snap on" : "Snap off", snap, true, 14);
  ui.button(reset, "Reset size", false, selected, 14);
  ui.button(duplicate, "Duplicate", false, custom && list.size() < hud_limit,
            13);
  ui.button(remove, "Remove", false, selected, 13);
  constexpr std::array layouts{"Standard", "Ultrawide", "Compact", "Empty"};
  for (int i = 0; i < 4; ++i)
    ui.button(top(i), layouts[std::size_t(i)], false, true, 14);
  ui.button(mirrors,
            o.hud_avoid_mirrors ? "Avoid mirrors   On" : "Avoid mirrors   Off",
            o.hud_avoid_mirrors, true, 14);
  ui.button(enabled,
            o.driving_aids ? "Driving overlay    On" : "Driving overlay    Off",
            o.driving_aids);
  const Preview p(f.width, f.height);
  ui.fill({238, 60, 591, 340}, theme::canvas);
  ui.frame(p.area, theme::line, render::rgb(0x243441));
  const auto &a = p.area;
  ui.fill({a.x + a.w / 2, a.y, 1, a.h}, theme::line);
  ui.fill({a.x, a.y + a.h / 2, a.w, 1}, theme::line);
  for (std::size_t i = 0; i < list.size(); ++i) {
    const auto &it = list[i];
    if (!it.visible)
      continue;
    const auto r = p.project(hud_bounds(o, it, f.width, f.height));
    auto fill = i == current ? theme::active : theme::well;
    if (!hud_group(it.kind))
      fill[3] = float(it.background) / 100;
    ui.fill(r, fill);
    const auto edge = i == current ? theme::accent : theme::line;
    ui.fill({r.x, r.y, r.w, 1}, edge);
    ui.fill({r.x, r.y + r.h - 1, r.w, 1}, edge);
    ui.fill({r.x, r.y, 1, r.h}, edge);
    ui.fill({r.x + r.w - 1, r.y, 1, r.h}, edge);
    if (!hud_group(it.kind) && it.kind != "label" && r.w > 4 && r.h > 3) {
      const auto level = hud_bar_fraction(it.kind, s.preview);
      if (level > 0)
        ui.fill({r.x + 2, r.y + r.h - 3, (r.w - 4) * level, 2}, hud_color(it));
    }
    if (r.w > 12 && r.h > 8) {
      if (hud_group(it.kind))
        ui.center(r, title(it), theme::text, std::min(14.f, r.h * .62f));
      else {
        const float size = std::min(
            {18.f, r.h * .73f,
             std::max(9.f, float(it.text_size) * r.w / float(it.width))});
        using Align = render::Overlay::Align;
        ui.label(r.x + 4, r.y + (r.h - 1.14f * size) / 2,
                 hud_text(it.pattern, s.preview), r.w - 8, hud_color(it), size,
                 it.alignment == 1   ? Align::Center
                 : it.alignment == 2 ? Align::Right
                                     : Align::Left);
      }
    }
  }
  if (drag && guide_x)
    ui.fill({a.x + *guide_x * p.scale, a.y, 1.5f, a.h}, theme::warning);
  if (drag && guide_y)
    ui.fill({a.x, a.y + *guide_y * p.scale, a.w, 1.5f}, theme::warning);
  if (selected && list[current].visible) {
    const auto r = p.project(hud_bounds(o, list[current], f.width, f.height));
    ui.frame(grip(r, list[current]), theme::ink, theme::accent);
  }
  if (!selected)
    ui.center(a, "Add an element to start", theme::muted);
  if (number) {
    const auto &n = *number;
    const auto hint = notice.empty() ? "Range  " + std::to_string(n.minimum) +
                                           " to " + std::to_string(n.maximum)
                                     : std::string(notice);
    ui.fill({238, 366, 591, 34}, theme::surface);
    ui.label(250, 374, hint, 245,
             n.parsed() && notice.empty() ? theme::accent : theme::warning, 15);
    ui.label(506, 374, "Enter to set     Esc to cancel", 310, theme::text, 15);
  }
  auto spinner = [&](Rect r, std::string name, std::string val) {
    ui.label(r.x == font_size.x ? 238 : r.x - 107, r.y + 8, name, 105,
             theme::muted, 14);
    ui.fill(r, theme::well);
    ui.button({r.x, r.y, 32, r.h}, "-");
    ui.button({r.x + r.w - 32, r.y, 32, r.h}, "+");
    const auto b = value_box(r);
    if (number && number->bounds.x == r.x && number->bounds.y == r.y) {
      const auto color = number->parsed() ? theme::accent : theme::warning;
      ui.frame(b, color, select_all ? theme::active : theme::canvas);
      ui.center(b,
                select_all ? number->input : with_caret(number->input, caret),
                color, 14);
    } else
      ui.center(b, val, theme::text, 14);
  };
  if (selected) {
    const auto &item = list[current];
    ui.button(visibility, item.visible ? "Visible" : "Hidden");
    ui.label(851, 103, "ANCHOR", 200, theme::muted, 13);
    constexpr std::array anchors{"Top left", "Top",    "Top right",
                                 "Left",     "Centre", "Right",
                                 "Bottom L", "Bottom", "Bottom R"};
    for (int i = 0; i < 9; ++i)
      ui.button(cell(i), anchors[std::size_t(i)],
                !item.free && item.anchor == i, true, 13);
    ui.button(free_position, "Free position", item.free);
    const std::array values{std::to_string(item.x),
                            std::to_string(item.y),
                            std::to_string(item.scale) + "%",
                            std::to_string(item.width),
                            std::to_string(item.height),
                            std::string(palette[std::size_t(item.color)]),
                            std::to_string(item.background) + "%"};
    for (int i = 0; i < (custom ? 7 : 5); ++i)
      spinner(prop(i), properties[std::size_t(i)], values[std::size_t(i)]);
    if (custom) {
      ui.label(238, 418, style ? "STYLE" : "TEMPLATE", 84, theme::accent, 14);
      const auto warning = notice.empty() || number
                               ? field_warning(item.pattern)
                               : std::string(notice);
      ui.label(324, 417,
               !warning.empty() ? warning
               : s.preview && !item.pattern.empty()
                   ? hud_text(item.pattern, s.preview)
                   : "Type or insert a live field",
               292, warning.empty() ? hud_color(item) : theme::warning, 15);
      ui.button(styling, style ? "Edit text" : "Text style", style, true, 14);
      if (style) {
        spinner(font_size, "Text size", std::to_string(item.text_size));
        ui.label(238, 516, "Alignment", 160, theme::muted, 15);
        ui.label(238, 564, "Text colour", 160, theme::muted, 15);
        constexpr std::array choices{"Left", "Centre", "Right"};
        for (int i = 0; i < 3; ++i)
          ui.button(align_button(i), choices[std::size_t(i)],
                    item.alignment == i);
        for (int i = 0; i < 6; ++i) {
          auto sample = item;
          sample.color = i;
          ui.fill(swatch(i), i == item.color ? theme::text : theme::well);
          ui.fill(swatch(i).inset(3), theme::ink);
          ui.fill(swatch(i).inset(5), hud_color(sample));
        }
      } else {
        ui.button(clear, "Clear");
        const bool editing = typing && !number;
        ui.field(field,
                 editing && !select_all ? with_caret(item.pattern, caret)
                                        : item.pattern,
                 editing);
        if (editing && select_all)
          ui.fill(field.inset(3), render::rgb(0x82c6fd, .3f));
        for (std::size_t i = 0; i < tokens.size(); ++i)
          ui.button(token(i), tokens[i], false, true, 13);
      }
    }
  }
  if (!custom) {
    ui.label(238, 422, "Drag to move. Drag the blue corner to resize.", 588);
    ui.label(238, 455,
             "Use the arrow keys to move by 1 px. Hold Shift for 10 px.", 588,
             theme::muted);
    ui.label(238, 488,
             "Turn on Snap to align edges and centres with other elements.",
             588, theme::muted);
    ui.label(238, 521, "Click a number to type a value. Ctrl + Z to undo.", 588,
             theme::muted);
    ui.label(238, 567,
             "Done returns to Settings. Apply to save, or Cancel to discard.",
             588, theme::accent);
  }
  for (int i = 0; i < 2; ++i)
    spinner(padding(i), i ? "Padding Y" : "Padding X",
            std::to_string(i ? o.hud_padding_y : o.hud_padding_x) + " px");
  ui.button(done, "Done", true);
}
} // namespace openbus::app
