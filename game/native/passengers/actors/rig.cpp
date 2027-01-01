#include "actor.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace openbus::actors {
namespace {
constexpr Point3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
constexpr float rad = .01745f; // 0062a2fc, the simulator's angle conversion

Point3 mirror(Point3 v, bool right) {
  if (!right)
    v.x = -v.x;
  return v;
}
bool valid(Point3 p) {
  return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
Mat4 at(Point3 pivot, const Mat4 &relative) {
  return Mat4::translation(pivot) * relative * Mat4::translation(-pivot);
}
Mat4 rx(float a) { return Mat4::rotation(x, a * rad); }
Mat4 ry(float a) { return Mat4::rotation(y, a * rad); }
Mat4 rz(float a) { return Mat4::rotation(z, a * rad); }

struct Record {
  std::uint32_t index, joint;
  float weight;
};

Part collect(assets::RigPart part, Counts &stats) {
  Part dst;
  dst.rest = std::move(part.rest);
  const auto size = dst.rest.mesh->vertices.size();
  std::vector<Record> found;
  if (part.skin) {
    stats.rejected += part.skin->unused_weights;
    for (const auto &bone : part.skin->bones) {
      const auto id = part.bones.find(bone.name);
      if (id == part.bones.end() || id->second < -14 || id->second > -2) {
        stats.unmapped += bone.weights.size();
        continue;
      }
      const auto joint = static_cast<std::uint32_t>(-id->second - 2);
      for (const auto &[index, amount] : bone.weights) {
        if (index >= size || !(amount > 0 && amount <= 1)) {
          ++stats.rejected;
          continue;
        }
        found.push_back({index, joint, amount});
      }
    }
  }
  if (size > std::numeric_limits<std::uint32_t>::max() ||
      found.size() > std::numeric_limits<std::uint32_t>::max() - size)
    throw std::runtime_error("skin exceeds 32-bit index range");
  std::ranges::sort(found, [](const auto &a, const auto &b) {
    return a.index == b.index ? a.joint < b.joint : a.index < b.index;
  });
  dst.offsets.reserve(size + 1);
  dst.influences.reserve(std::max(size, found.size()));
  std::size_t pos = 0;
  for (std::size_t i = 0; i < size; ++i) {
    ++stats.vertices;
    const auto begin = dst.influences.size();
    dst.offsets.push_back(static_cast<std::uint32_t>(begin));
    float sum = 0;
    while (pos < found.size() && found[pos].index == i) {
      const auto [index, joint, weight] = found[pos++];
      if (dst.influences.size() > begin && dst.influences.back().joint == joint)
        dst.influences.back().weight += weight;
      else
        dst.influences.push_back({joint, weight});
      sum += weight;
    }
    if (sum > 1e-6f) {
      for (std::size_t k = begin; k < dst.influences.size(); ++k)
        dst.influences[k].weight /= sum;
      ++stats.weighted;
    } else {
      dst.influences.resize(begin);
      dst.influences.push_back(
          {8, 1}); // same fallback as the runtime's human renderer
      ++stats.fallback;
    }
    stats.max_per_vertex =
        std::max(stats.max_per_vertex, dst.influences.size() - begin);
  }
  dst.offsets.push_back(static_cast<std::uint32_t>(dst.influences.size()));
  stats.influences += dst.influences.size();
  return dst;
}
} // namespace

std::vector<Skin4> Part::stream4() const {
  if (!rest.mesh || offsets.size() != rest.mesh->vertices.size() + 1 ||
      offsets.front() != 0 || offsets.back() != influences.size())
    throw std::invalid_argument("malformed skin offsets");
  std::vector<Skin4> out(rest.mesh->vertices.size());
  for (std::size_t i = 0; i < out.size(); ++i) {
    const auto start = offsets[i], end = offsets[i + 1];
    if (start >= end || end > influences.size() || end - start > 4)
      throw std::invalid_argument(
          "four-lane skin requires one to four influences per vertex");
    for (auto k = start; k < end; ++k) {
      const auto &src = influences[k];
      if (src.joint >= joint_count || !(src.weight > 0 && src.weight <= 1))
        throw std::invalid_argument("invalid skin influence");
      out[i].joints[k - start] = src.joint;
      out[i].weights[k - start] = src.weight;
    }
  }
  return out;
}

Rig::Rig(assets::HumanRig source, const assets::ModelInfo &info)
    : h(source.joints), body_height(info.height), stride_length(info.stride),
      cushion(info.seat_height) {
  if (!h.linked || !valid(h.hip) || !valid(h.knee) || !valid(h.waist) ||
      !valid(h.shoulder) || !valid(h.elbow) || !valid(h.neck) ||
      !valid(h.wrist) || !valid(h.finger) || !(h.hip.y > .05f) ||
      !(body_height > .1f) || !std::isfinite(body_height) ||
      !(stride_length > 0) || !std::isfinite(stride_length) ||
      !std::isfinite(cushion) || !std::isfinite(h.feet_distance) ||
      !std::isfinite(h.arm_angle) || !std::isfinite(h.arm_swing) ||
      !std::isfinite(h.hip_swing) || !std::isfinite(h.waist_swing))
    throw std::runtime_error("invalid human joint geometry");
  for (auto &part : source.parts) {
    if (!part.rest.mesh || part.rest.mesh->vertices.empty())
      continue;
    streams.push_back(collect(std::move(part), stats));
  }
  if (streams.empty())
    throw std::runtime_error("no readable rest geometry at this detail level");
  if (!stats.weighted)
    throw std::runtime_error(
        "no usable human skin weights at this detail level");
}

Palette Rig::palette(const Pose &pose) const {
  const auto &q = pose.degrees;
  if (!std::isfinite(pose.height_offset) ||
      std::ranges::any_of(q, [](float a) { return !std::isfinite(a); }))
    throw std::invalid_argument("nonfinite actor pose");
  // FUN_00626b98 multiplies row vectors. Reverse the product for
  // Mat4's column vectors, preserving the order of physical rotations.
  const Point3 centre{0, h.hip.y, h.hip.z};
  const Mat4 root =
      Mat4::translation({0, pose.height_offset, 0}) * at(centre, rx(q[11]));
  Palette out;
  out[8] = root * at(h.waist, rx(q[9]) * ry(q[10]));
  out[9] = root * at(h.waist, ry(q[29]) * rx(q[12]));
  out[10] = out[9] * at(h.neck, ry(q[6] - q[29]) * rx(q[7]) * rz(q[8]));
  for (std::size_t i = 0; i < 2; ++i) {
    const bool right = i != 0;
    const float sign = right ? -1.f : 1.f;
    const auto hip = mirror(h.hip, right), knee = mirror(h.knee, right);
    const auto shoulder = mirror(h.shoulder, right),
               elbow = mirror(h.elbow, right);
    out[i] =
        out[8] * at(hip, ry(-q[10]) * rx(-q[11] - q[i]) * rz(-sign * q[2 + i]));
    out[2 + i] = out[i] * at(knee, rx(q[4 + i]));
    const auto twist = Mat4::rotation(elbow - shoulder, sign * q[17 + i] * rad);
    out[4 + i] =
        out[9] * at(shoulder, ry(sign * q[13 + i]) * rz(sign * q[15 + i]) *
                                  ry(sign * q[19 + i]) * twist);
    out[6 + i] = out[4 + i] * at(elbow, ry(sign * q[21 + i]));
    out[11 + i] = out[6 + i] * at(mirror(h.wrist, right),
                                  rx(-q[23 + i]) * rz(sign * q[25 + i]) *
                                      ry(sign * q[27 + i]));
  }
  return out;
}

Point3 Rig::finger(const Palette &matrices, bool right) const {
  return matrices[right ? 12 : 11].point(mirror(h.finger, right));
}

std::vector<assets::Instance> Rig::skin(const Palette &bones) const {
  std::vector<assets::Instance> result;
  result.reserve(streams.size());
  for (const auto &stream : streams) {
    auto instance = stream.rest;
    auto mesh = std::make_shared<Mesh>(*instance.mesh);
    for (std::size_t i = 0; i < mesh->vertices.size(); ++i) {
      auto &v = mesh->vertices[i];
      Point3 position{}, normal{};
      for (auto k = stream.offsets[i]; k < stream.offsets[i + 1]; ++k) {
        const auto [index, weight] = stream.influences[k];
        position += bones[index].point(v.position) * weight;
        normal += bones[index].vector(v.normal) * weight;
      }
      if (!valid(position) || !valid(normal))
        throw std::runtime_error("nonfinite skin output");
      v.position = position;
      v.normal = normalized(normal, v.normal);
    }
    instance.mesh = std::move(mesh);
    result.push_back(std::move(instance));
  }
  return result;
}

} // namespace openbus::actors
