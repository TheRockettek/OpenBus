#include "actor.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::actors {
namespace {
// Form metadata at 008d7498, TrackBarChange at 00622b40, and runtime slot
// order at 00626b98. Alpha/beta/gamma are per-joint axes, not global axes.
constexpr std::array<Channel, angle_count> table{
    {{1, "L thigh alpha", -90, 90, 2, 3},
     {2, "R thigh alpha", -90, 90, 1, 3},
     {3, "L thigh beta", -30, 60, 4, 1},
     {4, "R thigh beta", -30, 60, 3, 1},
     {5, "L knee alpha", 0, 135, 6, 2},
     {6, "R knee alpha", 0, 135, 5, 2},
     {19, "Head alpha", -90, 90},
     {20, "Head beta", -90, 90},
     {21, "Head gamma", -90, 90},
     {7, "Hip alpha", -45, 45},
     {9, "Hip gamma", -45, 45},
     {8, "Waist alpha", -45, 45},
     {10, "Torso alpha", -45, 45},
     {11, "L upper arm alpha", -90, 180, 12, 6},
     {12, "R upper arm alpha", -90, 180, 11, 6},
     {13, "L upper arm beta", -90, 90, 14, 4},
     {14, "R upper arm beta", -90, 90, 13, 4},
     {17, "L upper arm gamma", -90, 90, 18, 7},
     {18, "R upper arm gamma", -90, 90, 17, 7},
     {22, "L upper arm delta", -90, 90, 23, 8},
     {23, "R upper arm delta", -90, 90, 22, 8},
     {15, "L elbow alpha", 0, 135, 16, 5},
     {16, "R elbow alpha", 0, 135, 15, 5},
     {24, "L hand alpha", -120, 120, 25, 10},
     {25, "R hand alpha", -120, 120, 24, 10},
     {26, "L hand beta", -45, 45, 27, 9},
     {27, "R hand beta", -45, 45, 26, 9},
     {28, "L hand gamma", -45, 45, 29, 11},
     {29, "R hand gamma", -45, 45, 28, 11},
     {32, "Torso gamma", -45, 45}}};

float finite(float value) {
  if (!std::isfinite(value))
    throw std::invalid_argument("nonfinite pose control");
  return value;
}
} // namespace

std::span<const Channel, angle_count> channels() { return table; }

std::size_t slot(int handle) {
  const auto it = std::ranges::find(table, handle, &Channel::handle);
  if (it == table.end())
    throw std::invalid_argument("joint control must be 1..29 or 32");
  return static_cast<std::size_t>(it - table.begin());
}

std::string_view joint_name(std::size_t index) {
  static constexpr std::array<std::string_view, joint_count> names{
      "Thigh.L",    "Thigh.R",   "Shin.L",    "Shin.R", "UpperArm.L",
      "UpperArm.R", "Forearm.L", "Forearm.R", "Pelvis", "Torso",
      "Head",       "Hand.L",    "Hand.R"};
  return names.at(index);
}

Pose blend(const Pose &a, const Pose &b, float amount) {
  Pose p;
  amount = std::clamp(finite(amount), 0.f, 1.f);
  for (std::size_t i = 0; i < angle_count; ++i)
    p.degrees[i] = std::lerp(a.degrees[i], b.degrees[i], amount);
  p.height_offset = std::lerp(a.height_offset, b.height_offset, amount);
  return p;
}

Pose follow(const Pose &from, const Pose &to, float seconds) {
  if (finite(seconds) < 0)
    throw std::invalid_argument("negative pose interval");
  auto out = blend(from, to, std::min(seconds * 10, 1.f));
  // The original per-angle slew limit uses milliseconds at 18 degrees/ms.
  const float cap = std::min(seconds, 1.f) * 18000;
  for (std::size_t i = 0; i < angle_count; ++i)
    out.degrees[i] = std::clamp(out.degrees[i], from.degrees[i] - cap,
                                from.degrees[i] + cap);
  return out;
}

bool Links::locked(int handle) const {
  const auto &c = table[slot(handle)];
  return c.link && c.handle > c.partner &&
         synced.test(static_cast<std::size_t>(c.link - 1));
}

void Links::set(int handle, float value) {
  const auto i = slot(handle);
  const auto &c = table[i];
  if (locked(handle))
    return;
  pose.degrees[i] = std::clamp(finite(value), c.low, c.high);
  if (c.link && synced.test(static_cast<std::size_t>(c.link - 1)))
    pose.degrees[slot(c.partner)] = pose.degrees[i];
}

void Links::sync(int handle, bool enabled) {
  const auto &c = table[slot(handle)];
  if (!c.link)
    throw std::invalid_argument("unpaired joint");
  synced.set(static_cast<std::size_t>(c.link - 1), enabled);
  if (enabled)
    pose.degrees[slot(std::max(handle, c.partner))] =
        pose.degrees[slot(std::min(handle, c.partner))];
}

void Links::reset() {
  for (int i = 1; i <= 29; ++i)
    pose.degrees[slot(i)] = 0;
  pose.height_offset = 0;
}

void Links::capture(const Pose &value) {
  // Activity angles can go beyond manual travel in a very low cabin.
  // Preserve those computed values until the individual slider is edited.
  for (float n : value.degrees)
    finite(n);
  finite(value.height_offset);
  synced.reset();
  pose = value;
}
} // namespace openbus::actors
