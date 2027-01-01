#include "viewer.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace openbus::actors {
namespace {
using render::rgb;
constexpr auto paper = 0xe9f1f6u, dim = 0xa0b4c4u, accent = 0x50dfc8u,
               orange = 0xffc684u;
std::string show(float n, int decimals = 0) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(decimals) << n;
  return out.str();
}
} // namespace

render::Frame Viewer::draw(int width, int height) {
  if (width <= 0 || height <= 0)
    throw std::invalid_argument("empty inspection viewport");
  render::Frame f;
  f.width = width;
  f.height = height;
  scale = std::min(static_cast<float>(height) / 800,
                   static_cast<float>(width) / 1030);
  const auto panel = view.show_panel ? 374 * scale : 0;
  view_edge = static_cast<float>(width) - panel;
  items.clear();
  stage(f, panel);
  bones(f, panel);
  if (view.show_panel)
    controls(f, panel);
  return f;
}

void Viewer::controls(render::Frame &frame, float panel) {
  auto &ui = frame.ui;
  const auto s = scale;
  const float x = (static_cast<float>(frame.width) - panel) / s,
              H = static_cast<float>(frame.height) / s;
  const auto text = [&](float left, float top, float size,
                        const std::string &label, std::uint32_t color = paper,
                        float w = 0) {
    ui.text(left * s, top * s, size * s, label, rgb(color), w * s);
  };
  const auto box = [&](float left, float top, float w, float h,
                       std::uint32_t color, float r = 0, float opacity = 1) {
    ui.box(left * s, top * s, w * s, h * s, rgb(color, opacity), r * s);
  };
  const auto hover = [&](float left, float top, float w, float h) {
    return mouse_x >= left * s && mouse_x < (left + w) * s &&
           mouse_y >= top * s && mouse_y < (top + h) * s;
  };
  const auto button = [&](float left, float top, float width, std::string label,
                          bool active, std::function<void()> fn,
                          float height = 32.f) {
    const bool over = hover(left, top, width, height);
    box(left, top, width, height,
        active ? (over ? 0x84efdc : accent) : (over ? 0x405b73 : 0x30465c), 5);
    text(left + 10, top + (height - 17) * .5f, 14, label,
         active ? 0x0a2e2b : paper, width - 18);
    items.push_back({left * s, top * s, width * s, height * s,
                     [go = std::move(fn)](float) { go(); }, false});
  };
  const auto slider = [&](float top, std::string label, float n, float lo,
                          float hi, std::string value,
                          std::function<void(float)> change,
                          bool locked = false, float left = 0) {
    const float start = x + 22 + left, width = 330 - left;
    text(start, top, 14, label, locked ? dim : paper, width - 93);
    text(x + 282, top, 14, value, locked ? dim : accent, 70);
    box(start, top + 25, width, 4, 0x304457, 2);
    const float extent = std::clamp((n - lo) / (hi - lo), 0.f, 1.f) * width;
    box(start, top + 25, extent, 4, locked ? 0x678397 : 0x2fae9b, 2);
    if (lo < 0)
      box(start - lo / (hi - lo) * width, top + 22, 1, 10, 0x8da0ab);
    box(start + extent - 5, top + 22, 10, 10, locked ? 0x94aabc : accent, 5);
    if (!locked)
      items.push_back({start * s, (top + 17) * s, width * s, 21 * s,
                       [lo, hi, go = std::move(change)](float f) {
                         go(std::lerp(lo, hi, f));
                       },
                       true});
  };
  // Viewport identity and navigation stay outside the controls panel.
  box(0, 0, x, 66, 0x0e1925, 0, .93f);
  box(0, 65, x, 1, 0x3c5265);
  box(20, 19, 4, 28, accent, 2);
  text(36, 11, 19, "Human pose", paper, 154);
  text(36, 35, 12, "NATIVE INSPECTOR", dim, 152);
  text(207, 11, 16, view.files[view.index].filename().string(), paper, x - 345);
  text(207, 35, 12,
       "Actor " + std::to_string(view.index + 1) + " / " +
           std::to_string(view.files.size()) + "    •    " +
           show(view.rig->height(), 2) + " m    •    " +
           std::to_string(view.rig->counts().vertices) + " vertices",
       dim, x - 345);
  button(x - 104, 17, 36, "<", false, [this] { view.next(-1); });
  button(x - 60, 17, 36, ">", false, [this] { view.next(1); });
  button(20, 84, 104, "Skeleton", view.show_joints,
         [this] { view.show_joints = !view.show_joints; });
  button(132, 84, 96, view.ratio > .01f ? "Near LOD" : "Far LOD", false,
         [this] { detail(); });
  button(236, 84, 125,
         "Skin " + std::to_string(view.livery) + " / " +
             std::to_string(view.model->liveries().size()),
         view.livery > 0, [this] { view.next_livery(); });
  if (view.show_joints) {
    box(24, 136, 9, 9, 0x4ee1d2, 5);
    text(40, 131, 14, "Left", dim);
    box(24, 158, 9, 9, orange, 5);
    text(40, 153, 14, "Right", dim);
  }
  if (!view.notice.empty()) {
    box(18, H - 121, x - 36, 35, 0x352f27, 4, .94f);
    text(30, H - 114, 14, view.notice, orange, x - 64);
  }
  box(0, H - 68, x, 68, 0x0d1721, 0, .93f);
  text(22, H - 55, 15,
       "Drag to orbit     Wheel to zoom     Space to play     H to hide", paper,
       x - 44);
  text(22, H - 30, 13,
       "13 matrices    •    " +
           std::to_string(view.rig->counts().max_per_vertex) +
           " max influences    •    Yaw " + show(view.yaw) + "°    Pitch " +
           show(view.pitch) + "°",
       dim, x - 44);
  box(x, 0, 374, H, 0x101c29);
  box(x, 0, 1, H, 0x38505f);
  text(x + 22, 17, 21, "Pose controls");
  text(x + 22, 47, 13, "Activities and local joint angles", dim);
  constexpr std::array names{"Motion", "Body", "Arms", "Legs", "Hands"};
  for (int i = 0; i < 5; ++i)
    button(x + 22 + 67 * static_cast<float>(i), 81, 62,
           names[static_cast<std::size_t>(i)], i == tab,
           [this, i] { page(i); });
  auto &a = view.actions;
  if (!tab) {
    constexpr std::array modes{"Stay", "Walk", "Sit"};
    for (int i = 0; i < 3; ++i)
      button(x + 22 + 112 * static_cast<float>(i), 133, 106,
             modes[static_cast<std::size_t>(i)],
             i == static_cast<int>(a.activity),
             [this, i] { choose(static_cast<Activity>(i)); });
    slider(182, "Walk cycle", a.cycle, 0, 1, show(a.cycle * 100) + "%",
           [this](float n) {
             view.actions.cycle = n;
             view.running = false;
           });
    slider(227, "Playback speed", view.speed, 0, 3, show(view.speed, 2) + " Hz",
           [this](float n) { view.speed = n; });
    button(x + 22, 273, 108, view.running ? "Pause" : "Play", view.running,
           [this] { view.running = !view.running; });
    button(x + 138, 273, 102, "Umbrella", a.umbrella,
           [this] { view.actions.umbrella = !view.actions.umbrella; });
    button(x + 248, 273, 104, a.right_handed ? "Right hand" : "Left hand",
           a.right_handed,
           [this] { view.actions.right_handed = !view.actions.right_handed; });
    slider(321, "Room height", a.room, 0, 2.5f, show(a.room, 2) + " m",
           [this](float n) { view.actions.room = std::round(n * 100) / 100; });
    slider(365, "Seat above floor", a.seat, 0, 2.5f, show(a.seat, 2) + " m",
           [this](float n) { view.actions.seat = std::round(n * 100) / 100; });
    box(x + 22, 411, 330, 1, 0x304457);
    text(x + 22, 426, 14, "TARGET", dim);
    button(x + 117, 420, 111, "Arm IK", a.reach, [this] { aim(true); });
    button(x + 236, 420, 116, "Head IK", a.look, [this] { aim(false); });
    const auto target = [&](float top, const char *label, float value,
                            float low, float high, float Point3::*field) {
      slider(top, label, value, low, high, show(value * 100) + " cm",
             [this, field](float n) {
               view.actions.target.*field = std::round(n * 100) / 100;
             });
    };
    target(466, "X   Right", a.target.x, -1, 1, &Point3::x);
    target(509, "Y   Up", a.target.y, 0, 2.5f, &Point3::y);
    target(552, "Z   Forward", a.target.z, 0, 1.5f, &Point3::z);
    if (a.reach) {
      const auto distance =
          length(view.rig->finger(view.palette, a.right_handed) - a.target);
      text(x + 22, 602, 13,
           "Fingertip error   " + show(distance * 1000, 1) + " mm",
           distance < .01f ? accent : orange);
    } else
      text(x + 22, 602, 13, "Arm and head share a local target.", dim);
  } else {
    static constexpr std::array<int, 10> body{19, 20, 21, 10, 32, 8, 7, 9};
    static constexpr std::array<int, 10> arms{11, 12, 13, 14, 17,
                                              18, 22, 23, 15, 16};
    static constexpr std::array<int, 10> legs{1, 2, 3, 4, 5, 6};
    static constexpr std::array<int, 10> hands{24, 25, 26, 27, 28, 29};
    const auto &ids = tab == 1   ? body
                      : tab == 2 ? arms
                      : tab == 3 ? legs
                                 : hands;
    for (std::size_t i = 0; i < ids.size() && ids[i]; ++i) {
      const auto handle = ids[i];
      const auto k = slot(handle);
      const auto &c = channels()[k];
      const float top = 131 + 42 * static_cast<float>(i);
      const auto angle = view.links.pose.degrees[k];
      const bool sync = view.links.locked(handle);
      if (c.link && c.partner < handle)
        button(
            x + 22, top + 2, 52, sync ? "Sync" : "Free", sync,
            [this, handle, sync] { view.links.sync(handle, !sync); }, 27);
      slider(
          top, std::to_string(handle) + "   " + std::string(c.name), angle,
          c.low, c.high, show(angle) + "°",
          [this, handle](float n) {
            view.links.set(handle, std::round(n));
            if (view.manual == 0)
              view.manual = 1;
          },
          sync, c.link ? 62.f : 0.f);
    }
    text(x + 22, 574, 13, "Capture angles to edit the current posture.", dim);
    if (tab != 1)
      text(x + 22, 599, 13, "Sync mirrors the first angle in a pair.", dim);
  }
  box(x + 22, 650, 330, 1, 0x304457);
  slider(669, "Manual blend", view.manual, 0, 1, show(view.manual * 100) + "%",
         [this](float n) { view.manual = n; });
  button(x + 22, 720, 145, "Capture angles", false, [this] { snapshot(); });
  button(x + 175, 720, 88, "Reset", false, [this] { pose_reset(); });
  button(x + 271, 720, 81, "Home", false, [this] {
    view.yaw = 18;
    view.pitch = 6;
    view.zoom = 1;
  });
  text(x + 22, 764, 13,
       view.manual == 1 ? "Manual angles active"
                        : "0% activity    •    100% manual",
       dim);
}

