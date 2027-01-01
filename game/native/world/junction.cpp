#include "detail.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <limits>

namespace openbus::world {
namespace {

using detail::Id;
constexpr Id none = std::numeric_limits<Id>::max();

// A local signed-distance field lets turning lanes, crossings and approach
// aprons share one sheet of geometry. Independent strips would overlap and
// flicker where several turning paths have the same elevation.
struct Sample {
  float x{}, z{};
  float road{-1000}, walk{-1000}, y{};
  float nearest{1000}, mouth{1000};
  Id index{none}, next{none};
  unsigned edges{};
  const Approach *port{};
};
// Extra information only needed while deciding whether a narrow strip
// between parallel lanes is a missing part of the pavement. Keep this out
// of Sample so polygon clipping stays independent of the proximity pass.
struct Footprint {
  Point3 point{}, axis{};
};
struct Neighbours {
  Footprint road, walk;
  // Closest one-way vehicle lane on each side of the sample. Scalar
  // gap is the distance outside the lane's swept radius.
  struct Side {
    Point3 axis{};
    float gap{1000}, height{};
  };
  Side sides[2];
};
struct Field {
  float x0{}, z0{}, step{};
  int cols{}, rows{};
  std::vector<Sample> points;
  std::vector<Neighbours> nearest;
  static constexpr float max_gap = 3.8f;
  static constexpr float max_lane_gap = 1.5f;
  static constexpr float separation = 1.20f;
  static constexpr int max_decks = 4;
  bool stacked = false, split = false, overflow = false;

  Field(float left, float right, float bottom, float top, float level) {
    step = std::max({0.6f, (right - left) / 160, (top - bottom) / 160});
    x0 = left - 2 * step;
    z0 = bottom - 2 * step;
    cols = 5 + static_cast<int>(std::ceil((right - left) / step));
    rows = 5 + static_cast<int>(std::ceil((top - bottom) / step));
    points.resize(static_cast<std::size_t>(cols * rows));
    nearest.resize(points.size());
    for (int j = 0; j < rows; ++j)
      for (int i = 0; i < cols; ++i) {
        auto &p = at(i, j);
        p.x = x0 + float(i) * step;
        p.z = z0 + float(j) * step;
        p.y = level;
        p.index = static_cast<Id>(j * cols + i);
      }
  }
  Sample &at(int i, int j) {
    return points[static_cast<std::size_t>(j * cols + i)];
  }

  // Sweep only the grid rectangle intersecting this segment and margin.
  // Use indices because deck() can append to points while visiting a cell.
  template <class F> void each(Point3 a, Point3 b, float margin, F update) {
    auto cell = [&](float x, float origin, int limit) {
      return int(std::clamp((x - origin) / step, 0.0f, float(limit - 1)));
    };
    int x1 = cell(std::min(a.x, b.x) - margin, x0, cols),
        x2 = cell(std::max(a.x, b.x) + margin, x0, cols);
    int z1 = cell(std::min(a.z, b.z) - margin, z0, rows),
        z2 = cell(std::max(a.z, b.z) + margin, z0, rows);
    for (int z = z1; z <= z2; ++z) {
      const auto first = static_cast<std::size_t>(z * cols + x1);
      const auto end = first + static_cast<std::size_t>(x2 - x1 + 1);
      for (auto i = first; i < end; ++i)
        update(points[i]);
    }
  }

  // A single SCO can include a street, tunnel and elevated deck that
  // cross at the same XZ position. Only expand the grid when an actual
  // height conflict was detected in the inexpensive first sweep.
  Sample *deck(Sample &first, float height) {
    if (!split)
      return &first;
    Id best = first.index, last = best;
    float difference = std::numeric_limits<float>::infinity();
    int count = 0;
    for (Id i = first.index; i != none; i = points[i].next) {
      auto &p = points[i];
      ++count;
      if (p.road == -1000 && p.walk == -1000) {
        p.y = height;
        return &p;
      }
      const auto dy = std::abs(height - p.y);
      if (dy < difference) {
        best = i;
        difference = dy;
      }
      last = i;
    }
    if (difference <= separation)
      return &points[best];
    if (count == max_decks) {
      overflow = true;
      return nullptr;
    }
    Sample p;
    p.x = first.x;
    p.z = first.z;
    p.y = height;
    p.index = static_cast<Id>(points.size());
    points[last].next = p.index;
    points.push_back(p);
    nearest.emplace_back();
    return &points.back();
  }

