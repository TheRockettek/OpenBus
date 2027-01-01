#include "dlss.hpp"
#include "log.hpp"
#ifdef OPENBUS_DLSS
#include <volk.h>

#include "platform/platform.hpp"
#include <DeviceContextVk.h>
#include <RenderDeviceVk.h>
#include <TextureViewVk.h>
#include <TextureVk.h>
#include <cstring>
#include <numbers>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_dlssg_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#endif

namespace openbus::render::diligent {
using namespace Diligent;
#ifdef OPENBUS_DLSS
namespace {
constexpr auto project_id = "a0f8048a-b9e9-4f4c-994d-befb76a95663";
bool success(NVSDK_NGX_Result result) {
  return result == NVSDK_NGX_Result_Success;
}
void diagnostic(std::string_view operation, NVSDK_NGX_Result result) {
  log::write(log::Level::Warn, "DLSS",
             std::string(operation) + " returned " +
                 std::to_string(static_cast<unsigned>(result)));
}
NVSDK_NGX_Resource_VK image(ITexture *texture, bool writable) {
  Handle<ITextureVk> vk(texture, IID_TextureVk);
  Handle<ITextureViewVk> view(
      texture->GetDefaultView(writable ? TEXTURE_VIEW_UNORDERED_ACCESS
                                       : TEXTURE_VIEW_SHADER_RESOURCE),
      IID_TextureViewVk);
  TextureNativeInfoVk info;
  vk->GetVkImageInfo(info);
  const auto &desc = texture->GetDesc();
  return NVSDK_NGX_Create_ImageView_Resource_VK(
      view->GetVulkanImageView(), vk->GetVkImage(),
      {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, info.Format, desc.Width,
      desc.Height, writable);
}
} // namespace
struct Dlss::Impl {
  const Context &gpu;
  Handle<IRenderDeviceVk> device;
  Handle<IDeviceContextVk> command;
  NVSDK_NGX_Parameter *params{};
  NVSDK_NGX_Handle *feature{}, *generation{};
  NVSDK_NGX_Parameter *generation_params{};
  bool generation_available{}, generation_history{};
  int generation_width{}, generation_height{}, generation_render_w{},
      generation_render_h{};
  Camera generation_camera;
  bool initialized{}, available{};
  int width{}, height{}, scale{}, input_w{}, input_h{};
  NVSDK_NGX_PerfQuality_Value quality = NVSDK_NGX_PerfQuality_Value_MaxQuality;
  explicit Impl(const Context &context)
      : gpu(context), device(gpu.device, IID_RenderDeviceVk),
        command(gpu.commands, IID_DeviceContextVk) {
    if (!gpu.dlss_extensions || !device || !command)
      return;
    auto path = platform::user_base(false) / "OpenBus-NGX";
    if (path.empty() || !path.is_absolute())
      return;
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec)
      return;
    auto result = NVSDK_NGX_VULKAN_Init_with_ProjectID(
        project_id, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "OpenBus", path.c_str(),
        device->GetVkInstance(), device->GetVkPhysicalDevice(),
        device->GetVkDevice(), vkGetInstanceProcAddr, vkGetDeviceProcAddr);
    if (!success(result)) {
      diagnostic("Initialization", result);
      return;
    }
    initialized = true;
    result = NVSDK_NGX_VULKAN_GetCapabilityParameters(&params);
    int supported = 0;
    available =
        success(result) &&
        success(NVSDK_NGX_Parameter_GetI(
            params, NVSDK_NGX_Parameter_SuperSampling_Available, &supported)) &&
        supported;
    if (gpu.dlss_generation_extensions &&
        success(NVSDK_NGX_VULKAN_GetCapabilityParameters(&generation_params))) {
      int fg_supported = 0;
      generation_available =
          success(NVSDK_NGX_Parameter_GetI(
              generation_params, NVSDK_NGX_Parameter_FrameGeneration_Available,
              &fg_supported)) &&
          fg_supported;
    }
    if (!available)
      log::write(log::Level::Warn, "DLSS",
                 "Super resolution unavailable on this device");
  }
  void release() {
    if (feature) {
      gpu.commands->WaitForIdle();
      NVSDK_NGX_VULKAN_ReleaseFeature(feature);
      feature = nullptr;
    }
  }
  void release_generation() {
    if (generation) {
      gpu.commands->WaitForIdle();
      NVSDK_NGX_VULKAN_ReleaseFeature(generation);
      generation = nullptr;
    }
    generation_history = false;
  }
  ~Impl() {
    release();
    release_generation();
    if (generation_params)
      NVSDK_NGX_VULKAN_DestroyParameters(generation_params);
    if (params)
      NVSDK_NGX_VULKAN_DestroyParameters(params);
    if (initialized)
      NVSDK_NGX_VULKAN_Shutdown1(device->GetVkDevice());
  }
};
bool Dlss::extensions(EngineVkCreateInfo &info,
                      const GraphicsAdapterInfo &adapter,
                      DlssRequirements &requirements) {
  unsigned i = 0, d = 0;
  const char **instances = nullptr, **devices = nullptr;
  const auto result =
      NVSDK_NGX_VULKAN_RequiredExtensions(&i, &instances, &d, &devices);
  if (!success(result))
    return false;
  auto add = [&](auto &list, const char *name) {
    if (std::ranges::none_of(list, [&](const char *existing) {
          return std::string_view(existing) == name;
        })) {
      requirements.names.emplace_back(name);
      list.push_back(requirements.names.back().c_str());
    }
  };
  for (unsigned index = 0; index < i; ++index)
    add(requirements.instance_extensions, instances[index]);
  for (unsigned index = 0; index < d; ++index)
    add(requirements.device_extensions, devices[index]);
  // Discover additional frame-generation requirements on a temporary native
  // instance before the actual Diligent device is constructed.
  auto path = platform::user_base(false) / "OpenBus-NGX";
  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  NVSDK_NGX_FeatureDiscoveryInfo discovery{};
  discovery.SDKVersion = NVSDK_NGX_Version_API;
  discovery.FeatureID = NVSDK_NGX_Feature_FrameGeneration;
  discovery.Identifier.IdentifierType =
      NVSDK_NGX_Application_Identifier_Type_Project_Id;
  discovery.Identifier.v.ProjectDesc = {
      project_id, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "OpenBus"};
  discovery.ApplicationDataPath = path.c_str();
  if (!ec && volkInitialize() == VK_SUCCESS) {
    uint32_t count{};
    VkExtensionProperties *extensions{};
    if (success(NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(
            &discovery, &count, &extensions))) {
      std::deque<std::string> extension_names;
      std::vector<const char *> requested;
      for (uint32_t index = 0; index < count; ++index) {
        extension_names.emplace_back(extensions[index].extensionName);
        requested.push_back(extension_names.back().c_str());
      }
      VkApplicationInfo app{};
      app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      app.apiVersion = VK_API_VERSION_1_3;
      VkInstanceCreateInfo create{};
      create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      create.pApplicationInfo = &app;
      create.enabledExtensionCount = count;
      create.ppEnabledExtensionNames = requested.data();
      VkInstance instance{};
      if (vkCreateInstance(&create, nullptr, &instance) == VK_SUCCESS) {
        auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(
            vkGetInstanceProcAddr(instance, "vkDestroyInstance"));
        auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
            vkGetInstanceProcAddr(instance, "vkEnumeratePhysicalDevices"));
        auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
            vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties"));
        auto list_extensions =
            reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
                vkGetInstanceProcAddr(instance,
                                      "vkEnumerateDeviceExtensionProperties"));
        if (destroy && enumerate && properties && list_extensions) {
          uint32_t adapter_count{};
          enumerate(instance, &adapter_count, nullptr);
          std::vector<VkPhysicalDevice> physical(adapter_count);
          enumerate(instance, &adapter_count, physical.data());
          for (auto candidate : physical) {
            VkPhysicalDeviceProperties props{};
            properties(candidate, &props);
            if (props.vendorID != adapter.VendorId ||
                props.deviceID != adapter.DeviceId)
              continue;
            NVSDK_NGX_FeatureRequirement support{};
            uint32_t required_count{};
            VkExtensionProperties *required{};
            if (success(NVSDK_NGX_VULKAN_GetFeatureRequirements(
                    instance, candidate, &discovery, &support)) &&
                support.FeatureSupported ==
                    NVSDK_NGX_FeatureSupportResult_Supported &&
                success(NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(
                    instance, candidate, &discovery, &required_count,
                    &required))) {
              uint32_t available_count{};
              list_extensions(candidate, nullptr, &available_count, nullptr);
              std::vector<VkExtensionProperties> available(available_count);
              list_extensions(candidate, nullptr, &available_count,
                              available.data());
              requirements.frame_generation = true;
              for (uint32_t index = 0; index < required_count; ++index) {
                const auto name =
                    std::string_view(required[index].extensionName);
                if (name == VK_NV_OPTICAL_FLOW_EXTENSION_NAME ||
                    std::ranges::none_of(available, [&](const auto &extension) {
                      return name == extension.extensionName;
                    })) {
                  requirements.frame_generation = false;
                  break;
                }
              }
              if (requirements.frame_generation) {
                for (const auto *name : requested)
                  add(requirements.instance_extensions, name);
                for (uint32_t index = 0; index < required_count; ++index)
                  add(requirements.device_extensions,
                      required[index].extensionName);
              }
            }
            break;
          }
        }
        if (destroy)
          destroy(instance, nullptr);
      }
    }
  }
  info.InstanceExtensionCount =
      static_cast<Uint32>(requirements.instance_extensions.size());
  info.ppInstanceExtensionNames = requirements.instance_extensions.data();
  info.DeviceExtensionCount =
      static_cast<Uint32>(requirements.device_extensions.size());
  info.ppDeviceExtensionNames = requirements.device_extensions.data();
  return true;
}
Dlss::Dlss(const Context &gpu) : impl(std::make_unique<Impl>(gpu)) {}
Dlss::~Dlss() = default;
bool Dlss::size(int width, int height, int scale, int &w, int &h) {
  auto &s = *impl;
  if (!s.available)
    return false;
  if (s.width != width || s.height != height || s.scale != scale) {
    s.release();
    s.width = width;
    s.height = height;
    s.scale = scale;
    s.quality = scale >= 95   ? NVSDK_NGX_PerfQuality_Value_DLAA
                : scale <= 55 ? NVSDK_NGX_PerfQuality_Value_MaxPerf
                : scale <= 65 ? NVSDK_NGX_PerfQuality_Value_Balanced
                              : NVSDK_NGX_PerfQuality_Value_MaxQuality;
    unsigned ow = 0, oh = 0, maxw = 0, maxh = 0, minw = 0, minh = 0;
    float sharpness = 0;
    auto result = NGX_DLSS_GET_OPTIMAL_SETTINGS(
        s.params, static_cast<unsigned>(width), static_cast<unsigned>(height),
        s.quality, &ow, &oh, &maxw, &maxh, &minw, &minh, &sharpness);
    if (!success(result) || !ow || !oh) {
      diagnostic("Optimal resolution", result);
      s.available = false;
      return false;
    }
    s.input_w = static_cast<int>(ow);
    s.input_h = static_cast<int>(oh);
  }
  w = s.input_w;
  h = s.input_h;
  return true;
}
void Dlss::reset_generation() { impl->release_generation(); }
bool Dlss::generation_size(int width, int height, int render_width,
                           int render_height) {
  auto &s = *impl;
  if (!s.generation_available)
    return false;
  if (s.generation_width != width || s.generation_height != height ||
      s.generation_render_w != render_width ||
      s.generation_render_h != render_height) {
    s.release_generation();
    s.generation_width = width;
    s.generation_height = height;
    s.generation_render_w = render_width;
    s.generation_render_h = render_height;
  }
  return true;
}
bool Dlss::generate(ITexture *color, ITexture *velocity, ITexture *depth,
                    ITexture *output, float jx, float jy, bool reset,
                    const Camera &camera) {
  auto &s = *impl;
  if (!s.generation_available)
    return false;
  auto &gpu = s.gpu;
  gpu.commands->SetRenderTargets(0, nullptr, nullptr,
                                 RESOURCE_STATE_TRANSITION_MODE_NONE);
  StateTransitionDesc barriers[] = {
      {color, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {velocity, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {depth, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE},
      {output, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_UNORDERED_ACCESS}};
  for (auto &barrier : barriers)
    barrier.Flags = STATE_TRANSITION_FLAG_UPDATE_STATE;
  gpu.commands->TransitionResourceStates(
      static_cast<Uint32>(std::size(barriers)), barriers);
  const auto cmd = s.command->GetVkCommandBuffer();
  if (!s.generation) {
    NVSDK_NGX_DLSSG_Create_Params create{};
    create.Width = static_cast<unsigned>(s.generation_width);
    create.Height = static_cast<unsigned>(s.generation_height);
    create.NativeBackbufferFormat = VK_FORMAT_R8G8B8A8_UNORM;
    create.RenderWidth = velocity->GetDesc().Width;
    create.RenderHeight = velocity->GetDesc().Height;
    const auto result = NGX_VK_CREATE_DLSSG(cmd, 1, 1, &s.generation,
                                            s.generation_params, &create);
    if (!success(result) || !s.generation) {
      diagnostic("Create frame generation", result);
      gpu.commands->Flush();
      gpu.commands->InvalidateState();
      s.generation_available = false;
      return false;
    }
    log::write(log::Level::Info, "DLSS",
               "Created Vulkan frame generation context");
  }
  reset = reset || !s.generation_history;
  const auto &prior = reset ? camera : s.generation_camera;
  auto inverse_projection = [](const Camera &c) {
    const auto p = c.projection(true);
    return Mat4{{1 / p.m[0], 0, 0, 0, 0, 1 / p.m[5], 0, 0, 0, 0, 0, 1 / p.m[14],
                 0, 0, 1, -p.m[10] / p.m[14]}};
  };
  auto reprojection = [&](const Camera &from, const Camera &to) {
    Camera relative = to;
    relative.position = to.position - from.position;
    const auto forward = normalized(from.forward),
               right = normalized(cross(from.up, forward)),
               up = cross(forward, right);
    const Mat4 camera_to_world{{right.x, right.y, right.z, 0, up.x, up.y, up.z,
                                0, forward.x, forward.y, forward.z, 0, 0, 0, 0,
                                1}};
    return to.projection(true) * relative.view() * camera_to_world *
           inverse_projection(from);
  };
  auto matrix = [](float (&out)[4][4], const Mat4 &mat) {
    std::memcpy(out, mat.m.data(), sizeof out);
  };
  auto position = [](float (&out)[3], Point3 p) {
    out[0] = p.x;
    out[1] = p.y;
    out[2] = p.z;
  };
  NVSDK_NGX_DLSSG_Opt_Eval_Params options{};
  matrix(options.cameraViewToClip, camera.projection(true));
  matrix(options.clipToCameraView, inverse_projection(camera));
  matrix(options.clipToLensClip, Mat4{});
  matrix(options.clipToPrevClip, reprojection(camera, prior));
  matrix(options.prevClipToClip, reprojection(prior, camera));
  options.jitterOffset[0] = jx;
  options.jitterOffset[1] = jy;
  options.mvecScale[0] = 1.f / static_cast<float>(velocity->GetDesc().Width);
  options.mvecScale[1] = 1.f / static_cast<float>(velocity->GetDesc().Height);
  const auto forward = normalized(camera.forward),
             right = normalized(cross(camera.up, forward)),
             up = cross(forward, right);
  position(options.cameraPos, camera.position);
  position(options.cameraFwd, forward);
  position(options.cameraUp, up);
  position(options.cameraRight, right);
  options.cameraNear = camera.near_plane;
  options.cameraFar = camera.far_plane;
  options.cameraFOV = camera.vertical_fov * std::numbers::pi_v<float> / 180.f;
  options.cameraAspectRatio = camera.aspect;
  options.cameraMotionIncluded = true;
  options.reset = reset;
  options.motionVectorsInvalidValue = -32768.f;
  options.mvecsSubrectSize = {velocity->GetDesc().Width,
                              velocity->GetDesc().Height};
  options.depthSubrectSize = options.mvecsSubrectSize;
  options.backbufferSubrectSize = {color->GetDesc().Width,
                                   color->GetDesc().Height};
  options.outputInterpSubrectSize = options.backbufferSubrectSize;
  auto c = image(color, false), v = image(velocity, false),
       d = image(depth, false), o = image(output, true);
  NVSDK_NGX_VK_DLSSG_Eval_Params eval{};
  eval.pBackbuffer = &c;
  eval.pDepth = &d;
  eval.pMVecs = &v;
  eval.pOutputInterpFrame = &o;
  const auto result = NGX_VK_EVALUATE_DLSSG(
      cmd, s.generation, s.generation_params, &eval, &options);
  gpu.commands->Flush();
  gpu.commands->InvalidateState();
  if (!success(result)) {
    diagnostic("Evaluate frame generation", result);
    s.generation_available = false;
    return false;
  }
  s.generation_camera = camera;
  s.generation_history = true;
  return !reset;
}
bool Dlss::evaluate(ITexture *color, ITexture *velocity, ITexture *depth,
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
  const auto cmd = s.command->GetVkCommandBuffer();
  if (!s.feature) {
    NVSDK_NGX_DLSS_Create_Params create{};
    create.Feature.InWidth = static_cast<unsigned>(s.input_w);
    create.Feature.InHeight = static_cast<unsigned>(s.input_h);
    create.Feature.InTargetWidth = static_cast<unsigned>(s.width);
    create.Feature.InTargetHeight = static_cast<unsigned>(s.height);
    create.Feature.InPerfQualityValue = s.quality;
    create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
                                  NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
    auto result =
        NGX_VULKAN_CREATE_DLSS_EXT(cmd, 1, 1, &s.feature, s.params, &create);
    if (!success(result) || !s.feature) {
      diagnostic("Create feature", result);
      gpu.commands->Flush();
      gpu.commands->InvalidateState();
      s.available = false;
      return false;
    }
    reset = true;
    log::write(log::Level::Info, "DLSS",
               "Created native Vulkan super resolution context");
  }
  auto c = image(color, false), v = image(velocity, false),
       d = image(depth, false), b = image(bias, false), o = image(output, true);
  NVSDK_NGX_VK_DLSS_Eval_Params eval{};
  eval.Feature.pInColor = &c;
  eval.Feature.pInOutput = &o;
  eval.pInMotionVectors = &v;
  eval.pInDepth = &d;
  eval.pInBiasCurrentColorMask = &b;
  eval.InJitterOffsetX = jx;
  eval.InJitterOffsetY = jy;
  eval.InMVScaleX = 1;
  eval.InMVScaleY = 1;
  eval.InReset = reset ? 1 : 0;
  eval.InRenderSubrectDimensions = {static_cast<unsigned>(s.input_w),
                                    static_cast<unsigned>(s.input_h)};
  eval.InPreExposure = 1;
  eval.InExposureScale = 1;
  auto result = NGX_VULKAN_EVALUATE_DLSS_EXT(cmd, s.feature, s.params, &eval);
  gpu.commands->Flush();
  gpu.commands->InvalidateState();
  if (!success(result)) {
    diagnostic("Evaluate", result);
    s.available = false;
    return false;
  }
  return true;
}
#else
struct Dlss::Impl {};
Dlss::Dlss(const Context &) : impl(std::make_unique<Impl>()) {}
Dlss::~Dlss() = default;
bool Dlss::extensions(EngineVkCreateInfo &, const GraphicsAdapterInfo &,
                      DlssRequirements &) {
  return false;
}
bool Dlss::generation_size(int, int, int, int) { return false; }
void Dlss::reset_generation() {}
bool Dlss::generate(ITexture *, ITexture *, ITexture *, ITexture *, float,
                    float, bool, const Camera &) {
  return false;
}
bool Dlss::size(int, int, int, int &, int &) { return false; }
bool Dlss::evaluate(ITexture *, ITexture *, ITexture *, ITexture *, ITexture *,
                    float, float, bool) {
  return false;
}
#endif
} // namespace openbus::render::diligent
