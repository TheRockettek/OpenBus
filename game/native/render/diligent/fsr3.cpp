#include "fsr3.hpp"
#include "log.hpp"
#ifdef OPENBUS_FSR3
#include <volk.h>

#include <DeviceContextVk.h>
#include <RenderDeviceVk.h>
#include <TextureVk.h>
#include <chrono>
#include <ffx_api/ffx_framegeneration.h>
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/vk/ffx_api_vk.h>
#include <numbers>
#endif

namespace openbus::render::diligent {
using namespace Diligent;
#ifdef OPENBUS_FSR3
namespace {
// The SDK requests the KHR alias even on core Vulkan 1.1+ devices.
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL sdk_proc(VkDevice device,
                                                  const char *name) {
  auto proc = vkGetDeviceProcAddr(device, name);
  if (!proc && std::string_view(name) == "vkGetBufferMemoryRequirements2KHR")
    proc = vkGetDeviceProcAddr(device, "vkGetBufferMemoryRequirements2");
  return proc;
}
void diagnostic(std::string_view operation, ffxReturnCode_t result) {
  log::write(log::Level::Warn, "FSR 3",
             std::string(operation) + " returned " + std::to_string(result));
}
FfxApiResource image(ITexture *texture, bool writable) {
  Handle<ITextureVk> vk(texture, IID_TextureVk);
  TextureNativeInfoVk info;
  vk->GetVkImageInfo(info);
  const auto &desc = texture->GetDesc();
  FfxApiResourceDescription description{};
  description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
  description.format = ffxApiGetSurfaceFormatVK(info.Format);
  description.width = desc.Width;
  description.height = desc.Height;
  description.depth = 1;
  description.mipCount = 1;
  description.usage =
      writable ? FFX_API_RESOURCE_USAGE_UAV : FFX_API_RESOURCE_USAGE_READ_ONLY;
  return ffxApiGetResourceVK(vk->GetVkImage(), description,
                             writable
                                 ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS
                                 : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
}
} // namespace
struct Fsr3::Impl {
  const Context &gpu;
  Handle<IRenderDeviceVk> device;
  Handle<IDeviceContextVk> command;
  SDL_SharedObject *library{};
  decltype(&ffxCreateContext) create{};
  decltype(&ffxDestroyContext) destroy{};
  decltype(&ffxDispatch) dispatch{};
  decltype(&ffxConfigure) configure{};
  ffxContext context{}, generation{};
  uint64_t frame_id{};
  bool available{};
  int width{}, height{}, input_w{}, input_h{};
  std::chrono::steady_clock::time_point previous{};
  explicit Impl(const Context &gpu)
      : gpu(gpu), device(gpu.device, IID_RenderDeviceVk),
        command(gpu.commands, IID_DeviceContextVk) {
    library = SDL_LoadObject("amd_fidelityfx_vk.dll");
    if (!library || !device || !command)
      return;
    create = reinterpret_cast<decltype(create)>(
        SDL_LoadFunction(library, "ffxCreateContext"));
    destroy = reinterpret_cast<decltype(destroy)>(
        SDL_LoadFunction(library, "ffxDestroyContext"));
    dispatch = reinterpret_cast<decltype(dispatch)>(
        SDL_LoadFunction(library, "ffxDispatch"));
    configure = reinterpret_cast<decltype(configure)>(
        SDL_LoadFunction(library, "ffxConfigure"));
    available = create && destroy && dispatch && configure;
  }
  void release() {
    if (context) {
      gpu.commands->WaitForIdle();
      destroy(&context, nullptr);
      context = nullptr;
    }
  }
  void release_generation() {
    if (generation) {
      gpu.commands->WaitForIdle();
      destroy(&generation, nullptr);
      generation = nullptr;
    }
  }
  ~Impl() {
    release();
    release_generation();
    if (library)
      SDL_UnloadObject(library);
  }
};
Fsr3::Fsr3(const Context &gpu) : impl(std::make_unique<Impl>(gpu)) {}
Fsr3::~Fsr3() = default;
bool Fsr3::size(int width, int height, int scale, int &w, int &h) {
  auto &s = *impl;
  if (!s.available)
    return false;
  w = std::max(1, width * std::min(scale, 100) / 100);
  h = std::max(1, height * std::min(scale, 100) / 100);
  if (s.context && s.width == width && s.height == height && s.input_w == w &&
      s.input_h == h)
    return true;
  s.release();
  s.width = width;
  s.height = height;
  s.input_w = w;
  s.input_h = h;
  s.previous = {};
  ffxCreateBackendVKDesc backend{};
  backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
  backend.vkDevice = s.device->GetVkDevice();
  backend.vkPhysicalDevice = s.device->GetVkPhysicalDevice();
  backend.vkDeviceProcAddr = sdk_proc;
  ffxCreateContextDescUpscale create{};
  create.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, &backend.header};
  create.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE |
                 FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
  create.maxRenderSize = {static_cast<unsigned>(w), static_cast<unsigned>(h)};
  create.maxUpscaleSize = {static_cast<unsigned>(width),
                           static_cast<unsigned>(height)};
  const auto result = s.create(&s.context, &create.header, nullptr);
  if (result != FFX_API_RETURN_OK) {
    diagnostic("Create context", result);
    s.available = false;
    return false;
  }
  log::write(log::Level::Info, "FSR 3",
             "Created native Vulkan temporal upscaler");
  return true;
}
bool Fsr3::generation_size(int width, int height, int render_width,
                           int render_height) {
  auto &s = *impl;
  if (!s.available)
    return false;
  if (s.generation && s.width == width && s.height == height &&
      s.input_w == render_width && s.input_h == render_height)
    return true;
  s.release_generation();
  s.width = width;
  s.height = height;
  s.input_w = render_width;
  s.input_h = render_height;
  s.frame_id = 0;
  s.previous = {};
  ffxCreateBackendVKDesc backend{};
  backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
  backend.vkDevice = s.device->GetVkDevice();
  backend.vkPhysicalDevice = s.device->GetVkPhysicalDevice();
  backend.vkDeviceProcAddr = sdk_proc;
  ffxCreateContextDescFrameGeneration create{};
  create.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION,
                   &backend.header};
  create.displaySize = {static_cast<unsigned>(width),
                        static_cast<unsigned>(height)};
  create.maxRenderSize = {static_cast<unsigned>(render_width),
                          static_cast<unsigned>(render_height)};
  create.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
  const auto result = s.create(&s.generation, &create.header, nullptr);
  if (result != FFX_API_RETURN_OK) {
    diagnostic("Create frame generation", result);
    s.available = false;
    return false;
  }
  log::write(log::Level::Info, "FSR 3",
             "Created Vulkan frame generation context");
  return true;
}
bool Fsr3::generate(ITexture *color, ITexture *velocity, ITexture *depth,
                    ITexture *output, float jx, float jy, bool reset,
                    const Camera &camera) {
  auto &s = *impl;
  if (!s.available || !s.generation)
    return false;
  const auto now = std::chrono::steady_clock::now();
  const float delta =
      s.frame_id
          ? std::chrono::duration<float, std::milli>(now - s.previous).count()
          : 16.667f;
  reset = reset || !s.frame_id || delta > 250;
  s.previous = now;
  ++s.frame_id;
  ffxConfigureDescFrameGeneration config{};
  config.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
  config.frameGenerationEnabled = true;
  config.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
  config.frameID = s.frame_id;
  auto result = s.configure(&s.generation, &config.header);
  if (result != FFX_API_RETURN_OK) {
    diagnostic("Configure frame generation", result);
    s.available = false;
    return false;
  }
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
  ffxDispatchDescFrameGenerationPrepareCameraInfo info{};
  info.header.type =
      FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_CAMERAINFO;
  const auto forward = normalized(camera.forward),
             right = normalized(cross(camera.up, forward)),
             up = normalized(cross(forward, right));
  const auto store = [](float *out, Point3 p) {
    out[0] = p.x;
    out[1] = p.y;
    out[2] = p.z;
  };
  store(info.cameraPosition, camera.position);
  store(info.cameraForward, forward);
  store(info.cameraRight, right);
  store(info.cameraUp, up);
  ffxDispatchDescFrameGenerationPrepare prepare{};
  prepare.header = {FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE,
                    &info.header};
  prepare.commandList = cmd;
  prepare.frameID = s.frame_id;
  prepare.renderSize = {static_cast<unsigned>(s.input_w),
                        static_cast<unsigned>(s.input_h)};
  prepare.jitterOffset = {jx, jy};
  prepare.motionVectorScale = {1, 1};
  prepare.frameTimeDelta = std::clamp(delta, 1.f, 250.f);
  prepare.cameraNear = camera.near_plane;
  prepare.cameraFar = camera.far_plane;
  prepare.cameraFovAngleVertical =
      camera.vertical_fov * std::numbers::pi_v<float> / 180.f;
  prepare.viewSpaceToMetersFactor = 1;
  prepare.depth = image(depth, false);
  prepare.motionVectors = image(velocity, false);
  result = s.dispatch(&s.generation, &prepare.header);
  if (result == FFX_API_RETURN_OK) {
    ffxDispatchDescFrameGeneration generate{};
    generate.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
    generate.commandList = cmd;
    generate.frameID = s.frame_id;
    generate.presentColor = image(color, false);
    generate.outputs[0] = image(output, true);
    generate.numGeneratedFrames = 1;
    generate.reset = reset;
    generate.backbufferTransferFunction =
        FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    generate.minMaxLuminance[0] = 0;
    generate.minMaxLuminance[1] = 100;
    generate.generationRect = {0, 0, s.width, s.height};
    result = s.dispatch(&s.generation, &generate.header);
  }
  gpu.commands->Flush();
  gpu.commands->InvalidateState();
  if (result != FFX_API_RETURN_OK) {
    diagnostic("Dispatch frame generation", result);
    s.available = false;
    return false;
  }
  if (s.frame_id == 2 && !reset)
    log::write(
        log::Level::Info, "FSR 3",
        "Generated intermediate frame using optical flow and motion vectors");
  return !reset;
}
bool Fsr3::evaluate(ITexture *color, ITexture *velocity, ITexture *depth,
                    ITexture *bias, ITexture *output, float jx, float jy,
                    bool reset, const Camera &camera) {
  auto &s = *impl;
  if (!s.context)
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
  ffxDispatchDescUpscale dispatch{};
  dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
  dispatch.commandList = s.command->GetVkCommandBuffer();
  dispatch.color = image(color, false);
  dispatch.motionVectors = image(velocity, false);
  dispatch.depth = image(depth, false);
  dispatch.reactive = image(bias, false);
  dispatch.output = image(output, true);
  dispatch.jitterOffset = {jx, jy};
  dispatch.motionVectorScale = {1, 1};
  dispatch.renderSize = {static_cast<unsigned>(s.input_w),
                         static_cast<unsigned>(s.input_h)};
  dispatch.upscaleSize = {static_cast<unsigned>(s.width),
                          static_cast<unsigned>(s.height)};
  dispatch.preExposure = 1;
  dispatch.reset =
      reset || s.previous == std::chrono::steady_clock::time_point{};
  const auto now = std::chrono::steady_clock::now();
  dispatch.frameTimeDelta =
      dispatch.reset ? 16.667f
                     : std::clamp(std::chrono::duration<float, std::milli>(
                                      now - s.previous)
                                      .count(),
                                  1.f, 250.f);
  s.previous = now;
  dispatch.cameraNear = camera.near_plane;
  dispatch.cameraFar = camera.far_plane;
  dispatch.cameraFovAngleVertical =
      camera.vertical_fov * std::numbers::pi_v<float> / 180.f;
  dispatch.viewSpaceToMetersFactor = 1;
  dispatch.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
  const auto result = s.dispatch(&s.context, &dispatch.header);
  gpu.commands->Flush();
  gpu.commands->InvalidateState();
  if (result != FFX_API_RETURN_OK) {
    diagnostic("Dispatch", result);
    s.available = false;
    return false;
  }
  return true;
}
#else
struct Fsr3::Impl {};
Fsr3::Fsr3(const Context &) : impl(std::make_unique<Impl>()) {}
Fsr3::~Fsr3() = default;
bool Fsr3::size(int, int, int, int &, int &) { return false; }
bool Fsr3::generation_size(int, int, int, int) { return false; }
bool Fsr3::generate(ITexture *, ITexture *, ITexture *, ITexture *, float,
                    float, bool, const Camera &) {
  return false;
}
bool Fsr3::evaluate(ITexture *, ITexture *, ITexture *, ITexture *, ITexture *,
                    float, float, bool, const Camera &) {
  return false;
}
#endif
} // namespace openbus::render::diligent
