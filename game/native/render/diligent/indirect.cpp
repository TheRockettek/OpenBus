#include "indirect.hpp"

#include <bit>
#include <bitset>
#include <limits>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
#include "draw.comp.h"
template <class T>
void reserve(const Context &gpu, const char *name, BIND_FLAGS usage,
             BufferHandle &buffer, std::size_t preserve, std::size_t count) {
  if (!buffer || buffer->GetDesc().Size < count * sizeof(T)) {
    BufferDesc desc;
    desc.Name = name;
    desc.Size = std::bit_ceil(std::max<std::size_t>(count, 1024)) * sizeof(T);
    desc.BindFlags = usage;
    desc.Usage = USAGE_DEFAULT;
    if (usage & (BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS)) {
      desc.Mode = BUFFER_MODE_STRUCTURED;
      desc.ElementByteStride = sizeof(T);
    }
    BufferHandle next;
    gpu.device->CreateBuffer(desc, nullptr, &next);
    if (!next)
      throw std::runtime_error(std::string("Cannot allocate ") + name);
    if (preserve)
      gpu.commands->CopyBuffer(buffer, 0, transition, next, 0,
                               preserve * sizeof(T), transition);
    buffer = std::move(next);
  }
}

template <class T>
void upload(const Context &gpu, const char *name, BIND_FLAGS usage,
            BufferHandle &buffer, std::size_t offset, std::vector<T> &items) {
  if (items.empty())
    return;
  reserve<T>(gpu, name, usage, buffer, offset, offset + items.size());
  gpu.commands->UpdateBuffer(buffer, offset * sizeof(T),
                             items.size() * sizeof(T), items.data(),
                             transition);
}

IShaderResourceVariable *variable(IShaderResourceBinding *binding,
                                  SHADER_TYPE stage, const char *name) {
  auto *slot = binding->GetVariableByName(stage, name);
  if (!slot)
    throw std::runtime_error(std::string("Missing indirect resource ") + name);
  return slot;
}
} // namespace

void MeshArena::clear() {
  recent.fill({});
  allocations.clear();
  new_vertices.clear();
  new_indices.clear();
  vertex_count = index_count = retired = 0;
  vertices.Release();
  indices.Release();
}

bool MeshArena::sweep() {
  const auto removed = std::erase_if(allocations, [&](const auto &entry) {
    if (!entry.second.owner.expired())
      return false;
    retired += entry.second.bytes;
    return true;
  });
  // Recycled mesh addresses and compaction must never see old offsets.
  if (removed)
    recent.fill({});
  const auto size =
      vertex_count * sizeof(Vertex) + index_count * sizeof(Uint32);
  // Keep live offsets stable across frames. Repack only after substantial
  // turnover, when a new visible set can reclaim at least half the storage.
  if (allocations.empty() || (retired > (32u << 20) && retired > size / 2)) {
    const bool compact = !allocations.empty();
    if (compact)
      recent.fill({});
    allocations.clear();
    vertex_count = index_count = retired = 0;
    return compact;
  }
  return false;
}

MeshArena::Range MeshArena::resolve(const std::shared_ptr<const Mesh> &mesh) {
  const auto hash = (reinterpret_cast<std::uintptr_t>(mesh.get()) >> 3) *
                    0x9e3779b97f4a7c15ull;
  auto &cached = recent[hash >> (64 - std::countr_zero(recent.size()))];
  if (cached.mesh == mesh.get())
    return cached.range;
  const auto [entry, inserted] = allocations.try_emplace(mesh.get());
  if (inserted) {
    const auto vertex = vertex_count + new_vertices.size();
    const auto index = index_count + new_indices.size();
    if (vertex + mesh->vertices.size() > std::numeric_limits<Int32>::max() ||
        index + mesh->indices.size() > std::numeric_limits<Uint32>::max())
      throw std::length_error("Indirect geometry exceeds addressable range");
    entry->second = {mesh,
                     {static_cast<Uint32>(vertex), static_cast<Uint32>(index)},
                     mesh->vertices.size() * sizeof(Vertex) +
                         mesh->indices.size() * sizeof(Uint32)};
    new_vertices.insert(new_vertices.end(), mesh->vertices.begin(),
                        mesh->vertices.end());
    new_indices.insert(new_indices.end(), mesh->indices.begin(),
                       mesh->indices.end());
    gpu.loading_heartbeat();
  }
  cached = {mesh.get(), entry->second.range};
  return cached.range;
}

