#include "actor.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace openbus::actors {
namespace {
void validate_pose(const Pose &pose) {
  if (!(std::abs(pose.height_offset) <= 3) ||
      std::ranges::any_of(pose.degrees,
                          [](float n) { return !(std::abs(n) <= 360); }))
    throw std::invalid_argument("invalid pose angle or height");
}
} // namespace

std::string encode(const Pose &pose) {
  validate_pose(pose);
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(std::numeric_limits<float>::max_digits10)
      << "OMSI_POSE 1\nheight_m " << pose.height_offset << '\n';
  for (const auto &c : channels())
    out << c.handle << ' ' << pose.degrees[slot(c.handle)] << '\n';
  return out.str();
}

Pose decode(std::string_view text) {
  if (text.size() > 4096)
    throw std::invalid_argument("oversized pose");
  std::istringstream in{std::string(text)};
  in.imbue(std::locale::classic());
  std::string name;
  int version;
  Pose out;
  if (!(in >> name >> version) || name != "OMSI_POSE" || version != 1 ||
      !(in >> name >> out.height_offset) || name != "height_m")
    throw std::invalid_argument("expected OMSI_POSE 1 and height_m");
  std::bitset<angle_count> seen;
  for (std::size_t k = 0; k < angle_count; ++k) {
    int handle;
    float value;
    if (!(in >> handle >> value))
      throw std::invalid_argument("expected 30 pose angles");
    const auto i = slot(handle);
    if (seen.test(i))
      throw std::invalid_argument("duplicate pose angle");
    seen.set(i);
    out.degrees[i] = value;
  }
  if (in >> name)
    throw std::invalid_argument("unexpected pose data");
  validate_pose(out);
  return out;
}
} // namespace openbus::actors
