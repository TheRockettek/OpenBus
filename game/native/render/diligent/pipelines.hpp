#pragma once

#include "constants.hpp"
#include "resources.hpp"

#include <cstring>
#include <limits>
#include <stdexcept>

namespace openbus::render::diligent {
enum class Pass {
  Surface,
  Shadow,
  IndirectSurface,
  IndirectShadow,
  Sky,
  Stars,
  Particle,
  Flare,
  Weather,
  Overlay,
  EnhancedOverlay,
  UiMesh,
  Fsr,
  Motion,
  TemporalInputs,
  Post,
  Meter,
  SmaaEdges,
  SmaaWeights,
  SmaaBlend
};

struct RasterState {
  bool blend = false, depth_test = false, depth_write = false, cull = false;
  constexpr unsigned index() const {
    return unsigned(blend) | unsigned(depth_test) << 1 |
           unsigned(depth_write) << 2 | unsigned(cull) << 3;
  }
};

// All raster variants of a program use the same two shader modules and
// resource layout. A binding owns its views, including the individual samplers.
class Program {
protected:
  const Context &gpu;
  BufferHandle constants, lighting;
  struct Binding {
    Handle<dg::IShaderResourceBinding> resources;
    // Borrowed from the resource binding for per-packet offset changes.
    std::array<dg::IShaderResourceVariable *, 2> params{};
    std::uint64_t last{};
  };
  Program(const Context &, Pass, std::size_t bytes,
          std::span<const char *const> texture_names);
  OPENBUS_TRACE_LEAF dg::IPipelineState *pipeline(RasterState);
  Binding bind(dg::IPipelineState *, std::span<dg::ITextureView *const>);
  bool reserve_constants(std::size_t bytes);
  void enhancement(bool enabled) { enhanced_offset = enabled ? 32u : 0u; }

private:
  Pass pass;
  const char *name;
  std::size_t block_size;
  std::vector<const char *> names;
  Handle<dg::IShader> vertex, fragment;
  Handle<dg::IShader> enhanced_vertex, enhanced_fragment;
  unsigned enhanced_offset = 0;
  std::array<Handle<dg::IPipelineState>, 64> states;
  Handle<dg::IPipelineState> create_pipeline(RasterState);
};

template <class Params, std::size_t N = 0> class Technique : protected Program {
  static_assert(std::is_trivially_copyable_v<Params>);

public:
  using Textures = std::array<dg::ITextureView *, N>;
  using Program::enhancement;
  Technique(const Context &context, Pass type,
            const std::array<const char *, N> &texture_names = {})
      : Program(context, type, sizeof(Params), texture_names) {}

  // A new pass can follow any other pipeline or render-target transition.
  void begin() {
    active_state = nullptr;
    active_binding = nullptr;
  }

  void set_lighting(const Lighting &view)
    requires std::is_same_v<Params, SurfaceParams>
  {
    write_buffer(gpu, lighting, &view, sizeof view);
  }

  OPENBUS_TRACE_LEAF void apply(const Params &params,
                                const Textures &textures = {},
                                RasterState raster = {})
    requires (!std::is_same_v<Params, OverlayParams>)
  {
    write_buffer(gpu, constants, &params, sizeof params);
    select(textures, raster);
  }

  void select_overlay(const Textures &textures, bool blend)
    requires std::is_same_v<Params, OverlayParams>
  {
    select(textures, {.blend = blend});
  }

  void sweep() {
    begin();
    // Retain stable materials, but promptly retire generated displays and
    // resized targets. Diligent defers in-flight resource destruction.
    ++frame;
    if ((frame % 8) == 0)
      std::erase_if(bindings, [this](const auto &item) {
        return frame - item.second.last > 8;
      });
  }

  void clear() {
    begin();
    bindings.clear();
  }

protected:
  OPENBUS_TRACE_LEAF void select(const Textures &textures, RasterState raster,
                                 dg::Uint32 offset = 0) {
    auto *state = pipeline(raster);
    if (state != active_state) {
      gpu.commands->SetPipelineState(state);
      active_state = state;
      active_binding = nullptr;
    }
    if (!active_binding || textures != active_binding->first) {
      auto it = bindings.try_emplace(textures).first;
      if (!it->second.resources)
        it->second = bind(state, textures);
      gpu.commands->CommitShaderResources(it->second.resources, transition);
      it->second.last = frame;
      active_binding = &*it;
    }
    // Diligent consumes dynamic offsets on Draw, including consecutive draws
    // using the same descriptors. Both stages index the same parameter block.
    if constexpr (std::is_same_v<Params, SurfaceParams> ||
                  std::is_same_v<Params, ShadowParams> ||
                  std::is_same_v<Params, MotionParams>)
      for (auto *variable : active_binding->second.params)
        variable->SetBufferOffset(offset);
  }

private:
  struct Hash {
    OPENBUS_TRACE_LEAF std::size_t
    operator()(const Textures &views) const noexcept {
      std::size_t key = 0;
      for (auto *view : views)
        key = key * 16777619u ^ (reinterpret_cast<std::uintptr_t>(view) >> 3);
      return key;
    }
  };
  using Cache = std::unordered_map<Textures, Binding, Hash>;
  Cache bindings;
  std::uint64_t frame = 0;
  dg::IPipelineState *active_state = nullptr;
  const typename Cache::value_type *active_binding = nullptr;
};

// Thousands of per-part discard maps can exhaust the engine's fixed dynamic
// heap before a single frame is submitted. Upload one contiguous buffer per
// view, then walk the same ordered packets with aligned constant offsets.
template <class Params, std::size_t N>
class PacketTechnique : public Technique<Params, N> {
  using Base = Technique<Params, N>;

public:
  using Textures = typename Base::Textures;

private:
  struct Pending {
    const Packet *packet;
    Textures views;
    RasterState raster;
    dg::Uint32 offset, instances;
  };
  std::vector<Pending> pending;
  std::vector<std::byte> data;
  std::size_t stride{}, used{};

public:
  using Base::Base;