void Viewer::choose(Activity activity) {
  view.actions.activity = activity;
  view.manual = 0;
}

void Viewer::detail() {
  try {
    view.load(view.files[view.index], view.ratio > .01f ? .002f : 1.f,
              view.livery);
  } catch (const std::exception &e) {
    view.notice = e.what();
  }
}
void Viewer::page(int i) { tab = std::clamp(i, 0, 4); }
void Viewer::snapshot() {
  view.links.capture(view.pose);
  view.manual = 1;
  view.running = false;
  page(1);
}
void Viewer::pose_reset() {
  view.links.reset();
  view.manual = 1;
  view.running = false;
}

void Viewer::aim(bool hand) {
  auto &a = view.actions;
  if (!a.reach && !a.look && a.target.y == 0) {
    a.target = {a.right_handed ? .25f : -.25f, view.rig->joints().shoulder.y,
                .48f};
  }
  if (hand)
    a.reach = !a.reach;
  else
    a.look = !a.look;
}

bool Viewer::down(float x, float y) {
  mouse_x = x;
  mouse_y = y;
  for (const auto &item : items) {
    if (x < item.x || x > item.x + item.w || y < item.y || y > item.y + item.h)
      continue;
    if (item.drag)
      held = item;
    item.change((x - item.x) / item.w);
    view.update();
    return true;
  }
  orbit = !view.show_panel || x < view_edge;
  return false;
}
void Viewer::move(float x, float y) {
  if (held.change) {
    held.change(std::clamp((x - held.x) / held.w, 0.f, 1.f));
    view.update();
  } else if (orbit) {
    view.yaw = std::remainder(view.yaw - (x - mouse_x) * .38f / scale, 360.f);
    view.pitch =
        std::clamp(view.pitch + (y - mouse_y) * .25f / scale, -65.f, 70.f);
  }
  mouse_x = x;
  mouse_y = y;
}
void Viewer::up() {
  orbit = false;
  held = {};
}
void Viewer::zoom(float amount) {
  view.zoom = std::clamp(view.zoom * std::exp(.09f * amount), .5f, 3.5f);
}

} // namespace openbus::actors
