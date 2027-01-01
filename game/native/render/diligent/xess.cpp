#include "xess.hpp"
#include "log.hpp"
#ifdef OPENBUS_XESS
#include <DeviceContextVk.h>
#include <RenderDeviceVk.h>
#include <TextureViewVk.h>
#include <TextureVk.h>
#include <cstring>
#include <xess/xess_vk.h>
#endif

namespace openbus::render::diligent {
using namespace Diligent;
#ifdef OPENBUS_XESS
namespace {
struct XessApi {
  SDL_SharedObject *library{};
  decltype(&xessVKGetRequiredInstanceExtensions) instance_extensions{};
  decltype(&xessVKGetRequiredDeviceExtensions) device_extensions{};
  decltype(&xessVKGetRequiredDeviceFeatures) device_features{};
  decltype(&xessVKCreateContext) create{};
  decltype(&xessDestroyContext) destroy{};
  decltype(&xessVKInit) initialize{};
  decltype(&xessGetInputResolution) input_resolution{};
  decltype(&xessVKExecute) execute{};
  bool available{};
  XessApi() {
    library = SDL_LoadObject("libxess.dll");
    if (!library)
      return;
    auto load = [&](auto &function, const char *name) {
      function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(
          SDL_LoadFunction(library, name));
      return function != nullptr;
    };
    available =
        load(instance_extensions, "xessVKGetRequiredInstanceExtensions") &&
        load(device_extensions, "xessVKGetRequiredDeviceExtensions") &&
        load(device_features, "xessVKGetRequiredDeviceFeatures") &&
        load(create, "xessVKCreateContext") &&
        load(destroy, "xessDestroyContext") && load(initialize, "xessVKInit") &&
        load(input_resolution, "xessGetInputResolution") &&
        load(execute, "xessVKExecute");
  }
  ~XessApi() {
    if (library)
      SDL_UnloadObject(library);
  }
};
XessApi &api() {
  static XessApi value;
  return value;
}
void diagnostic(std::string_view operation, xess_result_t result) {
  log::write(log::Level::Warn, "XeSS",
             std::string(operation) + " returned " +
                 std::to_string(static_cast<int>(result)));
}
bool success(xess_result_t result) { return result >= XESS_RESULT_SUCCESS; }
xess_vk_image_view_info image(ITexture *texture, bool writable) {
  Handle<ITextureVk> vk(texture, IID_TextureVk);
  Handle<ITextureViewVk> view(
      texture->GetDefaultView(writable ? TEXTURE_VIEW_UNORDERED_ACCESS
                                       : TEXTURE_VIEW_SHADER_RESOURCE),
      IID_TextureViewVk);
  TextureNativeInfoVk info;
  vk->GetVkImageInfo(info);
  const auto &desc = texture->GetDesc();
  return {view->GetVulkanImageView(),
          vk->GetVkImage(),
          {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
          info.Format,
          desc.Width,
          desc.Height};
}
} // namespace
bool Xess::requirements(EngineVkCreateInfo &info,
                        const GraphicsAdapterInfo &adapter,
                        XessRequirements &r) {
  if (adapter.Type == ADAPTER_TYPE_SOFTWARE || !api().available ||
      volkInitialize() != VK_SUCCESS)
    return false;
  uint32_t count{}, min_version{};
  const char *const *names{};
  if (!success(api().instance_extensions(&count, &names, &min_version)))
    return false;
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "OpenBus XeSS capability probe";
  app.apiVersion = std::max(min_version, VK_API_VERSION_1_3);
  VkInstanceCreateInfo create{};
  create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  create.pApplicationInfo = &app;
  create.enabledExtensionCount = count;
  create.ppEnabledExtensionNames = names;
  VkInstance instance{};
  if (vkCreateInstance(&create, nullptr, &instance) != VK_SUCCESS)
    return false;
  const auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(
      vkGetInstanceProcAddr(instance, "vkDestroyInstance"));
  const auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
      vkGetInstanceProcAddr(instance, "vkEnumeratePhysicalDevices"));
  const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
      vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties"));
  const auto features = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
      vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2"));
  if (!destroy || !enumerate || !properties || !features) {
    if (destroy)
      destroy(instance, nullptr);
    return false;
  }
  uint32_t devices{};
  enumerate(instance, &devices, nullptr);
  std::vector<VkPhysicalDevice> physical(devices);
  enumerate(instance, &devices, physical.data());
  VkPhysicalDevice selected{};
  for (auto candidate : physical) {
    VkPhysicalDeviceProperties props{};
    properties(candidate, &props);
    if (props.vendorID == adapter.VendorId &&
        props.deviceID == adapter.DeviceId) {
      selected = candidate;
      break;
    }
  }
  bool supported = false;
  if (selected) {
    uint32_t extensions{};
    const char *const *device_names{};
    void *required{};
    if (success(api().device_extensions(instance, selected, &extensions,
                                        &device_names)) &&
        success(api().device_features(instance, selected, &required))) {
      // XeSS 3.0.2 requests core storage-image writes, shaderInt8,
      // scalar block layout, integer dot product and mutable descriptors.
      VkPhysicalDeviceShaderFloat16Int8Features int8{};
      int8.sType =
          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
      r.mutable_descriptors.sType =
          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT;
      r.scalar_layout.sType =
          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES;
      r.dot_product.sType =
          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES;
      r.mutable_descriptors.pNext = &r.scalar_layout;
      r.scalar_layout.pNext = &r.dot_product;
      r.dot_product.pNext = &int8;
      VkPhysicalDeviceFeatures2 supported_features{};
      supported_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      supported_features.pNext = &r.mutable_descriptors;
      features(selected, &supported_features);
      r.dot_product.pNext = nullptr;
      supported =
          r.mutable_descriptors.mutableDescriptorType &&
          r.scalar_layout.scalarBlockLayout &&
          r.dot_product.shaderIntegerDotProduct && int8.shaderInt8 &&
          supported_features.features.shaderStorageImageWriteWithoutFormat;
      if (supported) {
        for (Uint32 i = 0; i < info.InstanceExtensionCount; ++i)
          r.instance_extensions.push_back(info.ppInstanceExtensionNames[i]);
        for (uint32_t i = 0; i < count; ++i)
          r.instance_extensions.push_back(names[i]);
        for (Uint32 i = 0; i < info.DeviceExtensionCount; ++i)
          r.device_extensions.push_back(info.ppDeviceExtensionNames[i]);
        for (uint32_t i = 0; i < extensions; ++i)
          r.device_extensions.push_back(device_names[i]);
        info.InstanceExtensionCount =
            static_cast<Uint32>(r.instance_extensions.size());
        info.ppInstanceExtensionNames = r.instance_extensions.data();
        info.DeviceExtensionCount =
            static_cast<Uint32>(r.device_extensions.size());
        info.ppDeviceExtensionNames = r.device_extensions.data();
        info.pDeviceExtensionFeatures = &r.mutable_descriptors;
        info.Features.ShaderInt8 = DEVICE_FEATURE_STATE_ENABLED;
      }
    }
  }
  destroy(instance, nullptr);
  return supported;
}
struct Xess::Impl {
  const Context &gpu;
  Handle<IRenderDeviceVk> device;
  Handle<IDeviceContextVk> command;
  xess_context_handle_t context{};
  bool available{};
  int width{}, height{}, scale{}, input_w{}, input_h{};
  explicit Impl(const Context &gpu)
      : gpu(gpu), device(gpu.device, IID_RenderDeviceVk),
        command(gpu.commands, IID_DeviceContextVk) {
    if (!gpu.xess_extensions || !device || !command)
      return;
    auto result =
        api().create(device->GetVkInstance(), device->GetVkPhysicalDevice(),
                     device->GetVkDevice(), &context);
    available = success(result) && context;
    if (!available)
      diagnostic("Create context", result);
  }
  ~Impl() {
    if (context) {
      gpu.commands->WaitForIdle();
      api().destroy(context);
    }
  }
};
Xess::Xess(const Context &gpu) : impl(std::make_unique<Impl>(gpu)) {}
Xess::~Xess() = default;
bool Xess::size(int width, int height, int scale, int &w, int &h) {
  auto &s = *impl;
  if (!s.available)
    return false;
  if (s.width != width || s.height != height || s.scale != scale) {
    s.gpu.commands->WaitForIdle();
    s.width = width;
    s.height = height;
    s.scale = scale;
    xess_vk_init_params_t init{};
    init.outputResolution = {static_cast<uint32_t>(width),
                             static_cast<uint32_t>(height)};
    init.qualitySetting = scale <= 55   ? XESS_QUALITY_SETTING_PERFORMANCE
                          : scale <= 65 ? XESS_QUALITY_SETTING_BALANCED
                          : scale < 85  ? XESS_QUALITY_SETTING_QUALITY
                                        : XESS_QUALITY_SETTING_AA;
    init.initFlags =
        XESS_INIT_FLAG_LDR_INPUT_COLOR | XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK;
    auto result = api().initialize(s.context, &init);
    xess_2d_t input{};
    if (success(result))
      result = api().input_resolution(s.context, &init.outputResolution,
                                      init.qualitySetting, &input);
    if (!success(result) || !input.x || !input.y) {
      diagnostic("Initialize", result);
      s.available = false;
      return false;
    }
    s.input_w = static_cast<int>(input.x);
    s.input_h = static_cast<int>(input.y);
    log::write(log::Level::Info, "XeSS",
               "Created native Vulkan super resolution context");
  }
  w = s.input_w;
  h = s.input_h;
  return true;
}
bool Xess::evaluate(ITexture *color, ITexture *velocity, ITexture *depth,
                    ITexture *bias, ITexture *output, float jx, float jy,
                    bool reset) {
  auto &s = *impl;
  if (!s.available)
    return false;
  auto &gpu = s.gpu;
  gpu.commands->SetRenderTargets(0, nullptr, nullptr,
                                 RESOURCE_STATE_TRANSITION_MODE_NONE);
  StateTransitionDesc barriers[] = {
      {color, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {velocity, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {depth, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {bias, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {output, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_UNORDERED_ACCESS}};
  for (auto &barrier : barriers)
    barrier.Flags = STATE_TRANSITION_FLAG_UPDATE_STATE;
  gpu.commands->TransitionResourceStates(
      static_cast<Uint32>(std::size(barriers)), barriers);
  xess_vk_execute_params_t exec{};
  exec.colorTexture = image(color, false);
  exec.velocityTexture = image(velocity, false);
  exec.depthTexture = image(depth, false);
  exec.responsivePixelMaskTexture = image(bias, false);
  exec.outputTexture = image(output, true);
  exec.jitterOffsetX = jx;
  exec.jitterOffsetY = jy;
  exec.exposureScale = 1;
  exec.resetHistory = reset;
  exec.inputWidth = static_cast<uint32_t>(s.input_w);
  exec.inputHeight = static_cast<uint32_t>(s.input_h);
  const auto result =
      api().execute(s.context, s.command->GetVkCommandBuffer(), &exec);
  gpu.commands->Flush();
  gpu.commands->InvalidateState();
  if (!success(result)) {
    diagnostic("Execute", result);
    s.available = false;
    return false;
  }
  return true;
}
#else
struct Xess::Impl {};
Xess::Xess(const Context &) : impl(std::make_unique<Impl>()) {}
Xess::~Xess() = default;
bool Xess::requirements(EngineVkCreateInfo &, const GraphicsAdapterInfo &,
                        XessRequirements &) {
  return false;
}
bool Xess::size(int, int, int, int &, int &) { return false; }
bool Xess::evaluate(ITexture *, ITexture *, ITexture *, ITexture *, ITexture *,
                    float, float, bool) {
  return false;
}
#endif
} // namespace openbus::render::diligent
