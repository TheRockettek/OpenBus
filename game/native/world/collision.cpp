#include "collision.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>

namespace openbus::world {
namespace {
using Id = std::uint32_t;
using Index = std::size_t;
constexpr float epsilon = 1e-5f;
constexpr float max_coordinate = 1e7f;
constexpr float cell_width = 12;
constexpr std::uint64_t overflow = std::uint64_t{1} << 63;

bool finite(Point3 p) {
  return std::abs(p.x) < max_coordinate && std::abs(p.y) < max_coordinate &&
         std::abs(p.z) < max_coordinate;
}
bool dimensions(Point3 size) {
  return finite(size) && size.x > 0 && size.y > 0 && size.z > 0;
}
Point3 smaller(Point3 a, Point3 b) {
  return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
Point3 larger(Point3 a, Point3 b) {
  return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}
Point3 absolute(Point3 p) {
  return {std::abs(p.x), std::abs(p.y), std::abs(p.z)};
}
int cell(float coordinate) {
  return static_cast<int>(std::floor(coordinate / cell_width));
}
std::uint64_t key(int x, int z) { return (std::uint64_t(Id(x)) << 32) | Id(z); }

struct Bounds {
  Point3 lo, hi;
  bool crosses(const Bounds &b) const {
    return hi.x >= b.lo.x && hi.y >= b.lo.y && hi.z >= b.lo.z &&
           lo.x <= b.hi.x && lo.y <= b.hi.y && lo.z <= b.hi.z;
  }
  template <class F> bool each_cell(F fn) const {
    const int x0 = cell(lo.x), x1 = cell(hi.x), z0 = cell(lo.z),
              z1 = cell(hi.z);
    if (std::int64_t(x1 - x0 + 1) * (z1 - z0 + 1) > 128)
      return false;
    for (int x = x0; x <= x1; ++x)
      for (int z = z0; z <= z1; ++z)
        fn(key(x, z));
    return true;
  }
};

using Basis = std::array<Point3, 3>;
Basis frame(const Mat4 &pose) {
  const auto x = normalized(pose.vector({1, 0, 0}));
  const auto up = normalized(pose.vector({0, 1, 0}));
  const auto z = normalized(cross(x, up));
  if (dot(z, z) < .99f || !finite(pose.point({})))
    throw std::invalid_argument("invalid collision pose");
  return {x, cross(z, x), z};
}
Point3 vector(const Basis &axes, Point3 local) {
  return axes[0] * local.x + axes[1] * local.y + axes[2] * local.z;
}
float extent(const Basis &axes, Point3 half, Point3 direction) {
  return half.x * std::abs(dot(axes[0], direction)) +
         half.y * std::abs(dot(axes[1], direction)) +
         half.z * std::abs(dot(axes[2], direction));
}
Point3 nearest_box(const Basis &axes, Point3 half, Point3 point) {
  return vector(axes, {std::clamp(dot(point, axes[0]), -half.x, half.x),
                       std::clamp(dot(point, axes[1]), -half.y, half.y),
                       std::clamp(dot(point, axes[2]), -half.z, half.z)});
}

// First project to the face. A point outside the triangle belongs to
// the nearest of its three finite edges, including the endpoint regions.
Point3 nearest_face(Point3 u, Point3 v, Point3 n, Point3 point) {
  const auto p = point - n * dot(point, n);
  if (dot(cross(u, p), n) >= 0 && dot(cross(v - u, p - u), n) >= 0 &&
      dot(cross(p, v), n) >= 0)
    return p;
  float best = std::numeric_limits<float>::infinity();
  Point3 result{};
  auto edge = [&](Point3 a, Point3 b) {
    const auto d = b - a;
    const auto q = a + d * std::clamp(dot(p - a, d) / dot(d, d), 0.f, 1.f);
    const float gap = dot(p - q, p - q);
    if (gap < best) {
      best = gap;
      result = q;
    }
  };
  edge({}, u);
  edge(u, v);
  edge(v, {});
  return result;
}

// A box stores three unit axes and positive half-extents. A mesh face
// stores the two edges from vertex A and its unit face normal.
struct Shape {
  Point3 origin{};
  Basis axes;
  Point3 half{};
  Bounds bounds;
  Id id{};
  ContactKind kind = ContactKind::scenery;
  bool face() const { return half.x == 0; }
  Point3 closest(Point3 point) const {
    return face() ? nearest_face(axes[0], axes[1], axes[2], point)
                  : nearest_box(axes, half, point);
  }
};

Shape box(Id id, ContactKind kind, const Mat4 &pose, Point3 size,
          Point3 centre) {
  Shape shape;
  shape.origin = pose.point(centre);
  shape.axes = frame(pose);
  shape.half = size * .5f;
  shape.id = id;
  shape.kind = kind;
  const auto radius = vector({absolute(shape.axes[0]), absolute(shape.axes[1]),
                              absolute(shape.axes[2])},
                             shape.half);
  shape.bounds = {shape.origin - radius, shape.origin + radius};
  return shape;
}

// The bus origin moves linearly. Its axes and centre offset rotate together
// about the shortest world-space rotation between the endpoint frames.
struct Sweep {
  Point3 origin, travel, centre, half, axis{};
  Basis first;
  float angle{}, angular_bound{};
  Bounds bounds;
  Sweep(const Mat4 &from, const Mat4 &to, Point3 size, Point3 local)
      : origin(from.point({})), travel(to.point({}) - origin), centre(local),
        half(size * .5f), first(frame(from)) {
    if (!dimensions(size) || !finite(local))
      throw std::invalid_argument("invalid collision dimensions");
    const auto last = frame(to);
    Point3 v{};
    float trace = 0;
    for (Index i = 0; i < 3; ++i) {
      v += cross(first[i], last[i]);
      trace += dot(first[i], last[i]);
    }
    const float sine = length(v) * .5f;
    const float cosine = std::clamp((trace - 1) * .5f, -1.f, 1.f);
    angle = std::atan2(sine, cosine);
    if (sine > 1e-6f)
      axis = normalized(v);
    else if (cosine < 0) {
      // At a half turn the cross products vanish. One of the
      // corresponding axis sums still points along the rotation.
      for (Index i = 0; i < 3; ++i) {
        const auto sum = first[i] + last[i];
        if (dot(sum, sum) > dot(axis, axis))
          axis = sum;
      }
      axis = normalized(axis, {0, 1, 0});
    } else
      angle = 0;
    const float radius = length(absolute(local) + half);
    angular_bound = angle * radius;
    const Point3 margin{radius, radius, radius};
    bounds = {smaller(origin, origin + travel) - margin,
              larger(origin, origin + travel) + margin};
  }
  Basis orientation(float t) const {
    if (angle == 0 || t == 0)
      return first;
    const auto rotation = Mat4::rotation(axis, angle * t);
    return {rotation.vector(first[0]), rotation.vector(first[1]),
            rotation.vector(first[2])};
  }
};

struct Separation {
  Point3 normal{};
  float gap = -std::numeric_limits<float>::infinity();
  float advance{};
};

// Continuous separating-axis test. On any fixed projection the fastest
// possible approach is translation plus |angular displacement| times the
// largest corner radius. A positive gap divided by this bound is a safe
// time advance. For translation alone the bound gives exact entry times.
Separation separation(const Shape &shape, const Sweep &sweep, const Basis &axes,
                      Point3 centre, Point3 travel) {
  Separation result;
  auto test = [&](Point3 axis) {
    const float squared = dot(axis, axis);
    if (squared < 1e-12f)
      return;
    axis = axis / std::sqrt(squared);
    float lo, hi;
    if (shape.face()) {
      const float u = dot(shape.axes[0], axis), v = dot(shape.axes[1], axis);
      lo = std::min({0.f, u, v});
      hi = std::max({0.f, u, v});
    } else {
      hi = extent(shape.axes, shape.half, axis);
      lo = -hi;
    }
    const float point = dot(centre, axis);
    const float radius = extent(axes, sweep.half, axis);
    const float positive = point - radius - hi, negative = lo - point - radius;
    const float gap = std::max(positive, negative);
    const auto normal = positive >= negative ? axis : -axis;
    const float closing = -dot(travel, normal) + sweep.angular_bound;
    if (gap > epsilon) {
      if (closing <= 0)
        result.advance = std::numeric_limits<float>::infinity();
      else
        result.advance = std::max(result.advance, gap / closing);
    }
    if (gap > result.gap ||
        (gap == result.gap &&
         dot(travel, normal) > dot(travel, result.normal))) {
      result.gap = gap;
      result.normal = normal;
    }
  };
  if (shape.face())
    test(shape.axes[2]);
  else
    for (const auto &axis : shape.axes)
      test(axis);
  for (const auto &axis : axes) {
    test(axis);
    test(cross(axis, shape.axes[0]));
    test(cross(axis, shape.axes[1]));
    test(cross(axis,
               shape.face() ? shape.axes[1] - shape.axes[0] : shape.axes[2]));
  }
  return result;
}

std::optional<Contact> hit(const Sweep &sweep, const Shape &shape,
                           Point3 velocity, float dt, float end) {
  const auto relative = sweep.origin - shape.origin;
  const auto travel = sweep.travel - velocity * dt;
  if (sweep.angle == 0 && dot(travel, travel) < 1e-15f)
    return {};
  float t = 0;
  for (int pass = 0; pass < 80; ++pass) {
    const auto axes = sweep.orientation(t);
    const auto origin = relative + travel * t;
    const auto centre = origin + vector(axes, sweep.centre);
    auto sep = separation(shape, sweep, axes, centre, travel);
    if (sep.gap <= epsilon) {
      const auto target = shape.closest(centre);
      const auto point = shape.closest(
          centre + nearest_box(axes, sweep.half, target - centre));
      const auto displacement =
          travel + cross(sweep.axis * sweep.angle, point - origin);
      // A pre-existing overlap must allow an escape or a parallel
      // slide. A separating or stationary touch is not an impact.
      if (dot(displacement, sep.normal) >= -1e-7f)
        return {};
      return Contact{
          t,        sep.normal, shape.origin + velocity * (dt * t) + point,
          velocity, shape.id,   shape.kind};
    }
    if (!(sep.advance > 0) || t + sep.advance > end + 1e-6f)
      return {};
    const float next = std::min(end, t + sep.advance);
    if (next <= t)
      return {};
    t = next;
  }
  return {};
}

struct Region {
  std::vector<Shape> shapes;
  std::unordered_map<std::uint64_t, std::vector<Id>> cells;
  CollisionStats stats;
  void insert(Shape shape) {
    if (!finite(shape.bounds.lo) || !finite(shape.bounds.hi))
      return;
    if (shapes.size() >= 2'000'000)
      throw std::length_error("excessive collision geometry");
    const auto id = static_cast<Id>(shapes.size());
    if (!shape.bounds.each_cell(
            [&](std::uint64_t key) { cells[key].push_back(id); }))
      cells[overflow].push_back(id);
    if (shape.face())
      ++stats.faces;
    else
      ++stats.boxes;
    shapes.push_back(shape);
  }
  void mesh(const Instance &object, const Mat4 &pose, const Mesh &source) {
    if (source.indices.empty() || source.indices.size() % 3)
      return;
    // A visual fallback must enclose a substantial footprint. Reject
    // flat backdrops and single-sided decorative cards.
    if (object.visual_collision) {
      if (source.vertices.empty())
        return;
      auto lo = source.vertices.front().position, hi = lo;
      unsigned walls = 0;
      for (Index i = 0; i < source.indices.size(); i += 3) {
        const auto a = source.vertices.at(source.indices[i]).position;
        const auto b = source.vertices.at(source.indices[i + 1]).position;
        const auto c = source.vertices.at(source.indices[i + 2]).position;
        lo = smaller(lo, smaller(a, smaller(b, c)));
        hi = larger(hi, larger(a, larger(b, c)));
        const auto n = normalized(cross(b - a, c - a));
        if (std::abs(n.y) > .5f)
          continue;
        if (std::abs(n.x) > std::abs(n.z))
          walls |= n.x > 0 ? 1u : 2u;
        else
          walls |= n.z > 0 ? 4u : 8u;
      }
      if (walls != 15 || hi.y - lo.y < 1.3f ||
          std::min(hi.x - lo.x, hi.z - lo.z) < .4f)
        return;
    }
    const auto before = stats.faces;
    for (Index i = 0; i < source.indices.size(); i += 3) {
      auto point = [&](Index j) {
        return pose.point(source.vertices.at(source.indices[i + j]).position);
      };
      const auto a = point(0), b = point(1), c = point(2);
      const auto u = b - a, v = c - a, n = normalized(cross(u, v));
      if (dot(n, n) < .99f || std::abs(n.y) > .75f)
        continue;
      insert({a,
              {u, v, n},
              {},
              {smaller(a, smaller(b, c)), larger(a, larger(b, c))},
              object.id,
              ContactKind::scenery});
    }
    if (before != stats.faces)
      ++stats.meshes;
  }
};
} // namespace

struct CollisionIndex::Data {
  std::map<Index, Region> regions;
};

CollisionIndex::CollisionIndex() : data(std::make_unique<Data>()) {}
CollisionIndex::~CollisionIndex() = default;
CollisionIndex::CollisionIndex(CollisionIndex &&) noexcept = default;
CollisionIndex &CollisionIndex::operator=(CollisionIndex &&) noexcept = default;

void CollisionIndex::add(const Tile &tile, Point3 origin,
                         const MeshReader &read) {
  if (!finite(origin))
    throw std::invalid_argument("invalid collision tile origin");
  Region region;
  std::map<std::filesystem::path, std::shared_ptr<const Mesh>> meshes;
  for (const auto &object : tile.objects) {
    // Breakaway poles have their own crash mode. A lamp head is an
    // animated attachment, not the solid pole supporting its lights.
    if (object.no_collision || object.editor_only || object.tree ||
        object.surface || object.breakaway || object.signal_head ||
        object.help_arrow || object.carpark_p)
      continue;
    const auto world = Mat4::translation(origin) * object.transform;
    if (dimensions(object.box_size) && finite(object.box_centre)) {
      const auto s = object.box_size;
      if (std::max({s.x, s.y, s.z}) <= .1f)
        continue; // small marker boxes on route plates
      region.insert(box(object.id, ContactKind::scenery, world, object.box_size,
                        object.box_centre));
    } else if (read && !object.collision.empty()) {
      auto [where, fresh] = meshes.try_emplace(object.collision);
      auto &mesh = where->second;
      if (fresh) {
        try {
          mesh = read(object.collision);
        } catch (const std::runtime_error &) {
          mesh.reset();
        }
        if (mesh &&
            (mesh->indices.empty() || mesh->indices.size() % 3 ||
             std::any_of(mesh->indices.begin(), mesh->indices.end(),
                         [&](auto index) {
                           return index >= mesh->vertices.size() ||
                                  !finite(mesh->vertices[index].position);
                         })))
          mesh.reset();
      }
      if (!mesh) {
        ++region.stats.unavailable;
        continue;
      }
      region.mesh(object, world, *mesh);
    }
  }
  data->regions.insert_or_assign(tile.index, std::move(region));
}

void CollisionIndex::add_box(Index tile, Id id, const Mat4 &world, Point3 size,
                             Point3 centre, ContactKind kind) {
  if (!dimensions(size) || !finite(centre))
    throw std::invalid_argument("invalid collision box");
  data->regions[tile].insert(box(id, kind, world, size, centre));
}
void CollisionIndex::remove(Index tile) { data->regions.erase(tile); }
CollisionStats CollisionIndex::stats() const {
  CollisionStats sum;
  sum.tiles = data->regions.size();
  for (const auto &[index, r] : data->regions) {
    sum.boxes += r.stats.boxes;
    sum.meshes += r.stats.meshes;
    sum.faces += r.stats.faces;
    sum.unavailable += r.stats.unavailable;
  }
  return sum;
}

std::optional<Contact> CollisionIndex::sweep(const Mat4 &from, const Mat4 &to,
                                             Point3 size, Point3 centre,
                                             const Traffic *traffic,
                                             float dt) const {
  if (!(dt >= 0 && dt <= 60))
    throw std::invalid_argument("invalid collision interval");
  const Sweep motion(from, to, size, centre);
  std::optional<Contact> nearest;
  auto check = [&](const Shape &shape, Point3 velocity = {}) {
    auto bounds = shape.bounds;
    bounds.lo = smaller(bounds.lo, bounds.lo + velocity * dt);
    bounds.hi = larger(bounds.hi, bounds.hi + velocity * dt);
    if (!motion.bounds.crosses(bounds))
      return;
    const auto contact =
        hit(motion, shape, velocity, dt, nearest ? nearest->fraction : 1);
    if (contact && (!nearest || contact->fraction < nearest->fraction))
      nearest = contact;
  };
  for (const auto &[index, r] : data->regions) {
    auto visit = [&](std::uint64_t cell) {
      const auto it = r.cells.find(cell);
      if (it != r.cells.end())
        for (const auto id : it->second)
          check(r.shapes[id]);
    };
    if (motion.bounds.each_cell(visit))
      visit(overflow);
    else
      for (const auto &shape : r.shapes)
        check(shape);
  }
  if (traffic) {
    for (const auto *actors :
         {&traffic->agents(), &traffic->buses(), &traffic->trains()})
      for (const auto &a : *actors) {
        if (a.kind != 0 && a.kind != 2 && a.kind != 3)
          continue;
        const float height = a.kind == 3 ? 4.f : a.kind == 2 ? 3.7f : 1.55f;
        const auto kind = a.kind == 3   ? ContactKind::train
                          : a.kind == 2 ? ContactKind::bus
                                        : ContactKind::car;
        const auto body =
            box(a.id, kind, a.transform, {a.width, height, a.length},
                {0, height * .5f, 0});
        check(body, a.transform.vector({0, 0, a.speed}));
      }
  }
  return nearest;
}
} // namespace openbus::world
