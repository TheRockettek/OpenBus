#include "image.hpp"

#ifdef OPENBUS_ASSET_PNG
#include <png.h>
#endif
#ifdef OPENBUS_ASSET_JPEG
#include <turbojpeg.h>
#include <utility>
#endif

namespace openbus::assets::detail {
namespace {

OPENBUS_TRACE_LEAF Pixel bgr(Reader &r, unsigned depth, bool alpha) {
  if (depth == 15 || depth == 16) {
    return Masks{{0x7c00, 0x03e0, 0x001f, alpha ? 0x8000u : 0u}}(r.u16());
  }
  if (depth != 24 && depth != 32)
    throw std::runtime_error("unsupported BGR bit depth");
  const auto b = r.u8(), g = r.u8(), red = r.u8();
  Pixel out{red, g, b, 255};
  if (depth == 32) {
    const auto a = r.u8();
    if (alpha)
      out[3] = a;
  }
  return out;
}

// The caller validates the whole source row, including any BMP padding.
// A fixed pixel stride lets the compiler vectorize the channel shuffle.
template <unsigned Channels>
OPENBUS_TRACE_LEAF bool bgr_row(const std::uint8_t *src, std::uint8_t *dst,
                                unsigned width) {
  static_assert(Channels == 3 || Channels == 4);
  std::uint8_t alpha = 0;
  for (unsigned x = 0; x < width; ++x) {
    dst[4 * x] = src[Channels * x + 2];
    dst[4 * x + 1] = src[Channels * x + 1];
    dst[4 * x + 2] = src[Channels * x];
    if constexpr (Channels == 4) {
      const auto a = src[Channels * x + 3];
      dst[4 * x + 3] = a;
      alpha |= a;
    } else
      dst[4 * x + 3] = 255;
  }
  return alpha != 0;
}

OPENBUS_TRACE_BOUNDARY Image read_bmp(Bytes data) {
  Reader r{data};
  if (r.text(2) != "BM")
    throw std::runtime_error("bad BMP signature");
  r.take(8);
  const auto offset = r.u32(), header = r.u32();
  const bool core =
      header == 12; // Legacy BITMAPCOREHEADER in some OFT glyph sheets.
  if (!core && (header < 40 || header > 124))
    throw std::runtime_error("unsupported BMP header");
  const auto width = core ? r.u16() : r.u32(),
             signed_height = core ? r.u16() : r.u32();
  const bool top = (signed_height >> 31) != 0;
  const auto height = top ? 0u - signed_height : signed_height;
  if (r.u16() != 1)
    throw std::runtime_error("multi-plane BMP");
  const unsigned depth = r.u16(), compression = core ? 0u : r.u32();
  const bool masks = compression == 3 || compression == 6;
  if ((compression && !masks) || (masks && depth != 16 && depth != 32))
    throw std::runtime_error("unsupported BMP compression");
  if (depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 &&
      depth != 32)
    throw std::runtime_error("unsupported BMP bit depth");
  unsigned used = 0;
  if (!core) {
    r.take(12);
    used = r.u32();
    r.take(4);
  }
  Masks channels;
  if (masks) {
    for (unsigned i = 0; i < 3; ++i)
      channels.bits[i] = r.u32();
    if (header >= 56 || compression == 6)
      channels.bits[3] = r.u32();
  }
  if (r.pos < 14 + header)
    r.take(14 + header - r.pos);

  std::array<Pixel, 256> palette{};
  // Some indexed exporters omit unused palette entries. A reference to an
  // omitted entry is displayed as opaque black, as in Windows DIBs.
  palette.fill({0, 0, 0, 255});
  unsigned entries = 0;
  if (depth <= 8) {
    entries = used ? used : 1u << depth;
    if (entries > palette.size())
      throw std::runtime_error("oversize BMP palette");
    for (unsigned i = 0; i < entries; ++i)
      palette[i] = bgr(r, core ? 24 : 32, false);
  }
  if (offset < r.pos || offset > data.size())
    throw std::runtime_error("bad BMP data offset");
  const std::size_t stride = ((std::size_t(width) * depth + 31) / 32) * 4;
  if (!stride || height > (data.size() - offset) / stride)
    throw std::runtime_error("truncated BMP data");
  auto image = make_image(width, height);
  bool has_alpha = false;
  for (unsigned row = 0; row < height; ++row) {
    const unsigned y = top ? row : height - row - 1;
    Reader pixels{data.subspan(offset + stride * row, stride)};
    auto *dst = image.rgba.data() + 4 * y * width;
    if (depth == 24) {
      bgr_row<3>(pixels.data.data(), dst, width);
      continue;
    }
    if (depth == 32 && !masks) {
      has_alpha |= bgr_row<4>(pixels.data.data(), dst, width);
      continue;
    }
    for (unsigned x = 0; x < width; ++x) {
      Pixel color;
      if (depth <= 8) {
        const auto bit = x * depth;
        const unsigned i = (pixels.data[bit / 8] >> (8 - depth - bit % 8)) &
                           ((1u << depth) - 1);
        color = palette[i];
      } else if (masks)
        color = channels(packed(pixels, depth / 8));
      else
        color = bgr(pixels, depth, depth == 32);
      put(image, x, y, color);
    }
  }
  // Most BI_RGB writers leave the high byte zero. Preserve a meaningful
  // alpha plane when present, including explicit all-zero alpha bitfields.
  if (depth == 32 && !masks && !has_alpha)
    for (std::size_t i = 3; i < image.rgba.size(); i += 4)
      image.rgba[i] = 255;
  return image;
}

OPENBUS_TRACE_LEAF Pixel tga_pixel(Reader &r, unsigned kind, unsigned depth,
                                   unsigned desc, unsigned first,
                                   const std::vector<Pixel> &palette) {
  if (kind == 2)
    return bgr(r, depth, depth == 32 || (desc & 15) != 0);
  if (depth != 8 && depth != 16)
    throw std::runtime_error("unsupported TGA pixel size");
  if (kind == 3) {
    const auto c = r.u8();
    return {c, c, c, depth == 16 ? r.u8() : std::uint8_t(255)};
  }
  const unsigned index = depth == 16 ? r.u16() : r.u8();
  if (index < first || index - first >= palette.size())
    throw std::runtime_error("TGA palette index out of range");
  return palette[index - first];
}

// True-color TGA packets may span several rows. Bound each packet once,
// then split it at row ends so the same conversion works bottom-up too.
template <unsigned Channels>
void tga_runs(Reader &r, Image &image, unsigned width, unsigned height,
              bool top) {
  unsigned x = 0, row = 0;
  while (row < height) {
    const unsigned packet = r.u8();
    unsigned left = 1 + (packet & 127);
    if (left > (height - row) * width - x)
      throw std::runtime_error("TGA packet exceeds image");
    const bool repeat = (packet & 128) != 0;
    const auto source = r.take((repeat ? 1 : left) * Channels);
    auto *src = source.data();
    Pixel color{};
    if (repeat)
      bgr_row<Channels>(src, color.data(), 1);
    while (left) {
      const auto n = std::min(left, width - x);
      const auto y = top ? row : height - row - 1;
      auto *out = image.rgba.data() + 4 * (y * width + x);
      if (repeat) {
        for (unsigned i = 0; i < n; ++i)
          std::memcpy(out + 4 * i, color.data(), 4);
      } else {
        bgr_row<Channels>(src, out, n);
        src += Channels * n;
      }
      left -= n;
      x += n;
      if (x == width) {
        x = 0;
        ++row;
      }
    }
  }
}

OPENBUS_TRACE_BOUNDARY Image read_tga(Bytes data) {
  Reader r{data};
  const auto id = r.u8(), map = r.u8(), type = r.u8();
  const unsigned first = r.u16(), entries = r.u16(), entry_bits = r.u8();
  r.take(4);
  const unsigned width = r.u16(), height = r.u16(), depth = r.u8(),
                 desc = r.u8();
  const bool rle = (type & 8) != 0;
  const unsigned kind = type & ~8u;
  if (kind < 1 || kind > 3 || map > 1 || (kind == 1 && !map) || desc & 0xc0)
    throw std::runtime_error("unsupported TGA type");
  r.take(id);
  std::vector<Pixel> palette;
  if (map) {
    if (first + entries > 65536)
      throw std::runtime_error("bad TGA palette range");
    palette.reserve(entries);
    for (unsigned i = 0; i < entries; ++i)
      palette.push_back(bgr(r, entry_bits, entry_bits != 15));
  }
  auto image = make_image(width, height);
  if (kind == 2 && !(desc & 16) && (depth == 24 || depth == 32)) {
    if (rle) {
      if (depth == 24)
        tga_runs<3>(r, image, width, height, (desc & 32) != 0);
      else
        tga_runs<4>(r, image, width, height, (desc & 32) != 0);
      return image;
    }
    for (unsigned row = 0; row < height; ++row) {
      const auto y = desc & 32 ? row : height - row - 1;
      auto *dst = image.rgba.data() + 4 * y * width;
      const auto src = r.take(width * (depth / 8));
      if (depth == 24)
        bgr_row<3>(src.data(), dst, width);
      else
        bgr_row<4>(src.data(), dst, width);
    }
    return image;
  }
  for (unsigned i = 0; i < width * height;) {
    const unsigned packet = rle ? r.u8() : 0;
    const unsigned n = 1 + (packet & 127);
    if (n > width * height - i)
      throw std::runtime_error("TGA packet exceeds image");
    auto color = tga_pixel(r, kind, depth, desc, first, palette);
    for (unsigned j = 0; j < n; ++j, ++i) {
      if (j && !(packet & 128))
        color = tga_pixel(r, kind, depth, desc, first, palette);
      const auto col = i % width, row = i / width;
      put(image, desc & 16 ? width - col - 1 : col,
          desc & 32 ? row : height - row - 1, color);
    }
  }
  return image;
}

#ifdef OPENBUS_ASSET_PNG
Image read_png(Bytes data) {
  png_image png{};
  png.version = PNG_IMAGE_VERSION;
  const auto destroy = [](png_image *descriptor) {
    png_image_free(descriptor);
  };
  const std::unique_ptr<png_image, decltype(destroy)> guard(&png, destroy);
  if (!png_image_begin_read_from_memory(&png, data.data(), data.size()))
    throw std::runtime_error(png.message);
  auto image = make_image(png.width, png.height);
  png.format = PNG_FORMAT_RGBA;
  if (!png_image_finish_read(&png, nullptr, image.rgba.data(), 0, nullptr))
    throw std::runtime_error(png.message);
  return image;
}
#endif

#ifdef OPENBUS_ASSET_JPEG
Image read_jpeg(Bytes data) {
  if (!std::in_range<unsigned long>(data.size()))
    throw std::runtime_error("JPEG input exceeds decoder size limit");
  const auto size = static_cast<unsigned long>(data.size());
  const auto destroy = [](tjhandle h) { tjDestroy(h); };
  const std::unique_ptr<void, decltype(destroy)> handle(tjInitDecompress(),
                                                        destroy);
  if (!handle)
    throw std::runtime_error("JPEG decoder unavailable");
  int w = 0, h = 0, subsampling = 0, colorspace = 0;
  if (tjDecompressHeader3(handle.get(), data.data(), size, &w, &h, &subsampling,
                          &colorspace))
    throw std::runtime_error(tjGetErrorStr2(handle.get()));
  auto image = make_image(static_cast<unsigned>(w), static_cast<unsigned>(h));
  if (tjDecompress2(handle.get(), data.data(), size, image.rgba.data(), w, 0, h,
                    TJPF_RGBA, 0))
    throw std::runtime_error(tjGetErrorStr2(handle.get()));
  return image;
}
#endif

} // namespace

Image read_image(const fs::path &path) {
  const auto ext = key(path.extension().string());
  const FileInput input(path);
  const auto data = input.bytes();
  Reader r{data};
  const auto magic = r.text(4);
  if (magic == "DDS ")
    return read_dds(data);
  if (magic.starts_with("BM"))
    return read_bmp(data);
  if (magic == "\x89PNG") {
#ifdef OPENBUS_ASSET_PNG
    return read_png(data);
#else
    throw std::runtime_error("PNG support unavailable at build time");
#endif
  }
  if (magic.starts_with("\xff\xd8\xff")) {
#ifdef OPENBUS_ASSET_JPEG
    return read_jpeg(data);
#else
    throw std::runtime_error("JPEG support unavailable at build time");
#endif
  }
  // Some add-ons keep the advertised extension when saving a TGA.
  // TGA 2.0 has an unambiguous signature at the end of its 26-byte
  // footer. Do not let short pixel data consume the footer itself.
  constexpr char footer[] = "TRUEVISION-XFILE.";
  const auto view = Bytes(data);
  if (view.size() >= 26 &&
      std::ranges::equal(view.last(sizeof(footer)), footer))
    return read_tga(view.first(view.size() - 26));
  if (ext == ".tga")
    return read_tga(view);
  throw std::runtime_error("unknown image signature");
}

} // namespace openbus::assets::detail
