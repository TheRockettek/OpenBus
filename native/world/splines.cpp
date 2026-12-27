#include "detail.hpp"

#include <algorithm>
#include <stdexcept>

namespace openbus::world::detail {
namespace {

Id sections(const Spline &s) {
  // A three-metre sampling interval, further reduced for turns or changes
  // of grade. The same sample stations drive meshes and contact surfaces.
  float turn = s.radius != 0 ? std::abs(s.length / s.radius) : 0;
  float slope = std::abs(s.grade_start - s.grade_end);
  if (s.delta_height) {
    const float middle = s.grade(s.length / 2);
    slope = std::abs(s.grade_start - middle) + std::abs(middle - s.grade_end);
  }
  const float count =
      std::max({1.0f, s.length / 3, turn / 0.06f, slope / 0.015f});
  if (!(count <= 32768))
    throw std::length_error("spline requires too many subdivisions");
  return static_cast<Id>(std::ceil(count));
}

float station(const Spline &s, float x, float fraction) {
  return fraction * s.length +
         x * std::lerp(s.skew_start, s.skew_end, fraction);
}

void add_path(Tile &tile, const PathDefinition &definition, const Rules &rules,
              int index, const Spline &s, const Instance *object = nullptr) {
  if (tile.paths.size() >= 100000)
    throw std::length_error("too many paths");
  auto &p = tile.paths.emplace_back();
  p.object_id = object ? object->id : s.id;
  p.spline = !object;
  p.index = index;
  p.width = definition.width;
  p.kind = definition.kind;
  p.direction = definition.direction;
  p.blinker = definition.blinker;
  p.signal = definition.signal;
  p.cant_start = s.cant_start + definition.cant;
  p.cant_end = s.cant_end + definition.cant;
  if (s.mirror && (p.direction == 0 || p.direction == 1))
    p.direction = 1 - p.direction;
  for (const auto &entry : rules) {
    if (entry.index != index)
      continue;
    std::erase_if(p.rules, [&](const Rule &r) {
      return r.type == entry.rule.type && r.group == entry.rule.group;
    });
    if (!entry.remove)
      p.rules.push_back(entry.rule);
  }
  const float x = s.mirror ? -definition.x : definition.x;
  const Id count = sections(s);
  p.points.reserve(count + 1);
  for (Id i = 0; i <= count; ++i) {
    Point3 q = s.point(x, definition.y, float(i) / float(count) * s.length);
    p.points.push_back(object ? object->transform.point(q) : q);
  }
}

void triangle(Mesh &mesh, Id a, Id b, Id c, bool mirror) {
  if (mirror)
    std::swap(b, c);
  auto &x = mesh.vertices[a];
  auto &y = mesh.vertices[b];
  auto &z = mesh.vertices[c];
  Point3 n = cross(y.position - x.position, z.position - x.position);
  x.normal += n;
  y.normal += n;
  z.normal += n;
  mesh.indices.insert(mesh.indices.end(), {a, b, c});
}

struct Patch {
  float start{}, end{};
  float v0{}, v1{};
};

// A texture atlas strip has one entry for every adjacent letter pair. Choose a
// compatible weighted successor. This seed is private to each spline, so
// loading surrounding tiles in a different order does not alter the selected
// sequence.
std::vector<Patch> patches(const Texture &texture, const Spline &spline) {
  if (texture.chain.empty())
    return {{0, 1, 0, 1}};
  float repeat =
      std::max(1.0f, std::round(spline.length / texture.patch_length));
  if (!(repeat <= 32768))
    throw std::length_error("too many texture patches");
  const auto n = static_cast<Id>(repeat),
             count = static_cast<Id>(texture.weights.size());
  struct Choice {
    Id from, to, cumulative;
  };
  std::vector<Choice> options;
  std::vector<Patch> out;
  char state = texture.chain.front();
  Id random = spline.id;
  for (Id i = 0; i < n; ++i) {
    Id total = 0;
    options.clear();
    for (Id j = 0; j < count; ++j) {
      Id weight = static_cast<Id>(std::clamp(texture.weights[j] - '0', 0, 9));
      if (!weight)
        continue;
      if (texture.chain[j] == state)
        options.push_back({j, j + 1, total += weight});
      if (texture.reversible[j] == '1' && texture.chain[j + 1] == state)
        options.push_back({j + 1, j, total += weight});
    }
    if (options.empty())
      options.push_back({0, 1, ++total});
    random = random * 1664525u + 1013904223u;
    const Id pick = (random >> 8) % total;
    const auto &choice =
        *std::find_if(options.begin(), options.end(),
                      [pick](Choice c) { return c.cumulative > pick; });
    state = texture.chain[choice.to];
    out.push_back({float(i) / repeat, float(i + 1) / repeat,
                   float(choice.from) / float(count),
                   float(choice.to) / float(count)});
  }
  return out;
}

void strip(Mesh &mesh, const Spline &s, const Profile &profile,
           const Texture &tex, Id material, Id count) {
  if (profile.points.size() < 2)
    return;
  const auto start_index = static_cast<Id>(mesh.indices.size());
  const auto start_vertex = static_cast<Id>(mesh.vertices.size());
  const auto width = static_cast<Id>(profile.points.size());
  const auto sequence = patches(tex, s);
  const auto steps = (count + static_cast<Id>(sequence.size()) - 1) /
                     static_cast<Id>(sequence.size());
  if (mesh.vertices.size() +
          std::uint64_t(width) * (steps + 1) * sequence.size() >
      4'000'000)
    throw std::length_error("too many spline vertices");
  for (const auto &patch : sequence) {
    for (Id i = 0; i <= steps; ++i) {
      float t = float(i) / float(steps),
            fraction = std::lerp(patch.start, patch.end, t);
      for (const auto &p : profile.points) {
        float x = s.mirror ? -p.x : p.x;
        float d = station(s, x, fraction);
        float v = tex.scale_by_length ? fraction * p.v_per_m
                                      : (d + s.start_z) * p.v_per_m;
        if (!tex.chain.empty())
          v = std::lerp(patch.v0, patch.v1, t);
        mesh.vertices.push_back(
            {s.point(x, p.y, d), {}, p.u, s.mirror ? -v : v});
      }
      if (i == 0)
        continue;
      const auto row = static_cast<Id>(mesh.vertices.size()) - width;
      for (Id j = 1; j < width; ++j) {
        const auto a = row + j - 1 - width, b = row + j - 1;
        triangle(mesh, a, b, b + 1, s.mirror);
        triangle(mesh, a, b + 1, a + 1, s.mirror);
      }
    }
  }
  for (std::size_t i = start_vertex; i < mesh.vertices.size(); ++i) {
    auto &v = mesh.vertices[i];
    v.normal = normalized(v.normal, {0, 1, 0});
  }
  const auto n = static_cast<Id>(mesh.indices.size()) - start_index;
  if (!mesh.parts.empty() && mesh.parts.back().material == material)
    mesh.parts.back().index_count += n;
  else
    mesh.parts.push_back({start_index, n, material});
}

void contact_strip(SurfaceIndex &surfaces, const Spline &s,
                   const HeightProfile &h, Id count) {
  const float left = s.mirror ? -h.left : h.left;
  const float right = s.mirror ? -h.right : h.right;
  Point3 a{}, b{};
  for (Id i = 0; i <= count; ++i) {
    const float t = float(i) / float(count);
    const auto c = s.point(left, h.y_left, station(s, left, t));
    const auto d = s.point(right, h.y_right, station(s, right, t));
    if (i) {
      surfaces.add(a, c, d);
      surfaces.add(a, d, b);
    }
    a = c;
    b = d;
  }
}

bool supported(const SplineDefinition &def, float x, float y) {
  return std::any_of(
      def.heights.begin(), def.heights.end(), [&](const HeightProfile &h) {
        if (x < std::min(h.left, h.right) || x > std::max(h.left, h.right) ||
            h.left == h.right)
          return false;
        return std::abs(std::lerp(h.y_left, h.y_right,
                                  (x - h.left) / (h.right - h.left)) -
                        y) < .12f;
      });
}

// Match a separate routing object's lanes to the actual visual surface.
// Require two separated, parallel, same-height sections inside the strip.
bool aligned(const Spline &s, const HeightProfile &span,
             const std::vector<const Path *> &lanes) {
  const float sign = s.mirror ? -1.f : 1.f;
  const float left = span.left * sign, right = span.right * sign;
  const auto centre = [&](float t) {
    return (s.point(left, span.y_left, station(s, left, t)) +
            s.point(right, span.y_right, station(s, right, t))) *
           .5f;
  };
  const float half = std::abs(right - left) * .5f;
  for (const auto t : {.25f, .75f}) {
    const auto mid = centre(t);
    const auto dir = normalized(centre(t + .01f) - centre(t - .01f));
    bool found = false;
    for (const auto *lane : lanes) {
      if (lane->width < 1)
        continue;
      for (std::size_t i = 1; i < lane->points.size(); ++i) {
        const auto a = lane->points[i - 1], d = lane->points[i] - a;
        const float run = dot(d, dir);
        if (std::abs(run) < .001f || run * run < .98f * .98f * dot(d, d))
          continue;
        const float u = dot(mid - a, dir) / run;
        if (u < -.001f || u > 1.001f)
          continue;
        const auto delta = a + d * u - mid;
        if (std::abs(delta.y) > .06f || dot(delta, delta) > half * half)
          continue;
        found = true;
        break;
      }
      if (found)
        break;
    }
    if (!found)
      return false;
  }
  return true;
}

} // namespace

// Some expanded road profiles retain the height intervals of a narrower
// street. Fill only a missing visible span corroborated by motor traffic.
// Keep all original contact triangles so stacked levels remain available.
void supplement_decks(Tile &tile, const Spline &s, const SplineDefinition &def,
                      const std::vector<const Path *> &external) {
  if (def.heights.empty() || (def.paths.empty() && external.empty()))
    return;
  for (const auto &profile : def.profiles) {
    const auto &material = def.textures.at(profile.texture).material;
    // Streets with an explicit local traffic layout can use blended
    // asphalt. Require solid strips for independent routing helpers.
    if (!external.empty() && (material.alpha_test || material.blend))
      continue;
    for (std::size_t j = 1; j < profile.points.size(); ++j) {
      const auto a = profile.points[j - 1], b = profile.points[j];
      const float width = std::abs(b.x - a.x);
      if (width < 1.8f || width > 22 || std::abs(b.y - a.y) > .12f)
        continue;
      if (supported(def, std::lerp(a.x, b.x, .1f), std::lerp(a.y, b.y, .1f)) &&
          supported(def, std::lerp(a.x, b.x, .5f), std::lerp(a.y, b.y, .5f)) &&
          supported(def, std::lerp(a.x, b.x, .9f), std::lerp(a.y, b.y, .9f)))
        continue;
      const HeightProfile span{a.x, b.x, a.y, b.y};
      const auto motor = [&](const PathDefinition &p) {
        if (p.kind != 0 || p.width < 1)
          return false;
        const auto u = (p.x - a.x) / (b.x - a.x);
        return u >= 0 && u <= 1 &&
               std::abs(std::lerp(a.y, b.y, u) - p.y) < .12f;
      };
      if (std::any_of(def.paths.begin(), def.paths.end(), motor) ||
          (!external.empty() && aligned(s, span, external)))
        contact_strip(tile.surfaces, s, span, sections(s));
    }
  }
}

void append_spline(Tile &tile, const Spline &s,
                   const SplineDefinition &definition, const Rules &rules) {
  int index = 0;
  for (const auto &p : definition.paths)
    add_path(tile, p, rules, index++, s);
  if (s.editor_only)
    return;
  const Id count = sections(s);
  auto &mesh = tile.roads;
  const auto first_material = static_cast<Id>(mesh.materials.size());
  for (const auto &texture : definition.textures)
    mesh.materials.push_back(texture.material);
  for (const auto &profile : definition.profiles) {
    strip(mesh, s, profile, definition.textures.at(profile.texture),
          first_material + static_cast<Id>(profile.texture), count);
  }
  for (const auto &height : definition.heights)
    contact_strip(tile.surfaces, s, height, count);
  supplement_decks(tile, s, definition);
}

void append_paths(Tile &tile, const Instance &object,
                  const ObjectDefinition &definition, const Rules &rules) {
  int index = 0;
  const auto first_path = tile.paths.size();
  const auto origin = object.transform.point({});
  for (const auto &p : definition.paths) {
    add_path(tile, p, rules, index++, p.shape, &object);
    // A few junctions contain a very short isolated arc kilometres
    // from the object. Keep path numbers stable for rules and services.
    // A long connector or a transformed coordinate near the tile is
    // deliberately eligible for the usual bounds and contact checks.
    if (!object.surface || p.shape.length >= 8 || (p.kind != 0 && p.kind != 1))
      continue;
    const auto &lane = tile.paths.back();
    const auto distant = [&](Point3 q) {
      return std::hypot(q.x - origin.x, q.z - origin.z) > 4096 &&
             std::hypot(q.x, q.z) > 4096;
    };
    if (!std::all_of(lane.points.begin(), lane.points.end(), distant))
      continue;
    tile.warnings.push_back("Distant isolated junction path " +
                            std::to_string(object.id) + ":" +
                            std::to_string(lane.index) + " skipped");
    tile.paths.pop_back();
  }
  if (!definition.signals.lights.empty()) {
    auto &group = tile.signals.emplace_back(definition.signals);
    group.object_id = object.id;
    // A lift bridge can repeat a short road-open interval until a
    // vessel calls for passage. Some maps encode the water route as
    // lower motor lanes with zero traffic density. Without a vessel
    // request, do not run the bridge's lifting cycle on a timer.
    for (const auto &rewind : definition.rewinds) {
      // Demand-based night programs can use a hidden, disabled
      // lane below an ordinary junction. Restrict this case to
      // a pair of complementary heads and a single rewind.
      if (group.idle || group.lights.size() != 2 ||
          definition.rewinds.size() != 1 || rewind.at > group.period ||
          std::size_t(rewind.signal) >= group.lights.size())
        continue;
      bool disabled = true;
      float high = -1e6f, low = -1e6f;
      for (auto i = first_path; i < tile.paths.size(); ++i) {
        const auto &path = tile.paths[i];
        if (path.signal < 0 || path.points.empty())
          continue;
        if (path.signal == rewind.signal) {
          disabled &= path.kind == 0 &&
                      std::any_of(path.rules.begin(), path.rules.end(),
                                  [](const Rule &r) {
                                    return r.group == 0 &&
                                           r.type == "trafficdensity" &&
                                           r.value == 0;
                                  });
          low = std::max(low, path.points.front().y);
        } else if (path.kind == 0)
          high = std::max(high, path.points.front().y);
      }
      if (disabled && low > -1e6f && high - low > 4)
        group.idle = rewind.destination;
    }
  }
}

void append_approach(Tile &tile, const Instance &object,
                     const SplineHelper &helper,
                     const SplineDefinition &definition) {
  // Width at an intersection mouth comes from the matching surface profile
  // (including parking strips and shoulders), not simply the vehicle width.
  float left = 0, right = 0, outer_left = 0, outer_right = 0, y = 0;
  bool found = false;
  for (const auto &p : definition.paths) {
    if (p.kind != 0)
      continue;
    left = std::min(left, p.x - 0.5f * p.width);
    right = std::max(right, p.x + 0.5f * p.width);
    y = p.y;
    found = true;
  }
  if (!found)
    return;
  for (auto &h : definition.heights) {
    if (std::abs(h.y_left - y) < 0.06f && std::abs(h.y_right - y) < 0.06f) {
      left = std::min(left, h.left);
      right = std::max(right, h.right);
    }
    outer_left = std::min(outer_left, h.left);
    outer_right = std::max(outer_right, h.right);
  }
  auto outward =
      object.transform.vector(pose(helper.heading, 0, 0).vector({0, 0, 1}));
  tile.approaches.push_back(
      {object.id, object.transform.point(helper.position + Point3{0, y, 0}),
       outward, left, right, std::min(left, outer_left),
       std::max(right, outer_right)});
}

} // namespace openbus::world::detail
