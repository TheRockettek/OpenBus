#include "context.hpp"
#include "dlss.hpp"
#include "log.hpp"
#include "xess.hpp"
#include <thread>

#include <volk.h>

// Diligent uses the Vulkan handle types supplied by the loader above.
#include <RenderDeviceVk.h>

#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
void DILIGENT_CALL_TYPE log_message(DEBUG_MESSAGE_SEVERITY severity,
                                    const char *message, const char *,
                                    const char *, int) {
  if (severity == DEBUG_MESSAGE_SEVERITY_INFO &&
      std::strstr(message, "usage stats:") &&
      SDL_getenv("OPENBUS_VULKAN_STATS"))
    std::fprintf(stderr, "Diligent: %s\n", message);
  else if (severity >= DEBUG_MESSAGE_SEVERITY_WARNING)
    log::write(severity == DEBUG_MESSAGE_SEVERITY_WARNING ? log::Level::Warn
                                                          : log::Level::Error,
               "Diligent", message);
  else if (severity == DEBUG_MESSAGE_SEVERITY_INFO)
    log::write(log::Level::Debug, "Diligent", message);
}

// A requested software run must not silently select the first discrete GPU.
Uint32 select_adapter(IEngineFactoryVk &factory, bool integrated) {
  Uint32 count = 0;
  factory.EnumerateAdapters({}, count, nullptr);
  std::vector<GraphicsAdapterInfo> adapters(count);
  factory.EnumerateAdapters({}, count, adapters.data());
  for (Uint32 i = 0; i < count; ++i)
    if (adapters[i].Type ==
        (integrated ? ADAPTER_TYPE_INTEGRATED : ADAPTER_TYPE_SOFTWARE))
      return i;
  if (integrated)
    throw std::runtime_error("No integrated Vulkan adapter found");
  throw std::runtime_error("No Vulkan software adapter found (install Mesa "
                           "lavapipe for software testing)");
}

class ElapsedQuery final : public RenderTimer {
  Handle<IDeviceContext> commands;
  Handle<IQuery> query;
  bool active = false;
  mutable QueryDataDuration result;
  mutable bool available = false;

public:
  explicit ElapsedQuery(const Context &gpu) : commands(gpu.commands) {
    QueryDesc desc{QUERY_TYPE_DURATION};
    desc.Name = "OpenBus frame";
    gpu.device->CreateQuery(desc, &query);
    if (!query)
      throw std::runtime_error("Cannot create Diligent frame duration query");
  }
  ~ElapsedQuery() override {
    if (active)
      commands->EndQuery(query);
  }
  void begin() override {
    available = false;
    commands->BeginQuery(query);
    active = true;
  }
  void end() override {
    commands->EndQuery(query);
    active = false;
  }
  bool ready() const override {
    // A successful data read releases the driver's query slot. Retain the
    // value until begin() so polling and reading only touch the pool once.
    if (!available)
      available = query->GetData(&result, sizeof result);
    return available;
  }
  std::uint64_t elapsed_ns() const override {
    if (!ready())
      commands->WaitForIdle();
    if (!ready() || !result.Frequency)
      throw std::runtime_error(
          "Diligent did not return a valid frame duration");
    return static_cast<std::uint64_t>(static_cast<double>(result.Duration) *
                                      1.e9 /
                                      static_cast<double>(result.Frequency));
  }
};
} // namespace

