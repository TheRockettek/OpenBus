#include "actor.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace openbus::actors {
namespace {
constexpr float pi = std::numbers::pi_v<float>, degrees = 180 / pi;
float control(float v, float lo, float hi) {
  if (!std::isfinite(v))
    throw std::invalid_argument("nonfinite actor activity control");
  return std::clamp(v, lo, hi);
}

float curve(float phase, const std::array<float, 4> &y) {
  if (phase < .2f)
    return std::lerp(y[0], y[1], phase * 5);
  if (phase < .8f)
    return std::lerp(y[1], y[2], (phase - .2f) / .6f);
  return std::lerp(y[2], y[3], (phase - .8f) * 5);
}
} // namespace

Pose Rig::activity(const Actions &input) const {
  Pose p;
  auto &q = p.degrees;
  const float room = control(input.room, 0, 2.5f),
              seat = control(input.seat, 0, 2.5f);
  const auto cycle = control(input.cycle - std::floor(input.cycle), 0, 1);
  const auto target =
      Point3{control(input.target.x, -1, 1), control(input.target.y, 0, 2.5f),
             control(input.target.z, 0, 1.5f)};
  const bool walk = input.activity == Activity::Walk,
             sit = input.activity == Activity::Sit;
  // Make room for a low ceiling by distributing the lean across
  // waist and torso. The recovered activity controller uses their sum.
  const float headroom = std::max(.001f, body_height - h.waist.y);
  const float lean =
      degrees * std::acos(std::clamp((room - h.waist.y) / headroom, 0.f, 1.f));
  q[11] = q[12] = lean * .5f;
  const float stride_angle =
      degrees * (control(input.stride, .2f, 1.8f) / (4 * h.hip.y));
  const float arm = std::max(0.f, 1 - lean / 90) * h.arm_swing * stride_angle;
  const float swing = std::sin(2 * pi * cycle);
  q[2] = q[3] = -degrees * h.feet_distance /
                (h.hip.y * (walk  ? 3.f
                            : sit ? 1.5f
                                  : 2.f));
  if (walk) {
    const float bounce = (std::cos(4 * pi * cycle) - 1) * .5f;
    p.height_offset =
        .8f * h.hip.y * (1 - std::cos(stride_angle / degrees)) * bounce;
    q[11] = std::max(q[11], 3.f) - stride_angle * bounce * h.waist_swing;
    q[12] = std::max(q[12], 3.f) + stride_angle * bounce * h.waist_swing;
    q[9] = -5;
    q[10] = swing * h.hip_swing;
    q[29] = swing * 5;
    for (std::size_t i = 0; i < 2; ++i) {
      const float step = i ? cycle : cycle + .5f;
      const float t = step - std::floor(step);
      q[i] = curve(t, {.75f, 1.1f, -1.1f, .75f}) * stride_angle;
      q[4 + i] = curve(t, {1, 0, 0, 1}) * stride_angle * 3;
    }
  } else if (sit) {
    const float thigh = std::max(.01f, length(h.knee - h.hip));
    const float bend =
        degrees * std::asin(std::clamp((.1f + cushion - thigh - seat) / thigh,
                                       0.f, .99f));
    q[9] = -20;
    q[0] = q[1] = 60 + bend;
    q[4] = q[5] = 90 + bend;
    // Put the authored seat point on the cushion in ground space.
    p.height_offset = seat - cushion;
  }
  for (std::size_t i = 0; i < 2; ++i) {
    const bool right = i != 0;
    const auto set_arm = [&](float alpha, float beta, float gamma, float delta,
                             float elbow, float a = 0, float b = 0,
                             float c = 0) {
      q[13 + i] = alpha;
      q[15 + i] = beta;
      q[17 + i] = gamma;
      q[19 + i] = delta;
      q[21 + i] = elbow;
      q[23 + i] = a;
      q[25 + i] = b;
      q[27 + i] = c;
    };
    if (input.umbrella && input.right_handed != right)
      set_arm(-22, 55, -13, 10, 113, 26, -11, 22);
    else if (sit)
      set_arm(-3 - .4f * lean, 67, -58, 35 + lean, 46, 41, -26, 5);
    else if (walk) {
      const float t = right ? -swing : swing;
      set_arm(-3, h.arm_angle - 3, -30, lean * .5f + arm * (t - .2f),
              arm * (1 + t) * (right ? 1.2f : 1.5f));
    } else
      set_arm(-3, h.arm_angle, -30, .6f * lean - 3, 29);
  }
  if (input.look) {
    const auto d = target - palette(p)[9].point(h.neck + Point3{0, .13f, 0});
    const auto distance = length(d);
    if (distance > 1e-5f && d.z > 0) {
      q[6] = degrees * std::asin(std::clamp(d.x / distance, -1.f, 1.f));
      q[7] = -degrees * std::asin(std::clamp(d.y / distance, -1.f, 1.f));
    }
  }
  if (input.reach)
    reach(p, target, input.right_handed);
  return p;
}

// Solve a local fingertip target in the same five channels exposed by
// the inspector. Damped least squares keeps extension and singular poses
// finite. No bone-length scaling, elbow teleportation or mesh edits.
void Rig::reach(Pose &p, Point3 target, bool right) const {
  if (!std::isfinite(target.x) || !std::isfinite(target.y) ||
      !std::isfinite(target.z))
    throw std::invalid_argument("nonfinite reach target");
  const std::size_t side = right ? 1 : 0;
  const auto at = [&](const Pose &pose) {
    return finger(palette(pose), right);
  };
  const std::array<std::size_t, 5> axes{13 + side, 15 + side, 17 + side,
                                        19 + side, 21 + side};
  const auto elbow = axes.back();
  p.degrees[elbow] = std::max(30.f, p.degrees[elbow]);
  for (int iteration = 0; iteration < 28; ++iteration) {
    const auto point = at(p), error = target - point;
    const auto residual = dot(error, error);
    if (residual < 1e-7f)
      break;
    std::array<Point3, 5> jacobian;
    constexpr float damping = .0000018f;
    Point3 a{damping, 0, 0}, b{0, damping, 0}, c{0, 0, damping};
    for (std::size_t i = 0; i < axes.size(); ++i) {
      auto trial = p;
      trial.degrees[axes[i]] += .1f;
      const auto v = (at(trial) - point) * 10;
      jacobian[i] = v;
      a += v * v.x;
      b += v * v.y;
      c += v * v.z;
    }
    const auto determinant = dot(a, cross(b, c));
    if (!(determinant > 1e-20f))
      break;
    const auto solve = (error.x * cross(b, c) + error.y * cross(c, a) +
                        error.z * cross(a, b)) /
                       determinant;
    float scale = 1;
    for (const auto v : jacobian)
      scale = std::max(scale, std::abs(dot(v, solve)) / 20);
    bool improved = false;
    for (int line = 0; line < 5; ++line, scale *= 2) {
      Pose trial = p;
      for (std::size_t i = 0; i < axes.size(); ++i) {
        const auto k = axes[i];
        const auto &limit = channels()[k];
        trial.degrees[k] =
            std::clamp(p.degrees[k] + dot(jacobian[i], solve) / scale,
                       limit.low, limit.high);
      }
      const auto next = target - at(trial);
      if (dot(next, next) < residual) {
        p = trial;
        improved = true;
        break;
      }
    }
    if (!improved)
      break;
  }
}

} // namespace openbus::actors
