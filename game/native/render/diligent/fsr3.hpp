#pragma once
#include "context.hpp"
#include <memory>

namespace openbus::render::diligent {
class Fsr3 {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  explicit Fsr3(const Context &);
  ~Fsr3();
  bool size(int width, int height, int scale, int &w, int &h);
  bool generation_size(int width, int height, int render_width,
                       int render_height);
  bool generate(dg::ITexture *color, dg::ITexture *velocity,
                dg::ITexture *depth, dg::ITexture *output, float jitter_x,
                float jitter_y, bool reset, const Camera &camera);
  bool evaluate(dg::ITexture *color, dg::ITexture *velocity,
                dg::ITexture *depth, dg::ITexture *bias, dg::ITexture *output,
                float jitter_x, float jitter_y, bool reset,
                const Camera &camera);
};
} // namespace openbus::render::diligent
