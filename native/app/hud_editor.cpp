#include "hud.hpp"
#include "settings_panel.hpp"

namespace openbus::app {
namespace {
using dialog::Rect;
constexpr float width = 1140, height = 624;
constexpr std::size_t layer_count = 13;
constexpr Rect add{16, 58, 202, 35}, done{952, 581, 172, 34},
    field{238, 451, 591, 38}, clear{733, 411, 96, 31}, remove{119, 573, 99, 36},
    duplicate{16, 573, 97, 36}, visibility{851, 58, 273, 34},
    free_position{851, 243, 273, 32}, mirrors{674, 12, 155, 34},
    enabled{851, 12, 273, 34};
constexpr std::array palette{"White", "Blue", "Green", "Amber", "Red", "Lilac"};
constexpr std::array properties{"X position", "Y position", "Scale",
                                "Width",      "Height",     "Colour",
                                "Background"};
constexpr std::array tokens{"stop",  "request",     "outside", "inside",
                            "time",  "passengers",  "mph",     "kmh",
                            "delay", "route",       "line",    "fuel",
                            "brake", "throttle",    "clutch",  "rpm",
                            "map",   "destination", "vehicle"};
constexpr Rect top(int i) { return {238 + float(i) * 107, 12, 101, 34}; }
constexpr Rect row(std::size_t i) { return {16, 101 + float(i) * 34, 202, 32}; }
constexpr Rect cell(int i) {
  return {851 + float(i % 3) * 93, 127 + float(i / 3) * 38, 87, 34};
}
constexpr Rect prop(int i) { return {958, 282 + float(i) * 32, 166, 30}; }
constexpr Rect token(std::size_t i) {
  return {238 + float(i % 5) * 119, 497 + float(i / 5) * 29, 115, 25};
}
constexpr Rect tile(std::size_t i) {
  return {40 + float(i % 3) * 355, 81 + float(i / 3) * 55, 346, 47};
}

struct Preview {
  float scale;
  Rect area;
  Preview(int w, int h)
      : scale(std::min(591.f / float(w), 340.f / float(h))),
        area{238 + (591 - float(w) * scale) / 2,
             60 + (340 - float(h) * scale) / 2, float(w) * scale,
             float(h) * scale} {}
  Rect project(Rect r) const {
    return {area.x + r.x * scale, area.y + r.y * scale, r.w * scale,
            r.h * scale};
  }
};
std::string title(const HudItem &item) {
  for (const auto &t : hud_templates())
    if (item.kind == t.kind &&
        (item.kind != "label" || item.pattern == t.pattern))
      return t.name;
  return item.pattern.empty() ? "Label" : item.pattern;
}
void adjust(HudItem &item, int dx, int dy) {
  item.x = std::clamp(item.x + dx, -32768, 32768);
  item.y = std::clamp(item.y + dy, -32768, 32768);
}
void erase_character(std::string &s) {
  if (s.empty())
    return;
  auto i = s.size() - 1;
  while (i && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80)
    --i;
  s.resize(i);
}
} // namespace
void SettingsPanel::open_editor() {
  editing = true;
  catalogue = dragging = typing = false;
  first = current = 0;
}
void SettingsPanel::select_item(std::size_t index) {
  const auto count = draft.values.hud.size();
  current = count ? std::min(index, count - 1) : 0;
  first = std::min(first, current);
  if (current >= first + layer_count)
    first = current - layer_count + 1;
  typing = dragging = false;
}
void SettingsPanel::editor_text(std::string_view text) {
  if (!entering_text() || current >= draft.values.hud.size())
    return;
  auto &s = draft.values.hud[current].pattern;
  if (text == "\b")
    erase_character(s);
  else if (s.size() + text.size() <= 256 &&
           text.find_first_of("\r\n") == text.npos)
    s += text;
}
void SettingsPanel::editor_move(int dx, int dy) {
  if (current < draft.values.hud.size() && !catalogue)
    adjust(draft.values.hud[current], dx, dy);
}
void SettingsPanel::editor_motion(float x, float y, int w, int h) {
  if (!dragging || !editing || current >= draft.values.hud.size())
    return;
  const dialog::Layout form(w, h, width, height);
  const Preview p(w, h);
  auto &item = draft.values.hud[current];
  item.free = true;
  const auto r = hud_bounds(draft.values, item, w, h);
  item.x =
      int(std::clamp(((x - form.x) / form.scale - p.area.x) / p.scale - grab_x,
                     0.f, std::max(0.f, float(w) - r.w)));
  item.y =
      int(std::clamp(((y - form.y) / form.scale - p.area.y) / p.scale - grab_y,
                     0.f, std::max(0.f, float(h) - r.h)));
}

void SettingsPanel::editor_pointer(float x, float y, int w, int h, bool down) {
  if (!down) {
    dragging = false;
    return;
  }
  const dialog::Layout form(w, h, width, height);
  auto hit = [&](Rect b) { return form.inside(b, x, y); };
  auto &o = draft.values;
  auto &list = o.hud;
  typing = dragging = false;
  if (hit(form.close_box()) || hit(done)) {
    if (catalogue)
      catalogue = false;
    else
      editing = false;
    return;
  }
  if (catalogue) {
    for (std::size_t i = 0; i < hud_templates().size(); ++i)
      if (hit(tile(i))) {
        const auto &t = hud_templates()[i];
        auto found = std::ranges::find(list, t.kind, &HudItem::kind);
        if (hud_group(t.kind) && found != list.end()) {
          found->visible = true;
          select_item(std::size_t(found - list.begin()));
        } else if (list.size() < hud_limit) {
          HudItem item{t.kind};
          item.pattern = t.pattern;
          item.y = int(list.size() % 5) * 54 - 108;
          if (item.kind != "label")
            item.color = 2;
          list.push_back(item);
          select_item(list.size() - 1);
        }
        catalogue = false;
        return;
      }
    return;
  }
  if (hit(add) && list.size() < hud_limit) {
    catalogue = true;
    return;
  }
  if (hit(enabled)) {
    o.driving_aids = !o.driving_aids;
    return;
  }
  if (hit(mirrors)) {
    o.hud_avoid_mirrors = !o.hud_avoid_mirrors;
    return;
  }
  for (int i = 0; i < 4; ++i)
    if (hit(top(i))) {
      list = standard_hud();
      o.hud_padding_x = o.hud_padding_y = 32;
      if (i == 1)
        o.hud_padding_x = std::clamp((w - h * 16 / 9) / 2 + 32, 32, 4096);
      if (i == 2) {
        list = {{"label", 0}, {"label", 2}, {"label", 6}, {"minimap", 8}};
        list[0].pattern = "{line}   {stop}";
        list[0].width = 300;
        list[1].pattern = "{time}   {delay}";
        list[2].pattern = "{kmh} km/h   {rpm} rpm";
      }
      if (i == 3)
        list.clear();
      select_item(0);
      return;
    }
  for (int i = 0; i < 2; ++i) {
    auto &v = i == 0 ? o.hud_padding_x : o.hud_padding_y;
    const Rect r{958, 511 + float(i) * 33, 166, 33};
    if (hit(r)) {
      v = std::clamp(v + (x < form.left(r.x + r.w / 2) ? -8 : 8), 0,
                     i ? 2160 : 4096);
      return;
    }
  }
  for (std::size_t i = first; i < list.size() && i < first + layer_count; ++i)
    if (hit(row(i - first))) {
      select_item(i);
      return;
    }
  const Preview p(w, h);
  if (hit(p.area)) {
    for (auto i = list.size(); i > 0; --i) {
      const auto r = hud_bounds(o, list[i - 1], w, h);
      if (!list[i - 1].visible || !hit(p.project(r)))
        continue;
      select_item(i - 1);
      grab_x = ((x - form.x) / form.scale - p.area.x) / p.scale - r.x;
      grab_y = ((y - form.y) / form.scale - p.area.y) / p.scale - r.y;
      dragging = true;
      break;
    }
    return;
  }
  if (current >= list.size())
    return;
  auto &item = list[current];
  if (hit(remove)) {
    list.erase(list.begin() + std::ptrdiff_t(current));
    select_item(current);
    return;
  }
  const bool custom = !hud_group(item.kind);
  if (hit(duplicate) && custom && list.size() < hud_limit) {
    auto copy = item;
    adjust(copy, 0, 44);
    list.push_back(copy);
    select_item(list.size() - 1);
    return;
  }
  if (hit(visibility))
    item.visible = !item.visible;
  if (hit(free_position)) {
    const auto r = hud_bounds(o, item, w, h);
    item.free = true;
    item.x = int(r.x);
    item.y = int(r.y);
  }
  for (int i = 0; i < 9; ++i)
    if (hit(cell(i))) {
      item.anchor = i;
      item.x = item.y = 0;
      item.free = false;
      return;
    }
  for (int i = 0; i < (custom ? 7 : 5); ++i)
    if (hit(prop(i))) {
      const int d = x < form.left(prop(i).x + 83) ? -1 : 1;
      if (i == 0)
        adjust(item, 8 * d, 0);
      if (i == 1)
        adjust(item, 0, 8 * d);
      if (i == 2)
        item.scale = std::clamp(item.scale + 5 * d, 40, 250);
      if (i == 3)
        item.width = std::clamp(item.width + 8 * d, item.min_width(), 720);
      if (i == 4)
        item.height = std::clamp(item.height + 4 * d, item.min_height(), 720);
      if (i == 5)
        item.color = (item.color + 6 + d) % 6;
      if (i == 6)
        item.background = std::clamp(item.background + 5 * d, 0, 100);
    }
  if (!custom)
    return;
  if (hit(clear))
    item.pattern.clear();
  typing = hit(field) || hit(clear);
  for (std::size_t i = 0; i < tokens.size(); ++i)
    if (hit(token(i))) {
      typing = true;
      editor_text("{" + std::string(tokens[i]) + "}");
      return;
    }
}

void SettingsPanel::draw_editor(render::Frame &f, const MenuContext &s) const {
  const auto &o = draft.values;
  const auto &list = o.hud;
  dialog::Form ui(f, width, height);
  ui.window(catalogue ? "Add an overlay element" : "Driving overlay");
  if (catalogue) {
    ui.label(
        40, 26,
        "Choose a ready-made instrument or start with a custom text template.",
        960, theme::muted, 17);
    for (std::size_t i = 0; i < hud_templates().size(); ++i) {
      const auto &t = hud_templates()[i];
      ui.button(tile(i), t.name, i == 22);
    }
    ui.button(done, "Back");
    return;
  }
  ui.label(16, 20, "ELEMENTS    " + std::to_string(list.size()) + " / 48", 210,
           theme::muted, 15);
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
    if (!hud_group(it.kind) && it.kind != "label")
      ui.fill({r.x + 2, r.y + r.h - 3, (r.w - 4) * .6f, 2}, hud_color(it));
    if (r.w > 12 && r.h > 8)
      ui.center(
          r, hud_group(it.kind) ? title(it) : hud_text(it.pattern, s.preview),
          hud_group(it.kind) ? theme::text : hud_color(it),
          std::min(14.f, r.h * .62f));
  }
  if (!selected)
    ui.center(a, "Add an element to start", theme::muted);
  auto spinner = [&](Rect r, std::string name, std::string val) {
    ui.label(851, r.y + 8, name, 105, theme::muted, 14);
    ui.fill(r, theme::well);
    ui.button({r.x, r.y, 32, r.h}, "-");
    ui.button({r.x + r.w - 32, r.y, 32, r.h}, "+");
    ui.center({r.x + 32, r.y, r.w - 64, r.h}, val, theme::text, 14);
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
      ui.label(238, 418, "TEMPLATE", 84, theme::accent, 14);
      ui.label(324, 417,
               s.preview ? hud_text(item.pattern, s.preview)
                         : "Type or insert a live field",
               400, hud_color(item), 15);
      ui.button(clear, "Clear");
      ui.field(field, item.pattern + (typing ? "|" : ""), typing);
      for (std::size_t i = 0; i < tokens.size(); ++i)
        ui.button(token(i), tokens[i], false, true, 13);
    }
  }
  if (!custom) {
    ui.label(238, 422,
             "Drag elements in the preview or choose one of nine anchors.",
             588);
    ui.label(238, 455,
             "Use the arrow keys to move by 1 px. Hold Shift for 10 px.", 588,
             theme::muted);
    ui.label(238, 488,
             "Width and height set the frame. Scale resizes everything inside.",
             588, theme::muted);
    ui.label(
        238, 521,
        "Edge padding is measured in screen pixels. Free positions ignore it.",
        588, theme::muted);
    ui.label(238, 567,
             "Done returns to Settings. Apply to save, or Cancel to discard.",
             588, theme::accent);
  }
  for (int i = 0; i < 2; ++i)
    spinner({958, 511 + float(i) * 33, 166, 31}, i ? "Padding Y" : "Padding X",
            std::to_string(i ? o.hud_padding_y : o.hud_padding_x) + " px");
  ui.button(done, "Done", true);
}
} // namespace openbus::app
