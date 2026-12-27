#pragma once

#include "assets.hpp"
#include "rail.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <bit>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>
#include <stdexcept>
#include <unordered_set>

namespace openbus::assets::detail {
namespace fs = std::filesystem;
using Bytes = std::span<const std::uint8_t>;

struct Reader {
    Bytes data;
    std::size_t pos = 0;
    OPENBUS_TRACE_LEAF std::size_t left() const { return data.size() - pos; }
    OPENBUS_TRACE_LEAF void require(std::size_t n) const {
        if (n > left()) throw std::runtime_error("unexpected end of data at " + std::to_string(pos));
    }
    OPENBUS_TRACE_LEAF Bytes take(std::size_t n) {
        require(n);
        const auto out = data.subspan(pos, n);
        pos += n;
        return out;
    }
    OPENBUS_TRACE_LEAF std::string_view text(std::size_t n) {
        const auto b = take(n);
        return {reinterpret_cast<const char*>(b.data()), n};
    }
    OPENBUS_TRACE_LEAF std::uint8_t u8() { require(1); return data[pos++]; }
    OPENBUS_TRACE_LEAF std::uint16_t u16() {
        const auto a = u8();
        return static_cast<std::uint16_t>(a + (u8() << 8));
    }
    OPENBUS_TRACE_LEAF std::uint32_t u32() {
        const std::uint32_t a = u16();
        return a | (std::uint32_t(u16()) << 16);
    }
    OPENBUS_TRACE_LEAF std::uint32_t integer(bool wide) { return wide ? u32() : u16(); }
    OPENBUS_TRACE_LEAF float real() {
        const auto v = std::bit_cast<float>(u32());
        if (!std::isfinite(v)) throw std::runtime_error("non-finite float at " + std::to_string(pos - 4));
        return v;
    }
    OPENBUS_TRACE_LEAF Point3 point() { return {real(), real(), real()}; }
};

constexpr std::uint32_t max_vertices = 4'000'000;
constexpr std::uint32_t max_faces = 4'000'000;
constexpr std::uint32_t max_materials = 65'535;

using Bone=SkinBone;
using Weight=SkinWeight;

struct Imported {
    std::shared_ptr<Mesh> mesh;
    Mat4 origin;
    std::shared_ptr<const Skin> skin{};
    std::size_t removed_vertices{}, removed_faces{};
};

struct Geometry {
    std::shared_ptr<const Mesh> mesh;
    Mat4 origin;
    std::shared_ptr<const Skin> skin{};
    std::vector<std::size_t> unresolved{};
};

struct FontIndex;

struct Cache {
    explicit Cache(const Content& content) : content(content) {}
    Content content;
    mutable std::mutex mutex;
    std::unordered_map<fs::path, Geometry> meshes;
    std::unordered_map<fs::path, std::weak_ptr<const Image>> images;
    std::unordered_map<fs::path, std::unordered_map<fs::path, fs::path>> textures;
    std::unordered_set<std::string> reported;
    std::vector<std::string> warnings;
    std::shared_ptr<FontIndex> fonts;

    Geometry mesh(const fs::path& path);
    fs::path texture(const fs::path& source, const fs::path& name);
    void warn(const std::string& message);
};

struct LibraryData {
    explicit LibraryData(const Content& content) : cache(std::make_shared<Cache>(content)) {}
    std::shared_ptr<Cache> cache;
    std::unordered_map<fs::path, std::shared_ptr<const Model>> models;
};

fs::path variant(const Content& content, const fs::path& base, std::string_view directory);
inline constexpr auto parking_texture=":standin/vehicle";
const std::shared_ptr<const Image>& parking_image();
std::shared_ptr<const Mesh> parking_standin(const ModelInfo& info);
std::shared_ptr<const Mesh> railway_standin(const ModelInfo& info, std::string_view stem);
std::shared_ptr<const Mesh> street_standin(const ModelInfo& info, std::string_view stem);
std::shared_ptr<const Mesh> rolling_standin(const Model&,const RailSpec&);

std::string decode_name(std::string_view name);
std::string trim(std::string_view s);
std::vector<std::uint8_t> bytes(const fs::path& path);
Imported read_o3d(const fs::path& path);
Imported read_x(const fs::path& path);
Image read_image(const fs::path& path);
std::optional<Glyph> find_glyph(Cache&, Library&, std::string_view font, char16_t character);
std::shared_ptr<ModelData> read_model(std::shared_ptr<Cache> cache, const fs::path& path);

// Turn per-triangle material selections into contiguous draw ranges.
void batch(Mesh& mesh, std::span<const std::uint32_t> materials);

} // namespace openbus::assets::detail
