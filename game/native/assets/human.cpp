#include "model.hpp"

#include <numbers>

namespace openbus::assets::detail {
namespace {
constexpr Point3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
constexpr float pi = std::numbers::pi_v<float>;

Mat4 pivot(Point3 p, Mat4 rotation) {
  return Mat4::translation(p) * rotation * Mat4::translation(-p);
}

Point3 side_of(Point3 v, float sign) {
  return {sign * std::abs(v.x), v.y, v.z};
}

Mat4 segment(Point3 start, Point3 end, Point3 moved_start, Point3 moved_end) {
  const auto a = normalized(end - start),
             b = normalized(moved_end - moved_start);
  const auto axis = cross(a, b);
  const auto q = Mat4::quaternion({axis.x, axis.y, axis.z, 1 + dot(a, b)});
  return Mat4::translation(moved_start) * q * Mat4::translation(-start);
}

// Negative [setbone] identifiers select a human's built-in joints. Frames
// below are original procedural motion evaluated against the supplied rig.
struct Skeleton {
  std::array<Mat4, 15> joints{};
  std::array<Mat4, 2> feet{};
  float ankle_height = 0;
};

Skeleton skeleton(const ModelInfo &info, const Human &h, int frame) {
  const bool seated = frame == seated_frame;
  const bool walking = frame < phase_count;
  const float cycle = static_cast<float>(frame) / phase_count;
  const float swing = walking ? std::cos(2 * pi * cycle) : 0;
  const float sideways = walking ? std::sin(2 * pi * cycle) : 0;
  const float scale = std::clamp(h.hip.y / .92f, .6f, 1.4f);
  const float stride = std::clamp(info.stride, .5f, 1.6f);
  const float hip_yaw = -.071f * swing * std::clamp(h.hip_swing, 0.f, 2.f);
  const float drop =
      walking ? .018f * scale + .067f * swing * swing * stride / 1.4f : 0;
  const Point3 shift{.018f * sideways, seated ? -info.seat_height : -drop, 0};
  const auto pelvis = Mat4::translation(shift) *
                      pivot({0, h.hip.y, h.hip.z}, Mat4::rotation(y, hip_yaw));
  const auto torso =
      pelvis *
      pivot(h.waist, Mat4::rotation(y, -.97f * hip_yaw + .065f * swing) *
                         Mat4::rotation(x, seated ? -.06f : .026f) *
                         Mat4::rotation(z, sideways * h.waist_swing * .05f));
  Skeleton out;
  out.joints[10] = pelvis;
  out.joints[11] = torso;
  out.joints[12] = torso * pivot(h.neck, Mat4::rotation(y, -.05f * swing));
  out.ankle_height = .1f * scale;
  for (unsigned i = 0; i < 2; ++i) {
    const float sign = i ? 1.f : -1.f;
    const Point3 shoulder = side_of(h.shoulder, sign),
                 elbow = side_of(h.elbow, sign);
    const float angle = std::clamp(h.arm_angle, 62.f, 86.f) * (pi / 180);
    const float arm_swing =
        seated ? -.31f : .048f + sign * swing * .29f * h.arm_swing;
    const auto upper =
        torso * pivot(shoulder, Mat4::rotation(x, arm_swing) *
                                    Mat4::rotation(z, -sign * angle));
    const float bend = seated ? 1.2f : .20f - sign * .083f * swing;
    const auto forearm =
        pivot(upper.point(elbow), Mat4::rotation(x, -bend)) * upper;
    out.joints[6 + i] = upper;
    out.joints[8 + i] = forearm;
    out.joints[13 + i] =
        pivot(forearm.point(side_of(h.wrist, sign)), Mat4::rotation(x, .085f)) *
        forearm;

    if (!walking && !seated)
      continue;
    const Point3 hip = side_of(h.hip, sign), knee = side_of(h.knee, sign);
    const Point3 ankle{knee.x, out.ankle_height, h.hip.z};
    const auto root = pelvis.point(hip);
    const float thigh = length(knee - hip), shin = length(ankle - knee);
    if (thigh < .06f || shin < .06f)
      continue;
    Point3 target, joint;
    float pitch = 0;
    if (seated) {
      joint = root + normalized(Point3{sign * .05f, -.04f, 1}) * thigh;
      target = joint + normalized(Point3{0, -1, .16f}) * shin;
    } else {
      // During stance the foot moves back at constant speed relative
      // to the body. A smooth return arc clears the ground in swing.
      const float t = std::fmod(cycle + (i ? 0.f : .5f), 1.f);
      const float u = std::max(0.f, 2 * t - 1);
      const float along = t <= .5f ? 1 - 4 * t : -1 + 2 * u * u * (3 - 2 * u);
      const float lift = std::sin(pi * u);
      pitch = .18f * std::sin(2 * pi * u);
      const float spread = std::clamp(h.feet_distance * .5f, .05f, .13f);
      target = {sign * spread, out.ankle_height + .114f * scale * lift * lift,
                h.hip.z + along * stride * .25f};
      // Two-link inverse kinematics, pole vector toward the knees.
      const auto direction = normalized(target - root, -y);
      const float reach =
          std::clamp(length(target - root), std::abs(thigh - shin) + .0001f,
                     thigh + shin - .0001f);
      const auto forward = normalized(z - direction * direction.z, x);
      const float distance =
          (thigh * thigh - shin * shin + reach * reach) / (2 * reach);
      const float rise =
          std::sqrt(std::max(0.f, thigh * thigh - distance * distance));
      joint = root + direction * distance + forward * rise;
      target = root + direction * reach;
    }
    out.joints[2 + i] = segment(hip, knee, root, joint);
    out.joints[4 + i] = segment(knee, ankle, joint, target);
    out.feet[i] = Mat4::translation(target) * Mat4::rotation(x, pitch) *
                  Mat4::translation(-ankle);
  }
  return out;
}

} // namespace

std::shared_ptr<const Mesh> pose_mesh(const ModelInfo &info, const Human &h,
                                      const Part &part, int frame) {
  const auto rig = skeleton(info, h, frame);
  const auto &source = *part.geometry.mesh;
  auto result = std::make_shared<Mesh>(source);
  std::vector<float> totals(source.vertices.size());
  for (auto &v : result->vertices)
    v.position = v.normal = {};
  for (const auto &bone : part.geometry.skin->bones) {
    const auto id = part.bones.find(bone.name);
    if (id == part.bones.end() || id->second > -2 || id->second < -14)
      continue;
    const auto joint = static_cast<unsigned>(-id->second);
    const auto &transform = rig.joints[joint];
    for (const auto &[index, weight] : bone.weights) {
      if (!(weight > 0 && weight <= 1))
        continue;
      const auto &v = source.vertices[index];
      auto p = transform.point(v.position), n = transform.vector(v.normal);
      if (joint == 4 || joint == 5) {
        // The source rig has one calf group down to the toes.
        // Blend a level sole into that group across the ankle.
        const auto &foot = rig.feet[joint - 4];
        const float mix =
            std::clamp(1.85f - v.position.y / rig.ankle_height, 0.f, 1.f);
        p += (foot.point(v.position) - p) * mix;
        n += (foot.vector(v.normal) - n) * mix;
      }
      auto &dst = result->vertices[index];
      dst.position += p * weight;
      dst.normal += n * weight;
      totals[index] += weight;
    }
  }
  float low = std::numeric_limits<float>::max();
  for (std::size_t i = 0; i < source.vertices.size(); ++i) {
    auto &v = result->vertices[i];
    if (totals[i] > 1e-6f) {
      v.position = v.position / totals[i];
      v.normal = normalized(v.normal, source.vertices[i].normal);
    } else {
      v.position = rig.joints[10].point(source.vertices[i].position);
      v.normal = rig.joints[10].vector(source.vertices[i].normal);
    }
    low = std::min(low, v.position.y);
  }
  if (frame != seated_frame && std::abs(low) < .15f)
    for (auto &v : result->vertices)
      v.position.y -= low;
  return result;
}

} // namespace openbus::assets::detail
