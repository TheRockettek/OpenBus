#pragma once

#include "vehicle/vehicle.hpp"

#include <map>
#include <tuple>

namespace openbus::app {
class Session;

std::string_view surface_name(SurfaceSource);

// Observe completed ticks only. This class never changes the driver's
// collision policy, the contact query or the route's service cursor.
class RouteAudit {
public:
  explicit RouteAudit(const Session &);
  void observe(const Session &, bool automatic);
  void write(const Session &, std::string_view driver, bool parked,
             std::string_view end_reason) const;

private:
  using Key = std::tuple<std::string_view, std::size_t, int, std::uint32_t>;
  struct Finding {
    Key key;
    int first{}, last{}, peak{};
    std::size_t stop{};
    Point3 position{};
    SurfaceSource source{};
    float value{};
    std::optional<std::size_t> tile;
  };
  std::vector<Finding> events;
  std::map<Key, std::size_t> recent;
  std::vector<vehicle::WheelContact> previous;
  std::vector<Mat4> bodies;
  unsigned resets{};
  std::size_t omitted{}, samples{}, terrain{}, roads{}, edges{};
  float max_step{}, max_travel{}, max_split{};
  void record(const Session &, Key, Point3, float,
              SurfaceSource = SurfaceSource::Other);
};
} // namespace openbus::app
