#include "capture.hpp"

#include <fstream>
#include <png.h>
#include <stdexcept>
#include <vector>

namespace openbus::render {
void write_png(const std::filesystem::path &path, const Image &image) {
  validate(image);
  png_image p{};
  p.version = PNG_IMAGE_VERSION;
  p.width = static_cast<unsigned>(image.width);
  p.height = static_cast<unsigned>(image.height);
  p.format = PNG_FORMAT_RGBA;
#ifdef _WIN32
  png_alloc_size_t size = 0;
  bool ok = png_image_write_to_memory(&p, nullptr, &size, 0, image.rgba.data(),
                                      0, nullptr) != 0;
  std::vector<unsigned char> buffer(size);
  if (ok)
    ok = png_image_write_to_memory(&p, buffer.data(), &size, 0,
                                   image.rgba.data(), 0, nullptr) != 0;
  std::ofstream file(path, std::ios::binary);
  if (ok)
    file.write(reinterpret_cast<const char *>(buffer.data()),
               static_cast<std::streamsize>(size));
  file.close();
  const bool closed = bool(file);
#else
  const bool ok = png_image_write_to_file(&p, path.c_str(), 0,
                                          image.rgba.data(), 0, nullptr) != 0;
  const bool closed = true;
#endif
  const std::string message = p.message;
  png_image_free(&p);
  if (!ok || !closed)
    throw std::runtime_error("cannot write " + path.string() + ": " + message);
}
} // namespace openbus::render
