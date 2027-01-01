#pragma once
#include "context.hpp"
#include <deque>
#include <memory>
#include <vector>
namespace openbus::render::diligent {
struct DlssRequirements {
  std::deque<std::string> names;
  std::vector<const char *> instance_extensions, device_extensions;
  bool frame_generation{};
};
// NGX is optional at build time; only the selected supported device creates it.
class Dlss {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  explicit Dlss(const Context &);
  ~Dlss();
  static bool extensions(dg::EngineVkCreateInfo &,
                         const dg::GraphicsAdapterInfo &, DlssRequirements &);
  bool generation_size(int width, int height, int render_width,
                       int render_height);
  void reset_generation();
  bool generate(dg::ITexture *color, dg::ITexture *velocity,
                dg::ITexture *depth, dg::ITexture *output, float jitter_x,
                float jitter_y, bool reset, const Camera &camera);
  bool size(int width, int height, int scale, int &w, int &h);
  bool evaluate(dg::ITexture *color, dg::ITexture *velocity,
                dg::ITexture *depth, dg::ITexture *bias, dg::ITexture *output,
                float jitter_x, float jitter_y, bool reset);
};
} // namespace openbus::render::diligent
