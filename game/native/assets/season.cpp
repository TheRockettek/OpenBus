#include "detail.hpp"
#include "masonry.hpp"
#include "platform/platform.hpp"

#include <charconv>
#include <numbers>
#include <random>
#include <sstream>

namespace openbus::assets {
namespace {
namespace fs = std::filesystem;

Season calendar(const fs::path &file, int day) {
  if (day < 0 || day > 366)
    throw std::invalid_argument("day of year outside 0..366");
  std::istringstream input(read_text(file));
  std::string line;
  const auto value = [&]() {
    if (!std::getline(input, line))
      throw std::runtime_error(platform::utf8(file) +
                               ": truncated [addseason]");
    const auto s = detail::trim(line);
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} ||
        (end != s.data() + s.size() && *end != ' ' && *end != '\t'))
      throw std::runtime_error(platform::utf8(file) +
                               ": invalid [addseason] value");
    return v;
  };
  // TMap.GetSeason uses [start,end). A later overlapping record wins.
  Season result = Season::Summer;
  while (std::getline(input, line)) {
    if (line.empty() || line.front() != '[' ||
        key(detail::trim(line)) != "[addseason]")
      continue;
    const int id = value(), begin = value(), end = value();
    if (id < 0 || id > 5 || begin < 0 || end < 0 || begin > 65535 ||
        end > 65535)
      throw std::runtime_error(platform::utf8(file) +
                               ": invalid [addseason] range");
    if (begin <= day && day < end)
      result = static_cast<Season>(id);
  }
  return result;
}
} // namespace

Season Library::season_for_day(const Path &map_directory,
                               int day_of_year) const {
  const auto &content = data_->cache->content;
  return calendar(content.require(map_directory, "global.cfg"), day_of_year);
}

Library::Path Library::seasonal_texture(const Path &file, Season season) const {
  if (file == detail::parking_texture)
    return file;
  if (platform::utf8(file).starts_with(":standin/")) {
    const bool snow =
        season == Season::WinterSnow || season == Season::WinterSnowfall;
    if (auto selected = detail::surface_variant(file, snow); !selected.empty())
      return selected;
  }
  const auto &content = data_->cache->content;
  const auto base = content.require(file);
  if (season == Season::Summer)
    return base;
  const auto variant = [&](std::string_view directory) {
    return data_->cache->texture_variant(base, directory);
  };
  fs::path selected;
  switch (season) {
  case Season::Spring:
    selected = variant("Spring");
    break;
  case Season::SummerDry:
    selected = variant("SummerDry");
    break;
  case Season::WinterSnowfall:
    selected = variant("WinterSnowfall");
    if (!selected.empty())
      break;
    [[fallthrough]];
  case Season::WinterSnow:
    selected = variant("WinterSnow");
    if (!selected.empty())
      break;
    [[fallthrough]];
  case Season::Winter:
    selected = variant("Winter");
    if (!selected.empty())
      break;
    [[fallthrough]];
  case Season::Autumn:
    selected = variant("Fall");
    break;
  case Season::Summer:
    break;
  }
  return selected.empty() ? base : selected;
}

std::shared_ptr<const Image> Library::image(const Path &file, Season season) {
  return season == Season::Summer ? image(file)
                                  : image(seasonal_texture(file, season));
}

Mat4 tree_transform(const ModelInfo &info, std::uint32_t seed) {
  if (!info.tree_range)
    return {};
  const auto &r = *info.tree_range;
  std::mt19937 engine(seed);
  const auto unit = [&]() {
    return static_cast<float>(engine() >> 8) / 16777216.f;
  };
  const float height = std::lerp(r.min_height, r.max_height, unit());
  const float aspect = std::lerp(r.min_aspect, r.max_aspect, unit());
  const float vertical = height * 2 / (r.min_height + r.max_height);
  const float horizontal =
      vertical * aspect * 2 / (r.min_aspect + r.max_aspect);
  if (!std::isfinite(vertical) || !std::isfinite(horizontal))
    return {};
  return Mat4::rotation({0, 1, 0}, unit() * std::numbers::pi_v<float> * 2) *
         Mat4::scale({horizontal, vertical, horizontal});
}

} // namespace openbus::assets
