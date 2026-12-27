#include "capture.hpp"

#include <png.h>
#include <stdexcept>

namespace openbus::render {
void write_png(const std::filesystem::path &path, const Image &image) {
  validate(image);
  png_image p{};
  p.version = PNG_IMAGE_VERSION;
  p.width = static_cast<unsigned>(image.width);
  p.height = static_cast<unsigned>(image.height);
  p.format = PNG_FORMAT_RGBA;
  const bool ok = png_image_write_to_file(&p, path.c_str(), 0,
                                          image.rgba.data(), 0, nullptr) != 0;
  const std::string message = p.message;
  png_image_free(&p);
  if (!ok)
    throw std::runtime_error("cannot write " + path.string() + ": " + message);
}
} // namespace openbus::render
