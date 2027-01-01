#pragma once

#include "pipelines.hpp"

namespace openbus::render::diligent {

// Lazily owned by the renderer. All three passes retain the source row order.
class Smaa {
  const Context &gpu;
  using Settings = std::array<Color, 2>;
  Technique<Settings, 1> edges;
  Technique<Settings, 3> weights;
  Technique<Settings, 2> blend;
  TextureHandle area, search, edge_target, weight_target, output;

public:
  Smaa(const Context &, dg::ISampler *);
  dg::ITextureView *apply(dg::ITextureView *, const GraphicsEffects &,
                          dg::ISampler *);
  dg::ITextureView *view() const;
};

} // namespace openbus::render::diligent
