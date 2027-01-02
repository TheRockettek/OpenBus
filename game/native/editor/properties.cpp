#include "platform/platform.hpp"
#include "workspace.hpp"

#include <algorithm>
#include <stdexcept>

namespace openbus::editor {

void Workspace::create_tile(TileId id, float height) {
  detail::Step step;
  step.title = "Add terrain tile";
  step.tiles.push_back({id, height});
  commit(std::move(step));
}

void Workspace::origin(std::optional<Geographic> anchor) {
  if (live_.world_coordinates)
    throw std::runtime_error("world maps already have a fixed coordinate grid");
  if (anchor == state_->active.origin)
    return;
  detail::Step step;
  step.title = anchor ? "Set geographic origin" : "Clear geographic origin";
  step.origin = anchor;
  step.clear_origin = !anchor;
  commit(std::move(step));
}

std::optional<Projection> Workspace::projection() const {
  if (live_.world_coordinates)
    return Projection{};
  if (const auto &anchor = state_->active.origin)
    return Projection(*anchor);
  return {};
}

void Workspace::convert(Geographic anchor) {
  if (live_.world_coordinates)
    throw std::runtime_error("world maps already have a fixed coordinate grid");
  auto projected = std::make_shared<WorldAtlas>(
      live_, Projection(anchor), [this](std::size_t i) { return load(i); });
  origin(anchor);
  atlas_ = std::move(projected);
}

std::shared_ptr<const WorldAtlas> Workspace::atlas() {
  if (!atlas_) {
    const auto p = projection();
    if (!p)
      throw std::runtime_error(
          "set an origin latitude and longitude for this local map first");
    atlas_ = std::make_shared<WorldAtlas>(
        live_, *p, [this](std::size_t i) { return load(i); });
  }
  return atlas_;
}

void Workspace::properties(
    std::optional<std::string> title,
    std::optional<std::vector<std::string>> description) {
  detail::Step step;
  step.title = "Edit map properties";
  if (title && *title != live_.friendly_name)
    step.display = std::move(title);
  if (description && *description != live_.description)
    step.description = std::move(description);
  commit(std::move(step));
}

detail::Ground Workspace::ground(std::size_t index) const {
  const auto &layer = state_->layers.at(index);
  return {layer.texture.lexically_relative(content_.root()),
          layer.detail.lexically_relative(content_.root()), layer.scale,
          layer.detail_scale, state_->resolution.at(index)};
}

std::size_t Workspace::ground(std::optional<std::size_t> index,
                              detail::Ground layer) {
  auto image = [&](const fs::path &file) {
    const auto absolute = state_->texture_path(file);
    if (!assets.image(absolute))
      throw std::runtime_error("cannot decode ground texture " +
                               platform::utf8(file));
    return absolute.lexically_relative(content_.root());
  };
  layer.texture = image(layer.texture);
  if (!layer.detail.empty())
    layer.detail = image(layer.detail);
  const auto slot = index.value_or(state_->layers.size());
  detail::Step step;
  step.title = index ? "Change ground layer" : "Add ground layer";
  step.ground.push_back({slot, !index,
                         index ? ground(slot).texture : fs::path{},
                         std::move(layer)});
  commit(std::move(step));
  return slot;
}

std::vector<fs::path> Workspace::textures(std::string_view filter,
                                          std::size_t limit) const {
  const auto needle = key(filter);
  std::vector<fs::path> files;
  for (const auto &e : fs::recursive_directory_iterator(
           content_.require("Texture"),
           fs::directory_options::skip_permission_denied)) {
    if (e.is_symlink() || !detail::texture_type(e.path()) ||
        !e.is_regular_file())
      continue;
    auto path = e.path().lexically_relative(content_.root());
    if (key(platform::utf8(path)).find(needle) != std::string::npos)
      files.push_back(std::move(path));
  }
  std::sort(files.begin(), files.end());
  if (files.size() > limit)
    files.resize(limit);
  return files;
}

} // namespace openbus::editor
