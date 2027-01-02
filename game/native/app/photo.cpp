#include "photo.hpp"
#include "dialog.hpp"

#include <charconv>
#include <format>
#include <limits>
#include <numbers>

namespace openbus::app {
namespace {
constexpr std::array tabs{"Body",   "Lens",  "Iris",     "Focus",
                          "Motion", "Bloom", "Vignette", "Grain",
                          "Panini", "Color", "Weather",  "World"};
constexpr std::array sensors{"8 mm",        "Super 8", "16 mm",
                             "Super 16",    "35 mm",   "Full frame",
                             "65 mm ALEXA", "70 mm",   "Custom"};
constexpr float gates[][2] = {
    {4.8f, 3.5f},     {5.79f, 4.01f}, {10.26f, 7.49f},  {12.52f, 7.41f},
    {24.89f, 18.66f}, {36, 24},       {54.12f, 25.58f}, {70, 48.5f}};
constexpr float photo_aspect = 16.f / 9;
constexpr std::array sizes{"Window", "1080p", "1440p", "4K UHD"};
constexpr std::array fits{"Vertical", "Horizontal", "Fill", "Overscan"};
constexpr std::array toggle{"Off", "On"};
constexpr std::array modes{"Off", "Physical", "Ranges"};
constexpr std::array grains{"Fine", "Coarse", "Color"};
constexpr int weather_page = 10, world_page = 11;
constexpr float panel_width = 356, panel_height = 656;
dialog::Rect tab(int i) {
  return {12 + 112.f * float(i % 3), 54 + 32.f * float(i / 3), 108, 28};
}
dialog::Rect field(int i) { return {12, 194 + 36.f * float(i), 332, 33}; }
constexpr dialog::Rect shot{12, 599, 144, 40}, guides{162, 599, 82, 40},
    hide{250, 599, 94, 40};
void dock(dialog::Layout &l) { l.x = std::round(8 * l.scale); }
} // namespace

void PhotoMode::open(Session &s, Cameras &c) {
  *this = PhotoMode{};
  previous = c;
  player_driver = s.options.player_driver ? 1.f : 0.f;
  if (c.view != View::Free || s.options.reference_view)
    c.select(View::Free, s);
  weather = Atmosphere::current(s.options);
  clock = s.state().time;
  panini = s.options.panini;
  squeeze = s.options.panini_squeeze;
  bloom = s.options.bloom;
  threshold = s.options.bloom_threshold;
  scatter = s.options.bloom_radius;
  scattering = s.options.scattering;
  fog = s.options.height_fog;
}

void PhotoMode::close(Cameras &c) {
  if (previous)
    c = *previous;
  release_pointer();
  previous.reset();
  scenery.reset();
  speed = 0;
  capture = false;
}

int PhotoMode::output_height() const {
  constexpr std::array heights{0, 1080, 1440, 2160};
  static_assert(heights.size() == sizes.size());
  return heights.at(size_t(resolution));
}

std::vector<PhotoMode::Field> PhotoMode::fields() {
  auto &p = filter;
  switch (page) {
  case 0:
    return {{"Sensor", sensor, 0, 8, 1, sensors},
            {"Width (mm)", width, .1f, 200, .1f},
            {"Height (mm)", height, .1f, 200, .1f},
            {"ISO", iso, 200, std::numeric_limits<float>::max(), 100},
            {"Shutter (s)", shutter, 0, 30, .001f},
            {"Gate fit", gate, 0, 3, 1, fits},
            {"Collision", collision, 0, 1, 1, toggle},
            {"Fly speed (x)", travel, .05f, 5, .05f},
            {"PNG size", resolution, 0, 3, 1, sizes}};
  case 1:
    return {{"Focal length (mm)", focal, .112f, 1466.162f, 1},
            {"Shift X (%)", shift_x, -10000, 10000, .1f},
            {"Shift Y (%)", shift_y, -10000, 10000, .1f},
            {"Aperture (f/)", aperture, .7f, 32, .1f},
            {"Roll (deg)", roll, -45, 45, .5f}};
  case 2:
    return {{"Blades", p.blades, 3, 10, 1},
            {"Curve min", curve_min, .7f, 32, .1f},
            {"Curve max", curve_max, .7f, 32, .1f},
            {"Barrel clipping", p.clipping, 0, 1, .05f},
            {"Anamorphism", p.anamorphism, -1, 1, .05f}};
  case 3:
    return {{"Mode", p.focus, 0, 2, 1, modes},
            {"Distance (m)", p.distance, .01f, 5000, .5f},
            {"Near start (m)", p.near_start, 0, 4999, .5f},
            {"Near end (m)", p.near_end, .01f, 5000, .5f},
            {"Far start (m)", p.far_start, 0, 4999, .5f},
            {"Far end (m)", p.far_end, .01f, 5000, 1},
            {"Near blur (px)", p.near_blur, 0, 48, 1},
            {"Far blur (px)", p.far_blur, 0, 48, 1}};
  case 4:
    return {{"Intensity", p.motion, 0, 2, .05f},
            {"Min speed (px)", p.minimum, 0, 255, 1},
            {"Max speed (px)", p.maximum, 1, 256, 1},
            {"Depth tolerance", p.tolerance, 0, 1, .01f}};
  case 5:
    return {{"Threshold", threshold, 0, 4, .05f},
            {"Intensity", bloom, 0, 4, .05f},
            {"Scatter (px)", scatter, 0, 24, .5f}};
  case 6:
    return {{"Intensity", p.vignette, 0, 1, .05f},
            {"Red", p.red, 0, 1, .05f},
            {"Green", p.green, 0, 1, .05f},
            {"Blue", p.blue, 0, 1, .05f},
            {"Center X", p.center_x, 0, 1, .02f},
            {"Center Y", p.center_y, 0, 1, .02f},
            {"Smoothness", p.smoothness, 0, 1, .05f},
            {"Roundness", p.shape, 0, 1, .05f}};
  case 7:
    return {{"Type", p.grain_type, 0, 2, 1, grains},
            {"Intensity", p.grain, 0, 1, .05f},
            {"Response", p.response, 0, 1, .05f}};
  case 8:
    return {{"Distance", panini, 0, 1, .05f},
            {"Crop to fit", p.crop, 0, 1, .05f},
            {"Vertical squeeze", squeeze, 0, 1, .05f}};
  case 9:
    return {{"Post EV", exposure, -16, 16, .1f},
            {"Contrast", p.contrast, 0, 3, .05f},
            {"Saturation", p.saturation, 0, 3, .05f},
            {"Brightness", p.brightness, -1, 1, .02f},
            {"Warmth", p.warmth, -1, 1, .05f},
            {"Tint", p.tint, -1, 1, .05f},
            {"Shadows", p.shadows, -1, 1, .02f},
            {"Highlights", p.highlights, -1, 1, .02f}};
  case weather_page:
    return {{"Cloud opacity", opacity, 0, 1, .05f},
            {"Cloud size", cloud_scale, .1f, 10, .1f},
            {"Scattering", scattering, 0, 1, .05f},
            {"Height fog", fog, 0, 1, .05f},
            {"Cloud cover *", weather.cloud, 0, 1, .05f},
            {"Visibility (m) *", weather.air.visibility, 0, 100000, 100},
            {"Rain / snow *", weather.rain, 0, 1, .05f},
            {"Wet roads *", weather.air.wetness, 0, 1, .05f},
            {"Lightness *", weather.air.lightness, 0, 2, .05f}};
  default:
    return {{"Time (HHMM) *", clock, 0, 86399, 60},
            {"Sim speed (x) *", speed, 0, 2, .05f},
            {"Temperature C *", weather.temperature, -60, 65, 1},
            {"Wind X (m/s) *", weather.air.wind_x, -80, 80, 1},
            {"Wind Z (m/s) *", weather.air.wind_z, -80, 80, 1},
            {"Cloud base (m) *", weather.air.cloud_height, 0, 20000, 50},
            {"Player driver", player_driver, 0, 1, 1, toggle}};
  }
}

void PhotoMode::move(int pages, int rows) {
  release_pointer();
  entry.clear();
  status.clear();
  page = (page + pages + int(tabs.size())) % int(tabs.size());
  const int n = int(fields().size());
  row = pages ? 0 : (row + rows + n) % n;
}

void PhotoMode::change(Session &s, float value) {
  auto item = fields().at(size_t(row));
  auto &v = item.value;
  status.clear();
  entry.clear();
  if (!std::isfinite(value))
    return;
  if (!item.choices.empty() || &v == &filter.blades)
    value = std::round(value);
  v = std::clamp(value, item.low, item.high);
  if (&v == &sensor && sensor < 8) {
    width = gates[int(sensor)][0];
    height = gates[int(sensor)][1];
  }
  if (&v == &width || &v == &height)
    sensor = 8;
  auto ordered = [&](float &a, float &b, float gap) {
    if (a + gap > b) {
      if (&v == &a)
        b = a + gap;
      else
        a = b - gap;
    }
  };
  ordered(curve_min, curve_max, 0);
  ordered(filter.minimum, filter.maximum, 0);
  ordered(filter.near_start, filter.near_end, .01f);
  ordered(filter.far_start, filter.far_end, .01f);
  if (&v == &clock)
    s.time(clock);
  else if ((page == weather_page && row >= 4) ||
           (page == world_page && row >= 2 && &v != &player_driver)) {
    weather.validate();
    s.conditions(weather);
  }
}

void PhotoMode::adjust(Session &s, float direction) {
  const auto item = fields().at(size_t(row));
  auto &v = item.value;
  if (&v == &clock)
    clock = s.state().time;
  const float step = item.choices.empty() && &v != &filter.blades
                         ? direction
                         : std::copysign(1.f, direction);
  float value = v + item.step * step;
  if (&v == &clock)
    value = std::fmod(value + 86400, 86400.f);
  if (!item.choices.empty() && (value < item.low || value > item.high))
    value = value < item.low ? item.high : item.low;
  change(s, value);
}

void PhotoMode::commit(Session &s) {
  if (entry.empty())
    return;
  float value{};
  auto end = entry.data() + entry.size();
  const auto parsed = std::from_chars(entry.data(), end, value);
  if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value)) {
    status = "Enter a number";
    return;
  }
  if (page == world_page && row == 0) {
    if (value < 0 || value > 2359 || std::fmod(value, 100.f) >= 60 ||
        value != std::floor(value)) {
      status = "Use 0000 to 2359";
      return;
    }
    value = std::floor(value / 100) * 3600 + std::fmod(value, 100.f) * 60;
  }
  change(s, value);
}