  // Rasterize a swept lane, updating pavement distances and the closest
  // measured elevation independently. The broader search finds adjacent lanes.
  void lane(Point3 a, Point3 b, float radius, bool pedestrian, int direction) {
    auto dir = b - a;
    const float squared = dir.x * dir.x + dir.z * dir.z;
    if (squared < 1e-8f)
      return;
    const auto axis = Point3{dir.x, 0, dir.z} / std::sqrt(squared);
    const float search = radius + std::max(max_gap + step, 2 * step);
    const float height_search = radius + 2 * step;
    const auto heading = direction == 0 ? axis : axis * -1;
    each(a, b, search, [&](Sample &first) {
      const float along =
          ((first.x - a.x) * dir.x + (first.z - a.z) * dir.z) / squared;
      const float t = std::clamp(along, 0.0f, 1.0f);
      const auto q = a + dir * t;
      // Junction extents are bounded to 4096 m. A double-precision
      // square root preserves float distance precision without hypot's
      // general overflow/underflow handling on every grid sample.
      const double dx = q.x - first.x, dz = q.z - first.z;
      const float distance = static_cast<float>(std::sqrt(dx * dx + dz * dz));
      if (distance > search)
        return;
      const auto height = q.y - (pedestrian ? .15f : 0.f);
      auto *layer = deck(first, height);
      if (!layer)
        return;
      auto &p = *layer;
      if (!split && distance < radius + .15f &&
          std::max(p.road, p.walk) > -.15f &&
          std::abs(p.y - height) > separation)
        stacked = true;
      // Project only onto the segment itself. A rounded cap cannot
      // establish that two lanes really run alongside one another.
      const float gap = distance - radius;
      if (!pedestrian && (direction == 0 || direction == 1) && t == along &&
          gap > 0 && gap < max_lane_gap) {
        const auto x = (p.x - q.x) * heading.z - (p.z - q.z) * heading.x;
        auto &side = nearest[p.index].sides[x > 0];
        if (gap < side.gap)
          side = {heading, gap, height};
      }
      auto &value = pedestrian ? p.walk : p.road;
      if (radius - distance > value) {
        value = radius - distance;
        auto &pair = nearest[p.index];
        auto &footprint = pedestrian ? pair.walk : pair.road;
        // A round cap at the end of a lane cannot prove that
        // there is also a footway following the road beyond it.
        footprint = {q, t == along ? axis : Point3{}};
      }
      // The proximity search is wider than the height search.
      if (distance > height_search)
        return;
      // Prefer a measured vehicle lane over a crossing's footpath.
      const float cost = distance + (pedestrian ? 8 : 0);
      if (cost < p.nearest) {
        p.nearest = cost;
        p.y = height;
      }
    });
  }

