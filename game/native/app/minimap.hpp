#pragma once

#include "landscape.hpp"

namespace openbus::app {
class Session;
class Presentation;
struct Route;

// A map belongs to one journey. Road geometry is immutable between landscape
// publications. The timetable, vehicle markers and camera are always live.
class Minimap {
  struct Path {
    std::size_t first, count;
    float left, top, right, bottom;
    void include(Point3 point) {
      left = std::min(left, point.x);
      top = std::min(top, point.z);
      right = std::max(right, point.x);
      bottom = std::max(bottom, point.z);
    }
    bool outside(Point3 center, float extent) const {
      return left - center.x >= extent || right - center.x <= -extent ||
             top - center.z >= extent || bottom - center.z <= -extent;
    }
  };
  struct Stretch {
    std::size_t line;
    Path path;
  };
  struct Segment {
    Point3 from, to;
    float scale;
  };
  std::vector<MapPatch> patches;
  std::vector<Point3> points;
  std::array<std::vector<Path>, 4> roads;
  std::vector<Stretch> stretches;
  std::vector<Segment> projected;
  std::optional<std::size_t> revision, line_revision;
  int theme_index = 0;
  struct Tile;
  std::shared_ptr<Tile> tile, next_tile;
  void prepare(const Session &);
  void prepare_route(const Route &);
  std::shared_ptr<Tile> make_tile(Point3 center, bool prepare_next) const;
  void select_tile(Point3 position);

public:
  struct PeerHit { float x,y; std::string id; };
  std::vector<PeerHit> hits;
  std::string pick(float x, float y) const;
  OPENBUS_TRACE_BOUNDARY void draw(render::Frame &, const Session &,
                                   const Presentation &, float width = 224,
                                   float height = 160);
};
} // namespace openbus::app