void PhotoMode::apply(render::Frame &frame) const {
  auto &c = frame.camera;
  // Fit the gate to the exported image. Extend the preview behind its bars
  // so a given point inside the guides has the same rectilinear ray.
  const float aspect = output_height() ? photo_aspect : c.aspect;
  const float horizontal = width / aspect;
  const float gate_height = gate == 0   ? height
                            : gate == 1 ? horizontal
                            : gate == 2 ? std::min(height, horizontal)
                                        : std::max(height, horizontal);
  const float film = gate_height * std::max(1.f, aspect / c.aspect);
  c.vertical_fov = std::min(178.99f, 360 / std::numbers::pi_v<float> *
                                         std::atan(film / (2 * focal)));
  c.shift_x = -.02f * shift_x * width / (c.aspect * film);
  c.shift_y = -.02f * shift_y * height / film;
  const auto right = normalized(cross(c.up, c.forward));
  const float angle = roll * std::numbers::pi_v<float> / 180;
  c.up = cross(c.forward, right) * std::cos(angle) - right * std::sin(angle);

  auto &fx = frame.effects;
  fx.bloom = bloom;
  fx.bloom_threshold = threshold;
  fx.bloom_radius = scatter;
  fx.scattering = scattering;
  fx.height_fog = fog;
  fx.panini = panini;
  fx.panini_squeeze = squeeze;
  fx.taa = fx.auto_exposure = 0;
  auto &p = fx.photo;
  p = filter;
  p.enabled = true;
  // Reference exposure: ISO 800, 1/50 s, f/4. Saturate before GPU conversion.
  p.gain = float(
      std::min(65504., double(iso) * shutter * std::exp2(double(exposure)) /
                           (aperture * aperture)));
  p.roundness = std::clamp((curve_max - aperture) /
                               std::max(.001f, curve_max - curve_min),
                           0.f, 1.f);
  // Thin-lens blur radius as a fraction of the fitted image height.
  p.coc = focal * focal /
          (2 * film * aperture * std::max(1.f, 1000 * p.distance - focal));
}