void MeshArena::bind() {
  upload(gpu, "World vertices", BIND_VERTEX_BUFFER, vertices, vertex_count,
         new_vertices);
  upload(gpu, "World indices", BIND_INDEX_BUFFER, indices, index_count,
         new_indices);
  vertex_count += new_vertices.size();
  index_count += new_indices.size();
  new_vertices.clear();
  new_indices.clear();
  // Release temporary startup copies, keeping space for smaller streamed loads.
  if (new_vertices.capacity() * sizeof(Vertex) > (8u << 20))
    std::vector<Vertex>().swap(new_vertices);
  if (new_indices.capacity() * sizeof(Uint32) > (8u << 20))
    std::vector<Uint32>().swap(new_indices);
  IBuffer *stream = vertices;
  constexpr Uint64 offset = 0;
  gpu.commands->SetVertexBuffers(0, 1, &stream, &offset, transition,
                                 SET_VERTEX_BUFFERS_FLAG_RESET);
  gpu.commands->SetIndexBuffer(indices, 0, transition);
}

template <class Params>
Indirect<Params>::Indirect(const Context &context, MeshArena &arena)
    : Program(context, surface ? Pass::IndirectSurface : Pass::IndirectShadow,
              sizeof(Params), {}),
      meshes(arena),
      max_draws(gpu.device->GetAdapterInfo().DrawCommand.MaxDrawIndirectCount) {
}

template <class Params>
void Indirect<Params>::begin(std::size_t count, ITextureView *fallback,
                             ITextureView *depth, const Lighting *lights) {
  calls = indexed = hits = copied = expanded_draws = resident_draws = 0;
  if (compute && lights)
    projection = {lights->vp.m, lights->camera_origin};
  last_mesh = nullptr;
  white = fallback;
  shadow = depth;
  if constexpr (surface)
    write_buffer(gpu, lighting, lights, sizeof(Lighting));
  count = std::min<std::size_t>(count, max_records);
  records.reserve(count);
  commands.reserve(count);
  previous = nullptr;
  runs.clear();
  commands.clear();
  records.clear();
  tables.clear();
  new_table();
}

template <class Params> void Indirect<Params>::new_table() {
  auto &table = tables.emplace_back();
  table.views.fill(white);
  table.used = 1;
  ++stamp;
  previous = nullptr;
}

template <class Params> Uint32 Indirect<Params>::slot(ITextureView *view) {
  if (view == white)
    return 0;
  // Hash address high bits as texture views are often strongly aligned.
  const auto key =
      (reinterpret_cast<std::uintptr_t>(view) >> 3) * 0x9e3779b97f4a7c15ull;
  auto index = key >> (64 - std::countr_zero(2 * capacity));
  for (;;) {
    auto &entry = slots[index];
    if (entry.stamp != stamp) {
      auto &table = tables.back();
      entry = {view, table.used++, stamp};
      table.views[entry.index] = view;
      return entry.index;
    }
    if (entry.view == view)
      return entry.index;
    index = (index + 1) & (slots.size() - 1);
  }
}

template <class Params> void Indirect<Params>::reset_prefix(std::size_t count) {
  // Keep at least half the address range free for dynamic records.
  prefix_capacity =
      static_cast<Uint32>(std::min<std::size_t>(count, max_records / 2));
  for (auto &slot : resident)
    slot.previous.clear();
  uploaded = 0;
  pending.clear();
  for (auto &block : blocks) {
    block.arguments.clear();
    block.images.clear();
    block.sections.clear();
    block.switches.clear();
  }
}

