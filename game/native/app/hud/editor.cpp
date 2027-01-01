#include "editor.hpp"
#include "editor_layout.hpp"

#include <charconv>
#include <cmath>

namespace openbus::app {
using namespace hud_controls;
namespace {
void adjust(HudItem &item, int dx, int dy) {
  item.x = std::clamp(item.x + dx, -32768, 32768);
  item.y = std::clamp(item.y + dy, -32768, 32768);
}

// Carets always refer to byte boundaries in the UTF-8 profile.
std::size_t adjacent(std::string_view s, std::size_t i, bool forward) {
  while (forward ? i < s.size() : i > 0) {
    i = forward ? i + 1 : i - 1;
    if (i == s.size() || (static_cast<unsigned char>(s[i]) & 0xc0) != 0x80)
      break;
  }
  return i;
}

struct Alignment {
  float origin, size, room, threshold;
  std::optional<float> guide{};
  float offset{};

  void consider(float target, float relative) {
    const float candidate = target - relative * size;
    const float distance = std::abs(candidate - origin);
    if (candidate >= 0 && candidate <= room && distance < threshold) {
      threshold = distance;
      guide = target;
      offset = candidate - origin;
    }
  }
  void match(float start, float extent) {
    consider(start, 0);
    consider(start + extent, 1);
    consider(start + extent * .5f, .5f);
    consider(start, 1);
    consider(start + extent, 0);
  }
  int result() const {
    return int(std::lround(std::clamp(origin + offset, 0.f, room)));
  }
};
} // namespace

void HudEditor::open(bool preview_mode) {
  *this = {};
  visible = true;
  full_size = preview_mode;
}
void HudEditor::close() { *this = {}; }

int &HudEditor::Number::value(Options &o, std::size_t index) const {
  return item ? o.hud.at(index).*item : o.*layout;
}

std::optional<int> HudEditor::Number::parsed() const {
  int v{};
  const auto *end = input.data() + input.size();
  const auto [ptr, error] = std::from_chars(input.data(), end, v);
  if (error != std::errc{} || ptr != end || v < minimum || v > maximum)
    return {};
  return v;
}

void HudEditor::finish_number(Options &o, bool accept) {
  if (accept) {
    if (auto value = number->parsed()) {
      auto before = snapshot(o);
      number->value(o, current) = *value;
      remember(o, std::move(before));
    }
  }
  number.reset();
  typing = typed = select_all = false;
}

HudEditor::Snapshot HudEditor::snapshot(const Options &o) const {
  return {o.hud,          o.hud_padding_x,     o.hud_padding_y,
          o.driving_aids, o.hud_avoid_mirrors, current};
}

void HudEditor::remember(const Options &o, Snapshot before) {
  if (before.items == o.hud && before.padding_x == o.hud_padding_x &&
      before.padding_y == o.hud_padding_y && before.enabled == o.driving_aids &&
      before.avoid == o.hud_avoid_mirrors)
    return;
  if (past.size() >= 64)
    past.pop_front();
  past.push_back(std::move(before));
  future.clear();
}

void HudEditor::finish_drag(const Options &o) {
  // One history entry for the gesture, even if the mouse leaves the canvas.
  if (drag)
    remember(o, std::move(drag->before));
  drag.reset();
  guide_x.reset();
  guide_y.reset();
}

void HudEditor::restore(Options &o, bool forward) {
  auto &from = forward ? future : past;
  if (from.empty())
    return;
  (forward ? past : future).push_back(snapshot(o));
  auto &state = from.back();
  o.hud = std::move(state.items);
  o.hud_padding_x = state.padding_x;
  o.hud_padding_y = state.padding_y;
  o.driving_aids = state.enabled;
  o.hud_avoid_mirrors = state.avoid;
  select(o, state.selection);
  from.pop_back();
}

void HudEditor::select(const Options &o, std::size_t index) {
  current = o.hud.empty() ? 0 : std::min(index, o.hud.size() - 1);
  first = current / layer_count * layer_count;
  typing = typed = select_all = style = false;
  notice = {};
}

void HudEditor::command(Options &o, Command key) {
  if (!visible)
    return;
  finish_drag(o);
  notice = {};
  using enum Command;
  if (number) {
    if (key == Back || key == Undo || key == Redo || key == Confirm) {
      if (key == Confirm && !number->parsed())
        return; // Keep the range hint visible for correction or Escape.
      finish_number(o, key == Confirm);
      return;
    }
    if (key == Previous || key == Next || key == Preview)
      return;
  }
  if (key == Back || key == Confirm) {
    if (full_size)
      full_size = false;
    else if (catalogue)
      catalogue = false;
    else if (typing)
      typing = typed = select_all = false;
    else if (style)
      style = false;
    else
      close();
    return;
  }
  if (catalogue)
    return;
  if (key == Preview) {
    full_size = !full_size;
    typing = typed = select_all = false;
    return;
  }
  if (full_size)
    return;
  if (key == Undo || key == Redo) {
    restore(o, key == Redo);
    return;
  }
  if (!number && current >= o.hud.size())
    return;
  if (key == Previous || key == Next) {
    select(o, key == Next ? current + 1 : current ? current - 1 : 0);
    return;
  }
  if (typing) {
    const auto &s = number ? number->input : o.hud[current].pattern;
    if (key == Delete) {
      text(o, "\x7f");
      return;
    }
    if (key == Left || key == Right)
      caret = select_all ? (key == Left ? 0 : s.size())
                         : adjacent(s, caret, key == Right);
    else if (key == Home)
      caret = 0;
    else if (key == End || key == SelectAll)
      caret = s.size();
    select_all = key == SelectAll;
    typed = false;
    return;
  }
  auto &item = o.hud[current];
  if (key == Remove || key == Duplicate) {
    auto before = snapshot(o);
    if (key == Remove) {
      o.hud.erase(o.hud.begin() + std::ptrdiff_t(current));
      select(o, current);
    } else if (!hud_group(item.kind) && o.hud.size() < hud_limit) {
      auto copy = item;
      adjust(copy, 0, 44);
      o.hud.push_back(std::move(copy));
      select(o, o.hud.size() - 1);
    }
    remember(o, std::move(before));
  }
}

void HudEditor::edit(std::string &s, std::string_view input) {
  notice = {};
  if (input.empty())
    return;
  const bool back = input == "\b", del = input == "\x7f";
  if (!back && !del) {
    if (number && (input.find_first_not_of("-0123456789") != input.npos ||
                   input.size() + (select_all ? 0 : s.size()) > 7))
      notice = "Enter a whole number";
    else if (input.size() > 256 - (select_all ? 0 : s.size()))
      notice = "Text limit reached (256 bytes)";
    else if (input.find_first_of("\r\n") != input.npos || input.contains('\0'))
      notice = "Use a single line of text";
    else {
      try {
        (void)from_utf8(input);
      } catch (const std::invalid_argument &) {
        notice = "Invalid UTF-8 text";
      }
    }
    if (!notice.empty())
      return;
  }
  if (select_all) {
    caret = 0;
    s.clear();
    select_all = false;
  }
  if (back || del) {
    const auto at = adjacent(s, caret, del);
    s.erase(std::min(at, caret), back ? caret - at : at - caret);
    caret = std::min(at, caret);
  } else {
    s.insert(caret, input);
    caret += input.size();
  }
}

void HudEditor::text(Options &o, std::string_view input) {
  if (!entering_text())
    return;
  if (number) {
    edit(number->input, input);
    return;
  }
  if (current >= o.hud.size())
    return;
  auto &item = o.hud[current];
  if (typed) {
    edit(item.pattern, input);
    return;
  }
  auto before = snapshot(o);
  edit(item.pattern, input);
  typed = before.items[current].pattern != item.pattern;
  remember(o, std::move(before));
}

void HudEditor::move(Options &o, int dx, int dy) {
  if (!visible || full_size || typing || catalogue || current >= o.hud.size())
    return;
  finish_drag(o);
  auto before = snapshot(o);
  adjust(o.hud[current], dx, dy);
  remember(o, std::move(before));
}

void HudEditor::motion(Options &o, float x, float y, int w, int h) {
  if (!drag || !visible || current >= o.hud.size() || w <= 0 || h <= 0)
    return;
  const dialog::Layout form(w, h, width, height);
  const Preview p(w, h);
  const float factor = form.scale * p.scale;
  const float dx = (x - drag->x) / factor, dy = (y - drag->y) / factor;
  auto &item = o.hud[current];
  const auto &initial = drag->before.items[current];
  if (dx == 0 && dy == 0) {
    item = initial;
    guide_x.reset();
    guide_y.reset();
    return;
  }
  auto changed = initial;
  const auto r = drag->initial;
  if (drag->resize) {
    const auto resize_axis = [&](float delta, int anchor, int initial,
                                 float size, int minimum) {
      // Resize away from an anchor. A centred element grows on both sides.
      const int direction = item.free || !anchor ? 1 : anchor == 1 ? 2 : -1;
      const float scale = size / float(initial);
      const float wanted = float(initial) + delta * float(direction) / scale;
      return int(std::round(std::clamp(wanted, float(minimum), 720.f)));
    };
    changed.width =
        resize_axis(dx, item.anchor % 3, drag->width, r.w, item.min_width());
    changed.height =
        resize_axis(dy, item.anchor / 3, drag->height, r.h, item.min_height());
  } else {
    Alignment horizontal{r.x + dx, r.w, std::max(0.f, float(w) - r.w),
                         5 / p.scale};
    Alignment vertical{r.y + dy, r.h, std::max(0.f, float(h) - r.h),
                       5 / p.scale};
    if (snap) {
      horizontal.match(float(o.hud_padding_x), float(w - 2 * o.hud_padding_x));
      vertical.match(float(o.hud_padding_y), float(h - 2 * o.hud_padding_y));
      for (const auto &other : o.hud) {
        if (!other.visible || &other == &item)
          continue;
        const auto b = hud_bounds(o, other, w, h);
        horizontal.match(b.x, b.w);
        vertical.match(b.y, b.h);
      }
    }
    guide_x = horizontal.guide;
    guide_y = vertical.guide;
    changed.free = true;
    changed.x = horizontal.result();
    changed.y = vertical.result();
  }
  item = std::move(changed);
}

void HudEditor::pointer(Options &o, float x, float y, int w, int h, bool down) {
  finish_drag(o);
  if (!down || !visible || w <= 0 || h <= 0)
    return;
  notice = {};
  if (full_size) {
    full_size = false;
    return;
  }
  const dialog::Layout form(w, h, width, height);
  if (number) {
    if (form.inside(value_box(number->bounds), x, y)) {
      select_all = true;
      return;
    }
    finish_number(o, true);
  }
  if (!catalogue) {
    for (auto [rect, action] :
         {std::pair{undo, Command::Undo}, std::pair{redo, Command::Redo},
          std::pair{duplicate, Command::Duplicate},
          std::pair{remove, Command::Remove}}) {
      if (form.inside(rect, x, y)) {
        typing = typed = select_all = false;
        command(o, action);
        return;
      }
    }
  }
  auto before = snapshot(o);
  click(o, form, x, y, w, h);
  if (visible)
    remember(o, std::move(before));
}

void HudEditor::click(Options &o, const dialog::Layout &form, float x, float y,
                      int w, int h) {
  auto hit = [&](Rect b) { return form.inside(b, x, y); };
  auto &list = o.hud;
  const bool was_typing = typing, replace = select_all;
  typing = typed = select_all = false;
  if (hit(form.close_box()) || hit(done)) {
    if (catalogue)
      catalogue = false;
    else
      close();
    return;
  }
  if (catalogue) {
    for (std::size_t i = 0; i < hud_templates().size(); ++i)
      if (hit(tile(i))) {
        const auto &t = hud_templates()[i];
        auto found = std::ranges::find(list, t.kind, &HudItem::kind);
        if (hud_group(t.kind) && found != list.end()) {
          found->visible = true;
          select(o, std::size_t(found - list.begin()));
        } else if (list.size() < hud_limit) {
          HudItem item{t.kind};
          item.pattern = t.pattern;
          item.y = int(list.size() % 5) * 54 - 108;
          if (item.kind != "label")
            item.color = 2;
          list.push_back(item);
          select(o, list.size() - 1);
        }
        catalogue = false;
        return;
      }
    return;
  }
  if (hit(preview)) {
    full_size = true;
    return;
  }
  if (hit(snapping)) {
    snap = !snap;
    return;
  }
  if (hit(prev) && first) {
    select(o, first - 1);
    return;
  }
  if (hit(next) && first + layer_count < list.size()) {
    select(o, first + layer_count);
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
      select(o, 0);
      return;
    }
  const auto spin = [&](Number n, int step) {
    if (!hit(n.bounds))
      return false;
    auto &v = n.value(o, current);
    const auto field_rect = value_box(n.bounds);
    if (hit(field_rect)) {
      n.input = std::to_string(v);
      caret = n.input.size();
      number = std::move(n);
      typing = select_all = true;
    } else
      v = std::clamp(v + (x < form.left(field_rect.x) ? -step : step),
                     n.minimum, n.maximum);
    return true;
  };
  if (spin({padding(0), 0, 4096, nullptr, &Options::hud_padding_x}, 8) ||
      spin({padding(1), 0, 2160, nullptr, &Options::hud_padding_y}, 8))
    return;
  for (std::size_t i = first; i < list.size() && i < first + layer_count; ++i)
    if (hit(row(i - first))) {
      select(o, i);
      return;
    }
  const Preview p(w, h);
  if (current < list.size() && list[current].visible) {
    const auto &it = list[current];
    const auto r = hud_bounds(o, it, w, h);
    if (hit(grip(p.project(r), it))) {
      drag = Drag{true, x, y, r, it.width, it.height, snapshot(o)};
      return;
    }
  }
  if (hit(p.area)) {
    for (auto i = list.size(); i > 0; --i) {
      const auto r = hud_bounds(o, list[i - 1], w, h);
      if (!list[i - 1].visible || !hit(p.project(r)))
        continue;
      select(o, i - 1);
      drag = Drag{false, x, y, r, 0, 0, snapshot(o)};
      break;
    }
    return;
  }
  if (current >= list.size())
    return;
  auto &item = list[current];
  if (hit(reset)) {
    item.width = item.default_width();
    item.height = item.default_height();
    item.scale = 100;
    return;
  }
  const bool custom = !hud_group(item.kind);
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
  if (spin({prop(0), -32768, 32768, &HudItem::x}, 8) ||
      spin({prop(1), -32768, 32768, &HudItem::y}, 8) ||
      spin({prop(2), 40, 250, &HudItem::scale}, 5) ||
      spin({prop(3), item.min_width(), 720, &HudItem::width}, 8) ||
      spin({prop(4), item.min_height(), 720, &HudItem::height}, 4))
    return;
  if (!custom)
    return;
  if (hit(prop(5))) {
    const int d = x < form.left(prop(5).x + 83) ? -1 : 1;
    item.color = (item.color + 6 + d) % 6;
    return;
  }
  if (spin({prop(6), 0, 100, &HudItem::background}, 5))
    return;
  if (hit(styling)) {
    style = !style;
    return;
  }
  if (style) {
    if (spin({font_size, 10, 32, &HudItem::text_size}, 1))
      return;
    for (int i = 0; i < 3; ++i)
      if (hit(align_button(i)))
        item.alignment = i;
    for (int i = 0; i < 6; ++i)
      if (hit(swatch(i)))
        item.color = i;
    return;
  }
  if (hit(clear))
    item.pattern.clear();
  if (hit(field) || hit(clear)) {
    typing = true;
    caret = item.pattern.size();
    return;
  }
  for (std::size_t i = 0; i < tokens.size(); ++i)
    if (hit(token(i))) {
      typing = true;
      if (!was_typing)
        caret = item.pattern.size();
      select_all = replace;
      edit(item.pattern, "{" + std::string(tokens[i]) + "}");
      return;
    }
}
} // namespace openbus::app