  void join_strips() {
    for (auto &p : points) {
      const auto &pair = nearest[p.index];
      // A stop bay can share one continuous carriageway with a
      // through lane. Preserve opposing medians, pedestrian islands,
      // wide verges and decks at different heights.
      const auto &[left, right] = pair.sides;
      const float width = left.gap + right.gap;
      if (p.walk < 0 && p.road < 0 && width < max_lane_gap &&
          dot(left.axis, right.axis) > .96f &&
          std::abs(left.height - right.height) < .12f) {
        p.road = std::min(step, max_lane_gap - width);
        p.y = std::lerp(left.height, right.height, left.gap / width);
      }
      const auto &road = pair.road;
      const auto &walk = pair.walk;
      if (std::abs(dot(road.axis, walk.axis)) < .96f)
        continue;
      // Either direction is accepted. Require two roadsides facing
      // each other, at compatible elevations, on this object's deck.
      const auto a = Point3{p.x - road.point.x, 0, p.z - road.point.z};
      const auto b = Point3{p.x - walk.point.x, 0, p.z - walk.point.z};
      const float road_distance = length(a), walk_distance = length(b);
      if (dot(a, b) >= -.90f * road_distance * walk_distance)
        continue;
      const auto dy = walk.point.y - road.point.y - .15f;
      if (std::abs(dy) > .18f)
        continue;
      const auto gap = -p.road - p.walk;
      if (gap <= 0 || gap >= max_gap)
        continue;
      // Close parallel paths share a kerb near the midpoint of the
      // two centrelines. The lane sweep includes 0.8 m of allowance.
      // Use at most 0.3 m of it, and never expand into a wide verge.
      // Adjust samples on both sides so interpolation keeps a
      // straight kerb straight even when it crosses a coarse grid.
      const float middle = (walk_distance - road_distance) * .5f;
      p.road = std::clamp(middle, p.road - .30f, p.road);
      if (p.walk >= 0 || p.road > step)
        continue;
      // Sweep the pedestrian sheet all the way to the curb. Asphalt
      // still wins in the overlap. Vary the elevation only in the gap.
      const float span = -p.road - p.walk;
      p.walk = std::min(step, max_gap - gap);
      if (p.road < 0)
        p.y = road.point.y + dy * std::clamp(-p.road / span, 0.f, 1.f);
    }
  }

  // Where a footpath rounds a corner the parallel-path test no longer
  // applies. Short pockets between the kerb, a curved path and the
  // connector to a crossing can then expose the terrain through the walk.
  // Fill only flat, small and fully surrounded pockets. Eight-connected
  // open space includes every diagonal used in the clipped surface mesh.
  void join_corners() {
    if (split || stacked || overflow || step > .8f)
      return;
    std::vector<bool> visited(points.size());
    std::vector<Id> pocket;
    constexpr float max_area = 12.f, max_span = 5.4f;
    const auto outside = [](const Sample &p) {
      return p.road < 0 && p.walk < 0;
    };
    const auto adjacent = [&](Id id, auto visit) {
      const int x = int(id) % cols, z = int(id) / cols;
      for (int j = std::max(z - 1, 0); j <= std::min(z + 1, rows - 1); ++j)
        for (int i = std::max(x - 1, 0); i <= std::min(x + 1, cols - 1); ++i)
          visit(points[static_cast<std::size_t>(j * cols + i)]);
    };
    for (auto &origin : points) {
      if (visited[origin.index] || !outside(origin))
        continue;
      bool closed = true, road = false, walk = false;
      float min_x = origin.x, max_x = origin.x, min_z = origin.z,
            max_z = origin.z;
      pocket.clear();
      pocket.push_back(origin.index);
      visited[origin.index] = true;
      for (std::size_t i = 0; i < pocket.size(); ++i) {
        const auto &p = points[pocket[i]];
        const int x = int(p.index) % cols, z = int(p.index) / cols;
        if (x == 0 || x == cols - 1 || z == 0 || z == rows - 1 ||
            p.road < -max_gap || p.walk < -max_gap)
          closed = false;
        const auto &pair = nearest[p.index];
        if (std::abs(pair.road.point.y + .15f - pair.walk.point.y) > .12f)
          closed = false;
        min_x = std::min(min_x, p.x);
        max_x = std::max(max_x, p.x);
        min_z = std::min(min_z, p.z);
        max_z = std::max(max_z, p.z);
        adjacent(p.index, [&](const Sample &q) {
          if (std::abs(q.y - origin.y) > .06f)
            closed = false;
          if (!outside(q)) {
            road |= q.road >= 0;
            walk |= q.road < 0 && q.walk >= 0;
          } else if (!visited[q.index]) {
            visited[q.index] = true;
            pocket.push_back(q.index);
          }
        });
      }
      if (!closed || !road || !walk ||
          float(pocket.size()) * step * step > max_area ||
          std::max(max_x - min_x, max_z - min_z) + step > max_span)
        continue;
      for (auto index : pocket) {
        points[index].walk = step;
        // Extend beyond the clipping line to avoid thin wedges.
        // The road keeps priority and its original elevation.
        adjacent(index, [&](Sample &q) {
          if (q.road >= 0)
            q.walk = std::max(q.walk, step);
        });
      }
    }
  }

