#include "script_texture.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::vehicle::detail {

namespace {
constexpr std::size_t max_pixels = 32 * 1024 * 1024;

int integer(float value) {
  if (!std::isfinite(value))
    return -1;
  return static_cast<int>(
      std::nearbyint(std::clamp(value, -16777216.0f, 16777216.0f)));
}

std::size_t offset(const Image &image, int x, int y) {
  return (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
          static_cast<std::size_t>(x)) *
         4;
}

bool valid(const Image &image) {
  return image.width > 0 && image.height > 0 &&
         static_cast<std::size_t>(image.width) *
                 static_cast<std::size_t>(image.height) <=
             max_pixels &&
         image.rgba.size() >= offset(image, 0, image.height);
}
} // namespace

ScriptTextures::ScriptTextures(const Config &config)
    : glyph(config.glyph), source(config.texture_source) {
  if (config.script_textures.size() > 256)
    throw std::runtime_error("too many script textures");
  std::size_t remaining = max_pixels;
  for (const auto &[width, height] : config.script_textures) {
    if (width < 1 || width > 8192 || height < 1 || height > 8192 ||
        static_cast<std::size_t>(width * height) > remaining)
      throw std::runtime_error("invalid script texture size");
    auto &image = canvases.emplace_back().pixels;
    image.width = width;
    image.height = height;
    image.rgba.resize(static_cast<std::size_t>(width * height) * 4);
    remaining -= static_cast<std::size_t>(width * height);
  }
  begin_frame();
}

void ScriptTextures::bind(const VehicleHost &host) {
  if (!glyph)
    return;
  for (const auto &[name, id] : host.fonts)
    fonts.emplace(id, to_utf8(name));
}

void ScriptTextures::begin_frame() { budget = 8 * 1024 * 1024; }

const Image *ScriptTextures::image(std::size_t index) const {
  return index < canvases.size() ? &canvases[index].pixels : nullptr;
}

std::uint64_t ScriptTextures::revision(std::size_t index) const {
  return index < canvases.size() ? canvases[index].revision : 0;
}

void ScriptTextures::rectangle(Canvas &target, int x0, int y0, int x1, int y1) {
  auto &image = target.pixels;
  x0 = std::max(0, x0);
  y0 = std::max(0, y0);
  x1 = std::min(x1, image.width - 1);
  y1 = std::min(y1, image.height - 1);
  if (x1 < x0 || y1 < y0)
    return;
  const auto pixels = static_cast<std::size_t>((x1 - x0 + 1) * (y1 - y0 + 1));
  if (pixels > budget)
    return;
  budget -= pixels;
  for (int y = y0; y <= y1; ++y) {
    auto *destination = image.rgba.data() + offset(image, x0, y);
    for (int x = x0; x <= x1; ++x) {
      if (!std::equal(target.color.begin(), target.color.end(), destination)) {
        std::copy(target.color.begin(), target.color.end(), destination);
        target.changed = true;
      }
      destination += 4;
    }
  }
}

// Glyph width includes the spacing between characters in the font's
// advance. TextLength omits the trailing gap. STTextOut can add tracking.
int ScriptTextures::text(Canvas *target, int x, int y, int font, int mode,
                         int spacing, const Text &string) {
  const auto it = fonts.find(font);
  if (!glyph || it == fonts.end())
    return 0;
  const int start = x;
  int width = 0;
  for (char16_t ch : std::u16string_view(string).substr(0, 16384)) {
    const auto result = glyph(it->second, ch);
    if (!result)
      continue;
    const auto &g = *result;
    if (!g.atlas || !valid(*g.atlas) || g.x < 0 || g.y < 0 || g.width <= 0 ||
        g.height <= 0 || g.width > g.atlas->width - g.x ||
        g.height > g.atlas->height - g.y)
      continue;
    if (target) {
      auto &image = target->pixels;
      const int x0 = std::max(0, -x), x1 = std::min(g.width, image.width - x);
      const int y0 = std::max(0, -y), y1 = std::min(g.height, image.height - y);
      for (int row = y0; row < y1; ++row) {
        for (int col = x0; col < x1; ++col) {
          if (budget == 0)
            return width;
          --budget;
          const auto *src =
              g.atlas->rgba.data() + offset(*g.atlas, g.x + col, g.y + row);
          if ((mode & 3) == 2 && !src[3])
            continue;
          auto *dst = image.rgba.data() + offset(image, x + col, y + row);
          std::copy_n((mode & 1) ? src : target->color.data(), 3, dst);
          dst[3] = src[3];
          target->changed = true;
        }
      }
    }
    width = x - start + g.width;
    x = std::clamp(x + std::clamp(g.advance, -65536, 65536) + spacing,
                   -16777216, 16777216);
  }
  return width;
}

