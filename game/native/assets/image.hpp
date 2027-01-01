#pragma once

#include "detail.hpp"

namespace openbus::assets::detail {

using Pixel = std::array<std::uint8_t, 4>;

inline Image make_image(std::uint32_t width, std::uint32_t height) {
    if (!width || !height || width > 16384 || height > 16384 ||
        width * height > 64 * 1024 * 1024) throw std::runtime_error("unsupported texture dimensions");
    return {static_cast<int>(width), static_cast<int>(height),
            std::vector<std::uint8_t>(4u * width * height)};
}

OPENBUS_TRACE_LEAF inline void put(Image& image, unsigned x, unsigned y, const Pixel& color) {
    auto* dst = image.rgba.data() + 4u * (y * static_cast<unsigned>(image.width) + x);
    std::copy(color.begin(), color.end(), dst);
}

OPENBUS_TRACE_LEAF inline std::uint32_t packed(Reader& r, unsigned byte_count) {
    std::uint32_t out = 0;
    for (unsigned i = 0; i < byte_count; ++i) out |= std::uint32_t(r.u8()) << (i * 8);
    return out;
}

struct Masks {
    std::array<std::uint32_t, 4> bits{};
    OPENBUS_TRACE_LEAF Pixel operator()(std::uint32_t word) const {
        Pixel color{255, 255, 255, 255};
        for (std::size_t i = 0; i < 4; ++i) {
            const auto mask = bits[i];
            if (!mask) continue;
            const auto shift = std::countr_zero(mask);
            const auto range = mask >> shift;
            const auto raw = (word & mask) >> shift;
            color[i] = static_cast<std::uint8_t>((std::uint64_t(raw) * 255 + range / 2) / range);
        }
        return color;
    }
};

Image read_dds(Bytes data);

} // namespace openbus::assets::detail