  void begin(std::size_t count) {
    Base::begin();
    pending.clear();
    used = 0;
    const auto alignment =
        this->gpu.device->GetAdapterInfo().Buffer.ConstantBufferOffsetAlignment;
    stride = (sizeof(Params) + alignment - 1) / alignment * alignment;
    // Each descriptor exposes the full array even on the last single draw.
    // Only the transforms indexed by the submitted instances are read.
    constexpr auto tail = std::is_same_v<Params, SurfaceParams> ? surface_tail : 0;
    if (count > (std::numeric_limits<dg::Uint32>::max() - tail) / stride)
      throw std::length_error("Diligent packet buffer exceeds offset range");
    if (count && this->reserve_constants(stride * count + tail))
      this->clear(); // All cached sets still refer to the old allocation.
    pending.reserve(count);
    if (data.size() < stride * count)
      data.resize(stride * count);
  }

  OPENBUS_TRACE_LEAF void add(const Packet &packet, const Params &params,
                              const Textures &textures, RasterState raster,
                              bool batch_opaque_scenery = false) {
    if (used + stride > data.size())
      throw std::logic_error("Packet plan exceeds reserved constants");
    if constexpr (std::is_same_v<Params, SurfaceParams>) {
      // Keep submission order. Only adjacent opaque copies of a single
      // scenery primitive can share the resolved shader state.
      const auto layer = packet.draw->source.layer;
      const bool batch = batch_opaque_scenery && raster.depth_test && raster.depth_write &&
                         (layer == Layer::Scenery || layer == Layer::Roads);
      if (!pending.empty() && !raster.blend &&
          (batch || (layer == Layer::Scenery && packet.draw->mesh->parts.size() == 1))) {
        auto &last = pending.back();
        constexpr auto prefix = offsetof(SurfaceParams, world);
        auto *base = data.data() + last.offset;
        if (last.instances < max_surface_instances &&
            last.packet->part == packet.part &&
            last.packet->draw->source.layer == layer &&
            last.packet->draw->stage == packet.draw->stage &&
            last.raster.index() == raster.index() && last.views == textures &&
            std::memcmp(base, &params, prefix) == 0) {
          std::memcpy(base + prefix + last.instances * sizeof(Mat4),
                      &params.world, sizeof(Mat4));
          ++last.instances;
          if (last.offset + prefix + last.instances * sizeof(Mat4) > used)
            used += stride;
          return;
        }
      }
    }
    std::memcpy(data.data() + used, &params, sizeof params);
    pending.push_back({&packet, textures, raster, static_cast<dg::Uint32>(used), 1});
    used += stride;
  }

  std::size_t draw(auto submit) {
    if (pending.empty())
      return 0;
    this->gpu.commands->UpdateBuffer(
        this->constants, 0, used, data.data(), transition);
    for (const auto &item : pending) {
      this->select(item.views, item.raster, item.offset);
      submit(*item.packet, item.instances);
    }
    return pending.size();
  }
};
} // namespace openbus::render::diligent