  void mouth(const Approach &port, bool trim) {
    const auto origin = port.position;
    const auto dir = normalized({port.outward.x, 0, port.outward.z});
    const float depth =
        std::clamp((port.right - port.left) * 0.8f, 4.0f, 16.0f);
    const float margin =
        std::max(std::abs(port.sidewalk_left), std::abs(port.sidewalk_right)) +
        step * 2;
    // A vertex of a triangle crossing the edge can be at most one
    // cell diagonal away. A wider trim can cut the next carriageway.
    const float border = std::min(std::sqrt(2.f) * step, 4.5f);
    each(origin + dir * 6, origin - dir * depth, margin, [&](Sample &first) {
      auto *layer = deck(first, origin.y);
      if (!layer)
        return;
      auto &p = *layer;
      const float lateral = (p.x - origin.x) * dir.z - (p.z - origin.z) * dir.x;
      const float inward =
          -((p.x - origin.x) * dir.x + (p.z - origin.z) * dir.z);
      if (trim) {
        if (inward < -6 || inward > depth ||
            lateral < port.sidewalk_left - border ||
            lateral > port.sidewalk_right + border)
          return;
        // Both surfaces end at the same plane. Encoding that edge
        // in both distances leaves tiny pavement polygons when
        // interpolation rounds the two zero crossings apart. Even
        // a zero-width walk can generate a full-height kerb.
        if (inward < p.mouth) {
          p.mouth = inward;
          p.port = &port;
        }
        // The interpolation border can exceed one metre on long
        // objects. Widening the actual side cut by the same amount
        // would erase a neighbouring carriageway on divided roads.
        if (inward < 1.5f && lateral >= port.sidewalk_left - 1 &&
            lateral <= port.sidewalk_right + 1) {
          p.road =
              std::min({p.road, lateral - port.left, port.right - lateral});
          p.walk = std::min({p.walk, lateral - port.sidewalk_left,
                             port.sidewalk_right - lateral});
        }
        return;
      }
      // Continue the profile across the plane before clipping. Two
      // diagonals cover a crossing cell and the interpolation for
      // its lateral boundary. Stay inside the six-metre trim region.
      const float edge =
          std::min(inward + std::min(3 * step, 4.5f), depth - inward);
      const float road =
          std::min({edge, lateral - port.left, port.right - lateral});
      const float walk = std::min(
          {edge, lateral - port.sidewalk_left, port.sidewalk_right - lateral});
      const auto delta = std::abs(p.y - origin.y);
      if (!split && walk > -.15f && std::max(p.road, p.walk) > -.15f &&
          delta > separation)
        stacked = true;
      p.road = std::max(p.road, road);
      p.walk = std::max(p.walk, walk);
      if (walk >= -border &&
          (p.nearest > 5 || (inward < std::max(1.5f, border) && delta < .18f)))
        p.y = origin.y;
    });
  }
};

// First clip the entire deck to the spline mouth. Then cut the carriageway
// and its complement. Only lateral borders of the pavement receive kerbs.
struct Polygon {
  // Each cut keeps the accepted vertices and adds two crossings per
  // rejected run. Even alternating signs give at most floor(3*n/2).
  // Three mouth planes, road and walk take 3 -> 4 -> 6 -> 9 -> 13 -> 19.
  std::array<Sample, 19> vertices;
  int count{};
  const Sample &operator[](int i) const {
    return vertices[static_cast<std::size_t>(i)];
  }
  void push(const Sample &p) {
    vertices[static_cast<std::size_t>(count++)] = p;
  }
  Polygon clip(float Sample::*field, bool positive) const {
    Polygon result;
    if (!count)
      return result;
    for (int i = 0; i < count; ++i) {
      const Sample &a = (*this)[(i + count - 1) % count];
      const Sample &b = (*this)[i];
      const float da = a.*field, db = b.*field;
      if ((da < 0 && db > 0) || (db < 0 && da > 0)) {
        const float t = da / (da - db);
        Sample q;
        q.x = std::lerp(a.x, b.x, t);
        q.z = std::lerp(a.z, b.z, t);
        q.y = std::lerp(a.y, b.y, t);
        q.road = std::lerp(a.road, b.road, t);
        q.walk = std::lerp(a.walk, b.walk, t);
        q.edges = a.edges & b.edges;
        q.*field = 0;
        result.push(q);
      }
      if (positive ? db >= 0 : db <= 0)
        result.push(b);
    }
    return result;
  }