Context::Context(SDL_Window *window, bool sync) : vsync(sync) {
  auto *factory = GetEngineFactoryVk();
  factory->SetMessageCallback(log_message);
  factory->SetBreakOnError(false);
  EngineVkCreateInfo info;
  info.Features.DurationQueries = DEVICE_FEATURE_STATE_OPTIONAL;
  info.Features.ShaderResourceRuntimeArrays = DEVICE_FEATURE_STATE_OPTIONAL;
  // All shader modules are embedded SPIR-V, built synchronously on demand.
  info.NumAsyncShaderCompilationThreads = 0;
  // Keep headroom for dynamic instances, overlays and per-view data across
  // in-flight frames. Mesh parts use growable buffers outside this heap.
  info.DynamicHeapSize = 32u << 20;
  if (const char *software = SDL_getenv("OPENBUS_VULKAN_SOFTWARE");
      software && std::string_view(software) == "1")
    info.AdapterId = select_adapter(*factory, false);
  else if (const char *integrated = SDL_getenv("OPENBUS_VULKAN_INTEGRATED");
           integrated && std::string_view(integrated) == "1")
    info.AdapterId = select_adapter(*factory, true);
#if defined(OPENBUS_DLSS) || defined(OPENBUS_XESS)
  Uint32 count = 0;
  factory->EnumerateAdapters({}, count, nullptr);
  std::vector<GraphicsAdapterInfo> adapters(count);
  factory->EnumerateAdapters({}, count, adapters.data());
  const auto adapter =
      info.AdapterId == DEFAULT_ADAPTER_ID ? 0u : info.AdapterId;
  DlssRequirements dlss_requirements;
  if (adapter < count && adapters[adapter].Vendor == ADAPTER_VENDOR_NVIDIA) {
    dlss_extensions =
        Dlss::extensions(info, adapters[adapter], dlss_requirements);
    dlss_generation_extensions = dlss_requirements.frame_generation;
  }
  XessRequirements xess_requirements;
  if (adapter < count)
    xess_extensions =
        Xess::requirements(info, adapters[adapter], xess_requirements);
#endif
  factory->CreateDeviceAndContextsVk(info, &device, &commands);
  if ((!device || !commands) && (dlss_extensions || xess_extensions)) {
    device.Release();
    commands.Release();
    dlss_extensions = dlss_generation_extensions = xess_extensions = false;
    info.InstanceExtensionCount = info.DeviceExtensionCount = 0;
    info.ppInstanceExtensionNames = info.ppDeviceExtensionNames = nullptr;
    info.pDeviceExtensionFeatures = nullptr;
    info.Features.ShaderInt8 = DEVICE_FEATURE_STATE_DISABLED;
    factory->CreateDeviceAndContextsVk(info, &device, &commands);
  }
  if (!device || !commands)
    throw std::runtime_error("Diligent Vulkan device unavailable. Check the "
                             "Vulkan loader and driver.");

  const auto required = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
  if ((device->GetTextureFormatInfoExt(depth_format).BindFlags & required) !=
      required)
    depth_format = TEX_FORMAT_D32_FLOAT;

  // A hidden capture uses the same render passes but needs no presentation
  // surface. In particular it must work with SDL's offscreen video driver.
  if ((SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_VULKAN)) ==
      SDL_WINDOW_VULKAN) {
    int width, height;
    if (!SDL_GetWindowSizeInPixels(window, &width, &height))
      throw std::runtime_error(SDL_GetError());
    SwapChainDesc desc;
    desc.Width = static_cast<Uint32>(width);
    desc.Height = static_cast<Uint32>(height);
    desc.ColorBufferFormat = color_format;
    desc.DepthBufferFormat = depth_format;
    desc.Usage = SWAP_CHAIN_USAGE_RENDER_TARGET | SWAP_CHAIN_USAGE_COPY_SOURCE;
    factory->CreateSwapChainVk(device, commands, desc, native_window(window),
                               &swap);
    if (!swap) {
      commands->WaitForIdle();
      throw std::runtime_error("Cannot create Diligent Vulkan swap chain");
    }
    color_format = swap->GetDesc().ColorBufferFormat;
  } else {
    FenceDesc desc;
    desc.Name = "Offscreen frame completion";
    device->CreateFence(desc, &completed);
    if (!completed)
      throw std::runtime_error("Cannot create Diligent frame fence");
  }
}

Context::~Context() {
  commands->WaitForIdle();
  if (generated_presentations)
    log::write(log::Level::Info, "frame generation",
               "Presented " + std::to_string(generated_presentations) +
                   " generated frames");
}

bool Context::supports_indirect() const {
  const auto required = DRAW_COMMAND_CAP_FLAG_BASE_VERTEX |
                        DRAW_COMMAND_CAP_FLAG_DRAW_INDIRECT |
                        DRAW_COMMAND_CAP_FLAG_DRAW_INDIRECT_FIRST_INSTANCE |
                        DRAW_COMMAND_CAP_FLAG_NATIVE_MULTI_DRAW_INDIRECT;
  const auto &draw = device->GetAdapterInfo().DrawCommand;
  if ((draw.CapFlags & required) != required || draw.MaxDrawIndirectCount < 2 ||
      device->GetDeviceInfo().Features.ShaderResourceRuntimeArrays !=
          DEVICE_FEATURE_STATE_ENABLED ||
      !vkGetPhysicalDeviceFeatures2)
    return false;
  Handle<IRenderDeviceVk> vk(device, IID_RenderDeviceVk);
  if (!vk)
    return false;
  auto physical = vk->GetVkPhysicalDevice();
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(physical, &properties);
  const auto &l = properties.limits;
  // One additional comparison sampler, lighting and the packet buffer.
  constexpr auto maps = OPENBUS_TEXTURE_SLOTS + 1u;
  if (properties.apiVersion < VK_API_VERSION_1_1 ||
      l.maxPerStageDescriptorSamplers < maps ||
      l.maxDescriptorSetSamplers < maps ||
      l.maxPerStageDescriptorSampledImages < maps ||
      l.maxDescriptorSetSampledImages < maps ||
      l.maxPerStageResources < maps + 2 ||
      l.maxPerStageDescriptorStorageBuffers < 1 ||
      l.maxDescriptorSetStorageBuffers < 2)
    return false;
  VkPhysicalDeviceDescriptorIndexingFeatures indexing{};
  indexing.sType =
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
  VkPhysicalDeviceFeatures2 features{};
  features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  features.pNext = &indexing;
  vkGetPhysicalDeviceFeatures2(physical, &features);
  return features.features.multiDrawIndirect &&
         features.features.drawIndirectFirstInstance &&
         indexing.shaderSampledImageArrayNonUniformIndexing;
}

