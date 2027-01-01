#include "pipelines.hpp"

#include <bit>
#include <stdexcept>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
#include "enhanced_indirect_surface.frag.h"
#include "enhanced_indirect_surface.vert.h"
#include "enhanced_overlay.frag.h"
#include "enhanced_overlay.vert.h"
#include "enhanced_sky.frag.h"
#include "enhanced_sky.vert.h"
#include "enhanced_surface.frag.h"
#include "enhanced_surface.vert.h"
#include "enhanced_weather.frag.h"
#include "enhanced_weather.vert.h"
#include "flare.frag.h"
#include "flare.vert.h"
#include "fsr.frag.h"
#include "fsr.vert.h"
#include "indirect_shadow.frag.h"
#include "indirect_shadow.vert.h"
#include "indirect_surface.frag.h"
#include "indirect_surface.vert.h"
#include "meter.frag.h"
#include "meter.vert.h"
#include "motion.frag.h"
#include "motion.vert.h"
#include "overlay.frag.h"
#include "overlay.vert.h"
#include "particle.frag.h"
#include "particle.vert.h"
#include "post.frag.h"
#include "post.vert.h"
#include "shadow.frag.h"
#include "shadow.vert.h"
#include "sky.frag.h"
#include "sky.vert.h"
#include "smaa_blend.frag.h"
#include "smaa_blend.vert.h"
#include "smaa_edges.frag.h"
#include "smaa_edges.vert.h"
#include "smaa_weights.frag.h"
#include "smaa_weights.vert.h"
#include "stars.frag.h"
#include "stars.vert.h"
#include "surface.frag.h"
#include "surface.vert.h"
#include "temporal_inputs.frag.h"
#include "temporal_inputs.vert.h"
#include "ui_mesh.frag.h"
#include "ui_mesh.vert.h"
#include "weather.frag.h"
#include "weather.vert.h"

struct Stages {
  const char *name;
  std::span<const std::uint32_t> vertex, fragment;
};

Stages stages(Pass pass, bool enhanced = false) {
  if (enhanced) {
    switch (pass) {
    case Pass::Surface:
      return {"Enhanced surface", enhanced_surface_vert, enhanced_surface_frag};
    case Pass::IndirectSurface:
      return {"Enhanced indirect surface", enhanced_indirect_surface_vert,
              enhanced_indirect_surface_frag};
    case Pass::Sky:
      return {"Enhanced sky", enhanced_sky_vert, enhanced_sky_frag};
    case Pass::Weather:
      return {"Enhanced precipitation", enhanced_weather_vert,
              enhanced_weather_frag};
    default:
      throw std::logic_error("Unsupported enhanced shader variant");
    }
  }
  switch (pass) {
  case Pass::Surface:
    return {"Surface", surface_vert, surface_frag};
  case Pass::Shadow:
    return {"Sun shadow", shadow_vert, shadow_frag};
  case Pass::IndirectSurface:
    return {"Indirect surface", indirect_surface_vert, indirect_surface_frag};
  case Pass::IndirectShadow:
    return {"Indirect sun shadow", indirect_shadow_vert, indirect_shadow_frag};
  case Pass::Sky:
    return {"Sky", sky_vert, sky_frag};
  case Pass::Stars:
    return {"Stars", stars_vert, stars_frag};
  case Pass::Particle:
    return {"Particles", particle_vert, particle_frag};
  case Pass::Flare:
    return {"Flares", flare_vert, flare_frag};
  case Pass::Weather:
    return {"Precipitation", weather_vert, weather_frag};
  case Pass::Overlay:
    return {"Overlay", overlay_vert, overlay_frag};
  case Pass::EnhancedOverlay:
    return {"Enhanced overlay", enhanced_overlay_vert, enhanced_overlay_frag};
  case Pass::UiMesh:
    return {"Indexed UI", ui_mesh_vert, ui_mesh_frag};
  case Pass::Fsr:
    return {"FidelityFX FSR 1", fsr_vert, fsr_frag};
  case Pass::Motion:
    return {"Temporal motion and depth", motion_vert, motion_frag};
  case Pass::SmaaEdges:
    return {"SMAA edge detection", smaa_edges_vert, smaa_edges_frag};
  case Pass::SmaaWeights:
    return {"SMAA blend weights", smaa_weights_vert, smaa_weights_frag};
  case Pass::SmaaBlend:
    return {"SMAA neighborhood blend", smaa_blend_vert, smaa_blend_frag};
  case Pass::Post:
    return {"Screen-space effects", post_vert, post_frag};
  case Pass::Meter:
    return {"Exposure meter", meter_vert, meter_frag};
  case Pass::TemporalInputs:
    return {"Temporal inputs", temporal_inputs_vert, temporal_inputs_frag};
  }
  throw std::logic_error("Unknown Diligent pass");
}