void ScriptTextures::load(Canvas &target, const Text &name) {
  if (!source)
    return;
  const auto input = source(to_utf8(name));
  auto &out = target.pixels;
  const auto count = out.rgba.size() / 4;
  if (!input || !valid(*input) || count > budget)
    return;
  budget -= count;
  for (int y = 0; y < out.height; ++y) {
    const int sy = static_cast<int>(static_cast<std::int64_t>(y) *
                                    input->height / out.height);
    for (int x = 0; x < out.width; ++x) {
      const int sx = static_cast<int>(static_cast<std::int64_t>(x) *
                                      input->width / out.width);
      std::copy_n(input->rgba.data() + offset(*input, sx, sy), 4,
                  out.rgba.data() + offset(out, x, y));
    }
  }
  ++target.revision;
}

// TComplMapObjInst.ScriptCallback at 007bb224. DrawRect and TextOut
// intentionally leave some arguments behind, matching the observed ABI.
bool ScriptTextures::handle(std::string_view name, Machine &vm) {
  // Headless hosts can omit every canvas and font. The stack contract
  // still applies: measure missing glyphs as zero, discard writes and
  // read zero channels, just as for an unknown canvas in a rendered cab.
  if (name == "textlength") {
    vm.stack[0] = static_cast<float>(
        text(nullptr, 0, 0, integer(vm.stack[0]), 0, 0, vm.take_string()));
    return true;
  }
  if (!name.starts_with("st"))
    return false;
  auto arg = [&](std::size_t i) { return integer(vm.stack[i]); };
  auto channel = [&](std::size_t i) {
    return static_cast<std::uint8_t>(std::clamp(arg(i), 0, 255));
  };
  auto canvas = [&](std::size_t i) -> Canvas * {
    const auto n = static_cast<std::size_t>(arg(i));
    return n < canvases.size() ? &canvases[n] : nullptr;
  };
  unsigned consume = 1;
  if (name == "stnewtex") {
    if (auto *c = canvas(0); c && c->pixels.rgba.size() / 4 <= budget) {
      budget -= c->pixels.rgba.size() / 4;
      std::fill(c->pixels.rgba.begin(), c->pixels.rgba.end(), 0);
      c->changed = false;
      ++c->revision;
    }
  } else if (name == "stlock") {
    if (auto *c = canvas(0))
      c->locked = true;
  } else if (name == "stunlock") {
    if (auto *c = canvas(0)) {
      if (c->changed)
        ++c->revision;
      c->locked = c->changed = false;
    }
  } else if (name == "stfilter") {
    // Mip generation belongs to the GPU backend. The base level is unchanged.
  } else if (name == "stsetcolor") {
    if (auto *c = canvas(4))
      c->color = {channel(2), channel(1), channel(0), channel(3)};
    consume = 5;
  } else if (name == "stdrawpixel" || name == "streadpixel") {
    if (auto *c = canvas(2); c && c->locked) {
      const int x = arg(1), y = arg(0);
      if (name == "stdrawpixel")
        rectangle(*c, x, y, x, y);
      else if (x >= 0 && x < c->pixels.width && y >= 0 && y < c->pixels.height)
        std::copy_n(c->pixels.rgba.data() + offset(c->pixels, x, y), 4,
                    c->color.begin());
      else
        c->color = {};
    }
    consume = 3;
  } else if (name == "stdrawrect") {
    if (auto *c = canvas(4); c && c->locked)
      rectangle(*c, arg(3), arg(2), arg(1), arg(0));
    consume = 3;
  } else if (name == "sttextout") {
    const auto data = vm.take_string();
    if (auto *c = canvas(5); c && c->locked)
      text(c, arg(4), arg(3), arg(2), arg(1), arg(0), data);
    consume = 5;
  } else if (name == "stcopycolor") {
    auto *from = canvas(1);
    auto *to = canvas(0);
    if (from && to)
      to->color = from->color;
    consume = 2;
  } else if (name == "stloadtex") {
    const auto path = vm.take_string();
    if (auto *c = canvas(0))
      load(*c, path);
  } else if (name == "stgetr" || name == "stgetg" || name == "stgetb" ||
             name == "stgeta") {
    const unsigned index = name == "stgetr"   ? 0
                           : name == "stgetg" ? 1
                           : name == "stgetb" ? 2
                                              : 3;
    const auto *c = canvas(0);
    vm.stack[0] = c ? c->color[index] : 0;
    return true;
  } else
    return false;
  for (unsigned i = 0; i < consume; ++i)
    vm.take_number();
  return true;
}

} // namespace openbus::vehicle::detail
