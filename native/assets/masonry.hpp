#pragma once

#include "scene.hpp"

#include <memory>

namespace openbus::assets::detail {

// Closed set of original scenery images. Indexes and keys are deliberately
// independent of the game's filenames and cannot resolve arbitrary paths.
enum class SurfaceArt { Plaster, Brick, Concrete, Roof, Umber, Slate, Snow, Panes, Entrance };
const std::filesystem::path& surface_key(SurfaceArt);
std::shared_ptr<const Image> surface_image(const std::filesystem::path&);
std::filesystem::path surface_variant(const std::filesystem::path&,bool snow);

} // namespace openbus::assets::detail