  // Two perpendicular approaches can meet in the same cell. A single
  // interpolated minimum would shave the corner off both footways.
  void trim(const Approach &port, unsigned edge) {
    const auto dir = normalized({port.outward.x, 0, port.outward.z});
    for (int i = 0; i < count; ++i) {
      auto &p = vertices[static_cast<std::size_t>(i)];
      p.mouth =
          -((p.x - port.position.x) * dir.x + (p.z - port.position.z) * dir.z);
    }
    *this = clip(&Sample::mouth, true);
    for (int i = 0; i < count; ++i) {
      auto &p = vertices[static_cast<std::size_t>(i)];
      if (p.mouth != 0)
        continue;
      // Recover the exact lateral profile on the cut. Where the
      // planes meet, allow the wider of the two profiles to reach it.
      const float x =
          (p.x - port.position.x) * dir.z - (p.z - port.position.z) * dir.x;
      const float road = std::min(x - port.left, port.right - x);
      const float walk =
          std::min(x - port.sidewalk_left, port.sidewalk_right - x);
      p.road = p.edges ? std::max(p.road, road) : road;
      p.walk = p.edges ? std::max(p.walk, walk) : walk;
      p.edges |= edge;
      if (std::abs(p.y - port.position.y) < .18f)
        p.y = port.position.y;
    }
  }
};

struct Junction {
  Tile &tile;
  Mesh &mesh;
  Id first;
  std::vector<Id> asphalt, pavement;
  std::vector<std::array<Id, 2>> lookup;

  Junction(Tile &owner, const Field &field)
      : tile(owner), mesh(owner.roads),
        first(static_cast<Id>(mesh.vertices.size())),
        lookup(field.points.size(), {none, none}) {}