void PhotoMode::fly(Cameras &c, const Session &s, Point3 axis, float dt,
                    bool boost) {
  const auto start = c.free_position;
  c.fly(axis, dt * travel, s.options.free_camera_speed, boost);
  auto &end = c.free_position;
  if (collision == 0 || end == start)
    return;
  // Driving collisions are optional. Keep a separate, lazily built index
  // for photo flight, including visible buildings without collision tags.
  const auto &land = s.landscape;
  if (!scenery || revision != land.revision) {
    scenery = std::make_shared<world::CollisionIndex>();
    revision = land.revision;
    for (const auto &[id, region] : land.loaded) {
      if (!s.options.needs_collision_index()) {
        scenery->add(region.tile, region.origin);
        for (const auto &b : region.parked_bodies)
          scenery->add_box(id, b.id, b.world, b.size, b.centre);
      }
      for (const auto &b : region.buildings) {
        const auto size = b.maximum - b.minimum;
        if (size.x > 0 && size.y > 0 && size.z > 0)
          scenery->add_box(id, 0, b.pose, size, (b.minimum + b.maximum) * .5f);
      }
    }
  }
  const auto sweep = [&](const world::CollisionIndex &index) {
    return index.sweep(Mat4::translation(start), Mat4::translation(end),
                       {.24f, .24f, .24f}, {});
  };
  auto hit = sweep(*scenery);
  if (s.options.needs_collision_index())
    if (auto other = sweep(land.collision);
        other && (!hit || other->fraction < hit->fraction))
      hit = other;
  if (hit)
    end = start + (end - start) * std::max(0.f, hit->fraction - .001f);
  if (auto ground = s.landscape.sample(end.x, end.z))
    end.y = std::max(end.y, ground->elevation + .15f);
}

