#pragma once
#include "render/frame.hpp"
#include <cstdint>
#include <map>
#include <tuple>

namespace openbus::render::diligent {
// Match only the same mesh and authored source. Multiple identical parts with
// changing transforms cannot be assigned safely unless their poses are unique.
class MotionHistory {
  using Key =
      std::tuple<Layer, std::uint64_t, Layer, std::uint32_t, std::uintptr_t>;

public:
  struct Entry {
    std::shared_ptr<const Mesh> mesh;
    Mat4 world;
  };

private:
  using ActorKey = std::tuple<Layer, std::uint64_t, Layer, std::uint32_t>;
  using Actors = std::map<ActorKey, std::vector<Entry>>;
  using Samples = std::map<Key, std::vector<Entry>>;
  Samples previous, current;
  Actors previous_actors, current_actors;
  Camera prior_camera;
  int prior_width{}, prior_height{};
  bool valid{};
  static Key key(const Draw &draw) {
    return {draw.source.layer, draw.source.id, draw.source.parent,
            draw.placement, reinterpret_cast<std::uintptr_t>(draw.mesh.get())};
  }
  static bool animated_actor(const Draw &draw) {
    return draw.source.layer == Layer::Pedestrians ||
           draw.source.layer == Layer::Drivers ||
           draw.source.layer == Layer::Passengers;
  }
  static ActorKey actor_key(const Draw &draw) {
    return {draw.source.layer, draw.source.id, draw.source.parent,
            draw.placement};
  }
  static bool compatible(const Mesh &old, const Mesh &now) {
    if (old.indices != now.indices ||
        old.vertices.size() != now.vertices.size())
      return false;
    for (std::size_t i = 0; i < old.vertices.size(); ++i)
      if (old.vertices[i].u != now.vertices[i].u ||
          old.vertices[i].v != now.vertices[i].v)
        return false;
    return true;
  }

public:
  void reset() {
    previous.clear();
    current.clear();
    previous_actors.clear();
    current_actors.clear();
    valid = false;
  }
  void begin(const Frame &frame, int width, int height) {
    current.clear();
    current_actors.clear();
    for (const auto &draw : frame.draws) {
      current[key(draw)].push_back({draw.mesh, draw.world});
      if (animated_actor(draw))
        current_actors[actor_key(draw)].push_back({draw.mesh, draw.world});
    }
    if (valid &&
        (width != prior_width || height != prior_height ||
         length(frame.camera.position - prior_camera.position) > 30.f ||
         dot(normalized(frame.camera.forward),
             normalized(prior_camera.forward)) < .8f ||
         dot(normalized(frame.camera.up), normalized(prior_camera.up)) < .8f ||
         frame.camera.shift_x != prior_camera.shift_x ||
         frame.camera.shift_y != prior_camera.shift_y ||
         frame.camera.vertical_fov != prior_camera.vertical_fov ||
         frame.camera.aspect != prior_camera.aspect ||
         frame.camera.near_plane != prior_camera.near_plane ||
         frame.camera.far_plane != prior_camera.far_plane))
      valid = false;
  }
  const Camera &camera() const { return prior_camera; }
  bool has_history() const { return valid; }
  std::optional<Entry> pose(const Draw &draw) const {
    if (!valid)
      return {};
    const auto identity = key(draw);
    const auto old = previous.find(identity), now = current.find(identity);
    if (old == previous.end() || now == current.end()) {
      // Animated actors publish new meshes. Accept previous per-vertex
      // positions only for unique, topology-identical instances.
      if (!animated_actor(draw))
        return {};
      const auto before = previous_actors.find(actor_key(draw)),
                 after = current_actors.find(actor_key(draw));
      if (before == previous_actors.end() || after == current_actors.end() ||
          before->second.size() != 1 || after->second.size() != 1)
        return {};
      const auto &sample = before->second.front();
      if (sample.mesh && draw.mesh && compatible(*sample.mesh, *draw.mesh))
        return sample;
      return {};
    }
    if (old->second.size() == 1 && now->second.size() == 1)
      return old->second.front();
    // Static repeated geometry may be safely matched at its exact transform.
    auto matches = [&](const auto &entries) {
      return std::ranges::count_if(
          entries, [&](const Entry &e) { return e.world.m == draw.world.m; });
    };
    if (matches(old->second) == 1 && matches(now->second) == 1 &&
        (draw.source.layer == Layer::Terrain ||
         draw.source.layer == Layer::Roads ||
         draw.source.layer == Layer::Scenery ||
         draw.source.layer == Layer::Parked))
      return Entry{draw.mesh, draw.world};
    return {};
  }
  void commit(const Camera &camera, int width, int height) {
    previous.swap(current);
    current.clear();
    previous_actors.swap(current_actors);
    current_actors.clear();
    prior_camera = camera;
    prior_width = width;
    prior_height = height;
    valid = true;
  }
};
} // namespace openbus::render::diligent
