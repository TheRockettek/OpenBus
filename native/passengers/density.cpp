#include "data_reader.hpp"
#include "passenger.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::passengers {

namespace {
// Preserve the route driver's original inclusive, platform-keyed draw.
// No global or VM random stream participates in a retrospective estimate.
unsigned seeded_count(unsigned seed, std::uint32_t id, float minimum,
                      float maximum) {
  const auto bound = [](float value, float low) {
    return std::clamp(std::isfinite(value) ? std::round(value) : low, low,
                      120.f);
  };
  const auto lo = static_cast<unsigned>(bound(minimum, 0));
  const auto hi = static_cast<unsigned>(bound(maximum, static_cast<float>(lo)));
  auto h = id + seed * 2654435761u;
  h = (h ^ (h >> 16)) * 2246822519u;
  return lo + ((h ^ (h >> 13)) % (hi - lo + 1));
}
} // namespace

Exchange exchange(Call stop, unsigned seed, unsigned onboard, unsigned capacity,
                  int passenger_factor, const Density &density) {
  if (stop.final)
    return {0, onboard};
  const auto count =
      seeded_count(seed, stop.id, stop.boarding_min, stop.boarding_max);
  const auto waiting =
      demand(count, passenger_factor, density.at(stop.arrival));
  const auto room = capacity - std::min(onboard, capacity);
  const auto leaving =
      seeded_count(seed + 1, stop.id, 0, std::min(stop.alighting, 60.f) * 2);
  return {std::min(room, waiting), std::min(onboard, leaving)};
}

unsigned estimate_load(std::span<const Call> completed, unsigned seed,
                       unsigned capacity, int passenger_factor,
                       const Density &density) {
  unsigned onboard = 0;
  for (const auto &stop : completed) {
    const auto transfer =
        exchange(stop, seed, onboard, capacity, passenger_factor, density);
    onboard = onboard - transfer.leave + transfer.board;
  }
  return onboard;
}

Density Density::load(const Content &content,
                      const std::filesystem::path &map_or_global) {
  auto file = content.require(map_or_global);
  if (std::filesystem::is_directory(file))
    file = content.require(file, "global.cfg");
  data::Reader reader(file);
  Density result;
  const auto number = [&] {
    auto token = reader.word();
    std::replace(token.begin(), token.end(), ',', '.');
    try {
      return numeric(token);
    } catch (const std::invalid_argument &e) {
      reader.fail(e.what());
    }
  };
  for (std::string tag; reader.tag(tag);) {
    if (tag != "[trafficdensity_passenger]")
      continue;
    const auto seconds = number() * 3600.f;
    const auto factor = number();
    if (!std::isfinite(seconds))
      reader.fail("invalid passenger density hour");
    result.points.emplace_back(seconds, factor);
  }
  // TMap.loadGlobalFile supplies one point at noon with a factor of 1.
  if (result.points.empty())
    result.points.emplace_back(43200, 1);
  return result;
}

float Density::at(float seconds) const {
  if (points.empty() || !std::isfinite(seconds))
    return 1;
  seconds = std::fmod(seconds, 86400.f);
  if (seconds < 0)
    seconds += 86400.f;
  // Keep authored order. Real maps contain duplicate and descending hours.
  return std::max(0.f, interpolate(points, seconds));
}

} // namespace openbus::passengers