std::string Context::adapter() const {
  const auto api = device->GetDeviceInfo().APIVersion;
  return "Vulkan " + std::to_string(api.Major) + "." +
         std::to_string(api.Minor) + " | " +
         device->GetAdapterInfo().Description;
}

std::unique_ptr<RenderTimer> Context::timer() const {
  if (device->GetDeviceInfo().Features.DurationQueries !=
      DEVICE_FEATURE_STATE_ENABLED)
    return {};
  return std::make_unique<ElapsedQuery>(*this);
}

TextureHandle Context::texture(const TextureDesc &desc,
                               const TextureData *initial) const {
  TextureHandle result;
  device->CreateTexture(desc, initial, &result);
  if (!result)
    throw std::runtime_error(
        std::string("Diligent texture creation failed for ") + desc.Name);
  return result;
}

TextureHandle Context::attachment(const char *name, int width, int height,
                                  TEXTURE_FORMAT format,
                                  BIND_FLAGS flags) const {
  TextureDesc desc;
  desc.Name = name;
  desc.Type = RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Uint32>(width);
  desc.Height = static_cast<Uint32>(height);
  desc.Format = format;
  desc.BindFlags = flags;
  return texture(desc);
}

void Context::copy(ITexture *from, ITexture *to) const {
  commands->CopyTexture({from, transition, to, transition});
}

void Context::begin(int width, int height, bool offscreen) {
  const auto w = static_cast<Uint32>(width), h = static_cast<Uint32>(height);
  if (swap && !offscreen) {
    // Release temporary photo targets when returning to the drawable.
    color.Release();
    depth.Release();
    if (swap->GetDesc().Width != w || swap->GetDesc().Height != h)
      swap->Resize(w, h);
  } else if (!color || color->GetDesc().Width != w ||
             color->GetDesc().Height != h) {
    auto next_color = attachment("Offscreen color", width, height, color_format,
                                 BIND_RENDER_TARGET);
    auto next_depth = attachment("Offscreen depth", width, height, depth_format,
                                 BIND_DEPTH_STENCIL);
    color = std::move(next_color);
    depth = std::move(next_depth);
  }
}

ITextureView *Context::current_color() const {
  return color ? color->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET)
               : swap->GetCurrentBackBufferRTV();
}

ITextureView *Context::current_depth() const {
  return depth ? depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL)
               : swap->GetDepthBufferDSV();
}

void Context::bind_and_clear(ITextureView *view, ITextureView *z) const {
  target_format = view->GetDesc().Format;
  commands->SetRenderTargets(1, &view, z, transition);
  constexpr float black[] = {0, 0, 0, 1};
  commands->ClearRenderTarget(view, black, transition);
  commands->ClearDepthStencil(z, CLEAR_DEPTH_FLAG, 1, 0, transition);
}

void Context::bind_primary(bool clear) const {
  auto *view = current_color();
  target_format = view->GetDesc().Format;
  auto *z = current_depth();
  if (clear)
    bind_and_clear(view, z);
  else
    commands->SetRenderTargets(1, &view, z, transition);
}

void Context::bind_output_image(ITextureView *view) const {
  target_format = view->GetDesc().Format;
  commands->SetRenderTargets(1, &view, current_depth(), transition);
}

void Context::bind_world(ISampler *sampler, int width, int height, bool clear,
                         bool hdr, bool sampled_depth) {
  const auto format = hdr ? TEX_FORMAT_RGBA16_FLOAT : color_format;
  if (!world || world->GetDesc().Format != format ||
      world->GetDesc().Width != static_cast<Uint32>(width) ||
      world->GetDesc().Height != static_cast<Uint32>(height)) {
    world = attachment("World background", width, height, format,
                       BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
    world_view()->SetSampler(sampler);
  }
  const auto &output = current_color()->GetTexture()->GetDesc();
  const bool native = output.Width == static_cast<Uint32>(width) &&
                      output.Height == static_cast<Uint32>(height);
  const bool separate_depth = !native || sampled_depth;
  const auto depth_bindings =
      BIND_DEPTH_STENCIL | (sampled_depth ? BIND_SHADER_RESOURCE : BIND_NONE);
  if (!separate_depth)
    world_depth.Release();
  else if (!world_depth || world_depth->GetDesc().BindFlags != depth_bindings ||
           world_depth->GetDesc().Width != static_cast<Uint32>(width) ||
           world_depth->GetDesc().Height != static_cast<Uint32>(height)) {
    world_depth =
        attachment("World depth", width, height, depth_format, depth_bindings);
    if (sampled_depth)
      world_depth_view()->SetSampler(sampler);
  }
  auto *target = world->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
  target_format = format;
  auto *z = separate_depth
                ? world_depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL)
                : current_depth();
  if (clear)
    bind_and_clear(target, z);
  else
    commands->SetRenderTargets(1, &target, z, transition);
}