void PhotoMode::focus_bus(const Session &s, const Cameras &c) {
  const auto camera = c.camera(s, 1);
  const auto target = s.state().transform().point(s.bus->spec().centre);
  const float distance = dot(target - camera.position, camera.forward);
  if (distance <= 0) {
    status = "Turn towards the bus to focus";
    return;
  }
  entry.clear();
  filter.focus = 1;
  filter.distance = std::clamp(distance, .01f, 5000.f);
  status = std::format("Bus focus locked at {:.2f} m", filter.distance);
}

void PhotoMode::release_pointer() {
  dragging.reset();
  wheel_remainder = 0;
}

void PhotoMode::wheel(Session &s, float x, float y, int w, int h, float delta,
                      float step) {
  if (dragging || delta == 0)
    return;
  dialog::Layout l(w, h, panel_width, panel_height, 0);
  dock(l);
  if (hidden || !l.inside({0, 0, panel_width, panel_height}, x, y)) {
    wheel_remainder = 0;
    focal = std::clamp(focal * std::exp2(delta * .1f), .112f, 1466.162f);
    return;
  }
  // Accumulate fractional trackpad events only within the same row.
  const auto list = fields();
  for (int i = 0; i < int(list.size()); ++i) {
    if (!l.inside(field(i), x, y))
      continue;
    if (row != i) {
      wheel_remainder = 0;
      entry.clear();
      row = i;
    }
    wheel_remainder += delta;
    const float ticks = std::trunc(wheel_remainder);
    wheel_remainder -= ticks;
    if (ticks == 0)
      return;
    const auto &item = list[size_t(i)];
    if (!item.choices.empty()) {
      const float count = item.high + 1;
      change(s, std::fmod(item.value + std::fmod(ticks, count) + count, count));
    } else if (&item.value == &filter.blades)
      change(s, item.value + ticks);
    else
      adjust(s, ticks * step);
    return;
  }
  wheel_remainder = 0;
}

void PhotoMode::drag(Session &s, float x, float step) {
  if (!dragging || hidden)
    return;
  auto &d = *dragging;
  // Anchor at the original value, so moving back undoes the drag even
  // after clipping at an endpoint. Never jump to a different row.
  const int steps = int((x - d.origin) / d.pixels);
  if (steps == d.steps)
    return;
  const auto item = fields().at(size_t(row));
  const bool discrete = !item.choices.empty() || &item.value == &filter.blades;
  d.offset += float(steps - d.steps) * (discrete ? 1.f : step);
  d.steps = steps;
  float value = d.initial + d.offset * d.step;
  if (&item.value == &clock)
    value = std::fmod(std::fmod(value, 86400.f) + 86400.f, 86400.f);
  if (std::clamp(value, item.low, item.high) != item.value)
    change(s, value);
}

void PhotoMode::click(Session &s, float x, float y, int w, int h) {
  release_pointer();
  if (hidden)
    return;
  dialog::Layout l(w, h, panel_width, panel_height, 0);
  dock(l);
  for (int i = 0; i < int(tabs.size()); ++i)
    if (l.inside(tab(i), x, y)) {
      page = i;
      row = 0;
      move(0, 0);
      return;
    }
  const auto list = fields();
  for (int i = 0; i < int(list.size()); ++i) {
    const auto r = field(i);
    if (!l.inside(r, x, y))
      continue;
    row = i;
    entry.clear();
    if (x >= l.left(313))
      adjust(s, 1);
    else if (x >= l.left(157) && x < l.left(187))
      adjust(s, -1);
    else {
      const auto &item = list[size_t(i)];
      if (&item.value == &clock)
        clock = s.state().time;
      const float pixels = item.choices.empty() ? 5.f : 18.f;
      dragging = Drag{x, pixels * l.scale, item.value, item.step};
    }
    return;
  }
  if (l.inside(shot, x, y))
    capture = true;
  if (l.inside(guides, x, y))
    grid = !grid;
  if (l.inside(hide, x, y))
    hidden = true;
}

