#include "inspector_panel.hpp"
#include "canvas.hpp"
#include "presentation.hpp"

#include <algorithm>

namespace openbus::app {
namespace {
constexpr float width = 1084, height = 624, top = 124, stride = 29;
constexpr std::size_t rows = 9, fields = 4;
constexpr float tab_height =
    std::min(32.f, 454.f / static_cast<float>(tables.size()));
std::string display(std::string_view s) {
  if (s.empty())
    return "—";
  std::string result(s);
  for (auto &c : result)
    if (static_cast<unsigned char>(c) < 32)
      c = ' ';
  return result;
}
} // namespace

void InspectorPanel::show(TableId initial) {
  active = true;
  select(static_cast<std::size_t>(initial));
}
void InspectorPanel::close() {
  active = false;
  data = {};
  mixer.reset();
}
std::size_t InspectorPanel::row() const {
  return data.rows.empty() ? 0 : std::min(cursor, data.rows.size() - 1);
}
std::size_t InspectorPanel::first() const { return row() / rows * rows; }
void InspectorPanel::select(std::size_t index) {
  tab = index;
  cursor = field = 0;
  data = {};
  stale = true;
}
void InspectorPanel::action(Session &sim, Key k) {
  if (!active)
    return;
  const auto n =
      table() == TableId::Layers ? render::layers.size() : data.rows.size();
  switch (k) {
  case Key::Close:
    close();
    return;
  case Key::PrevTab:
    select((tab + tables.size() - 1) % tables.size());
    return;
  case Key::NextTab:
    select((tab + 1) % tables.size());
    return;
  case Key::First:
    cursor = 0;
    return;
  case Key::Last:
    cursor = n ? n - 1 : 0;
    return;
  case Key::Up:
    cursor = cursor ? cursor - 1 : n ? n - 1 : 0;
    return;
  case Key::Down:
    cursor = n ? (cursor + 1) % n : 0;
    return;
  case Key::PrevPage:
    cursor = cursor >= rows ? cursor - rows : 0;
    return;
  case Key::NextPage:
    cursor = n ? std::min(cursor + rows, n - 1) : 0;
    return;
  case Key::Left:
    field = field >= fields ? field - fields : 0;
    return;
  case Key::Right:
    if (field + fields < data.columns.size())
      field += fields;
    return;
  case Key::Toggle:
    if (table() == TableId::Layers && cursor < render::layers.size()) {
      sim.options.hidden_layers.flip(cursor);
      stale = true;
    } else
      action(sim, Key::Right);
    return;
  case Key::Refresh:
    stale = true;
    return;
  case Key::Reset:
    sim.options.hidden_layers.reset();
    stale = true;
    return;
  }
}

void InspectorPanel::point(Session &s, float px, float py, int w, int h) {
  const auto unit = Canvas::factor(w, h);
  const float x = (px - static_cast<float>(w) / 2) / unit + width / 2;
  const float y = (py - static_cast<float>(h) / 2) / unit + height / 2;
  if (x < 0 || x >= width || y < 0 || y >= height)
    return;
  if (x >= 23 && x < 229 && y >= 89 && y < 89 + tab_height * tables.size()) {
    select(static_cast<std::size_t>((y - 89) / tab_height));
  } else if (x >= 247 && x < 1060 && y >= top && y < top + rows * stride) {
    const auto at = first() + static_cast<std::size_t>((y - top) / stride);
    if (at < data.rows.size()) {
      cursor = at;
      if (table() == TableId::Layers)
        action(s, Key::Toggle);
    }
  } else if (y >= 394 && y < 427 && x >= 936 && x < 1052)
    action(s, x < 991 ? Key::Left : Key::Right);
  else if (y >= 555 && y < 600) {
    if (x >= 24 && x < 228)
      action(s, Key::Reset);
    else if (x >= 780 && x < 838)
      action(s, Key::PrevPage);
    else if (x >= 845 && x < 903)
      action(s, Key::NextPage);
    else if (x >= 914 && x < 1060)
      action(s, Key::Close);
  }
}

void InspectorPanel::draw(render::Frame &f, const Session &s,
                          const Presentation &scene) const {
  if (stale) {
    data = inspect_table(table(), s, scene, f, mixer ? &*mixer : nullptr);
    stale = false;
  }
  Canvas c(f);
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  c.window(x, y, width, height);
  c.text(x + 26, y + 23, 25, "Scene inspector", theme::text);
  c.text(x + 250, y + 29, 18, std::string(tables[tab].name), theme::accent,
         230);
  const auto remaining = s.options.hidden_layers.count();
  c.text(x + 504, y + 32, 14,
         "Tick   " + std::to_string(s.frame) + "    /    " +
             clock_string(s.state().time),
         theme::muted, 241);
  c.text(x + 760, y + 32, 14, std::to_string(remaining) + " hidden",
         remaining ? theme::warning : theme::muted, 128);
  const auto n = data.rows.size();
  c.text(x + 896, y + 32, 14,
         std::to_string(n ? row() + 1 : 0) + "   /   " + std::to_string(n) +
             (data.omitted ? "+" : ""),
         theme::text, 156);
  c.box(x + 24, y + 71, width - 48, 1, theme::control);
  for (std::size_t i = 0; i < tables.size(); ++i) {
    const auto at = y + 89 + tab_height * static_cast<float>(i);
    if (i == tab)
      c.box(x + 23, at, 205, tab_height - 2, theme::accent);
    c.text(x + 37, at + 5, 15, std::string(tables[i].name),
           i == tab ? theme::well : theme::muted, 181);
  }
  c.box(x + 247, y + 89, 813, 298, theme::well);
  const auto cols = std::min(fields, data.columns.size());
  const bool is_layers = table() == TableId::Layers;
  const std::array<float, 5> positions =
      is_layers   ? std::array<float, 5>{262, 610, 760, 910, 1055}
      : cols == 4 ? std::array<float, 5>{262, 456, 581, 740, 1055}
      : cols == 3 ? std::array<float, 5>{262, 557, 860, 1055, 1055}
                  : std::array<float, 5>{262, 502, 1055, 1055, 1055};
  for (std::size_t i = 0; i < cols; ++i) {
    c.text(x + positions[i], y + 96, 14,
           is_layers && i == 0 ? "Layer" : std::string(data.columns[i]),
           theme::muted, positions[i + 1] - positions[i] - 10);
  }
  if (!n)
    c.text(x + 267, y + 164, 17,
           table() == TableId::Wheels && s.state().surface_missing
               ? "Missing wheel support. No complete axle survey this tick."
               : "No entries in this frame.",
           theme::muted);
  for (auto j = first(); j < std::min(n, first() + rows); ++j) {
    const float at = y + top + static_cast<float>(j - first()) * stride;
    const auto focus = j == row();
    if (focus || j % 2 == 0)
      c.box(x + 251, at, 805, 28, focus ? theme::control : theme::row);
    const bool off = is_layers && s.options.hidden_layers[j];
    for (std::size_t i = 0; i < cols; ++i) {
      auto text = display(data.rows[j][i].display());
      if (is_layers && i == 0)
        text = std::string(render::layers[j].label);
      if (is_layers && i == 1)
        text = off ? "Hidden" : "On";
      c.text(x + positions[i], at + 5, 14, text,
             off     ? theme::warning
             : focus ? theme::accent
                     : theme::text,
             positions[i + 1] - positions[i] - 9);
    }
  }
  c.box(x + 247, y + 395, 813, 139, theme::row);
  if (n) {
    const auto &values = data.rows[row()];
    if (is_layers) {
      const auto &layer = render::layers[row()];
      c.text(x + 263, y + 409, 16, std::string(layer.description), theme::text,
             774);
      c.text(x + 263, y + 443, 15,
             "Command line    --hide " + std::string(layer.key), theme::accent,
             774);
      c.text(x + 263, y + 476, 14,
             "Source counts are taken before filtering. Kept counts include "
             "parent visibility.",
             theme::muted, 775);
      c.text(x + 263, y + 503, 14,
             "Filtering only changes the image. Close this panel to resume "
             "driving.",
             theme::muted, 775);
    } else {
      const auto start = std::min(field, (values.size() - 1) / fields * fields);
      c.text(x + 263, y + 403, 13,
             "FIELDS    " + std::to_string(start + 1) + " – " +
                 std::to_string(std::min(values.size(), start + fields)) +
                 "    /    " + std::to_string(values.size()),
             theme::accent, 600);
      if (values.size() > fields) {
        c.text(x + 946, y + 402, 17, "[   ‹", theme::muted);
        c.text(x + 1003, y + 402, 17, "›   ]", theme::muted);
      }
      for (auto j = start; j < std::min(values.size(), start + fields); ++j) {
        const float at = y + 431 + 24 * static_cast<float>(j - start);
        c.text(x + 263, at, 14, std::string(data.columns[j]), theme::muted,
               178);
        c.text(x + 450, at, 14, display(values[j].display()), theme::text, 590);
      }
    }
  }
  auto button = [&](float left, float w, const std::string &label) {
    c.box(x + left, y + 555, w, 43, theme::control);
    c.text(x + left + 17, y + 566, 16, label, theme::text, w - 30);
  };
  button(24, 204, "R   Show all layers");
  c.text(x + 249, y + 568, 14,
         is_layers
             ? "Enter    Toggle layer       ← →    Category       ↑ ↓    Row"
             : "← →    Category       ↑ ↓    Row       [ ]    Fields      F5   "
               " Refresh",
         theme::muted, 526);
  button(780, 58, "↑");
  button(845, 58, "↓");
  button(914, 146, "Close");
}
} // namespace openbus::app
