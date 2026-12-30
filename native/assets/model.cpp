#include "model.hpp"

#include <numbers>
#include <set>
#include <tuple>

namespace openbus::assets::detail {
namespace {

float value(const Numbers &vars, const std::string &name, float fallback = 0) {
  const auto it = vars.find(name);
  return it != vars.end() && std::isfinite(it->second) ? it->second : fallback;
}

float sample_animation(const Animation &animation, const Numbers &vars,
                       std::vector<float> *history, float dt) {
  if (animation.factor == 0)
    return 0;
  const float target =
      value(vars, animation.variable) * animation.factor + animation.offset;
  if (!std::isfinite(target))
    return 0;
  if (!history)
    return target;
  auto &last = history->at(animation.slot);
  float delta = target - last;
  if (animation.delay > 0)
    delta *= std::min(1.0f, dt * animation.delay);
  if (animation.maxspeed > 0) {
    const float limit = dt * animation.maxspeed;
    delta = std::clamp(delta, -limit, limit);
  }
  last += delta;
  return last;
}

Mat4 inverse(const Mat4 &frame) {
  const auto x = frame.vector({1, 0, 0}), y = frame.vector({0, 1, 0}),
             z = frame.vector({0, 0, 1});
  const auto det = dot(x, cross(y, z));
  if (!(std::abs(det) > 1e-12f))
    throw std::runtime_error("singular animation frame");
  const auto a = cross(y, z) / det, b = cross(z, x) / det,
             c = cross(x, y) / det;
  const auto t = frame.point({});
  return {{a.x, b.x, c.x, 0, a.y, b.y, c.y, 0, a.z, b.z, c.z, 0, -dot(t, a),
           -dot(t, b), -dot(t, c), 1}};
}

Mat4 animate(const Animation &a, float n, const Mat4 &origin) {
  const auto frame = a.mesh_origin ? origin * a.origin : a.origin;
  if (a.translation)
    return Mat4::translation(frame.vector({n, 0, 0}));
  const auto rotation =
      Mat4::rotation({1, 0, 0}, n * (std::numbers::pi_v<float> / 180.0f));
  return frame * rotation * inverse(frame);
}

// Merge only the channels in this record. Repeated [matl] and [matl_change]
// dispatches can contribute to different channels of the same material.
void apply(const MaterialRule &rule, Instance &instance, const Numbers &vars,
           int night_mode) {
  if (rule.index >= instance.mesh->materials.size())
    return;
  if (instance.materials.empty()) {
    instance.materials = instance.mesh->materials;
    instance.bindings.resize(instance.materials.size());
  }
  auto &material = instance.materials[rule.index];
  auto &dst = instance.bindings[rule.index];
  const auto &src = rule.binding;
  // Reflective vehicle paint can store gloss in the albedo alpha channel.
  // Both the full and distant MAN EN92 paint meshes export fractional
  // diffuse alpha. Their gloss maps must not make them transparent.
  const bool gloss = (rule.empty_transmap && src.reflection > 1) ||
                     (!src.environment_mask.empty() && src.reflection > 0 &&
                      src.transparency.empty() && src.script_alpha_index < 0);
  if (gloss && rule.alpha < 0 && !rule.colors && rule.opacity.empty()) {
    material.diffuse[3] = 1;
    material.blend = false;
    material.alpha_test = false;
  }
  if (rule.colors) {
    const auto &c = *rule.colors;
    std::copy_n(c.begin(), 4, material.diffuse.begin());
    material.specular = {c[7], c[8], c[9]};
    material.emissive = {c[10], c[11], c[12]};
    material.power = c[13];
  }
  if (rule.alpha >= 0) {
    material.alpha_test = rule.alpha == 1;
    material.blend = rule.alpha == 2;
  }
  if (!rule.opacity.empty()) {
    // The ICU400 declares its screen opacity but never writes it in the
    // installed controller. Its script texture supplies the display mask.
    const auto base = rule.opacity == "envir_brightness" ||
                              (rule.opacity == "signcontroller_alphascale" &&
                               src.script_alpha_index >= 0)
                          ? 1.0f
                          : 0.0f;
    material.diffuse[3] *=
        std::clamp(value(vars, rule.opacity, base), 0.0f, 1.0f);
    material.blend = true;
  }
  if (!src.light_map.empty() || !rule.extra_lights.empty()) {
    dst.light_map = src.light_map;
    dst.light = rule.light.empty() ? 1.0f : value(vars, rule.light);
    dst.extra_light_maps.clear();
    for (const auto &[map, variable] : rule.extra_lights)
      if (!map.empty() && (variable.empty() || value(vars, variable) >= .5f))
        dst.extra_light_maps.push_back(map);
  }
  if (!src.night_map.empty()) {
    dst.night_map = src.night_map;
    dst.night_active = rule.state > 0 && !rule.scenery_night;
    dst.night_mode = night_mode;
  }
  if (!src.environment.empty()) {
    dst.environment = src.environment;
    dst.reflection = src.reflection;
  }
  if (!src.environment_mask.empty())
    dst.environment_mask = src.environment_mask;
  if (!src.bump_map.empty()) {
    dst.bump_map = src.bump_map;
    dst.bump = src.bump;
  }
  if (!src.transparency.empty())
    dst.transparency = src.transparency;
  if (!src.light_texture_variable.empty())
    dst.light_texture_variable = src.light_texture_variable;
  if (!src.texture_variable.empty())
    dst.texture_variable = src.texture_variable;
  if (src.text_index >= 0)
    dst.text_index = src.text_index;
  if (src.script_index >= 0)
    dst.script_index = src.script_index;
  if (src.script_alpha_index >= 0)
    dst.script_alpha_index = src.script_alpha_index;
  if (!rule.u_offset.empty())
    dst.u_offset = value(vars, rule.u_offset);
  if (!rule.v_offset.empty())
    dst.v_offset = value(vars, rule.v_offset);
  dst.depth_test &= src.depth_test;
  dst.depth_write &= src.depth_write;
  // A selected item can change the base sampler in either direction.
  if (src.border || src.clamp) {
    dst.clamp = src.clamp;
    dst.border = src.border;
  }
}

} // namespace

void ModelData::prepare(Part &part) {
  if (part.attempted)
    return;
  part.attempted = true;
  try {
    const auto path = cache->content.require(part.folder, part.filename);
    part.geometry = cache->mesh(path);
    const auto &materials = part.geometry.mesh->materials;
    for (auto &rule : part.rules) {
      int match = 0;
      for (std::size_t i = 0; i < materials.size(); ++i) {
        if (key(materials[i].name) == rule.target &&
            match++ == rule.occurrence) {
          rule.index = i;
          break;
        }
      }
      if (rule.index >= materials.size())
        continue;
      auto &b = rule.binding;
      const auto resolve = [&](auto &slot) {
        if (slot.empty())
          return;
        const auto resolved = cache->texture(path, slot);
        if (resolved.empty())
          part.missing_textures.push_back(slot);
        slot = resolved;
      };
      for (auto *slot : {&b.light_map, &b.night_map, &b.environment,
                         &b.environment_mask, &b.bump_map, &b.transparency})
        resolve(*slot);
      for (auto &entry : rule.extra_lights)
        resolve(entry.first);
    }
    for (const auto index : part.geometry.unresolved) {
      const bool dynamic = std::any_of(
          part.rules.begin(), part.rules.end(), [index](const MaterialRule &r) {
            return r.index == index &&
                   (r.binding.text_index >= 0 || r.binding.script_index >= 0 ||
                    !r.binding.texture_variable.empty());
          });
      if (!dynamic) {
        part.missing_textures.push_back(platform::path(materials[index].name));
        cache->warn(path.parent_path().string() + ": missing texture " +
                    materials[index].name);
      }
    }
    // Scenery and AI rolling stock can have a same-stem companion
    // under Night even without an explicit material command.
    const auto ext = key(info.source.extension().string());
    if (ext == ".sco" || ext == ".ovh") {
      for (auto &rule : part.rules)
        rule.scenery_night = rule.state == 1 &&
                             rule.selector == "nightlighta" &&
                             !rule.binding.night_map.empty();
      for (std::size_t i = 0; i < materials.size(); ++i) {
        const auto &base = materials[i].texture;
        if (base.empty())
          continue;
        if (std::any_of(part.rules.begin(), part.rules.end(),
                        [i](const MaterialRule &rule) {
                          return rule.index == i &&
                                 (!rule.binding.night_map.empty() ||
                                  rule.binding.text_index >= 0 ||
                                  rule.binding.script_index >= 0 ||
                                  !rule.binding.texture_variable.empty());
                        }))
          continue;
        auto night = cache->texture_variant(base, "Night");
        if (night.empty())
          continue;
        auto &rule = part.rules.emplace_back();
        rule.index = i;
        rule.binding.night_map = std::move(night);
      }
    }
    // Only an immutable, ordinary scenery part with no material rules or
    // livery can safely use an independently reordered index sequence.
    // Other users of this file retain the original triangle order.
    if (part.geometry.imported_rigid && ext == ".sco" && !info.surface &&
        !info.tree && !info.editor_only && !info.helper_arrow &&
        changes.empty() &&
        (info.render_stage == RenderStage::Scenery1 ||
         info.render_stage == RenderStage::Scenery2 ||
         info.render_stage == RenderStage::Scenery3 ||
         info.render_stage == RenderStage::Scenery4) &&
        part.rules.empty() && part.animations.empty() && !part.parent &&
        part.visible.empty() && part.event.empty() &&
        part.geometry.mesh->indices.size() >= 96 &&
        std::all_of(materials.begin(), materials.end(), [](const Material &m) {
          return !m.blend && !m.alpha_test && m.diffuse[3] == 1.f;
        })) {
      if (cache->optimization == MeshOptimization::OpaqueCache)
        part.geometry.mesh = cache->opaque_mesh(part.geometry.mesh);
      if (info.lod_thresholds.empty() && !info.scenery_updates)
        part.geometry.lods = cache->mesh_lods(part.geometry.mesh);
    }
  } catch (const std::exception &e) {
    part.geometry = {};
    ++failed;
    cache->warn(info.source.string() + ": " + e.what());
  }
}

// Resolve the visible LOD and all animation ancestors before loading meshes.
// Parent indices precede their children. Pose history is caller-owned so
// different vehicles sharing this model advance independently.
std::vector<Instance> ModelData::sample(const Numbers &vars, float screen_ratio,
                                        View view, std::vector<float> *history,
                                        float dt, int frame,
                                        std::vector<std::size_t> *sources,
                                        std::vector<Mat4> *transforms_only,
                                        bool route_marker) {
  const auto lod = info.lod_index(screen_ratio);
  if (info.editor_only && !info.tree && !route_marker)
    return {};
  std::lock_guard lock(mutex);
  part_use.assign(parts.size(), PartUse::Hidden);
  std::size_t visible_count = 0;
  // Walk backwards so an attached visible mesh marks every earlier parent.
  for (std::size_t i = parts.size(); i-- != 0;) {
    const auto &p = parts[i];
    if (!p.excluded && (p.lod < 0 || static_cast<std::size_t>(p.lod) == lod) &&
        (!p.view ||
         (static_cast<unsigned>(p.view) & static_cast<unsigned>(view))) &&
        (p.visible.empty() || std::nearbyint(value(vars, p.visible)) ==
                                  static_cast<float>(p.visible_value))) {
      part_use[i] = PartUse::Visible;
      ++visible_count;
    }
    if (part_use[i] != PartUse::Hidden && p.parent &&
        part_use[*p.parent] == PartUse::Hidden)
      part_use[*p.parent] = PartUse::Ancestor;
  }

  part_transforms.assign(parts.size(), Mat4{});
  std::vector<Instance> out;
  if (transforms_only) {
    transforms_only->clear();
    transforms_only->reserve(visible_count);
  } else
    out.reserve(visible_count);
  std::vector<std::size_t> selected;
  // Evaluate parents in declaration order, retaining animation progress
  // even when an LOD or view temporarily hides a part.

  for (std::size_t i = 0; i < parts.size(); ++i) {
    auto &p = parts[i];
    const bool needed = part_use[i] != PartUse::Hidden;
    if (needed)
      prepare(p);
    auto &transform = part_transforms[i];
    for (const auto &a : p.animations) {
      if (!needed && !history)
        continue;
      const float amount = sample_animation(a, vars, history, dt);
      if (amount == 0 || !needed)
        continue;
      try {
        transform = animate(a, amount, p.geometry.origin) * transform;
      } catch (const std::runtime_error &e) {
        cache->warn(info.source.string() + ": " + p.filename.string() + ": " +
                    e.what());
      }
    }
    if (needed && p.parent)
      transform = part_transforms[*p.parent] * transform;
    if (part_use[i] != PartUse::Visible || !p.geometry.mesh ||
        p.geometry.mesh->indices.empty())
      continue;
    if (transforms_only) {
      transforms_only->push_back(transform);
      continue;
    }
    if (sources)
      sources->push_back(i);
    auto &instance = out.emplace_back();
    instance.mesh = p.geometry.mesh;
    instance.lods = p.geometry.lods;
    instance.authored = true;
    if (frame >= 0 && human.linked && p.geometry.skin && !p.bones.empty()) {
      auto &cached = p.poses[frame];
      if (!cached)
        cached = pose_mesh(info, human, p, frame);
      instance.mesh = cached;
    }
    instance.mouse_event = p.event;
    instance.transform = transform;
    // A selected [matl_item] snapshots the base state at its definition.
    // Later edits to the base do not retroactively modify the snapshot.
    selected.clear();
    for (const auto &rule : p.rules) {
      if (std::ranges::contains(selected, rule.index))
        continue;
      if (!rule.selector.empty() && rule.state > 0) {
        // A static tile is sampled once, often during daylight.
        // Defer the scenery night mask to the renderer so a change
        // of clock does not require rebuilding all the tile meshes.
        // Other changes in the item still require explicit selection.
        if (rule.scenery_night && !vars.contains(rule.selector)) {
          MaterialRule deferred;
          deferred.index = rule.index;
          deferred.binding.night_map = rule.binding.night_map;
          apply(deferred, instance, vars, info.night_mode);
          continue;
        }
        if (std::nearbyint(value(vars, rule.selector)) !=
            static_cast<float>(rule.state))
          continue;
        selected.push_back(rule.index);
      }
      apply(rule, instance, vars, info.night_mode);
    }
  }
  return out;
}

std::vector<Light> ModelData::lights(const Numbers &vars, float ratio,
                                     View view) {
  const auto lod = info.lod_index(ratio);
  if (info.editor_only || attachments.empty())
    return {};
  std::lock_guard lock(mutex);
  std::vector<Light> result;
  result.reserve(attachments.size());
  for (const auto &attached : attachments) {
    if (attached.lod >= 0 && static_cast<std::size_t>(attached.lod) != lod)
      continue;
    if (attached.part) {
      const auto &owner = parts[*attached.part];
      if (owner.excluded || (owner.view && !(static_cast<unsigned>(owner.view) &
                                             static_cast<unsigned>(view))))
        continue;
    }
    auto &lamp = result.emplace_back(attached.light);
    if (!lamp.variable.empty()) {
      const float fallback = lamp.variable == "1" ? 1.f : 0.f;
      lamp.intensity *= std::max(0.f, value(vars, lamp.variable, fallback));
    }
    Mat4 transform;
    for (auto owner = attached.part; owner; owner = parts[*owner].parent) {
      auto &p = parts[*owner];
      for (const auto &a : p.animations) {
        const auto amount = sample_animation(a, vars, nullptr, 0);
        if (amount == 0)
          continue;
        if (a.mesh_origin)
          prepare(p);
        try {
          transform = animate(a, amount, p.geometry.origin) * transform;
        } catch (const std::runtime_error &e) {
          cache->warn(info.source.string() + ": " + e.what());
        }
      }
    }
    lamp.position = transform.point(lamp.position);
    lamp.direction =
        normalized(transform.vector(lamp.direction), lamp.direction);
    lamp.up = normalized(transform.vector(lamp.up), lamp.up);
  }
  return result;
}

} // namespace openbus::assets::detail