template <class Params>
bool Indirect<Params>::retain(const Params &params, const Packet &packet) {
  if (uploaded + pending.size() >= prefix_capacity)
    return false;
  auto &record = pending.emplace_back(params);
  if constexpr (surface) {
    // Albedo-only retained records have no secondary image slots. Match
    // the exact section length because adjacent merged ranges may vary.
    const auto &part = *packet.part;
    if (compute && part.index_count &&
        packet.draw->source.layer == Layer::Scenery) {
      const auto &mesh = *packet.geometry();
      Point3 lo = mesh.vertices[mesh.indices[part.first_index]].position,
             hi = lo;
      for (auto index : std::span(mesh.indices)
                            .subspan(part.first_index, part.index_count)) {
        const auto p = mesh.vertices[index].position;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
      }
      const std::array<float, 6> box{lo.x, lo.y, lo.z, hi.x, hi.y, hi.z};
      std::memcpy(record.maps.data() + 8, box.data(), sizeof(box));
      record.maps[14] = part.index_count;
      record.maps[15] = 1;
    }
  }
  return true;
}

template <class Params> void Indirect<Params>::prepare_command() {
  if (records.size() + prefix_capacity == max_records ||
      commands.size() == max_records) {
    flush();
    new_table();
  } else if (tables.back().used + slot_count > capacity) {
    new_table();
  }
}

template <class Params>
void Indirect<Params>::add_retained(const Packet &packet, Uint32 id,
                                    ITextureView *albedo, RasterState raster,
                                    bool batch_opaque_scenery,
                                    const MeshArena::Range &range) {
  prepare_command();
  append(packet, id | (slot(albedo) << OPENBUS_PACKET_BITS), raster,
         batch_opaque_scenery, &range);
}

