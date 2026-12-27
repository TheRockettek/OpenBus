#pragma once

#include "frame.hpp"

namespace openbus::render {
void write_png(const std::filesystem::path& file, const Image& image);
} // namespace openbus::render