ITextureView *Context::world_depth_view() const {
  return world_depth->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
}

ITextureView *Context::world_view() const {
  return world->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
}

Image Context::capture() const {
  auto *source = current_color()->GetTexture();
  const auto &desc = source->GetDesc();
  TextureDesc target;
  target.Name = "Screenshot readback";
  target.Type = RESOURCE_DIM_TEX_2D;
  target.Width = desc.Width;
  target.Height = desc.Height;
  target.Format = color_format;
  target.Usage = USAGE_STAGING;
  target.CPUAccessFlags = CPU_ACCESS_READ;
  auto staging = texture(target);
  commands->SetRenderTargets(0, nullptr, nullptr,
                             RESOURCE_STATE_TRANSITION_MODE_NONE);
  copy(source, staging);
  commands->WaitForIdle();

  // Mapped rows can be padded. The viewport already has a top-left origin.
  const auto pitch = std::size_t(desc.Width) * 4;
  Image result{static_cast<int>(desc.Width), static_cast<int>(desc.Height), {}};
  result.rgba.resize(pitch * desc.Height);
  MappedTextureSubresource data;
  commands->MapTextureSubresource(staging, 0, 0, MAP_READ, MAP_FLAG_DO_NOT_WAIT,
                                  nullptr, data);
  if (!data.pData)
    throw std::runtime_error("Cannot map Diligent screenshot staging texture");
  for (std::size_t y = 0; y < desc.Height; ++y) {
    auto *row = result.rgba.data() + pitch * y;
    std::memcpy(row,
                static_cast<const std::uint8_t *>(data.pData) + data.Stride * y,
                pitch);
    if (color_format == TEX_FORMAT_BGRA8_UNORM)
      for (std::size_t i = 0; i < pitch; i += 4)
        std::swap(row[i], row[i + 2]);
  }
  commands->UnmapTextureSubresource(staging, 0, 0);
  return result;
}

void Context::loading_heartbeat() const {
  if (!swap || !SDL_IsMainThread())
    return;
  const auto now = SDL_GetTicks();
  if (now - last_loading_pump >= 50) {
    // Cold assets must be uploaded on the device thread. Service native
    // window messages without dispatching host input inside a render pass.
    SDL_PumpEvents();
    last_loading_pump = now;
  }
}

void Context::set_vsync(bool enabled) {
  if (vsync != enabled) {
    vsync = enabled;
    last_real_present = {};
  }
}

void Context::present() {
  if (swap) {
    swap->Present(vsync ? 1 : 0);
    last_real_present = std::chrono::steady_clock::now();
  } else {
    // A real swap chain bounds work in flight at image acquisition. Keep at
    // most two pending submissions here too, even during long hidden runs.
    commands->EnqueueSignal(completed, ++submitted);
    commands->Flush();
    commands->FinishFrame();
    if (submitted > 2)
      completed->Wait(submitted - 2);
    device->ReleaseStaleResources();
  }
}
void Context::present_pair(ITexture *generated, ITexture *real) {
  if (!swap) {
    present();
    return;
  }
  // Save the real, UI-composited frame before writing the generated one to
  // the acquired image. Both presentations use the same authoritative tick.
  commands->SetRenderTargets(0, nullptr, nullptr,
                             RESOURCE_STATE_TRANSITION_MODE_NONE);
  copy(current_color()->GetTexture(), real);
  copy(generated, current_color()->GetTexture());
  const auto previous = last_real_present;
  const auto now = std::chrono::steady_clock::now();
  swap->Present(vsync ? 1 : 0);
  ++generated_presentations;
  if (!vsync && previous != std::chrono::steady_clock::time_point{}) {
    const auto interval =
        std::chrono::duration<float, std::milli>(now - previous).count();
    std::this_thread::sleep_for(std::chrono::duration<float, std::milli>(
        std::clamp(interval * .5f, 0.f, 12.f)));
  }
  copy(real, current_color()->GetTexture());
  present();
}
} // namespace openbus::render::diligent