// Cache only consecutive immutable, single-image packets within one pass,
// raster state and texture table. A merged range retains its first original
// section, so its current index count is part of the identity as well.
template <class Params>
std::size_t Indirect<Params>::add_block(std::span<const Packet> packets,
                                        const SurfaceEntry &head,
                                        std::span<const SurfaceLookup> lookup,
                                        std::span<const SurfaceEntry> entries,
                                        bool batch, std::uint64_t frame_id,
                                        const Environment &sky)
  requires surface
{
  const auto &first = packets.front();
  // A preceding instance run may still accept this packet.
  if ((previous && previous->part == first.part) ||
      records.size() + prefix_capacity == max_records ||
      tables.back().used + slot_count > capacity)
    return 0;
  auto raster = head.raster;
  raster.blend = true;
  const auto table = tables.size() - 1;
  const bool extend = !runs.empty() && runs.back().table == table &&
                      runs.back().raster.index() == raster.index();
  const auto limit =
      std::min<std::size_t>({packets.size(), 128, max_records - commands.size(),
                             max_draws - (extend ? runs.back().count : 0)});
  if (limit < min_block)
    return 0;
  auto &block = blocks[(first.static_part * 0x9e3779b9u) >>
                       (32 - std::countr_zero(blocks.size()))];
  const auto matches = [&] {
    if (block.arguments.empty() || block.sections.size() > limit ||
        block.batch != batch ||
        tables.back().used + slot_count + block.images.size() > capacity)
      return false;
    for (std::size_t i = 0; i < block.sections.size(); ++i)
      if (packets[i].size_fade < 1.f ||
          packets[i].static_part != block.sections[i].slot ||
          packets[i].part->index_count != block.sections[i].indices)
        return false;
    for (auto [i, lit] : block.switches)
      if (packets[i].night_enabled(sky) != lit)
        return false;
    return true;
  };
  if (matches()) {
    // A vehicle or sign can occupy an earlier descriptor. Replay the same
    // first-use sequence, translating only the high bits of firstInstance.
    std::array<Uint32, capacity> slots_now;
    bool remap = false;
    for (const auto &image : block.images) {
      image.texture->last = frame_id;
      const auto index = slot(image.view);
      remap |= index != image.index;
      slots_now[image.index] = index << OPENBUS_PACKET_BITS;
    }
    if (!extend)
      runs.push_back({static_cast<Uint32>(commands.size()), 0, raster, table});
    runs.back().count += static_cast<Uint32>(block.arguments.size());
    if (remap) {
      for (auto command : block.arguments) {
        const auto slot_index = command.first_instance >> OPENBUS_PACKET_BITS;
        command.first_instance = (command.first_instance & (max_records - 1)) |
                                 slots_now[slot_index];
        commands.push_back(command);
      }
    } else {
      commands.insert(commands.end(), block.arguments.begin(),
                      block.arguments.end());
    }
    previous = &packets[block.sections.size() - 1];
    copied += block.sections.size();
    return block.sections.size();
  }
  staging.arguments.clear();
  staging.sections.clear();
  staging.images.clear();
  staging.switches.clear();
  staging.batch = batch;
  const auto start = commands.size();
  std::bitset<capacity> sampled;
  for (const auto &packet : packets.first(limit)) {
    if (packet.size_fade < 1.f || packet.static_part >= lookup.size() ||
        tables.back().used + slot_count > capacity)
      break;
    const auto &key = lookup[packet.static_part];
    const bool lit = key.variable && packet.night_enabled(sky);
    const auto id = lit ? key.night : key.base;
    if (!id)
      break;
    const auto &item = entries[id - 1];
    if (!item.texture || item.raster.index() != head.raster.index())
      break;
    item.texture->last = frame_id;
    const auto image = slot(item.albedo);
    append(packet, item.record | (image << OPENBUS_PACKET_BITS), item.raster,
           batch, &item.geometry);
    if (key.variable)
      staging.switches.emplace_back(
          static_cast<Uint32>(staging.sections.size()), lit);
    staging.sections.push_back({packet.static_part, packet.part->index_count});
    if (!sampled[image]) {
      sampled.set(image);
      staging.images.push_back({item.texture, item.albedo, image});
    }
  }
  const auto consumed = staging.sections.size();
  if (consumed >= min_block) {
    staging.arguments.assign(
        commands.begin() + static_cast<std::ptrdiff_t>(start), commands.end());
    std::swap(staging, block);
  }
  return consumed;
}

// Without alpha testing the shadow shader only reads the transform. Share
// that record across one draw and join adjacent triangle lists in order.
template <class Params>
void Indirect<Params>::add_solid_caster(const Packet &packet, const Mat4 &light)
  requires(!surface)
{
  prepare_command();
  if (previous && previous->draw == packet.draw &&
      !records.back().params.cutout) {
    auto &last = commands.back();
    if (last.first + last.indices ==
            last_range.index + packet.part->first_index &&
        last.indices % 3 == 0) {
      last.indices += packet.part->index_count;
      return;
    }
  } else {
    ShadowParams params{};
    params.transform = light * packet.draw->world;
    records.emplace_back(params);
  }
  constexpr RasterState raster{.depth_test = true, .depth_write = true};
  append(packet, static_cast<Uint32>(records.size() - 1), raster, false);
}

template <class Params>
void Indirect<Params>::add(const Packet &packet, const Params &params,
                           const Textures &textures, RasterState raster,
                           bool batch_opaque_scenery) {
  prepare_command();
  auto id = prefix_capacity + static_cast<Uint32>(records.size());
  auto &record = records.emplace_back(params);
  if constexpr (surface) {
    id |= slot(textures[Albedo]) << OPENBUS_PACKET_BITS;
    // Bits 8, 9 and 11 describe mirror, text and UV handling. Only the
    // remaining feature bits select additional sampled images.
    constexpr std::array<unsigned, 15> layers{
        Night,  Light, Reflection, ReflectionMask, Alpha, Bump,   Coverage,
        Detail, 0,     0,          Ground,         0,     Light1, Light2,
        Light3};
    for (auto mask = static_cast<unsigned>(params.layers) & 0x74ffu; mask;
         mask &= mask - 1) {
      const auto i = layers[static_cast<unsigned>(std::countr_zero(mask))];
      record.maps[i] = slot(textures[i]);
    }
  } else if (params.cutout) {
    record.maps[0] = slot(textures[0]);
    if (params.use_alpha_map)
      record.maps[1] = slot(textures[1]);
    if (params.use_coverage)
      record.maps[2] = slot(textures[2]);
  }
  append(packet, id, raster, batch_opaque_scenery);
}

