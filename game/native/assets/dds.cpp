#include "image.hpp"

namespace openbus::assets::detail {
namespace {

enum class Format { Raw, BC1, BC2, BC3, BC4, BC5 };

struct Surface {
  Format format = Format::Raw;
  unsigned bits = 0;
  Masks masks;
  bool premultiplied = false;
};

Surface dx10(Reader &r) {
  const auto dxgi = r.u32();
  const auto dimension = r.u32();
  r.take(4);
  const auto layers = r.u32(), mode = r.u32();
  if (dimension != 3 || !layers)
    throw std::runtime_error("expected a 2D DDS surface");
  Surface out;
  out.premultiplied = (mode & 7) == 2;
  switch (dxgi) {
  case 70:
  case 71:
  case 72:
    out.format = Format::BC1;
    break;
  case 73:
  case 74:
  case 75:
    out.format = Format::BC2;
    break;
  case 76:
  case 77:
  case 78:
    out.format = Format::BC3;
    break;
  case 79:
  case 80:
    out.format = Format::BC4;
    break;
  case 82:
  case 83:
    out.format = Format::BC5;
    break;
  case 27:
  case 28:
  case 29:
    out.bits = 32;
    out.masks.bits = {0xff, 0xff00, 0xff0000, 0xff000000};
    break;
  case 87:
  case 88:
  case 90:
  case 91:
  case 92:
  case 93:
    out.bits = 32;
    out.masks.bits = {0xff0000, 0xff00, 0xff,
                      dxgi == 88 || dxgi >= 92 ? 0u : 0xff000000u};
    break;
  case 61:
    out.bits = 8;
    out.masks.bits = {255, 255, 255, 0};
    break;
  case 65:
    out.bits = 8;
    out.masks.bits = {0, 0, 0, 255};
    break;
  default:
    throw std::runtime_error("unsupported DDS DXGI format " +
                             std::to_string(dxgi));
  }
  return out;
}

Surface surface(Reader &r) {
  if (r.u32() != 32)
    throw std::runtime_error("bad DDS pixel format size");
  const auto flags = r.u32();
  const auto code = r.text(4);
  Surface out;
  out.bits = r.u32();
  for (auto &mask : out.masks.bits)
    mask = r.u32();
  r.take(20); // caps and reserved
  if (flags & 4) {
    if (code == "DX10")
      return dx10(r);
    if (code == "DXT1")
      out.format = Format::BC1;
    else if (code == "DXT2" || code == "DXT3")
      out.format = Format::BC2;
    else if (code == "DXT4" || code == "DXT5")
      out.format = Format::BC3;
    else if (code == "ATI1" || code == "BC4U")
      out.format = Format::BC4;
    else if (code == "ATI2" || code == "BC5U")
      out.format = Format::BC5;
    else
      throw std::runtime_error("unsupported DDS FourCC");
    out.premultiplied = code == "DXT2" || code == "DXT4";
  } else {
    if (out.bits != 8 && out.bits != 16 && out.bits != 24 && out.bits != 32)
      throw std::runtime_error("unsupported DDS bit depth");
    if (flags & 0x20000) { // luminance
      if (!out.masks.bits[0])
        out.masks.bits[0] = 255;
      out.masks.bits[1] = out.masks.bits[2] = out.masks.bits[0];
    } else if (flags & 2) { // alpha only
      if (!out.masks.bits[3])
        out.masks.bits[3] = 255;
    } else if (!(flags & 0x40))
      throw std::runtime_error("unsupported raw DDS format");
    if (!(flags & 3))
      out.masks.bits[3] = 0;
  }
  return out;
}

using Block = std::array<Pixel, 16>;
using Channel = std::array<std::uint8_t, 16>;

OPENBUS_TRACE_LEAF Channel alpha(Reader &r) {
  std::array<unsigned, 8> table{r.u8(), r.u8()};
  const unsigned n = table[0] > table[1] ? 7 : 5;
  for (unsigned i = 1; i < n; ++i)
    table[i + 1] = ((n - i) * table[0] + i * table[1]) / n;
  if (n == 5) {
    table[6] = 0;
    table[7] = 255;
  }
  std::uint64_t indices = 0;
  for (unsigned i = 0; i < 6; ++i)
    indices |= std::uint64_t(r.u8()) << (i * 8);
  Channel result{};
  for (auto &v : result) {
    v = static_cast<std::uint8_t>(table[indices & 7]);
    indices >>= 3;
  }
  return result;
}

OPENBUS_TRACE_LEAF Pixel rgb565(std::uint16_t code) {
  const unsigned red = code >> 11, green = (code >> 5) & 63, blue = code & 31;
  return {static_cast<std::uint8_t>((red << 3) | (red >> 2)),
          static_cast<std::uint8_t>((green << 2) | (green >> 4)),
          static_cast<std::uint8_t>((blue << 3) | (blue >> 2)), 255};
}

OPENBUS_TRACE_LEAF Block colors(Reader &r, bool alpha_mode) {
  const auto a = r.u16(), b = r.u16();
  std::array<Pixel, 4> table{rgb565(a), rgb565(b), Pixel{}, Pixel{}};
  if (alpha_mode && a <= b) {
    for (unsigned i = 0; i < 4; ++i)
      table[2][i] = static_cast<std::uint8_t>((table[0][i] + table[1][i]) / 2);
  } else {
    for (unsigned i = 0; i < 4; ++i) {
      table[2][i] =
          static_cast<std::uint8_t>((2 * table[0][i] + table[1][i]) / 3);
      table[3][i] =
          static_cast<std::uint8_t>((table[0][i] + 2 * table[1][i]) / 3);
    }
  }
  auto indices = r.u32();
  Block out{};
  for (auto &pixel : out) {
    pixel = table[indices & 3];
    indices >>= 2;
  }
  return out;
}

OPENBUS_TRACE_LEAF Block decode_block(Reader &r, Format format) {
  if (format == Format::BC1)
    return colors(r, true);
  if (format == Format::BC4 || format == Format::BC5) {
    const auto red = alpha(r);
    const auto green = format == Format::BC5 ? alpha(r) : red;
    Block result{};
    for (unsigned i = 0; i < 16; ++i)
      result[i] = {red[i], green[i],
                   format == Format::BC5 ? std::uint8_t(0) : red[i], 255};
    return result;
  }

  Channel opacity{};
  if (format == Format::BC2) {
    for (unsigned i = 0; i < 16; i += 2) {
      const auto a = r.u8();
      opacity[i] = static_cast<std::uint8_t>((a & 15) * 17);
      opacity[i + 1] = static_cast<std::uint8_t>((a >> 4) * 17);
    }
  } else
    opacity = alpha(r);
  auto result = colors(r, false);
  for (unsigned i = 0; i < 16; ++i)
    result[i][3] = opacity[i];
  return result;
}

} // namespace

Image read_dds(Bytes data) {
  Reader r{data};
  if (r.text(4) != "DDS " || r.u32() != 124)
    throw std::runtime_error("bad DDS header");
  const auto flags = r.u32(), height = r.u32(), width = r.u32(),
             pitch = r.u32();
  r.take(52);
  const auto s = surface(r);
  auto image = make_image(width, height);
  if (s.format == Format::Raw) {
    const unsigned size = s.bits / 8;
    const auto stride = (flags & 8) && pitch ? pitch : size * width;
    if (stride < width * size || stride > r.left() / height)
      throw std::runtime_error("bad DDS pitch");
    for (unsigned y = 0; y < height; ++y) {
      Reader row{r.take(stride)};
      for (unsigned x = 0; x < width; ++x)
        put(image, x, y, s.masks(packed(row, size)));
    }
  } else {
    const auto block_size =
        s.format == Format::BC1 || s.format == Format::BC4 ? 8u : 16u;
    r.require(((width + 3) / 4) * ((height + 3) / 4) * block_size);
    for (unsigned y = 0; y < height; y += 4) {
      for (unsigned x = 0; x < width; x += 4) {
        const auto block = decode_block(r, s.format);
        for (unsigned j = 0; j < 4 && y + j < height; ++j)
          for (unsigned i = 0; i < 4 && x + i < width; ++i)
            put(image, x + i, y + j, block[j * 4 + i]);
      }
    }
  }
  if (s.premultiplied) {
    for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
      const unsigned a = image.rgba[i + 3];
      for (unsigned j = 0; j < 3; ++j) {
        auto &v = image.rgba[i + j];
        v = static_cast<std::uint8_t>(a ? std::min(255u, (v * 255u + a / 2) / a)
                                        : 0);
      }
    }
  }
  return image;
}

} // namespace openbus::assets::detail