Handle<IShader> shader(const Context &gpu, const char *name, SHADER_TYPE type,
                       std::span<const std::uint32_t> code) {
  ShaderCreateInfo info;
  info.Desc = ShaderDesc{name, type};
  info.SourceLanguage = SHADER_SOURCE_LANGUAGE_BYTECODE;
  info.ByteCode = code.data();
  info.ByteCodeSize = code.size_bytes();
  Handle<IShader> result;
  gpu.device->CreateShader(info, &result);
  if (!result)
    throw std::runtime_error(
        std::string("Diligent shader creation failed for ") + name);
  return result;
}

InputLayoutDesc layout(Pass pass) {
  static constexpr LayoutElement surface[] = {
      {0, 0, 3, VT_FLOAT32, false, offsetof(Vertex, position), sizeof(Vertex)},
      {1, 0, 3, VT_FLOAT32, false, offsetof(Vertex, normal), sizeof(Vertex)},
      {2, 0, 2, VT_FLOAT32, false, offsetof(Vertex, u), sizeof(Vertex)}};
  static constexpr LayoutElement shadow[] = {surface[0], surface[2]};
  static constexpr LayoutElement motion[] = {
      surface[0],
      surface[2],
      {1, 1, 3, VT_FLOAT32, false, offsetof(Vertex, position), sizeof(Vertex)}};
  constexpr auto instance = INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
  static constexpr LayoutElement stars[] = {
      {0, 0, 3, VT_FLOAT32, false, offsetof(Star, direction), sizeof(Star),
       instance},
      {1, 0, 3, VT_FLOAT32, false, offsetof(Star, color), sizeof(Star),
       instance},
      {2, 0, 1, VT_FLOAT32, false, offsetof(Star, diameter), sizeof(Star),
       instance}};
  static constexpr LayoutElement particles[] = {
      {0, 0, 4, VT_FLOAT32, false, offsetof(Sprite, center_radius),
       sizeof(Sprite), instance},
      {1, 0, 4, VT_FLOAT32, false, offsetof(Sprite, color_opacity),
       sizeof(Sprite), instance},
      {2, 0, 2, VT_FLOAT32, false, offsetof(Sprite, angle), sizeof(Sprite),
       instance}};
  using UiVertex = OverlayMesh::Vertex;
  static constexpr LayoutElement ui_mesh[] = {
      {0, 0, 2, VT_FLOAT32, false, offsetof(UiVertex, x), sizeof(UiVertex)},
      {1, 0, 2, VT_FLOAT32, false, offsetof(UiVertex, u), sizeof(UiVertex)},
      {2, 0, 4, VT_UINT8, true, offsetof(UiVertex, rgba), sizeof(UiVertex)}};
  static constexpr LayoutElement overlay[] = {
      {0, 0, 2, VT_FLOAT32, false, offsetof(OverlayParams, origin),
       sizeof(OverlayParams), instance},
      {1, 0, 2, VT_FLOAT32, false, offsetof(OverlayParams, u),
       sizeof(OverlayParams), instance},
      {2, 0, 2, VT_FLOAT32, false, offsetof(OverlayParams, v),
       sizeof(OverlayParams), instance},
      {3, 0, 2, VT_FLOAT32, false, offsetof(OverlayParams, viewport),
       sizeof(OverlayParams), instance},
      {4, 0, 4, VT_FLOAT32, false, offsetof(OverlayParams, tint),
       sizeof(OverlayParams), instance},
      {5, 0, 2, VT_FLOAT32, false, offsetof(OverlayParams, extent),
       sizeof(OverlayParams), instance},
      {6, 0, 1, VT_FLOAT32, false, offsetof(OverlayParams, radius),
       sizeof(OverlayParams), instance},
      {7, 0, 1, VT_INT32, false, offsetof(OverlayParams, mode),
       sizeof(OverlayParams), instance},
      {8, 0, 4, VT_FLOAT32, false, offsetof(OverlayParams, panini),
       sizeof(OverlayParams), instance}};
  switch (pass) {
  case Pass::IndirectSurface:
  case Pass::Surface:
    return {surface, std::size(surface)};
  case Pass::IndirectShadow:
  case Pass::Shadow:
    return {shadow, std::size(shadow)};
  case Pass::Motion:
    return {motion, std::size(motion)};
  case Pass::Stars:
    return {stars, std::size(stars)};
  case Pass::Particle:
    return {particles, std::size(particles)};
  case Pass::Overlay:
  case Pass::EnhancedOverlay:
    return {overlay, std::size(overlay)};
  case Pass::UiMesh:
    return {ui_mesh, std::size(ui_mesh)};
  default:
    return {};
  }
}
} // namespace

