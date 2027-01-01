#pragma once

#include "pipelines.hpp"

#include <bit>

namespace openbus::render::diligent {
// The surface shader's texture slots. The comparison sampler never shares
// the ordinary sampler2D array, even for an unshadowed view.
enum SurfaceSlot : unsigned {
  Albedo, ShadowMap, Night, Light, Reflection, ReflectionMask, Alpha, Bump,
  Coverage, Detail, Ground, Light1, Light2, Light3, SurfaceSlots
};

// The base vertex and first index allow one binding for every visible mesh.
// New ranges append without relocating older ranges, including across views.
class MeshArena {
public:
  struct Range {
    dg::Uint32 vertex, index;
  };
  explicit MeshArena(const Context &context) : gpu(context) {}
  void clear();
  // Returns true when compaction invalidates even live geometry offsets.
  bool sweep();
  OPENBUS_TRACE_LEAF Range resolve(const std::shared_ptr<const Mesh> &);
  void bind();
  std::size_t size() const { return allocations.size(); }
  std::size_t storage_bytes() const {
    return (vertices ? static_cast<std::size_t>(vertices->GetDesc().Size) : 0) +
           (indices ? static_cast<std::size_t>(indices->GetDesc().Size) : 0);
  }

private:
  const Context &gpu;
  struct Allocation {
    std::weak_ptr<const Mesh> owner;
    Range range;
    std::size_t bytes;
  };
  std::unordered_map<const Mesh *, Allocation> allocations;
  struct Lookup {
    const Mesh *mesh{};
    Range range{};
  };
  std::array<Lookup, 4096> recent{};
  BufferHandle vertices, indices;
  std::size_t vertex_count{}, index_count{}, retired{};
  std::vector<Vertex> new_vertices;
  std::vector<dg::Uint32> new_indices;
};

struct SurfaceEntry {
  Texture *texture;
  dg::ITextureView *albedo;
  RasterState raster;
  dg::Uint32 record;
  MeshArena::Range geometry{};
};

struct SurfaceLookup {
  dg::Uint32 base{}, night{};
  // Indirect fades reuse resolved material files with per-view constants.
  dg::Uint32 fade_base{}, fade_night{};
  bool variable{};
  dg::Uint32 &select(bool lit, bool fading = false) {
    if (fading)
      return variable && lit ? fade_night : fade_base;
    return variable && lit ? night : base;
  }
};

// Packets stay in the planner's order. Each command indexes one or more
// consecutive records. Only adjacent compatible raster states share a call.
template <class Params> class Indirect : private Program {
  static constexpr bool surface = std::is_same_v<Params, SurfaceParams>;
  static constexpr auto slot_count = surface ? unsigned(SurfaceSlots) : 3u;
  static constexpr unsigned capacity = OPENBUS_TEXTURE_SLOTS;
  static_assert(std::has_single_bit(capacity) && capacity > slot_count);

public:
  using Textures = std::array<dg::ITextureView *, slot_count>;
  using Program::enhancement;
  Indirect(const Context &, MeshArena &);
  void begin(std::size_t count, dg::ITextureView *white,
             dg::ITextureView *depth = nullptr, const Lighting *lights = nullptr);
  OPENBUS_TRACE_LEAF void add(const Packet &, const Params &, const Textures &,
                              RasterState, bool batch_opaque_scenery = false);
  OPENBUS_TRACE_LEAF void add_solid_caster(const Packet &, const Mat4 &light)
      requires (!surface);
  // Albedo-only scenery uses a persistent range at the start of Packets.
  // A material's slot remains valid across views until the next reset.
  void reset_prefix(std::size_t count);
  OPENBUS_TRACE_LEAF bool retain(const Params &, const Packet &);
  OPENBUS_TRACE_LEAF void add_retained(const Packet &, dg::Uint32 id,
      dg::ITextureView *albedo, RasterState, bool batch_opaque_scenery,
      const MeshArena::Range &);
  bool persistent = false, primary = false, compute = false;
  std::size_t expanded_draws{}, resident_draws{};
  static constexpr std::size_t min_block = 8;
  OPENBUS_TRACE_LEAF std::size_t add_block(std::span<const Packet>,
      const SurfaceEntry &head, std::span<const SurfaceLookup>, std::span<const SurfaceEntry>,
      bool batch, std::uint64_t frame_id, const Environment &) requires surface;
  std::size_t draw();
  std::size_t submissions() const { return calls; }
  std::size_t table_hits() const { return hits; }
  std::size_t repeated() const { return copied; }
  void sweep();
  void clear() {
    bindings.clear();
    resident = {};
    expanded_gpu.Release();
    packed_gpu.Release();
    reset_prefix(0);
  }

private:
  struct Record {
    Params params;
    std::array<dg::Uint32, surface ? 16 : 4> maps;
    explicit Record(const Params &p) : params(p), maps{} {}
  };
  static_assert(sizeof(Record) == (surface ? 272 : 144));
  static constexpr dg::Uint32 max_records = 1u << OPENBUS_PACKET_BITS;
  static_assert(max_records * sizeof(Record) <= (128u << 20));
  static_assert(OPENBUS_PACKET_BITS + std::countr_zero(capacity) <= 31);
  // Layout of one Vulkan indexed indirect command in the arguments buffer.
  struct Command {
    dg::Uint32 indices, instances, first, base_vertex, first_instance;
    bool operator==(const Command &) const = default;
  };
  static_assert(sizeof(Command) == 20);
  struct Run {
    dg::Uint32 first, count;
    RasterState raster;
    std::size_t table;
  };
  struct Table {
    std::array<dg::IDeviceObject *, capacity> views;
    dg::Uint32 used;
  };
  struct Binding {
    // The resource binding retains all three kinds of borrowed objects.
    Handle<dg::IShaderResourceBinding> resources;
    dg::IBufferView *data;
    dg::ITextureView *shadow;
    Table table;
    std::uint64_t last;
  };
  struct Entry {
    dg::ITextureView *view;
    dg::Uint32 index;
    std::uint64_t stamp;
  };
  struct Block {
    struct Section {
      dg::Uint32 slot, indices;
    };
    struct Image {
      Texture *texture;
      dg::ITextureView *view;
      dg::Uint32 index;
    };
    std::vector<Section> sections;
    std::vector<std::pair<dg::Uint32, bool>> switches;
    std::vector<Image> images;
    std::vector<Command> arguments;
    bool batch{};
  };
  std::array<Block, surface ? 1024 : 0> blocks;
  Block staging;
  MeshArena &meshes;
  const dg::Uint32 max_draws;
  const Mesh *last_mesh{};
  MeshArena::Range last_range{};
  BufferHandle records_gpu, commands_gpu;
  struct Projection {
    std::array<float,16> vp{};
    Point3 origin{};
    bool operator==(const Projection &) const = default;
  } projection;
  struct Resident {
    Projection view;
    BufferHandle buffer;
    std::vector<Command> previous;
  };
  std::array<Resident, 2> resident;
  Handle<dg::IPipelineState> assembly;
  BufferHandle packed_gpu, expanded_gpu;
  std::vector<std::array<dg::Uint32, 4>> packed;
  bool expand_commands();
  dg::Uint32 prefix_capacity{}, uploaded{};
  std::vector<Record> pending;
  std::vector<Record> records;
  std::vector<Command> commands;
  std::vector<Run> runs;
  std::vector<Table> tables;
  std::vector<Binding> bindings;
  std::array<Entry, 2 * capacity> slots{};
  std::uint64_t stamp{};
  dg::ITextureView *white{}, *shadow{};
  const Packet *previous{};
  std::size_t calls{}, indexed{}, hits{}, copied{};
  std::uint64_t frame{};
  void new_table();
  [[gnu::always_inline]] OPENBUS_TRACE_LEAF void prepare_command();
  [[gnu::always_inline]] OPENBUS_TRACE_LEAF void append(const Packet &, dg::Uint32 id, RasterState, bool batch,
                                 const MeshArena::Range * = nullptr);
  OPENBUS_TRACE_LEAF dg::Uint32 slot(dg::ITextureView *);
  Handle<dg::IShaderResourceBinding> bind_table(dg::IPipelineState *, const Table &);
  OPENBUS_TRACE_BOUNDARY void flush();
};
} // namespace openbus::render::diligent
