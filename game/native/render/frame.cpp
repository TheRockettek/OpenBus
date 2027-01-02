#include "frame.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::render {
namespace {
constexpr float pi = std::numbers::pi_v<float>;
// Reproducible samples for individual buildings. Drawing an object must
// never consume a script or traffic random number.
float sample(std::uint32_t placement, std::uint32_t salt) {
  auto v = placement ^ salt;
  v = (v ^ (v >> 16)) * 0x7feb352du;
  v = (v ^ (v >> 15)) * 0x846ca68bu;
  return static_cast<float>((v ^ (v >> 16)) >> 8) * (1.f / 16777216.f);
}
} // namespace

Mat4 Camera::view() const {
  const auto z = normalized(forward, {0, 0, 1});
  const auto x = normalized(cross(up, z), {1, 0, 0});
  const auto y = cross(z, x);
  return {{x.x, y.x, z.x, 0, x.y, y.y, z.y, 0, x.z, y.z, z.z, 0,
           -dot(x, position), -dot(y, position), -dot(z, position), 1}};
}

Mat4 Camera::projection(bool zero_to_one) const {
  if (!(vertical_fov > 0 && vertical_fov < 179 && near_plane > 0 &&
        far_plane > near_plane && aspect > 0 && std::isfinite(far_plane) &&
        std::isfinite(aspect)))
    throw std::invalid_argument("invalid camera projection");
  const float fy = 1 / std::tan(vertical_fov * pi / 360);
  const float depth = far_plane - near_plane;
  const float a = (far_plane + (zero_to_one ? 0 : near_plane)) / depth;
  const float b = -(zero_to_one ? 1.0f : 2.0f) * far_plane * near_plane / depth;
  return {
      {fy / aspect, 0, 0, 0, 0, fy, 0, 0, shift_x, shift_y, a, 1, 0, 0, b, 0}};
}

Point3 Camera::ray(float x, float y) const {
  const auto z = normalized(forward, {0, 0, 1});
  const auto right = normalized(cross(up, z), {1, 0, 0});
  const float scale = std::tan(vertical_fov * pi / 360);
  return normalized(z + right * (scale * aspect * (x - shift_x)) +
                    cross(z, right) * (scale * (y - shift_y)));
}

PaniniProjection::PaniniProjection(const Camera &camera, float strength,
                                   float vertical_squeeze)
    : distance(std::clamp(strength, 0.f, 1.f)),
      horizontal(std::tan(camera.vertical_fov * pi / 360) * camera.aspect),
      squeeze(std::clamp(vertical_squeeze, 0.f, 1.f)) {
  fit = scale_at(1);
}

float PaniniProjection::scale_at(float perspective_x) const {
  if (distance == 0)
    return 1;
  return (1 + distance) /
         (1 + distance * std::hypot(1.f, horizontal * perspective_x));
}

float PaniniProjection::vertical_scale_at(float x) const {
  return std::lerp(scale_at(x) / fit, 1.f, squeeze);
}

std::array<float, 2> PaniniProjection::project(float x, float y) const {
  const float scale = scale_at(x) / fit;
  return {x * scale, y * std::lerp(scale, 1.f, squeeze)};
}

std::array<float, 2> PaniniProjection::inverse(float x, float y) const {
  if (distance == 0)
    return {x, y};
  // Solve sin(theta) = q * (distance + cos(theta)) for the front-facing ray.
  const float q = x * fit * horizontal / (1 + distance);
  const float q2 = q * q;
  const float cosine =
      (std::sqrt(1 + (1 - distance * distance) * q2) - distance * q2) /
      (1 + q2);
  const float scale = fit * (distance + cosine) / ((1 + distance) * cosine);
  return {x * scale, y * scale / std::lerp(1.f, scale, squeeze)};
}

Frustum::Frustum(const Camera &camera)
    : view_(camera.view()), near_(camera.near_plane), far_(camera.far_plane),
      ty_(std::tan(camera.vertical_fov * pi / 360)), tx_(ty_ * camera.aspect) {
  // Enclose both off-axis edges so shifted subjects survive early culling.
  tx_ *= 1 + std::abs(camera.shift_x);
  ty_ *= 1 + std::abs(camera.shift_y);
  nx_ = std::sqrt(1 + tx_ * tx_);
  ny_ = std::sqrt(1 + ty_ * ty_);
}