Program::Program(const Context &context, Pass type, std::size_t bytes,
                 std::span<const char *const> texture_names)
    : gpu(context), pass(type), block_size(bytes),
      names(texture_names.begin(), texture_names.end()) {
  const auto code = stages(pass);
  name = code.name;
  vertex = shader(gpu, name, SHADER_TYPE_VERTEX, code.vertex);
  fragment = shader(gpu, name, SHADER_TYPE_PIXEL, code.fragment);
  if (pass != Pass::Surface && pass != Pass::Shadow && pass != Pass::Overlay &&
      pass != Pass::EnhancedOverlay && pass != Pass::IndirectSurface &&
      pass != Pass::IndirectShadow && pass != Pass::Motion)
    constants = buffer(gpu, name, BIND_UNIFORM_BUFFER, bytes);
  if (pass == Pass::Surface || pass == Pass::IndirectSurface) {
    block_size += surface_tail;
    lighting = buffer(gpu, "Lighting", BIND_UNIFORM_BUFFER, sizeof(Lighting));
  }
}

bool Program::reserve_constants(std::size_t bytes) {
  if (!bytes || (constants && constants->GetDesc().Size >= bytes))
    return false;
  BufferDesc desc;
  desc.Name = name;
  desc.Size = std::bit_ceil(bytes);
  desc.BindFlags = BIND_UNIFORM_BUFFER;
  desc.Usage = USAGE_DEFAULT;
  BufferHandle next;
  gpu.device->CreateBuffer(desc, nullptr, &next);
  if (!next)
    throw std::runtime_error(std::string("Cannot allocate constants for ") +
                             name);
  constants = std::move(next);
  return true;
}

IPipelineState *Program::pipeline(RasterState raster) {
  const bool hdr = gpu.target_format == TEX_FORMAT_RGBA16_FLOAT &&
                   pass != Pass::Shadow && pass != Pass::IndirectShadow &&
                   pass != Pass::Motion && pass != Pass::TemporalInputs;
  auto &state = states[raster.index() + (hdr ? 16 : 0) + enhanced_offset];
  if (!state)
    state = create_pipeline(raster);
  return state;
}