namespace openbus::assets {

std::size_t ModelInfo::lod_index(float ratio) const {
  if (!std::isfinite(ratio))
    throw std::invalid_argument("non-finite screen ratio");
  std::size_t level = 0;
  while (level + 1 < lod_thresholds.size() && ratio < lod_thresholds[level])
    ++level;
  return level;
}

BodyExtent body_extent(std::span<const Instance> parts, Point3 size) {
  if (parts.empty())
    return BodyExtent::Empty;
  if (!(size.x > 0 && size.y > 0 && size.z > 0 && std::isfinite(length(size))))
    return BodyExtent::Partial;
  bool first = true;
  Point3 lo{}, hi{};
  for (const auto &part : parts) {
    if (!part.mesh)
      continue;
    for (const auto &v : part.mesh->vertices) {
      const auto p = part.transform.point(v.position);
      if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
        return BodyExtent::Partial;
      if (first) {
        lo = hi = p;
        first = false;
      } else {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
      }
    }
  }
  if (first)
    return BodyExtent::Empty;
  const auto span = hi - lo;
  // Only mark as fragments when all three axes are short. A narrow but
  // useful instrument panel or one unusually short side remains partial.
  if (span.x < .55f * size.x && span.y < .30f * size.y &&
      span.z < .45f * size.z)
    return BodyExtent::Fragments;
  if (span.x >= .72f * size.x && span.y >= .72f * size.y &&
      span.z >= .72f * size.z && span.x <= 1.6f * size.x &&
      span.y <= 1.6f * size.y && span.z <= 1.6f * size.z)
    return BodyExtent::Full;
  return BodyExtent::Partial;
}

bool scenery_time(Numbers &vars, const ModelInfo &info, float seconds,
                  unsigned month) {
  if (!info.scenery_updates)
    return true;
  if (!std::isfinite(seconds) || month < 1 || month > 12)
    throw std::invalid_argument("invalid scenery time");
  const bool summer = month > 3 && month < 11;
  vars["sommerhalbjahr"] = summer ? 1.f : 0.f;
  if (!summer && info.summer_only)
    return false;
  float local = std::fmod(seconds, 86400.f);
  if (local < 0)
    local += 86400.f;
  if (info.clock_hands) {
    vars["clock_hand_hour"] = local / 120;
    vars["clock_hand_minute"] = local / 10;
  }
  if (info.escalator_rate != 0) {
    const auto night = vars.find("nightlighta");
    const float phase = night != vars.end() && night->second > 0
                            ? 0.f
                            : local * info.escalator_rate;
    vars["rolltreppe"] = phase - std::floor(phase);
  }
  return true;
}

Model::Model(std::shared_ptr<detail::ModelData> data)
    : data_(std::move(data)) {}
const ModelInfo &Model::info() const { return data_->info; }

std::optional<Bounds> Model::scenery_bounds() const {
  std::call_once(data_->scenery_bounded, [&] {
    std::lock_guard lock(data_->mutex);
    // Script-driven transforms have no guaranteed finite envelope.
    if (std::ranges::any_of(data_->parts, [](const auto &part) {
          return !part.animations.empty();
        }))
      return;
    std::optional<Bounds> bound;
    const auto include = [&](Point3 point) {
      if (!bound)
        bound = Bounds{point, point};
      auto &lo = bound->minimum;
      auto &hi = bound->maximum;
      lo = {std::min(lo.x, point.x), std::min(lo.y, point.y),
            std::min(lo.z, point.z)};
      hi = {std::max(hi.x, point.x), std::max(hi.y, point.y),
            std::max(hi.z, point.z)};
    };
    for (auto &part : data_->parts) {
      if (part.excluded)
        continue;
      data_->prepare(part);
      if (!part.geometry.mesh)
        return;
      for (const auto &vertex : part.geometry.mesh->vertices)
        include(vertex.position);
    }
    for (const auto &attachment : data_->attachments) {
      const auto &light = attachment.light;
      // Scenery map lights affect surfaces within their displayed radius,
      // including when the source is offscreen. Cab-only lights are ignored.
      if (light.kind != LightKind::Map && light.kind != LightKind::Flare)
        continue;
      const float radius =
          light.kind == LightKind::Map
              ? std::clamp(light.radius * 3, 3.f, 55.f)
              : std::abs(light.depth_offset) + std::max(.02f, light.size);
      const Point3 extent{radius, radius, radius};
      include(light.position - extent);
      include(light.position + extent);
    }
    data_->scenery_bound = bound;
  });
  return data_->scenery_bound;
}

bool road_signal_flash(float seconds) {
  return std::fmod(std::max(0.f, seconds), .75f) < .375f;
}

Numbers road_signal_variables(int phase, float seconds) {
  const bool flash = road_signal_flash(seconds);
  return {{"main_red", phase >= 0 && phase <= 5 ? 1.f : 0.f},
          {"main_yellow", ((phase >= 3 && phase <= 5) ||
                           (phase == 8 && flash) || (phase >= 9 && phase <= 11))
                              ? 1.f
                              : 0.f},
          {"main_green", phase == 6 || phase == 7 ? 1.f : 0.f},
          {"supp_green", phase == 1 || phase == 4 || phase == 7 ? 1.f : 0.f}};
}

std::vector<Dependency> Model::dependencies() const {
  using Kind = Dependency::Kind;
  using State = Dependency::State;
  using Path = std::filesystem::path;
  std::lock_guard lock(data_->mutex);
  std::set<std::tuple<Kind, State, Path>> unique;
  const auto texture = [&](const Path &path) {
    if (!path.empty())
      unique.emplace(Kind::Texture, State::Available, path);
  };
  for (auto &part : data_->parts) {
    if (part.excluded)
      continue;
    data_->prepare(part);
    const auto &mesh = part.geometry.mesh;
    if (!part.filename.empty()) {
      const auto path = data_->cache->content.find(part.folder, part.filename);
      if (path.empty())
        unique.emplace(Kind::Mesh, State::Missing, part.filename);
      else
        unique.emplace(Kind::Mesh, mesh ? State::Available : State::Unreadable,
                       path);
    }
    for (const auto &name : part.missing_textures)
      unique.emplace(Kind::Texture, State::Missing, name);
    if (!mesh)
      continue;
    for (const auto &mat : mesh->materials)
      texture(mat.texture);
    for (const auto &rule : part.rules) {
      if (rule.index >= mesh->materials.size())
        continue;
      const auto &b = rule.binding;
      for (const auto *slot :
           {&b.light_map, &b.night_map, &b.environment, &b.environment_mask,
            &b.bump_map, &b.transparency})
        texture(*slot);
      for (const auto &entry : rule.extra_lights)
        texture(entry.first);
    }
  }
  for (const auto &attachment : data_->attachments)
    texture(attachment.light.texture);
  std::vector<Dependency> result;
  result.reserve(unique.size());
  for (const auto &[kind, state, path] : unique)
    result.push_back({kind, state, path});
  return result;
}

std::optional<HumanRig> Model::human_rig(float screen_ratio) const {
  if (!data_->human.linked)
    return {};
  std::vector<std::size_t> sources;
  auto instances =
      data_->sample({}, screen_ratio, View::AI, nullptr, 0, -1, &sources);
  HumanRig rig{data_->human, {}};
  rig.parts.reserve(instances.size());
  std::lock_guard lock(data_->mutex);
  for (std::size_t i = 0; i < instances.size(); ++i) {
    const auto &part = data_->parts[sources[i]];
    rig.parts.push_back(
        {std::move(instances[i]), part.bones, part.geometry.skin});
  }
  return rig;
}

std::size_t Model::failed_mesh_count() const {
  std::lock_guard lock(data_->mutex);
  return data_->failed;
}

std::vector<Instance> Model::instances(const Numbers &vars, float screen_ratio,
                                       View view) const {
  return data_->sample(vars, screen_ratio, view);
}

std::vector<Instance> Model::route_marker_instances() const {
  if (!info().helper_arrow)
    return {};
  return data_->sample({}, 1, View::Exterior, nullptr, 0, -1, nullptr, nullptr,
                       true);
}

std::optional<std::vector<Instance>>
Model::road_instances(InstanceLayout &pose, const Numbers &vars, float ratio,
                      View fallback) const {
  return sample_instances(pose, vars, ratio, View::AI, fallback, nullptr, 0);
}

std::optional<std::vector<Instance>>
Model::animated_instances(InstanceLayout &layout, Pose &pose, float dt,
                          const Numbers &vars, float ratio, View view) const {
  prepare_pose(pose, dt);
  return sample_instances(layout, vars, ratio, view, {}, &pose.previous_, dt);
}

// Missing selectors and zero values can choose different material rules.
static bool update_channels(
    std::vector<std::pair<std::string, std::optional<float>>> &channels,
    const Numbers &vars) {
  bool changed = false;
  for (auto &[name, last] : channels) {
    const auto found = vars.find(name);
    const auto current =
        found == vars.end() ? std::nullopt : std::optional{found->second};
    changed |= current != last;
    last = current;
  }
  return changed;
}

std::optional<std::vector<Instance>>
Model::sample_instances(InstanceLayout &pose, const Numbers &vars, float ratio,
                        View view, std::optional<View> fallback,
                        std::vector<float> *history, float dt) const {
  if (pose.owner.lock() != data_) {
    pose = {};
    // Mirror the inputs to part selection and apply(). Animation-only
    // channels affect the pose and can change on every interpolated frame.
    std::set<std::string> channels;
    std::lock_guard lock(data_->mutex);
    for (const auto &part : data_->parts) {
      pose.animated |= !part.animations.empty();
      part.each_layout_input([&](const auto &name) { channels.insert(name); });
    }
    for (const auto &channel : channels)
      if (!channel.empty())
        pose.channels.emplace_back(channel, std::nullopt);
    pose.owner = data_;
  }
  const auto lod = info().lod_index(ratio);
  bool changed =
      pose.lod != lod || pose.view != view || pose.fallback_view != fallback;
  changed |= update_channels(pose.channels, vars);
  if (!changed) {
    if (pose.animated && (history || !pose.poses.empty()))
      data_->sample(vars, pose.fallback ? 1.f : ratio,
                    pose.fallback ? *fallback : view, history, dt, -1, nullptr,
                    &pose.poses);
    return std::nullopt;
  }
  pose.lod.reset();
  auto parts = data_->sample(vars, ratio, view, history, dt);
  pose.view = view;
  pose.fallback = fallback && parts.empty();
  pose.fallback_view = fallback;
  if (pose.fallback)
    parts = instances(vars, 1, *fallback);
  pose.poses.clear();
  for (const auto &part : parts)
    pose.poses.push_back(part.transform);
  pose.lod = lod;
  return parts;
}

std::vector<Light> Model::lights(const Numbers &vars, float screen_ratio,
                                 View view) const {
  return data_->lights(vars, screen_ratio, view);
}

std::span<const Light> Model::sample_lights(LightLayout &layout,
                                            const Numbers &vars, float ratio,
                                            View view) const {
  if (layout.owner.lock() != data_) {
    layout = {};
    std::set<std::string> names;
    std::lock_guard lock(data_->mutex);
    for (const auto &attached : data_->attachments) {
      names.insert(attached.light.variable);
      for (auto owner = attached.part; owner;
           owner = data_->parts[*owner].parent)
        for (const auto &animation : data_->parts[*owner].animations)
          names.insert(animation.variable);
    }
    for (const auto &name : names)
      if (!name.empty())
        layout.channels.emplace_back(name, std::nullopt);
    layout.owner = data_;
  }
  const auto lod = info().lod_index(ratio);
  if (update_channels(layout.channels, vars) || layout.lod != lod ||
      layout.view != view) {
    layout.lod.reset();
    layout.lamps = data_->lights(vars, ratio, view);
    layout.view = view;
    layout.lod = lod;
  }
  return layout.lamps;
}

void Model::prepare_pose(Pose &pose, float dt_seconds) const {
  if (!(dt_seconds >= 0) || !std::isfinite(dt_seconds))
    throw std::invalid_argument("invalid animation step");
  if (pose.owner_.lock() != data_) {
    pose.owner_ = data_;
    pose.previous_.assign(data_->slots, 0);
  }
}

std::vector<Instance> Model::animate(Pose &pose, float dt_seconds,
                                     const Numbers &vars, float screen_ratio,
                                     View view) const {
  prepare_pose(pose, dt_seconds);
  return data_->sample(vars, screen_ratio, view, &pose.previous_, dt_seconds);
}

std::vector<Instance> Model::walk(float cycle, float screen_ratio) const {
  if (!std::isfinite(cycle))
    throw std::invalid_argument("invalid walk cycle");
  const auto phase = cycle - std::floor(cycle);
  const auto frame =
      static_cast<int>(phase * detail::phase_count + .5f) % detail::phase_count;
  return data_->sample({}, screen_ratio, View::AI, nullptr, 0, frame);
}

std::vector<Instance> Model::standing(float screen_ratio) const {
  return data_->sample({}, screen_ratio, View::AI, nullptr, 0,
                       detail::standing_frame);
}

std::vector<Instance> Model::seated(float screen_ratio) const {
  return data_->sample({}, screen_ratio, View::AI, nullptr, 0,
                       detail::seated_frame);
}

} // namespace openbus::assets
