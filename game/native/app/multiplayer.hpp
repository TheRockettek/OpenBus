#pragma once
#include "options.hpp"
#include <deque>
#include <memory>

namespace openbus::app {
class Session;
struct RemoteBus {
  std::string id, name, vehicle, line, next, model;
  Point3 position{};
  float heading{}, speed{};
  unsigned pax{}, completed{}, total{};
  bool horn{};
  double timestamp{}; // Relay seconds, zero for legacy replies.
  Mat4 pose() const;
  std::string details() const;
};

// Map exports and live sessions must use exactly the same origin.
std::string network_map_id(const TerrainMap &, std::string_view name,
                           std::string_view revision);
void export_network_map(const Content &, const Options &);
std::string presence_pose(const Session &, std::string_view map_id,
                          std::string_view name, Point3 origin, bool horn);
std::vector<RemoteBus> parse_peers(std::string_view, Point3 origin);
std::string model_id(const fs::path &local_file, const Content &);

// Playback uses differences between clocks, never a shared wall clock.
class RemoteMotion {
  struct Sample {
    double time;
    Point3 position;
    float heading, speed;
  };
  std::deque<Sample> samples;
  double received{}, offset{}, jitter{};

public:
  void push(const RemoteBus &, double arrival);
  bool sample(RemoteBus &, double now) const;
};

class Multiplayer {
  struct Data;
  std::unique_ptr<Data> data;

public:
  explicit Multiplayer(const Session &);
  ~Multiplayer();
  void update(Session &);
  void present(Session &);
};
} // namespace openbus::app