template <class Params>
void Indirect<Params>::append(const Packet &packet, Uint32 id,
                              RasterState raster, bool batch_opaque_scenery,
                              const MeshArena::Range *range) {
  if constexpr (surface) {
    // The shader writes alpha one for opaque packets, so source-over
    // replaces the target exactly. Adjacent opaque and translucent packets
    // can now share a call while retaining depth, culling and draw order.
    const bool opaque = !raster.blend;
    raster.blend = true;
    // Use the same instancing boundaries as direct submission. A new
    // texture table begins a new instance run even if slot numbers repeat.
    const auto layer = packet.draw->source.layer;
    const bool batch = batch_opaque_scenery && raster.depth_test &&
                       raster.depth_write &&
                       (layer == Layer::Scenery || layer == Layer::Roads);
    if (previous && previous->part == packet.part && opaque &&
        (batch ||
         (layer == Layer::Scenery && packet.draw->mesh->parts.size() == 1)) &&
        previous->draw->source.layer == layer &&
        previous->draw->stage == packet.draw->stage &&
        runs.back().raster.index() == raster.index()) {
      auto &last = commands.back();
      // The shader reads all attributes per instance. A run may only span
      // consecutive record addresses with the same encoded albedo slot.
      if (last.instances < max_surface_instances &&
          last.first_instance + last.instances == id) {
        ++last.instances;
        return;
      }
    }
  }

  if (!range) {
    if (last_mesh != packet.geometry().get()) {
      last_mesh = packet.geometry().get();
      last_range = meshes.resolve(packet.geometry());
    }
    range = &last_range;
  }
  const auto table = tables.size() - 1;
  if (runs.empty() || runs.back().raster.index() != raster.index() ||
      runs.back().table != table || runs.back().count == max_draws)
    runs.push_back({static_cast<Uint32>(commands.size()), 0, raster, table});
  ++runs.back().count;
  commands.push_back({packet.part->index_count, 1,
                      range->index + packet.part->first_index, range->vertex,
                      id});
  previous = &packet;
}

template <class Params> void Indirect<Params>::sweep() {
  ++frame;
  std::erase_if(bindings,
                [this](const auto &item) { return frame - item.last > 8; });
}

template <class Params>
Handle<IShaderResourceBinding>
Indirect<Params>::bind_table(IPipelineState *state, const Table &table) {
  // Buffer contents change at each upload, while their view identity often
  // stays fixed. Reuse a whole descriptor set only for the same ordered
  // views (including sampler variants), shadow attachment and packet buffer.
  auto *data = records_gpu->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE);
  for (auto &item : bindings) {
    if (item.data == data && item.shadow == shadow &&
        item.table.used == table.used && item.table.views == table.views) {
      item.last = frame;
      ++hits;
      return item.resources;
    }
  }
  Handle<IShaderResourceBinding> binding;
  state->CreateShaderResourceBinding(&binding);
  if (!binding)
    throw std::runtime_error("Cannot allocate indirect shader resources");
  for (auto stage : {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL}) {
    variable(binding, stage, "Packets")->Set(data);
    if constexpr (surface)
      variable(binding, stage, "Lighting")->Set(lighting);
  }
  variable(binding, SHADER_TYPE_PIXEL, "images")
      ->SetArray(table.views.data(), 0, capacity);
  if constexpr (surface)
    variable(binding, SHADER_TYPE_PIXEL, "shadowMap")->Set(shadow);
  // Bound residency even if generated displays or streaming change the
  // ordering every frame. Diligent defers in-flight resource destruction.
  constexpr std::size_t limit = 8;
  Binding entry{binding, data, shadow, table, frame};
  if (bindings.size() < limit)
    bindings.push_back(std::move(entry));
  else
    *std::ranges::min_element(bindings, {}, &Binding::last) = std::move(entry);
  return binding;
}