Handle<IPipelineState> Program::create_pipeline(RasterState raster) {
  GraphicsPipelineStateCreateInfo info;
  info.PSODesc.Name = name;
  info.PSODesc.ResourceLayout.DefaultVariableType =
      SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
  if (enhanced_offset && !enhanced_vertex) {
    const auto code = stages(pass, true);
    enhanced_vertex = shader(gpu, code.name, SHADER_TYPE_VERTEX, code.vertex);
    enhanced_fragment =
        shader(gpu, code.name, SHADER_TYPE_PIXEL, code.fragment);
  }
  info.pVS = enhanced_offset ? enhanced_vertex : vertex;
  info.pPS = enhanced_offset ? enhanced_fragment : fragment;
  auto &pipeline = info.GraphicsPipeline;
  pipeline.InputLayout = layout(pass);
  pipeline.PrimitiveTopology =
      (pass == Pass::Surface || pass == Pass::Shadow || pass == Pass::Sky ||
       pass == Pass::UiMesh || pass == Pass::IndirectSurface ||
       pass == Pass::IndirectShadow || pass == Pass::Motion)
          ? PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
          : PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  pipeline.DSVFormat = gpu.depth_format;
  pipeline.RasterizerDesc.CullMode =
      raster.cull ? CULL_MODE_BACK : CULL_MODE_NONE;
  pipeline.RasterizerDesc.FrontCounterClockwise = true;
  pipeline.RasterizerDesc.ScissorEnable = pass == Pass::UiMesh;
  pipeline.DepthStencilDesc.DepthEnable = raster.depth_test;
  pipeline.DepthStencilDesc.DepthWriteEnable =
      raster.depth_write && raster.depth_test;
  pipeline.DepthStencilDesc.DepthFunc = COMPARISON_FUNC_LESS_EQUAL;
  if (pass == Pass::Shadow || pass == Pass::IndirectShadow) {
    pipeline.RasterizerDesc.DepthBias = 3;
    pipeline.RasterizerDesc.SlopeScaledDepthBias = 1.7f;
  } else {
    pipeline.NumRenderTargets = 1;
    pipeline.RTVFormats[0] = pass == Pass::Motion ? TEX_FORMAT_RGBA32_FLOAT
                             : gpu.target_format == TEX_FORMAT_RGBA16_FLOAT
                                 ? TEX_FORMAT_RGBA16_FLOAT
                                 : gpu.color_format;
    // The diagnostic field uses conventional top-left rows, reversing winding.
    if (pass == Pass::Motion)
      pipeline.RasterizerDesc.FrontCounterClockwise = false;
  }
  if (pass == Pass::Post || pass == Pass::Meter || pass == Pass::SmaaBlend) {
    pipeline.RTVFormats[0] = TEX_FORMAT_RGBA16_FLOAT;
    pipeline.DSVFormat = TEX_FORMAT_UNKNOWN;
  }
  if (pass == Pass::SmaaEdges || pass == Pass::SmaaWeights) {
    pipeline.RTVFormats[0] = TEX_FORMAT_RGBA8_UNORM;
    pipeline.DSVFormat = TEX_FORMAT_UNKNOWN;
  }
  if (pass == Pass::TemporalInputs) {
    pipeline.NumRenderTargets = 5;
    pipeline.RTVFormats[0] = TEX_FORMAT_RGBA16_FLOAT;
    pipeline.RTVFormats[1] = TEX_FORMAT_RG16_FLOAT;
    pipeline.RTVFormats[2] = TEX_FORMAT_R32_FLOAT;
    pipeline.RTVFormats[3] = TEX_FORMAT_R8_UNORM;
    pipeline.RTVFormats[4] = TEX_FORMAT_RG16_FLOAT;
    pipeline.DSVFormat = TEX_FORMAT_UNKNOWN;
  }
  if (raster.blend) {
    auto &target = pipeline.BlendDesc.RenderTargets[0];
    target.BlendEnable = true;
    target.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    target.DestBlend = target.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    target.SrcBlendAlpha = BLEND_FACTOR_ONE;
    if (pass == Pass::Sky)
      target.SrcBlend =
          BLEND_FACTOR_ONE; // sky alpha attenuates the star catalogue
    if (pass == Pass::Flare) {
      target.SrcBlend = target.DestBlend = target.DestBlendAlpha =
          BLEND_FACTOR_ONE;
      target.SrcBlendAlpha = BLEND_FACTOR_ZERO;
    }
  }
  Handle<IPipelineState> state;
  gpu.device->CreateGraphicsPipelineState(info, &state);
  if (!state)
    throw std::runtime_error(
        std::string("Diligent pipeline creation failed for ") + name);
  return state;
}

Program::Binding Program::bind(IPipelineState *state,
                               std::span<ITextureView *const> views) {
  Binding binding;
  auto &result = binding.resources;
  state->CreateShaderResourceBinding(&result);
  if (!result)
    throw std::runtime_error(
        std::string("Cannot allocate Diligent resources for ") + name);
  for (auto stage : {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL}) {
    auto *params = result->GetVariableByName(stage, "Params");
    if (pass == Pass::Surface || pass == Pass::Shadow || pass == Pass::Motion) {
      if (!params)
        throw std::runtime_error(std::string("Missing packet constants for ") +
                                 name);
      params->SetBufferRange(constants, 0, block_size);
      binding.params[stage == SHADER_TYPE_VERTEX ? 0 : 1] = params;
    } else if (params) {
      params->Set(constants);
    }
    if (lighting)
      if (auto *lights = result->GetVariableByName(stage, "Lighting"))
        lights->Set(lighting);
  }
  for (std::size_t i = 0; i < views.size(); ++i) {
    auto *slot = result->GetVariableByName(SHADER_TYPE_PIXEL, names[i]);
    if (!slot || !views[i])
      throw std::runtime_error(std::string(name) + " missing texture " +
                               names[i]);
    slot->Set(views[i]);
  }
  return binding;
}
} // namespace openbus::render::diligent
