#include "rail.hpp"
#include "omsi.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace openbus::assets {
namespace {
std::string trim(std::string value) {
  const auto a = value.find_first_not_of(" \t\r");
  return a == value.npos
             ? std::string{}
             : value.substr(a, value.find_last_not_of(" \t\r") - a + 1);
}
} // namespace

std::optional<RailComponent>
rail_component(const Content &content,
               const std::filesystem::path &vehicle) try {
  const auto file = content.find(vehicle);
  if (file.empty() || key(file.extension().string()) != ".ovh")
    return {};
  std::istringstream input(read_text(file));
  std::string line;
  RailComponent component;
  auto &result = component.spec;
  bool rail = false, axle = false, front = false, back = false;
  const auto read = [&]() {
    if (!std::getline(input, line) || line.starts_with('['))
      throw std::invalid_argument("incomplete vehicle record");
    return trim(line);
  };
  const auto number = [&]() {
    const auto value = read();
    return numeric(value.substr(0, value.find_first_of(" \t")));
  };
  while (std::getline(input, line)) {
    if (line.empty() || line.front() == ' ' || line.front() == '\t' ||
        line.front() == '\'')
      continue;
    const auto tag = key(trim(line));
    if (tag == "[type]")
      rail = number() == 2;
    else if (tag == "[model]")
      component.visual = !read().empty();
    else if (tag == "[number]") {
      const auto list = read();
      if (key(std::filesystem::path(list).extension().string()) == ".org")
        result.numbers = content.find(file.parent_path(), list);
    } else if (tag == "[coupling_front]" || tag == "[coupling_back]") {
      auto &present = tag == "[coupling_front]" ? front : back;
      if (present)
        return {};
      present = true;
      number();
      const float longitudinal = number();
      number();
      if (tag == "[coupling_front]")
        result.front = longitudinal;
      else
        result.back = longitudinal;
    } else if (tag == "[couple_back]") {
      const auto target = read();
      const auto flag = key(read());
      if (flag != "true" && flag != "false" && flag != "1" && flag != "0")
        return {};
      result.reversed = flag == "true" || flag == "1";
      if (key(std::filesystem::path(target).extension().string()) == ".ovh")
        result.couple_back = content.find(file.parent_path(), target);
    } else if (tag == "[boogies]")
      result.bogie = std::abs(number());
    else if (tag == "[newachse]")
      axle = true;
    else if (axle && tag == "achse_long") {
      if (result.axles.size() >= 32)
        return {};
      result.axles.push_back(number());
    } else if (axle && tag == "achse_raddurchmesser" &&
               result.wheel_diameter == 0) {
      const auto diameter = number();
      if (diameter >= .2f && diameter <= 2.f)
        result.wheel_diameter = diameter;
    }
  }
  if (!rail || !front || !back ||
      !(std::abs(result.front) <= 80 && std::abs(result.back) <= 80 &&
        std::abs(result.front - result.back) <= 80 &&
        result.front != result.back && result.bogie > 0 && result.bogie <= 80))
    return {};
  return component;
} catch (const std::runtime_error &) {
  return {};
} catch (const std::invalid_argument &) {
  return {};
}

std::optional<RailSpec> rail_spec(const Content &content,
                                  const std::filesystem::path &vehicle) {
  auto component = rail_component(content, vehicle);
  if (!component)
    return {};
  auto &result = component->spec;
  if (!(result.front > 0 && result.back < 0 && result.front - result.back >= 1))
    return {};
  const float half = std::min(result.front, -result.back);
  if (result.bogie > half) {
    // Some freight cars carry a passenger coach's 9.5 m offset.
    // Average the wheel offsets if all lie within the couplers.
    float mean = 0;
    for (float axle_position : result.axles)
      mean += std::abs(axle_position);
    if (!result.axles.empty())
      mean /= static_cast<float>(result.axles.size());
    result.bogie = mean > 0 && mean <= half ? mean : half * .72f;
  }
  return std::move(result);
}

} // namespace openbus::assets
