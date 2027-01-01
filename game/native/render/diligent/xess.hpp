#pragma once
#include "context.hpp"
#include <memory>
#include <volk.h>

namespace openbus::render::diligent {
// Individual promoted feature structures avoid duplicating Diligent's own
// Vulkan 1.2/1.3 feature chains.
struct XessRequirements {
  VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT mutable_descriptors{};
  VkPhysicalDeviceScalarBlockLayoutFeatures scalar_layout{};
  VkPhysicalDeviceShaderIntegerDotProductFeatures dot_product{};
  std::vector<const char *> instance_extensions, device_extensions;
};
class Xess {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  explicit Xess(const Context &);
  ~Xess();
  static bool requirements(dg::EngineVkCreateInfo &,
                           const dg::GraphicsAdapterInfo &, XessRequirements &);
  bool size(int width, int height, int scale, int &w, int &h);
  bool evaluate(dg::ITexture *color, dg::ITexture *velocity,
                dg::ITexture *depth, dg::ITexture *bias, dg::ITexture *output,
                float jitter_x, float jitter_y, bool reset);
};
} // namespace openbus::render::diligent
