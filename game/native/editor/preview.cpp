#include "preview.hpp"
#include "platform/platform.hpp"

#include "app/landscape.hpp"
#include "assets/geometry.hpp"
#include "assets/standins.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace openbus::editor {
namespace {

std::shared_ptr<const Mesh> stage(float size) {
  using namespace assets::geometry;
  Builder builder;
  builder.panel(-y * (size * .003f), x * (size * 19), z * (size * 19), y,
                0x323f4a);
  const auto step = std::pow(10.f, std::floor(std::log10(size * .7f)));
  const auto cells = static_cast<int>(std::ceil(2 * size / step));
  const float thickness = size * .0017f;
  const float radius = step * static_cast<float>(cells);
  for (int i = -cells; i <= cells; ++i) {
    const float distance = step * static_cast<float>(i);
    const auto p = Point3{0, -size * .002f, 0};
    builder.panel(p + x * distance, x * thickness, z * radius, y,
                  i ? 0x44545f : 0x5c8586);
    builder.panel(p + z * distance - y * (size * .0001f), x * radius,
                  z * thickness, y, i ? 0x44545f : 0x80645d);
  }
  return builder.finish();
}
} // namespace

void Preview::reset() {
  title.clear();
  description.clear();
  dimensions.clear();
  kind.clear();
  allowed = prop = false;
  span_ = 1;
  size_ = {};
  frame_ = {};
  auto &env = frame_.environment;
  env = render::Environment::outdoor(night_ ? 82800.f : 43200.f, .18f, 0);
  env.horizon = night_ ? Point3{.04f, .07f, .11f} : Point3{.24f, .32f, .39f};
  env.zenith = env.horizon * .7f;
  env.shadows = !night_;
  if (!night_) {
    env.ambient = {.49f, .51f, .54f};
    env.sun = normalized(Point3{-.4f, .8f, .44f});
  }
}

