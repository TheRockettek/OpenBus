#include "smaa.hpp"
#include "shaders/smaa/AreaTex.h"
#include "shaders/smaa/SearchTex.h"

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
TextureHandle lookup(const Context &gpu, const char *name,
                     TEXTURE_FORMAT format, unsigned width, unsigned height,
                     unsigned pitch, const unsigned char *bytes,
                     ISampler *sampler) {
  TextureDesc desc;
  desc.Name = name;
  desc.Type = RESOURCE_DIM_TEX_2D;
  desc.Width = width;
  desc.Height = height;
  desc.Format = format;
  desc.Usage = USAGE_IMMUTABLE;
  desc.BindFlags = BIND_SHADER_RESOURCE;
  TextureSubResData data{bytes, pitch};
  const TextureData initial{&data, 1};
  auto texture = gpu.texture(desc, &initial);
  texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)->SetSampler(sampler);
  return texture;
}
ITextureView *sample(ITexture *texture) {
  return texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
}
} // namespace

Smaa::Smaa(const Context &context, ISampler *sampler)
    : gpu(context), edges(context, Pass::SmaaEdges, {"colorTex"}),
      weights(context, Pass::SmaaWeights, {"edgesTex", "areaTex", "searchTex"}),
      blend(context, Pass::SmaaBlend, {"colorTex", "blendTex"}),
      area(lookup(gpu, "SMAA area lookup", TEX_FORMAT_RG8_UNORM, AREATEX_WIDTH,
                  AREATEX_HEIGHT, AREATEX_PITCH, areaTexBytes, sampler)),
      search(lookup(gpu, "SMAA search lookup", TEX_FORMAT_R8_UNORM,
                    SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, SEARCHTEX_PITCH,
                    searchTexBytes, sampler)) {}

ITextureView *Smaa::apply(ITextureView *source, const GraphicsEffects &effect,
                          ISampler *sampler) {
  const auto &desc = source->GetTexture()->GetDesc();
  if (!output || output->GetDesc().Width != desc.Width ||
      output->GetDesc().Height != desc.Height) {
    const auto attach = [&](const char *name, TEXTURE_FORMAT format) {
      auto image = gpu.attachment(name, static_cast<int>(desc.Width),
                                  static_cast<int>(desc.Height), format,
                                  BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
      sample(image)->SetSampler(sampler);
      return image;
    };
    edge_target = attach("SMAA edges", TEX_FORMAT_RGBA8_UNORM);
    weight_target = attach("SMAA weights", TEX_FORMAT_RGBA8_UNORM);
    output = attach("SMAA output", TEX_FORMAT_RGBA16_FLOAT);
  }
  const float w = static_cast<float>(desc.Width),
              h = static_cast<float>(desc.Height);
  const Settings settings{Color{1 / w, 1 / h, w, h},
                          Color{effect.smaa_threshold,
                                static_cast<float>(effect.smaa_steps),
                                static_cast<float>(effect.smaa_steps / 2), 25}};
  auto draw = [&](ITexture *image, auto &program, const auto &textures,
                  bool clear = false) {
    auto *target = image->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    gpu.commands->SetRenderTargets(1, &target, nullptr, transition);
    if (clear) {
      constexpr float zero[4]{};
      gpu.commands->ClearRenderTarget(target, zero, transition);
    }
    program.sweep();
    program.apply(settings, textures);
    gpu.commands->Draw({4, DRAW_FLAG_VERIFY_ALL});
  };
  draw(edge_target, edges, std::array{source}, true);
  draw(weight_target, weights,
       std::array{sample(edge_target), sample(area), sample(search)});
  draw(output, blend, std::array{source, sample(weight_target)});
  return view();
}

ITextureView *Smaa::view() const { return sample(output); }
} // namespace openbus::render::diligent