  Id vertex(const Sample &p, bool raised, bool share = true) {
    const bool cached = share && p.index != none;
    if (cached && lookup[p.index][raised] != none)
      return lookup[p.index][raised];
    const auto id = static_cast<Id>(mesh.vertices.size());
    if (cached)
      lookup[p.index][raised] = id;
    const float scale = raised ? 0.25f : 0.125f;
    mesh.vertices.push_back({{p.x, p.y + (raised ? 0.15f : 0.0f), p.z},
                             {},
                             p.x * scale,
                             p.z * scale});
    return id;
  }
  void face(Id a, Id b, Id c, bool raised, bool surface = true) {
    auto &x = mesh.vertices[a];
    auto &y = mesh.vertices[b];
    auto &z = mesh.vertices[c];
    auto normal = cross(y.position - x.position, z.position - x.position);
    if (dot(normal, normal) < 1e-14f)
      return;
    x.normal += normal;
    y.normal += normal;
    z.normal += normal;
    auto &indices = raised ? pavement : asphalt;
    indices.insert(indices.end(), {a, b, c});
    if (surface)
      tile.surfaces.add(x.position, y.position, z.position);
  }
  OPENBUS_TRACE_LEAF void emit(const Polygon &poly, bool raised) {
    if (poly.count < 3)
      return;
    Id a = vertex(poly[0], raised), b = vertex(poly[1], raised);
    for (int i = 2; i < poly.count; ++i) {
      const Id c = vertex(poly[i], raised);
      face(a, b, c, raised);
      b = c;
    }
    if (!raised)
      return;
    for (int i = 0; i < poly.count; ++i) {
      const auto &p = poly[i];
      const auto &q = poly[(i + 1) % poly.count];
      if (p.edges & q.edges)
        continue; // Both ends lie on the same open mouth.
      if ((p.road == 0 && q.road == 0) || (p.walk == 0 && q.walk == 0)) {
        const auto l = vertex(p, true, false), r = vertex(q, true, false);
        const auto lower_l = vertex(p, false, false),
                   lower_r = vertex(q, false, false);
        face(l, lower_l, lower_r, true, false);
        face(l, lower_r, r, true, false);
      }
    }
  }
  OPENBUS_TRACE_LEAF void cut(const Sample &a, const Sample &b,
                              const Sample &c) {
    const bool trim = std::min({a.mouth, b.mouth, c.mouth}) < 0;
    const bool road = trim || std::max({a.road, b.road, c.road}) >= 0;
    const bool walk = trim || (std::max({a.walk, b.walk, c.walk}) >= 0 &&
                               std::min({a.road, b.road, c.road}) <= 0);
    if (!road && !walk)
      return;
    Polygon deck{{a, b, c}, 3};
    if (trim) {
      // Coincident opposing helpers can describe separate sides of
      // a divided street. Keep their local limits in this cell.
      const auto opposed = [](const Approach *p, const Approach *q) {
        return p && q && dot(p->outward, q->outward) < -.95f;
      };
      if (opposed(a.port, b.port) || opposed(b.port, c.port) ||
          opposed(c.port, a.port))
        deck = deck.clip(&Sample::mouth, true);
      else {
        const auto u = a.mouth < 0 ? a.port : nullptr;
        const auto v = b.mouth < 0 ? b.port : nullptr;
        const auto w = c.mouth < 0 ? c.port : nullptr;
        if (u)
          deck.trim(*u, 1);
        if (v && v != u)
          deck.trim(*v, 2);
        if (w && w != v && w != u)
          deck.trim(*w, 4);
      }
      if (deck.count < 3)
        return;
    }
    if (road)
      emit(deck.clip(&Sample::road, true), false);
    if (walk)
      emit(deck.clip(&Sample::road, false).clip(&Sample::walk, true), true);
  }
  // Height sheets are local to one grid node. Match the three corners
  // by elevation so that a bridge can cross a ramp in the same object.
  void cut_decks(const Field &field, const Sample &a, const Sample &b,
                 const Sample &c) {
    if (a.next == none && b.next == none && c.next == none)
      return cut(a, b, c);
    constexpr auto max = Field::max_decks;
    std::array<std::array<const Sample *, max>, 3> decks{};
    const std::array<const Sample *, 3> corners{&a, &b, &c};
    for (std::size_t i = 0; i < 3; ++i) {
      std::size_t n = 0;
      for (auto id = corners[i]->index; id != none; id = field.points[id].next)
        decks[i][n++] = &field.points[id];
    }
    for (;;) {
      const Sample *seed = nullptr;
      float coverage = 0;
      for (const auto &column : decks)
        for (auto p : column)
          if (p && std::max(p->road, p->walk) >= coverage) {
            seed = p;
            coverage = std::max(p->road, p->walk);
          }
      if (!seed)
        return;
      std::array<Sample, 3> sheet;
      for (std::size_t i = 0; i < 3; ++i) {
        const Sample **best = nullptr;
        auto distance = Field::separation;
        for (auto &p : decks[i])
          if (p && std::abs(p->y - seed->y) <= distance) {
            best = &p;
            distance = std::abs(p->y - seed->y);
          }
        if (best) {
          sheet[i] = **best;
          *best = nullptr;
        } else {
          // Missing neighbour outside a lane footprint. Clip to
          // the edge locally, never interpolate to the other road.
          auto &p = sheet[i];
          p.x = corners[i]->x;
          p.z = corners[i]->z;
          p.y = seed->y;
          p.road = p.walk = -field.step;
        }
      }
      cut(sheet[0], sheet[1], sheet[2]);
    }
  }