void PhotoMode::draw(render::Frame &f, const Session &s) const {
  f.ui.items.clear();
  if (capture)
    return;
  dialog::Form l(f, panel_width, panel_height, 0);
  dock(l);
  const float w = l.screen_width, h = l.screen_height;
  const float x =
      output_height() ? std::max(0.f, (w - h * photo_aspect) / 2) : 0;
  const float y =
      output_height() ? std::max(0.f, (h - w / photo_aspect) / 2) : 0;
  if (x > 0) {
    f.ui.box(0, 0, x, h, render::rgb(0));
    f.ui.box(w - x, 0, x, h, render::rgb(0));
  }
  if (y > 0) {
    f.ui.box(0, 0, w, y, render::rgb(0));
    f.ui.box(0, h - y, w, y, render::rgb(0));
  }
  if (hidden)
    return;
  if (grid) {
    for (float fraction : {1.f / 3, 2.f / 3}) {
      f.ui.box(x + (w - 2 * x) * fraction, y, 1, h - 2 * y,
               render::rgb(0xffffff, .5f));
      f.ui.box(x, y + (h - 2 * y) * fraction, w - 2 * x, 1,
               render::rgb(0xffffff, .5f));
    }
  }
  l.fill({0, 0, panel_width, panel_height}, theme::hud);
  l.label(15, 12, "Camera mode", 190, theme::text, 21);
  l.label(196, 16, speed == 0 ? "Frozen" : std::format("Live  {:.2f}x", speed),
          144, speed == 0 ? theme::accent : theme::warning, 15,
          dialog::Align::Right);
  for (int i = 0; i < int(tabs.size()); ++i)
    l.button(tab(i), tabs[size_t(i)], i == page);
  auto snapshot = *this;
  snapshot.clock = s.state().time;
  const auto list = snapshot.fields();
  for (int i = 0; i < int(list.size()); ++i) {
    const auto r = field(i);
    const auto &item = list[size_t(i)];
    const bool focus = i == row;
    l.fill(r, focus ? theme::active : theme::row);
    l.label(18, r.y + 7, std::string(item.name), 138,
            focus ? theme::accent : theme::text);
    auto value = item.choices.empty()
                     ? std::format("{:.5g}", item.value)
                     : std::string(item.choices[size_t(item.value)]);
    if (page == world_page && i == 0)
      value = clock_string(item.value);
    if (focus && !entry.empty())
      value = entry + "_";
    l.button({157, r.y, 30, 33}, "-", focus);
    if (item.high < std::numeric_limits<float>::max()) {
      const float t = std::clamp(
          (item.value - item.low) / (item.high - item.low), 0.f, 1.f);
      l.fill({188, r.y + 30, 124, 3}, theme::well);
      if (t > 0)
        l.fill({188, r.y + 30, 124 * t, 3},
               focus ? theme::accent : theme::line);
    }
    l.center({188, r.y, 124, 30}, value,
             focus && dragging ? theme::accent : theme::text, 14);
    l.button({313, r.y, 31, 33}, "+", focus);
  }
  const std::array help{"Scroll or drag a row. Ctrl fine, Shift coarse.",
                        "Wheel over scene zooms. F focuses bus.",
                        "Blade shape is visible with focus blur.",
                        "F sets physical focus on your bus.",
                        "Move the camera or run the simulation.",
                        "Diffuse bright areas around highlights.",
                        "Center coordinates run from 0 to 1.",
                        "Response reduces grain in highlights.",
                        "Wide angles show more curvature.",
                        "Post EV is measured in stops.",
                        "* Changes the journey immediately.",
                        "* Live ticks and time changes persist."};
  l.label(14, 524, status.empty() ? help[size_t(page)] : status, 328,
          page >= weather_page ? theme::warning : theme::accent, 14);
  l.label(14, 550, "WASD move    T / Y height    RMB look", 328, theme::text,
          14);
  l.label(14, 572, "Tab pages    H hide    Esc back", 328, theme::muted, 14);
  l.button(shot, "Save PNG   F12", true);
  l.button(guides, "Grid", grid);
  l.button(hide, "Hide   H");
}
} // namespace openbus::app