void Preview::load(Workspace &w, const fs::path &path) {
  if (path.empty()) {
    description = "No scenery matches this search";
    return;
  }
  const auto source = w.history().asset_path(path);
  title = platform::utf8(path.stem());
  // Discard the inspector after extracting this item's render data.
  // Scrolling through a library should not retain every viewed mesh.
  assets::Library inspector(w.content());
  const auto model = inspector.model(source);
  const auto &info = model->info();
  if (!info.name.empty())
    title = info.name;
  const auto seconds = frame_.environment.seconds;
  Numbers variables{{"inuse", 1}, {"streetlights", night_ ? 1.f : 0.f}};
  for (auto n : {"nightlighta", "nightlightb", "nightlightc", "nightlight"})
    variables[n] = night_ ? 1.f : 0.f;
  assets::scenery_time(variables, info, seconds, 6);
  auto pieces = model->instances(variables);
  const auto failures = model->failed_mesh_count();
  kind = failures ? "Partial source model" : "Installed model";
  if (pieces.empty()) {
    const auto mesh = assets::standin(info);
    if (!mesh) {
      kind = failures ? "Unavailable mesh" : "No visible geometry";
      description = info.editor_only ? "Editor marker"
                                     : "No drawable source or replacement";
      return;
    }
    kind = "Native substitute";
    auto &item = pieces.emplace_back();
    item.mesh = mesh;
    item.bindings = assets::standin_bindings(*mesh, info.night_mode);
    for (auto &attachment : assets::standin_attachments(info, seconds))
      pieces.push_back(std::move(attachment));
  }
  // Preview road-linked scenery too. The placement guard remains active
  // here and is checked again at the actual brush selection.
  try {
    prop = detail::definition(w.content(), source).prop;
    if (prop) {
      kind = "Visual prop only";
      description = "No driving surface, traffic paths or collision.";
    }
    allowed = true;
  } catch (const std::exception &e) {
    description = e.what();
  }
  Point3 lo{1e9f, 1e9f, 1e9f}, hi = -lo;
  std::size_t triangles = 0;
  for (auto &piece : pieces) {
    for (const auto &vertex : piece.mesh->vertices) {
      const auto p = piece.transform.point(vertex.position);
      lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
      hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    triangles += piece.mesh->indices.size() / 3;
  }
  size_ = hi - lo;
  span_ = std::max({.05f, size_.x, size_.y, size_.z});
  if (!(span_ <= 10000 && size_.x >= 0 && size_.y >= 0 && size_.z >= 0))
    throw std::runtime_error("Invalid preview dimensions");
  const auto pose =
      Mat4::translation({-(lo.x + hi.x) * .5f, -lo.y, -(lo.z + hi.z) * .5f});
  for (auto &piece : pieces)
    frame_.draws.push_back(app::draw_instance(pose, std::move(piece)));
  if (night_)
    for (const auto &source_light : model->lights(variables)) {
      if (source_light.kind != assets::LightKind::Map ||
          source_light.radius <= 0)
        continue;
      frame_.lights.push_back(
          {pose.point(source_light.position), source_light.color * 2,
           std::clamp(source_light.radius * 3, 3.f, 55.f), true});
    }
  if (description.empty())
    description = platform::utf8(path.parent_path());
  std::ostringstream text;
  text << std::fixed << std::setprecision(2) << size_.x << " × " << size_.y
       << " × " << size_.z << " m"
       << "    ·    " << triangles << " triangles";
  dimensions = text.str();
}

render::Frame &Preview::frame(Workspace &w, const fs::path &path, bool night,
                              int width, int height, float left) {
  if (frame_.draws.empty() || source_ != path || night != night_) {
    if (source_ != path) {
      yaw = 153;
      pitch = 18;
      zoom = 1;
    }
    night_ = night;
    source_ = path;
    reset();
    try {
      load(w, path);
    } catch (const std::exception &e) {
      reset();
      title = platform::utf8(path.stem());
      description = e.what();
      kind = "Unavailable";
    }
    auto &floor = frame_.draws.emplace_back();
    floor.mesh = stage(span_);
    floor.stage = RenderStage::Terrain;
    floor.ground = true;
    floor.casts_shadow = false;
    frame_.environment.fog_density = .011f / span_;
  }
  auto &frame = frame_;
  frame.width = width;
  frame.height = height;
  frame.ui.items.clear();
  auto &cam = frame.camera;
  const float sw = static_cast<float>(width), sh = static_cast<float>(height);
  const float rad = std::numbers::pi_v<float> / 180;
  cam.vertical_fov = 31;
  cam.aspect = sw / sh;
  const float a = yaw * rad, b = pitch * rad;
  cam.forward = {std::sin(a) * std::cos(b), -std::sin(b),
                 std::cos(a) * std::cos(b)};
  const auto right = normalized(cross(cam.up, cam.forward)),
             up = cross(cam.forward, right);
  // Reserve the left panel in clip space. Fit the transformed corners
  // under perspective so even long, low pieces stay fully visible.
  const auto offset = left / sw;
  const auto wx = (1 - offset) * .83f,
             wy = left > 0 ? std::max(.42f, 1 - 240 / sh) : .85f;
  const auto v = std::tan(cam.vertical_fov * .5f * rad), u = v * cam.aspect;
  float distance = .25f * span_;
  for (int i = 0; i < 8; ++i) {
    const auto corner =
        .5f * Point3{i & 1 ? size_.x : -size_.x, i & 2 ? size_.y : -size_.y,
                     i & 4 ? size_.z : -size_.z};
    const auto z = dot(corner, cam.forward);
    const auto x = std::abs(dot(corner, right) / u - offset * z) / wx;
    const auto y = std::abs(dot(corner, up) / v) / wy;
    distance = std::max(distance, std::max(x, y) - z);
  }
  distance /= zoom;
  const auto aim = Point3{0, size_.y * .5f, 0};
  cam.position = aim - distance * (cam.forward + right * (offset * u));
  cam.near_plane = span_ * .005f;
  cam.far_plane = distance + span_ * 24;
  return frame;
}
} // namespace openbus::editor