  void finish(bool split) {
    for (std::size_t i = first; i < mesh.vertices.size(); ++i) {
      auto &v = mesh.vertices[i];
      v.normal = normalized(v.normal, {0, 1, 0});
    }
    auto append = [&](const std::vector<Id> &indices,
                      const Material &material) {
      if (indices.empty())
        return;
      mesh.parts.push_back({static_cast<Id>(mesh.indices.size()),
                            static_cast<Id>(indices.size()),
                            static_cast<Id>(mesh.materials.size())});
      mesh.materials.push_back(material);
      // Downward views see the upper deck from above. A driver on
      // the lower level also needs its underside.
      if (split)
        mesh.materials.back().double_sided = true;
      mesh.indices.insert(mesh.indices.end(), indices.begin(), indices.end());
    };
    append(asphalt, tile.asphalt);
    append(pavement, tile.pavement);
  }
};

} // namespace

// Generate missing junction geometry from authored path and approach data.
// The first sweep uses a single height field. A second, layered sweep is
// needed only when overlapping lanes have incompatible elevations.
void Tile::add_junction(const Instance &object) {
  if (!object.surface || object.editor_only)
    return;
  std::vector<const Path *> lanes;
  std::vector<const Approach *> mouths;
  float left = 1e6f, right = -1e6f, bottom = 1e6f, top = -1e6f;
  auto include = [&](Point3 p, float margin) {
    left = std::min(left, p.x - margin);
    right = std::max(right, p.x + margin);
    bottom = std::min(bottom, p.z - margin);
    top = std::max(top, p.z + margin);
  };
  float level = object.transform.point({}).y + 0.1f;
  for (auto &p : paths) {
    if (p.spline || p.object_id != object.id || p.points.size() < 2 ||
        (p.kind != 0 && p.kind != 1))
      continue;
    lanes.push_back(&p);
    for (auto &q : p.points)
      include(q, 4);
    if (p.kind == 0)
      level = p.points.front().y;
  }
  if (lanes.empty())
    return;
  for (auto &a : approaches)
    if (a.object_id == object.id) {
      include(a.position,
              std::max(std::abs(a.sidewalk_left), std::abs(a.sidewalk_right)));
      mouths.push_back(&a);
    }
  if (!(right >= left && top >= bottom && right - left < 4096 &&
        top - bottom < 4096)) {
    warnings.push_back("Invalid junction bounds for " +
                       std::to_string(object.id));
    return;
  }
  Field field(left, right, bottom, top, level);
  const auto sweep = [&] {
    bool pedestrian_paths = false;
    for (auto p : lanes) {
      const bool pedestrian = p->kind == 1;
      pedestrian_paths |= pedestrian;
      const float radius = pedestrian
                               ? std::clamp(p->width / 2 + 0.85f, 1.25f, 3.0f)
                               : std::clamp(p->width / 2 + 0.8f, 2.05f, 4.0f);
      for (std::size_t i = 1; i < p->points.size(); ++i)
        field.lane(p->points[i - 1], p->points[i], radius, pedestrian,
                   p->direction);
    }
    field.join_strips();
    for (auto p : mouths)
      field.mouth(*p, false);
    for (auto p : mouths)
      field.mouth(*p, true);
    if (pedestrian_paths)
      field.join_corners();
  };
  sweep();
  if (field.stacked) {
    field = Field(left, right, bottom, top, level);
    field.split = true;
    sweep();
  }
  Junction mesh(*this, field);
  for (int z = 1; z < field.rows; ++z)
    for (int x = 1; x < field.cols; ++x) {
      const auto &a = field.at(x - 1, z - 1);
      const auto &b = field.at(x - 1, z);
      const auto &c = field.at(x, z);
      const auto &d = field.at(x, z - 1);
      if (field.split) {
        mesh.cut_decks(field, a, b, c);
        mesh.cut_decks(field, a, c, d);
      } else {
        mesh.cut(a, b, c);
        mesh.cut(a, c, d);
      }
    }
  mesh.finish(field.split);
  if (field.overflow)
    warnings.push_back("More than four local road decks for " +
                       std::to_string(object.id));
}

} // namespace openbus::world
