#pragma once

#include "assets.hpp"
#include "rail.hpp"
#include "platform/trace_detail.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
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
    // The formats store little-endian words, often at unaligned offsets.
    // Copy an entire checked word and byteswap only on big-endian targets.
    template<class T>
    OPENBUS_TRACE_LEAF T word() {
        static_assert(std::endian::native == std::endian::little ||
                      std::endian::native == std::endian::big);
        require(sizeof(T));
        T value;
        std::memcpy(&value, data.data() + pos, sizeof(T));
        pos += sizeof(T);
        if constexpr(std::endian::native == std::endian::big)
            return std::byteswap(value);
        return value;
    }
    OPENBUS_TRACE_LEAF std::uint16_t u16() { return word<std::uint16_t>(); }
    OPENBUS_TRACE_LEAF std::uint32_t u32() { return word<std::uint32_t>(); }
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
    std::size_t fallback_faces{};
};

struct Geometry {
    std::shared_ptr<const Mesh> mesh;
    Mat4 origin;
    std::shared_ptr<const Skin> skin{};
    std::vector<std::size_t> unresolved{};
    bool imported_rigid = false;
    std::shared_ptr<const MeshLods> lods{};
};

struct FontIndex;

struct Cache {
    explicit Cache(const Content& content, MeshOptimization optimization) : content(content), optimization(optimization) {}
    Content content;
    const MeshOptimization optimization;
    bool prepare_lods = false;
    mutable std::mutex mutex;
    std::unordered_map<fs::path, Geometry> meshes;
    std::unordered_map<const Mesh*, std::shared_ptr<const Mesh>> opaque_meshes;
    std::unordered_map<const Mesh*, std::shared_ptr<const MeshLods>> generated_lods;
    MeshOptimizationStats mesh_stats;
    std::unordered_map<fs::path, std::weak_ptr<const Image>> images;
    std::unordered_map<fs::path, std::unordered_map<fs::path, fs::path>> textures;
    std::unordered_map<fs::path, std::unordered_map<std::string, fs::path>> variants, variant_folders;
    std::unordered_set<std::string> reported;
    std::vector<std::string> warnings;
    std::shared_ptr<FontIndex> fonts;

    Geometry mesh(const fs::path& path);
    std::shared_ptr<const Mesh> opaque_mesh(const std::shared_ptr<const Mesh>& source);
    std::shared_ptr<const MeshLods> mesh_lods(const std::shared_ptr<const Mesh>& source);
    fs::path texture(const fs::path& source, const fs::path& name);
    fs::path texture_variant(const fs::path& base, std::string_view directory);
    void warn(const std::string& message);
};

struct LibraryData {
    explicit LibraryData(const Content& content, MeshOptimization optimization) : cache(std::make_shared<Cache>(content, optimization)) {}
    std::shared_ptr<Cache> cache;
    std::unordered_map<fs::path, std::shared_ptr<const Model>> models;
};

inline constexpr auto parking_texture=":standin/vehicle";
const std::shared_ptr<const Image>& parking_image();
std::shared_ptr<const Mesh> parking_standin(const ModelInfo& info);
std::shared_ptr<const Mesh> railway_standin(const ModelInfo& info, std::string_view stem);
std::shared_ptr<const Mesh> street_standin(const ModelInfo& info, std::string_view stem);
std::shared_ptr<const Mesh> rolling_standin(const Model&,const RailSpec&);

std::string decode_name(std::string_view name);
std::string trim(std::string_view s);
// Readers borrow a bounded view only while the file owns its input block.
// Nested imports and different decoder threads always use distinct blocks.
class FileInput {
    struct Block {
        std::unique_ptr<std::uint8_t[]> data;
        std::size_t capacity{};
    };
    static thread_local Block spare;
    Block block;
    std::size_t length;
public:
    explicit FileInput(const fs::path&);
    ~FileInput();
    Bytes bytes() const & {return {block.data.get(),length};}
    Bytes bytes() const && = delete;
};
Imported read_o3d(const fs::path& path);
Imported read_x(const fs::path& path);
// Exact attribute remapping preserves all unique vertices and triangle order.
void optimize_vertex_locality(Mesh& mesh);
// Reorder triangles within their original material section, then remap fetches.
// The caller must establish that the model's opaque depth-writing state is fixed.
bool optimize_opaque_cache(Mesh& mesh);
MeshLods::Levels simplify_mesh_lods(const Mesh& mesh);
Image read_image(const fs::path& path);
std::optional<Glyph> find_glyph(Cache&, Library&, std::string_view font, char16_t character);
std::shared_ptr<ModelData> read_model(std::shared_ptr<Cache> cache, const fs::path& path);

// Turn per-triangle material selections into contiguous draw ranges.
void batch(Mesh& mesh, std::span<const std::uint32_t> materials);

} // namespace openbus::assets::detail
