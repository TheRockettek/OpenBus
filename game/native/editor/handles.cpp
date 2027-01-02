#include "interface.hpp"
#include "world/detail.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace openbus::editor {
std::optional<Point3> View::plane(Pixel pixel, float height) const {
  auto eye = frame_.camera.position, direction = ray(pixel);
  if (std::abs(direction.y) < 1e-5f)
    return {};
  const auto t = (height - eye.y) / direction.y;
  if (t <= 0 || t >= frame_.camera.far_plane)
    return {};
  return eye + t * direction;
}

void View::handles(const world::Spline *preview) {
  const auto gold = render::rgb(0xffbc48), white = render::rgb(0xffffff);
  for (auto &original : segments_) {
    if (original.file.empty() || original.length <= 0)
      continue;
    const bool active = preview && preview->id == original.id;
    const auto &s = active ? *preview : original;
    if (active) {
      for (const auto &lane : lanes_) {
        if (!lane.spline || lane.object_id != s.id)
          continue;
        const auto delta = lane.points.front() - original.start;
        const float angle = original.heading * world::detail::rad;
        const float x = delta.x * std::cos(angle) - delta.z * std::sin(angle);
        const float y = lane.points.front().y - original.point(x, 0, 0).y;
        auto last = s.point(x, y, 0);
        for (int i = 1; i <= 96; ++i) {
          auto p = s.point(x, y, s.length * static_cast<float>(i) / 96);
          line(last, p, white, 1.5f);
          last = p;
        }
      }
      auto previous = s.start;
      for (int i = 1; i <= 96; ++i) {
        auto p = s.point(0, 0, s.length * static_cast<float>(i) / 96);
        line(previous, p, gold, 4);
        previous = p;
      }
    }
    for (int grip = 0; grip <= 2; ++grip) {
      auto p =
          project(s.point(0, 0, s.length * .5f * static_cast<float>(grip)));
      if (!p)
        continue;
      frame_.ui.box(p->x - 6, p->y - 6, 12, 12, render::rgb(0x102235),
                    grip == 1 ? 0 : 6);
      frame_.ui.box(p->x - 4, p->y - 4, 8, 8, grip == 1 ? gold : white,
                    grip == 1 ? 0 : 4);
    }
  }
  if (preview) {
    std::ostringstream label;
    label << std::fixed << std::setprecision(2) << "Length " << preview->length
          << " m    Radius " << preview->radius << " m    Rise "
          << *preview->delta_height << " m";
    const float x = std::max(8.f, static_cast<float>(frame_.width) * .5f - 194);
    const float y = static_cast<float>(frame_.height) - 78;
    frame_.ui.box(x, y, 388, 34, render::rgb(0x102235), 5);
    frame_.ui.text(x + 10, y + 8, 14, label.str(), white, 368);
  }
}

// The chord bisects the change of tangent. A midpoint grip controls
// signed sagitta, while endpoint grips preserve the far-end tangent.
void Interface::move_handle(Pixel pixel) {
  auto &dragging = *bend;
  dragging.preview.reset();
  if (over_ui || dragging.tile != ctl.tile ||
      dragging.revision != work.revision())
    return;
  const auto &s = dragging.original;
  const int grip = dragging.grip;
  if (std::hypot(pixel.x - dragging.press.x, pixel.y - dragging.press.y) < 2 &&
      dragging.lift == 0)
    return;
  auto anchor = s.point(0, 0, s.length * .5f * static_cast<float>(grip));
  auto down = view.plane(dragging.press, anchor.y),
       now = view.plane(pixel, anchor.y);
  if (!down || !now)
    return;
  auto point = anchor + (*now - *down);
  point.y = anchor.y + dragging.lift;
  if (grip != 1 && dragging.lift == 0) {
    const auto intended = point;
    float nearest = 1;
    for (auto &other : view.segments())
      if (other.id != s.id)
        for (auto q : {other.start, other.point(0, 0, other.length)}) {
          float gap = length(intended - q);
          if (gap < nearest) {
            point = q;
            nearest = gap;
          }
        }
  }
  auto a = grip == 0 ? point : s.start;
  auto b = grip == 2 ? point : s.point(0, 0, s.length);
  float chord = std::hypot(b.x - a.x, b.z - a.z);
  if (chord < .1f)
    return;
  constexpr auto rad = world::detail::rad;
  float angle = std::atan2(b.x - a.x, b.z - a.z);
  float turn;
  if (grip == 1) {
    float sag =
        ((point.x - a.x) * (b.z - a.z) - (point.z - a.z) * (b.x - a.x)) / chord;
    turn = -4 * std::atan(2 * sag / chord);
  } else {
    const auto initial = s.heading * rad;
    const auto final = initial + (s.radius == 0 ? 0 : s.length / s.radius);
    turn = 2 * std::remainder(grip == 0 ? final - angle : angle - initial,
                              360 * rad);
  }
  if (std::abs(turn) > 300 * rad)
    return;
  world::Spline draft = s;
  draft.start = a;
  draft.delta_height = b.y - a.y;
  if (std::abs(turn) < std::max(.00001f, chord / 1000000.f))
    turn = 0;
  draft.heading = (angle - turn * .5f) / rad;
  draft.radius = turn == 0 ? 0 : chord / (2 * std::sin(turn * .5f));
  draft.length = turn == 0 ? chord : draft.radius * turn;
  if (std::abs(draft.radius) <= 1000000 && draft.length <= 10000)
    dragging.preview = draft;
}
} // namespace openbus::editor
