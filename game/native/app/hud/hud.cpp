#include "hud.hpp"
#include "app/canvas.hpp"

namespace openbus::app {
namespace {
constexpr HudTemplate templates[]{
    {"Next stop", "label", "Next   {stop}"},
    {"Stop request", "label", "{request}"},
    {"Outside temperature", "label", "Outside   {outside} C"},
    {"Inside temperature", "label", "Inside   {inside} C"},
    {"OMSI time", "label", "{time}"},
    {"Passengers", "label", "{passengers} passengers"},
    {"Speed in mph", "label", "{mph} mph"},
    {"Speed in km/h", "label", "{kmh} km/h"},
    {"Timetable delay", "label", "Delay   {delay}"},
    {"Timetable route", "label", "{route}"},
    {"Timetable line", "label", "Line   {line}"},
    {"Fuel left", "label", "Fuel   {fuel}"},
    {"Brake bar", "brake", "Brake"},
    {"Accelerator bar", "throttle", "Accelerator"},
    {"Clutch bar", "clutch", "Clutch"},
    {"RPM bar", "rpm", "Engine   {rpm} rpm"},
    {"Engine RPM", "label", "{rpm} rpm"},
    {"Map name", "label", "{map}"},
    {"Minimap", "minimap", ""},
    {"Destination", "label", "{destination}"},
    {"Vehicle", "label", "{vehicle}"},
    {"Fuel bar", "fuel", "Fuel   {fuel}"},
    {"Custom text", "label", "{line}   {stop}   {delay}"},
    {"Journey panel", "route", ""},
    {"Clock panel", "status", ""},
    {"Instruments", "gauges", ""},
    {"Driver prompts", "hints", ""},
    {"Speed and gear", "label", "{speed}    {gear}"},
    {"Next stop distance", "label", "{distance}    {stop}"},
    {"Door status", "label", "{doors}"}};
constexpr std::array colors{theme::text,           theme::accent,
                            render::rgb(0x76edbc), theme::warning,
                            theme::alert,          render::rgb(0xd9afff)};
std::string value(std::string_view key, const Session &sim) {
  const auto &s = sim.state();
  const auto &host = sim.bus->host();
  auto number = [](double v) { return std::to_string(std::lround(v)); };
  if (key == "request")
    return s.stop_requested ? "STOP REQUESTED" : "No request";
  if (key == "stop")
    return sim.route.complete ? "Service complete" : s.stop;
  if (key == "time")
    return clock_string(s.time);
  if (key == "speed")
    return number(sim.display_speed(std::abs(s.speed))) + " " +
           sim.speed_unit();
  if (key == "gear")
    return s.manual && s.manual_gear > 0 ? std::to_string(s.manual_gear)
                                         : std::string(gear_name(s.gear));
  if (key == "distance")
    return sim.route.current() && !sim.route.complete
               ? number(sim.route.distance) + " m"
               : "--";
  if (key == "doors")
    return s.door_front > .05f
               ? (s.door_rear > .05f ? "Doors open" : "Front open")
               : (s.door_rear > .05f ? "Rear open" : "Doors closed");
  if (key == "capacity")
    return std::to_string(sim.route.capacity);
  if (key == "outside")
    return number(sim.options.temperature);
  if (key == "inside")
    return number(sim.bus->climate().cabin_temperature);
  if (key == "passengers")
    return std::to_string(sim.route.onboard);
  if (key == "mph")
    return number(std::abs(s.speed) * 2.23693629);
  if (key == "kmh")
    return number(std::abs(s.speed) * 3.6);
  if (key == "delay")
    return host.schedule ? hud_delay(host.delay_seconds) : "--";
  if (key == "route")
    return host.schedule ? to_utf8(host.schedule->target) : s.destination;
  if (key == "line")
    return host.schedule ? to_utf8(host.schedule->line) : s.line;
  if (key == "destination")
    return s.destination;
  if (key == "vehicle")
    return sim.bus->spec().model;
  if (key == "fuel") {
    const auto m = sim.bus->maintenance();
    return m.fuel ? number(m.litres) + " L" : "--";
  }
  if (key == "rpm")
    return number(s.rpm);
  if (key == "map")
    return sim.landscape.map.friendly_name;
  if (key == "brake")
    return number(s.brake * 100) + "%";
  if (key == "throttle")
    return number(s.throttle * 100) + "%";
  if (key == "clutch")
    return number(s.clutch * 100) + "%";
  return "{" + std::string(key) + "}";
}
} // namespace

std::span<const HudTemplate> hud_templates() { return templates; }
std::string hud_delay(float seconds) {
  const auto n = std::lround(seconds), t = std::abs(n);
  return std::string(n < 0 ? "-" : "+") + std::to_string(t / 60) +
         (t % 60 < 10 ? ":0" : ":") + std::to_string(t % 60);
}

std::string hud_text(std::string_view text, const Session *sim) {
  if (!sim)
    return std::string(text);
  std::string out;
  while (!text.empty()) {
    const auto a = text.find('{');
    if (a == text.npos)
      break;
    const auto b = text.find('}', a + 1);
    if (b == text.npos)
      break;
    out += text.substr(0, a);
    const auto v = value(text.substr(a + 1, b - a - 1), *sim);
    out += v.empty() ? "--" : v;
    text.remove_prefix(b + 1);
  }
  out += text;
  return out;
}

HudRect hud_bounds(const Options &o, const HudItem &item, int w, int h,
                   std::span<const MirrorPanel> glass, float width,
                   float height) {
  const float vw = float(w), vh = float(h);
  if (width <= 0) {
    width = float(item.width);
    height = float(item.height);
  }
  const float scale =
      std::min({Canvas::factor(w, h, true) * float(item.scale) / 100,
                vw / width, vh / height});
  HudRect r{0, 0, width * scale, height * scale};
  const auto axis = [&](float room, int anchor, int offset, int padding) {
    room = std::max(0.f, room);
    const float inset = std::min(float(padding), room / 2);
    const float start = item.free     ? 0.f
                        : anchor == 0 ? inset
                        : anchor == 2 ? room - inset
                                      : room / 2;
    return std::clamp(start + float(offset), 0.f, room);
  };
  r.x = axis(vw - r.w, item.anchor % 3, item.x, o.hud_padding_x);
  r.y = axis(vh - r.h, item.anchor / 3, item.y, o.hud_padding_y);
  if (!o.hud_avoid_mirrors || glass.empty())
    return r;
  // Search the closest clear edge of any mirror without changing saved offsets.
  auto clear = [&](HudRect b) {
    return std::ranges::none_of(glass, [&](const auto &p) {
      return b.x < p.right * vw + 6 && b.x + b.w > p.left * vw - 6 &&
             b.y < p.bottom * vh + 6 && b.y + b.h > p.top * vh - 6;
    });
  };
  if (clear(r))
    return r;
  auto best = r;
  float distance = vw + vh;
  const auto consider = [&](float x, float y) {
    const float d = std::abs(x - r.x) + std::abs(y - r.y);
    if (x >= 0 && y >= 0 && x + r.w <= vw && y + r.h <= vh && d < distance &&
        clear({x, y, r.w, r.h})) {
      best.x = x;
      best.y = y;
      distance = d;
    }
  };
  for (const auto &p : glass) {
    consider(p.right * vw + 8, r.y);
    consider(p.left * vw - 8 - r.w, r.y);
    consider(r.x, p.bottom * vh + 8);
    consider(r.x, p.top * vh - 8 - r.h);
  }
  return best;
}

void place_hud(render::Frame &f, const Options &o,
               std::span<const MirrorPanel> glass, std::string_view kind,
               std::size_t first, HudRect original) {
  auto &items = f.ui.items;
  const auto it = std::ranges::find(o.hud, kind, &HudItem::kind);
  if (it == o.hud.end() || !it->visible) {
    items.resize(first);
    return;
  }
  const auto factor = Canvas::factor(f.width, f.height, true);
  // Keep content-dependent dimensions (e.g. extra timetable rows) until
  // the operator explicitly sizes that axis. The map already projects to fit.
  const auto dst = hud_bounds(
      o, *it, f.width, f.height, glass,
      it->width == it->default_width() ? original.w : float(it->width),
      it->height == it->default_height() ? original.h : float(it->height));
  const auto sx = dst.w / (original.w * factor);
  const auto sy = dst.h / (original.h * factor);
  const auto ratio = std::min(sx, sy);
  const auto x = [&](float v) {
    return dst.x + (v - original.x * factor) * sx;
  };
  const auto y = [&](float v) {
    return dst.y + (v - original.y * factor) * sy;
  };
  for (auto &p : std::span(items).subspan(first)) {
    p.x = x(p.x);
    p.y = y(p.y);
    p.weight *= ratio;
    using enum render::Overlay::Kind;
    if (p.kind == Line || p.kind == Triangle) {
      p.w = x(p.w);
      p.h = y(p.h);
      if (p.kind == Triangle) {
        p.third.x = x(p.third.x);
        p.third.z = y(p.third.z);
      }
    } else {
      p.w *= sx;
      if (p.kind == Text) {
        p.y += p.h * (sy - ratio) * .5f;
        p.h *= ratio;
      } else
        p.h *= sy;
    }
  }
}

render::Color hud_color(const HudItem &item) {
  return colors.at(static_cast<std::size_t>(item.color));
}
float hud_bar_fraction(std::string_view kind, const Session *sim) {
  if (!sim)
    return .6f; // Sample level before a vehicle is selected.
  const auto &s = sim->state();
  const float amount = kind == "brake"      ? s.brake
                       : kind == "throttle" ? s.throttle
                       : kind == "clutch"   ? s.clutch
                       : kind == "fuel"     ? sim->bus->maintenance().fraction
                                            : s.rpm / 2400.f;
  return std::clamp(amount, 0.f, 1.f);
}
void draw_labels(render::Frame &f, const Session &sim, const Options &layout,
                 std::span<const MirrorPanel> glass) {
  for (const auto &item : layout.hud) {
    if (!item.visible || hud_group(item.kind))
      continue;
    const auto r = hud_bounds(layout, item, f.width, f.height, glass);
    const float z = r.w / float(item.width);
    const auto color = hud_color(item);
    auto bg = theme::hud;
    bg[3] = float(item.background) / 100;
    if (item.background)
      f.ui.box(r.x, r.y, r.w, r.h, bg, 5 * z);
    const float content = std::min(z, r.h / float(item.default_height()));
    const float top =
        item.kind == "label" ? r.y + (r.h - 36 * content) / 2 : r.y;
    using Align = render::Overlay::Align;
    const auto alignment = item.alignment == 1   ? Align::Center
                           : item.alignment == 2 ? Align::Right
                                                 : Align::Left;
    const float size =
        std::min(float(item.text_size) * content,
                 (item.kind == "label" ? r.h : 30 * content) * .8f);
    // Centre changes around the original 17 px baseline, retaining the same
    // fit on short panels and always reserving space for the track.
    const float text_y =
        std::max(r.y, top + 6 * content + (17 * content - size) * .57f);
    f.ui.text(r.x + 10 * z, text_y, size, hud_text(item.pattern, &sim), color,
              r.w - 20 * z, alignment);
    if (item.kind == "label")
      continue;
    const auto amount = hud_bar_fraction(item.kind, &sim);
    const auto width = r.w - 20 * z;
    const float track = r.h - 40 * content;
    f.ui.box(r.x + 10 * z, top + 32 * content, width, track, theme::control,
             3 * z);
    if (amount > 0)
      f.ui.box(r.x + 10 * z, top + 32 * content, width * amount, track, color,
               3 * z);
  }
}
} // namespace openbus::app