template <class Params> bool Indirect<Params>::expand_commands() {
  if (!compute || gpu.device->GetDeviceInfo().Features.ComputeShaders !=
                      DEVICE_FEATURE_STATE_ENABLED)
    return false;
  const auto groups = static_cast<Uint32>((commands.size() + 63) / 64);
  packed.resize(groups * 64);
  std::fill(packed.begin() + static_cast<std::ptrdiff_t>(commands.size()),
            packed.end(), std::array<Uint32, 4>{});
  for (std::size_t i = 0; i < commands.size(); ++i) {
    const auto &c = commands[i];
    if (c.indices >= (1u << 24) || c.instances >= 256)
      return false;
    packed[i] = {c.indices | (c.instances << 24), c.first, c.base_vertex,
                 c.first_instance};
  }
  if (!assembly) {
    ShaderCreateInfo shader;
    shader.Desc = ShaderDesc{"Draw expansion", SHADER_TYPE_COMPUTE};
    shader.SourceLanguage = SHADER_SOURCE_LANGUAGE_BYTECODE;
    shader.ByteCode = draw_comp;
    shader.ByteCodeSize = sizeof(draw_comp);
    Handle<IShader> program;
    gpu.device->CreateShader(shader, &program);
    if (!program)
      return false;
    ComputePipelineStateCreateInfo info;
    info.PSODesc.Name = "Indexed draw expansion";
    info.PSODesc.ResourceLayout.DefaultVariableType =
        SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
    info.pCS = program;
    gpu.device->CreateComputePipelineState(info, &assembly);
    if (!assembly)
      return false;
  }
  upload(gpu, "Compact draws", BIND_SHADER_RESOURCE, packed_gpu, 0, packed);
  reserve<Uint32>(gpu, "Expanded draws",
                  BIND_UNORDERED_ACCESS | BIND_INDIRECT_DRAW_ARGS, expanded_gpu,
                  0, packed.size() * 5);
  Handle<IShaderResourceBinding> resources;
  assembly->CreateShaderResourceBinding(&resources);
  if (!resources)
    return false;
  variable(resources, SHADER_TYPE_COMPUTE, "Packed")
      ->Set(packed_gpu->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE));
  variable(resources, SHADER_TYPE_COMPUTE, "Arguments")
      ->Set(expanded_gpu->GetDefaultView(BUFFER_VIEW_UNORDERED_ACCESS));
  variable(resources, SHADER_TYPE_COMPUTE, "Packets")
      ->Set(records_gpu->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE));
  variable(resources, SHADER_TYPE_COMPUTE, "Lighting")->Set(lighting);
  gpu.commands->SetPipelineState(assembly);
  gpu.commands->CommitShaderResources(resources, transition);
  gpu.commands->DispatchCompute(DispatchComputeAttribs{groups, 1, 1});
  return true;
}

