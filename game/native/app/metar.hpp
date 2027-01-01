#pragma once
#include "atmosphere.hpp"
namespace openbus::app {
struct Station {
  const char *code, *name;
  double latitude, longitude;
};
std::span<const Station> stations();
class Session;
std::size_t nearest_station(const Session &);
std::size_t nearest_station(double latitude, double longitude);
Atmosphere decode_metar(std::string_view code, const std::string &report,
                        std::chrono::system_clock::time_point now);
} // namespace openbus::app