OPENBUS_TRACE_LEAF bool Camera::visible(Point3 center, float radius) const {
  return Frustum(*this).visible(center, radius);
}

bool Environment::in_use(int mode, std::uint32_t placement) const {
  // Instance constructor 00611444, calendar checks 00611a88.
  if (mode < 2 || mode > 4)
    return true;
  if ((mode >= 3 && !workday) || (mode == 4 && !school_day))
    return false;
  const float u = sample(placement, 0x9e3779b9u);
  const float v = sample(placement, 0xa511e9b3u);
  const float on = mode == 2 ? 5.5f + 4 * u : 6 + 2 * u;
  const float off = (mode == 2 ? 22.f : mode == 3 ? 17.f : 14.f) + 2 * v;
  float time = std::fmod(seconds, 86400.f);
  if (time < 0)
    time += 86400.f;
  return time >= on * 3600 && time <= off * 3600;
}

float Environment::brightness() const {
  const auto all = ambient + (light + overhead) * .5f;
  return (std::clamp(all.x, 0.f, 1.f) + std::clamp(all.y, 0.f, 1.f) +
          std::clamp(all.z, 0.f, 1.f)) /
         3;
}

float Environment::night_factor(int mode, std::uint32_t placement) const {
  if (!in_use(mode, placement))
    return 0;
  const float threshold =
      mode == 0 ? .6f : .30f + .45f * sample(placement, 0xb5297a4du);
  if (light_curves)
    return light_curves->switch_brightness < threshold ? 1.f : 0.f;
  // A synthetic frame can supply linear lights without a weather model.
  const auto all = ambient + overhead + light * std::max(sun.y, 0.f);
  return (all.x + all.y + all.z) / 3.f < threshold ? 1.f : 0.f;
}

Bounds bounds(const Mesh &mesh) {
  if (mesh.vertices.empty())
    return {{}, 0};
  Point3 a = mesh.vertices[0].position, b = a;
  for (auto &v : mesh.vertices) {
    auto p = v.position;
    a = {std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)};
    b = {std::max(b.x, p.x), std::max(b.y, p.y), std::max(b.z, p.z)};
  }
  return {(a + b) * 0.5f, length(b - a) * 0.5f};
}
OPENBUS_TRACE_LEAF Bounds transform(Bounds b, const Mat4 &m) {
  // The largest column length is insufficient after nonuniform scaling
  // followed by a rotation of local axes. Bound the largest eigenvalue of
  // L^T L by its largest absolute row sum. Exact for orthogonal columns.
  const auto x = m.vector({1, 0, 0}), y = m.vector({0, 1, 0}),
             z = m.vector({0, 0, 1});
  const float xy = std::abs(dot(x, y)), xz = std::abs(dot(x, z)),
              yz = std::abs(dot(y, z));
  const float square =
      std::max({dot(x, x) + xy + xz, dot(y, y) + xy + yz, dot(z, z) + xz + yz});
  return {m.point(b.center), std::sqrt(square) * b.radius};
}
void validate(const Image &image) {
  if (image.width <= 0 || image.height <= 0 || image.width > 32768 ||
      image.height > 32768 ||
      std::uint64_t(image.width) * std::uint64_t(image.height) * 4 !=
          image.rgba.size())
    throw std::invalid_argument("invalid RGBA8 image dimensions or buffer");
}
void validate(const Mesh &mesh) {
  if (mesh.vertices.empty() || mesh.indices.empty() || mesh.parts.empty())
    throw std::invalid_argument("empty mesh");
  for (auto &v : mesh.vertices) {
    const auto [x, y, z] = v.position;
    const auto [a, b, c] = v.normal;
    for (float n : {x, y, z, a, b, c, v.u, v.v})
      if (!std::isfinite(n))
        throw std::invalid_argument("nonfinite vertex");
  }
  for (auto i : mesh.indices)
    if (i >= mesh.vertices.size())
      throw std::invalid_argument("invalid vertex index");
  for (const auto &p : mesh.parts)
    if (p.material >= mesh.materials.size() || p.index_count % 3 != 0 ||
        std::uint64_t(p.first_index) + p.index_count > mesh.indices.size() ||
        p.index_count > 0x7fffffff)
      throw std::invalid_argument("invalid mesh section");
}
} // namespace openbus::render