template <class Params> void Indirect<Params>::flush() {
  if (commands.empty())
    return;
  meshes.bind();
  // Only new immutable records and this view's dynamic suffix need a copy.
  // Preserve the initialized prefix when the dynamic range forces growth.
  reserve<Record>(gpu, "Ordered packet data", BIND_SHADER_RESOURCE, records_gpu,
                  uploaded, prefix_capacity + records.size());
  if (!pending.empty()) {
    upload(gpu, "Ordered packet data", BIND_SHADER_RESOURCE, records_gpu,
           uploaded, pending);
    uploaded += static_cast<Uint32>(pending.size());
    pending.clear();
  }
  upload(gpu, "Ordered packet data", BIND_SHADER_RESOURCE, records_gpu,
         prefix_capacity, records);
  auto &slot = resident[primary ? 0 : 1];
  // A compute result can contain zero-instance draws for this exact eye.
  // Never patch CPU arguments over a partially culled command list.
  if (slot.buffer &&
      (slot.buffer->GetDesc().BindFlags & BIND_UNORDERED_ACCESS) &&
      (!compute || slot.view != projection))
    slot.previous.clear();
  const bool resident_hit = persistent && slot.previous == commands;
  const bool expanded = !resident_hit && expand_commands();
  if (expanded)
    expanded_draws += commands.size();
  if (resident_hit)
    resident_draws += commands.size();
  if (expanded && persistent) {
    // Recycle the last compute allocation after the next pass. CPU-only
    // argument buffers have no storage view and cannot be compute targets.
    slot.view = projection;
    std::swap(slot.buffer, expanded_gpu);
    if (expanded_gpu &&
        !(expanded_gpu->GetDesc().BindFlags & BIND_UNORDERED_ACCESS))
      expanded_gpu.Release();
    slot.previous = commands;
  } else if (persistent && !resident_hit) {
    // Equal arguments are safe across material and arena changes. Their
    // bindings and geometry are still resolved for this specific pass.
    if (slot.buffer &&
        (slot.buffer->GetDesc().BindFlags & BIND_UNORDERED_ACCESS)) {
      slot.previous.clear();
      slot.buffer.Release();
    }
    auto &old = slot.previous;
    const auto common = std::min(old.size(), commands.size());
    std::size_t first = 0, end = commands.size();
    while (first < common && old[first] == commands[first])
      ++first;
    while (end > first && end <= common && old[end - 1] == commands[end - 1])
      --end;
    if (end > first) {
      reserve<Command>(gpu, "Resident draws", BIND_INDIRECT_DRAW_ARGS,
                       slot.buffer, first, commands.size());
      gpu.commands->UpdateBuffer(slot.buffer, first * sizeof(Command),
                                 (end - first) * sizeof(Command),
                                 commands.data() + first, transition);
      old = commands;
    }
  } else if (!expanded && !persistent) {
    upload(gpu, "Indexed draw arguments", BIND_INDIRECT_DRAW_ARGS, commands_gpu,
           0, commands);
  }
  DrawIndexedIndirectAttribs args;
  args.IndexType = VT_UINT32;
  args.pAttribsBuffer =
      persistent ? slot.buffer : (expanded ? expanded_gpu : commands_gpu);
  args.AttribsBufferStateTransitionMode = transition;
  args.DrawArgsStride = sizeof(Command);
  // Lighting is mapped once per view. Raster changes share its dynamic
  // offset and the current descriptor set until the next explicit commit.
  args.Flags = DRAW_FLAG_VERIFY_ALL | DRAW_FLAG_DYNAMIC_RESOURCE_BUFFERS_INTACT;
  std::size_t active = tables.size();
  Handle<IShaderResourceBinding> binding;
  for (const auto &run : runs) {
    auto *state = pipeline(run.raster);
    gpu.commands->SetPipelineState(state);
    // Raster variants share a compatible layout. Keep the immutable table
    // bound across raster changes until the next table or view.
    if (active != run.table) {
      active = run.table;
      binding = bind_table(state, tables[active]);
      gpu.commands->CommitShaderResources(binding, transition);
    }
    args.DrawArgsOffset = sizeof(Command) * run.first;
    args.DrawCount = run.count;
    gpu.commands->DrawIndexedIndirect(args);
  }
  calls += runs.size();
  indexed += commands.size();
  runs.clear();
  tables.clear();
  commands.clear();
  records.clear();
  previous = nullptr;
}

template <class Params> std::size_t Indirect<Params>::draw() {
  flush();
  return indexed;
}

template class Indirect<SurfaceParams>;
template class Indirect<ShadowParams>;
} // namespace openbus::render::diligent
