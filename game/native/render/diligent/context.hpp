#pragma once

#include "render/backend.hpp"

#include <EngineFactoryVk.h>
#include <RefCntAutoPtr.hpp>
#include <chrono>

namespace openbus::render::diligent {
namespace dg = Diligent;
template <class T> using Handle = dg::RefCntAutoPtr<T>;
using TextureHandle = Handle<dg::ITexture>;
using BufferHandle = Handle<dg::IBuffer>;
inline constexpr auto transition =
    dg::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;

// Platform bridge. SDL retains ownership of the native window handles.
dg::NativeWindow native_window(SDL_Window *);
std::string ui_font_file();

class Context {
public:
  Context(SDL_Window *, bool vsync);
  ~Context();
  Context(const Context &) = delete;

  Handle<dg::IRenderDevice> device;
  Handle<dg::IDeviceContext> commands;
  bool dlss_extensions = false, dlss_generation_extensions = false,
       xess_extensions = false;
  dg::TEXTURE_FORMAT color_format = dg::TEX_FORMAT_RGBA8_UNORM;
  mutable dg::TEXTURE_FORMAT target_format = dg::TEX_FORMAT_RGBA8_UNORM;
  dg::TEXTURE_FORMAT depth_format = dg::TEX_FORMAT_D24_UNORM_S8_UINT;

  std::string adapter() const;
  bool supports_indirect() const;
  std::unique_ptr<RenderTimer> timer() const;
  TextureHandle texture(const dg::TextureDesc &,
                        const dg::TextureData * = nullptr) const;
  TextureHandle attachment(const char *name, int width, int height,
                           dg::TEXTURE_FORMAT, dg::BIND_FLAGS) const;
  void copy(dg::ITexture *from, dg::ITexture *to) const;
  void begin(int width, int height, bool offscreen = false);
  void bind_and_clear(dg::ITextureView *color, dg::ITextureView *depth) const;
  void bind_primary(bool clear = false) const;
  void bind_output_image(dg::ITextureView *) const;
  void bind_world(dg::ISampler *, int width, int height, bool clear = true,
                  bool hdr = false, bool sampled_depth = false);
  dg::ITextureView *world_depth_view() const;
  dg::ITextureView *world_view() const;
  Image capture() const;
  void set_vsync(bool enabled);
  void present();
  void present_pair(dg::ITexture *generated, dg::ITexture *real);
  void loading_heartbeat() const;

private:
  bool vsync;
  Handle<dg::ISwapChain> swap;
  Handle<dg::IFence> completed;
  dg::Uint64 submitted = 0;
  std::uint64_t generated_presentations{};
  std::chrono::steady_clock::time_point last_real_present{};
  mutable std::uint64_t last_loading_pump = 0;
  TextureHandle color, depth, world, world_depth;
  dg::ITextureView *current_color() const;
  dg::ITextureView *current_depth() const;
};
} // namespace openbus::render::diligent
