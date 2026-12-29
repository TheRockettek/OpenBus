#include "resources.hpp"

#include <atomic>
#include <barrier>
#include <cstring>
#include <exception>
#include <iostream>
#include <new>
#include <stdexcept>
#include <thread>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
std::runtime_error sdl_error(std::string_view operation) {
  return std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

Handle<ISampler> make_sampler(const Context &gpu, const SamplerDesc &desc) {
  Handle<ISampler> result;
  gpu.device->CreateSampler(desc, &result);
  if (!result)
    throw std::runtime_error("Diligent sampler creation failed");
  return result;
}

Handle<ITextureView> texture_view(ITexture *image, TEXTURE_VIEW_TYPE type,
                                  TEXTURE_FORMAT format) {
  TextureViewDesc desc;
  desc.ViewType = type;
  desc.Format = format;
  Handle<ITextureView> result;
  image->CreateView(desc, &result);
  if (!result)
    throw std::runtime_error(std::string("Cannot create view for ") +
                             image->GetDesc().Name);
  return result;
}
} // namespace

BufferHandle buffer(const Context &gpu, const char *name, BIND_FLAGS flags,
                    std::size_t bytes, const void *immutable) {
  BufferDesc desc;
  desc.Name = name;
  desc.Size = bytes;
  desc.BindFlags = flags;
  desc.Usage = immutable ? USAGE_IMMUTABLE : USAGE_DYNAMIC;
  desc.CPUAccessFlags = immutable ? CPU_ACCESS_NONE : CPU_ACCESS_WRITE;
  BufferData data{immutable, bytes};
  BufferHandle result;
  gpu.device->CreateBuffer(desc, immutable ? &data : nullptr, &result);
  if (!result)
    throw std::runtime_error(
        std::string("Diligent buffer creation failed for ") + name);
  return result;
}

void write_buffer(const Context &gpu, IBuffer *destination, const void *source,
                  std::size_t bytes) {
  void *mapped = nullptr;
  gpu.commands->MapBuffer(destination, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
  if (!mapped)
    throw std::runtime_error("Cannot map Diligent dynamic buffer");
  std::memcpy(mapped, source, bytes);
  gpu.commands->UnmapBuffer(destination, MAP_WRITE);
}

Geometry::Geometry(const Context &gpu, const std::shared_ptr<const Mesh> &mesh)
    : owner(mesh), vertices(buffer(gpu, "Mesh vertices", BIND_VERTEX_BUFFER,
                                   mesh->vertices.size() * sizeof(Vertex),
                                   mesh->vertices.data())),
      indices(buffer(gpu, "Mesh indices", BIND_INDEX_BUFFER,
                     mesh->indices.size() * sizeof(std::uint32_t),
                     mesh->indices.data())) {}

Samplers::Samplers(const Context &gpu) {
  const auto anisotropy =
      std::min<Uint32>(8, gpu.device->GetAdapterInfo().Sampler.MaxAnisotropy);
  for (unsigned i = 0; i < count; ++i) {
    const auto mode = static_cast<Sampling>(i);
    SamplerDesc desc;
    desc.AddressU = desc.AddressV =
        mode == Sampling::Repeat ? TEXTURE_ADDRESS_WRAP : TEXTURE_ADDRESS_CLAMP;
    desc.MaxLOD = 0;
    base[i] = make_sampler(gpu, desc);
    desc.MaxLOD = SamplerDesc{}.MaxLOD;
    // Coverage and ground light maps clamp independently of the material.
    if (mode != Sampling::Mask && anisotropy > 1) {
      desc.MinFilter = desc.MagFilter = desc.MipFilter =
          FILTER_TYPE_ANISOTROPIC;
      desc.MaxAnisotropy = anisotropy;
    }
    filtered[i] = make_sampler(gpu, desc);
  }
  SamplerDesc shadow;
  shadow.MinFilter = shadow.MagFilter = FILTER_TYPE_COMPARISON_LINEAR;
  shadow.ComparisonFunc = COMPARISON_FUNC_LESS_EQUAL;
  shadow.MaxLOD = 0;
  comparison = make_sampler(gpu, shadow);
}

void Texture::upload(const Context &gpu, const Image &pixels, bool linear,
                     bool mipmaps) {
  validate(pixels);
  const auto limit = gpu.device->GetAdapterInfo().Texture.MaxTexture2DDimension;
  TextureDesc desc;
  desc.Name = linear ? "Linear data" : "sRGB color";
  desc.Type = RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Uint32>(pixels.width);
  desc.Height = static_cast<Uint32>(pixels.height);
  if (desc.Width > limit || desc.Height > limit)
    throw std::runtime_error("texture exceeds device limit");
  desc.Format = linear ? TEX_FORMAT_RGBA8_UNORM : TEX_FORMAT_RGBA8_UNORM_SRGB;
  desc.BindFlags = BIND_SHADER_RESOURCE;
  if (mipmaps && (desc.Width > 1 || desc.Height > 1)) {
    desc.MipLevels = 0; // full chain
    desc.MiscFlags = MISC_TEXTURE_FLAG_GENERATE_MIPS;
  }
  auto next = gpu.texture(desc);
  const TextureSubResData base{pixels.rgba.data(), Uint64{desc.Width} * 4};
  gpu.commands->UpdateTexture(next, 0, 0, Box{0, desc.Width, 0, desc.Height},
                              base, transition, transition);
  if (next->GetDesc().MipLevels > 1)
    gpu.commands->GenerateMips(
        next->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
  image = std::move(next);
  target.Release();
  views = {};
  filtered = mipmaps;
  missing = false;
}

void Texture::set_mipmaps(const Context &gpu, bool enabled) {
  if (!image || target || filtered == enabled)
    return;
  auto desc = image->GetDesc();
  if (enabled && desc.MipLevels == 1 && (desc.Width > 1 || desc.Height > 1)) {
    // Enable on a resident base-only image without decoding the file again.
    desc.MipLevels = 0;
    desc.MiscFlags = MISC_TEXTURE_FLAG_GENERATE_MIPS;
    auto next = gpu.texture(desc);
    gpu.copy(image, next);
    gpu.commands->GenerateMips(
        next->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
    image = std::move(next);
  }
  views = {};
  filtered = enabled;
}

void Texture::mirror(const Context &gpu, int width, int height) {
  if (target && image->GetDesc().Width == static_cast<Uint32>(width) &&
      image->GetDesc().Height == static_cast<Uint32>(height))
    return;
  // The lighting shader already writes display RGB. Resolve through an sRGB
  // view when the panel reads it back, without encoding a second time.
  const auto storage = gpu.color_format == TEX_FORMAT_BGRA8_UNORM
                           ? TEX_FORMAT_BGRA8_TYPELESS
                           : TEX_FORMAT_RGBA8_TYPELESS;
  image = gpu.attachment("Mirror color", width, height, storage,
                         BIND_RENDER_TARGET | BIND_SHADER_RESOURCE);
  target = texture_view(image, TEXTURE_VIEW_RENDER_TARGET, gpu.color_format);
  views = {};
  missing = filtered = false;
}

ITextureView *Texture::view(const Samplers &samplers, Sampling mode) {
  auto &srv = views[static_cast<unsigned>(mode)];
  if (!srv) {
    auto format = image->GetDesc().Format;
    if (target)
      format = format == TEX_FORMAT_BGRA8_TYPELESS
                   ? TEX_FORMAT_BGRA8_UNORM_SRGB
                   : TEX_FORMAT_RGBA8_UNORM_SRGB;
    // A view owns its sampler. Never change the sampler of an already
    // recorded draw when this texture appears again with different UV rules.
    srv = texture_view(image, TEXTURE_VIEW_SHADER_RESOURCE, format);
    srv->SetSampler(samplers.get(mode, filtered));
  }
  return srv;
}

Images::Images(const Context &context, ImageLoader loader, std::size_t budget)
    : gpu(context), samplers(gpu), load(std::move(loader)),
      decode_budget(budget) {
  white.upload(gpu, {1, 1, {255, 255, 255, 255}}, false, false);
}

std::shared_ptr<const Image>
Images::cached_decode(const std::filesystem::path &path) {
  const auto found = decoded_index.find(path);
  if (found == decoded_index.end())
    return {};
  recent.splice(recent.begin(), recent, found->second);
  return found->second->pixels;
}

void Images::remember_decode(const std::filesystem::path &path,
                             const std::shared_ptr<const Image> &pixels) {
  const auto bytes = pixels->rgba.size();
  if (bytes > decode_budget || decoded_index.contains(path))
    return;
  // Cache allocation failure must not turn a successful GPU upload into a
  // missing texture. Publish the index and list node together.
  try {
    recent.push_front({path, pixels});
    try {
      decoded_index.emplace(path, recent.begin());
    } catch (...) {
      recent.pop_front();
      throw;
    }
  } catch (const std::bad_alloc &) {
    return;
  }
  while (decoded_bytes > decode_budget - bytes) {
    const auto &old = recent.back();
    decoded_bytes -= old.pixels->rgba.size();
    decoded_index.erase(old.path);
    recent.pop_back();
  }
  decoded_bytes += bytes;
}

std::shared_ptr<const Image>
Images::decode_file(const std::filesystem::path &path) const {
  return load ? load(path) : nullptr;
}
// Resolve generated images by owner identity and installed images by their
// path and color space. Missing files use the same white fallback per mode.
Texture &Images::get(const Frame &f, const std::filesystem::path &path,
                     bool linear) {
  if (path.empty())
    return white;
  auto &textures = linear ? linear_cache : cache;
  auto &t = textures[path];
  t.last = frame;
  const auto local = f.images.find(path);
  if (local != f.images.end()) {
    if (local->second && t.owner.lock() != local->second) {
      t.upload(gpu, *local->second, linear, mipmaps);
      t.owner = local->second;
    }
  } else if (!t.image && !t.missing) {
    ++cold_loads;
    load_file(t, path, linear);
  }
  return t.image && !t.missing ? t : white;
}
void Images::load_file(Texture &t, const std::filesystem::path &path,
                       bool linear) {
  try {
    auto img = cached_decode(path);
    if (!img)
      img = decode_file(path);
    if (!img)
      throw std::runtime_error("image unavailable");
    t.upload(gpu, *img, linear, mipmaps);
    remember_decode(path, img);
  } catch (const std::exception &ex) {
    if (++errors <= 12)
      std::cerr << "Texture " << path << ": " << ex.what() << '\n';
    t.missing = true;
  }
}
// Decode the cold textures needed by selected views in bounded batches.
// Only the context thread publishes and uploads textures, in stable order.
void Images::prefetch(const Frame &f, const Plan &plan) {
  if (f.draws.empty())
    return;
  if (!parallel_loading || !load ||
      (!prefetch_next && cold_loads < 4 &&
       scenery_revision == f.scenery_revision)) {
    cold_loads = 0;
    return;
  }
  prefetch_next = false;
  scenery_revision = f.scenery_revision;
  cold_loads = 0;
  using Path = std::filesystem::path;
  struct Request {
    Path path;
    unsigned modes;
  };
  std::vector<Request> requests;
  std::unordered_map<Path, std::size_t> seen;
  const auto add = [&](const Path &path, bool linear = false) {
    if (path.empty() || f.images.contains(path) ||
        std::any_of(f.mirrors.begin(), f.mirrors.end(),
                    [&](const auto &m) { return m.texture == path; }))
      return;
    const auto &textures = linear ? linear_cache : cache;
    if (const auto it = textures.find(path);
        it != textures.end() && (it->second.image || it->second.missing))
      return;
    const auto [it, inserted] = seen.try_emplace(path, requests.size());
    const auto mode = 1u << unsigned(linear);
    if (inserted)
      requests.push_back({path, mode});
    else
      requests[it->second].modes |= mode;
  };
  const auto cutout = [&](const Packet &packet) {
    const auto &m = packet.material();
    if (!m.alpha_test)
      return;
    add(m.texture);
    const auto &b = packet.layers();
    add(b.transparency, true);
    add(b.coverage_mask, true);
  };
  if (f.environment.shadows)
    for (const auto &packet : plan.casters)
      cutout(packet);
  const auto view = [&](const ViewPlan &v) {
    for (const auto *list : {&v.opaque, &v.transparent})
      for (const auto &packet : *list) {
        const auto &m = packet.material();
        const auto &b = packet.layers();
        add(m.texture);
        if (packet.night_enabled(f.environment))
          add(b.night_map);
        if (b.light >= .5f)
          add(b.light_map, true);
        for (std::size_t i = 0; i < 3 && i < b.extra_light_maps.size(); ++i)
          add(b.extra_light_maps[i], true);
        if (!b.environment.empty() && b.reflection > 0) {
          add(b.environment);
          add(b.environment_mask, true);
        }
        add(b.transparency, true);
        if (b.bump != 0)
          add(b.bump_map, true);
        add(b.coverage_mask, true);
        add(b.detail_map);
        const auto &d = *packet.draw;
        if (d.ground_light && d.ground && d.receives_map_light &&
            .38f - f.environment.sun.y * 5 > 0)
          add(d.ground_light->image, true);
      }
  };
  for (const auto &mirror : plan.mirrors)
    if (mirror.updated)
      view(mirror);
  view(plan.main);
  // Small misses are cheaper through the normal synchronous lookup.
  if (requests.size() < 8)
    return;
  constexpr std::size_t batch_size = 4;
  struct Decoded {
    std::shared_ptr<const Image> image;
    std::exception_ptr failure;
  };
  std::array<Decoded, batch_size> decoded;
  std::size_t first = 0, count = 0;
  std::atomic_size_t next{0};
  bool stopping = false;
  const auto decode = [&] {
    for (;;) {
      const auto i = next.fetch_add(1, std::memory_order_relaxed);
      if (i >= count)
        return;
      if (decoded[i].image)
        continue;
      try {
        decoded[i].image = decode_file(requests[first + i].path);
      } catch (...) {
        decoded[i].failure = std::current_exception();
      }
    }
  };
  // Keep the same workers through all batches and hold up to four in-flight
  // decoded images beyond the cache. The two barriers publish the next batch
  // and its finished images without polling or concurrent GPU operations.
  const bool all_cached =
      std::all_of(requests.begin(), requests.end(), [&](const auto &request) {
        return decoded_index.contains(request.path);
      });
  const auto workers =
      all_cached ? 1u : std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
  std::barrier rendezvous(static_cast<std::ptrdiff_t>(workers));
  const auto work = [&] {
    for (;;) {
      rendezvous.arrive_and_wait();
      if (stopping)
        return;
      decode();
      rendezvous.arrive_and_wait();
    }
  };
  std::vector<std::jthread> threads;
  threads.reserve(workers - 1);
  try {
    for (unsigned i = 1; i < workers; ++i)
      threads.emplace_back(work);
  } catch (const std::system_error &) {
    // Reduce the barrier's participant count for workers not started.
    for (auto i = threads.size() + 1; i < workers; ++i)
      rendezvous.arrive_and_drop();
  }
  const auto finish = [&] {
    stopping = true;
    rendezvous.arrive_and_wait();
  };
  try {
    for (first = 0; first < requests.size(); first += batch_size) {
      count = std::min(batch_size, requests.size() - first);
      for (std::size_t i = 0; i < count; ++i)
        decoded[i].image = cached_decode(requests[first + i].path);
      next.store(0, std::memory_order_relaxed);
      rendezvous.arrive_and_wait();
      decode();
      rendezvous.arrive_and_wait();
      for (std::size_t i = 0; i < count; ++i) {
        const auto &request = requests[first + i];
        // Both GPU color spaces can use the same decoded pixels.
        for (unsigned mode = 0; mode < 2; ++mode) {
          if (!(request.modes & (1u << mode)))
            continue;
          auto &texture = (mode ? linear_cache : cache)[request.path];
          texture.last = frame;
          try {
            if (decoded[i].failure)
              std::rethrow_exception(decoded[i].failure);
            if (!decoded[i].image)
              throw std::runtime_error("image unavailable");
            texture.upload(gpu, *decoded[i].image, mode != 0, mipmaps);
            remember_decode(request.path, decoded[i].image);
          } catch (const std::exception &ex) {
            if (++errors <= 12)
              std::cerr << "Texture " << request.path << ": " << ex.what()
                        << '\n';
            texture.missing = true;
          }
        }
        decoded[i] = {};
      }
      gpu.loading_heartbeat();
    }
  } catch (...) {
    // Workers are waiting at the next batch boundary, even if publishing
    // an image fails. Release them before unwinding and joining.
    finish();
    throw;
  }
  finish();
}

void Images::set_mipmaps(bool enabled) {
  if (mipmaps == enabled)
    return;
  mipmaps = enabled;
  for (auto *textures : {&cache, &linear_cache})
    for (auto &[path, texture] : *textures)
      texture.set_mipmaps(gpu, enabled);
}
void Images::clear() {
  cache.clear();
  linear_cache.clear();
  errors = 0;
  cold_loads = 0;
  prefetch_next = true;
  decoded_index.clear();
  recent.clear();
  decoded_bytes = 0;
}
void Images::sweep() {
  ++frame;
  if (frame % 60 == 0)
    for (auto *textures : {&cache, &linear_cache})
      std::erase_if(*textures, [this](const auto &it) {
        return frame - it.second.last > 300;
      });
}

Fonts::Fonts(const Context &context) : gpu(context), file(ui_font_file()) {
  if (!TTF_Init())
    throw sdl_error("TTF_Init");
}
Fonts::~Fonts() {
  faces.clear();
  TTF_Quit();
}
Texture &Fonts::get(std::string_view text, float size) {
  int pixels = std::clamp(static_cast<int>(std::round(size)), 6, 128);
  auto &glyph = glyphs[{pixels, std::string(text)}];
  glyph.last = frame;
  if (glyph.image)
    return glyph;
  auto it = faces.find(pixels);
  if (it == faces.end()) {
    Font font(TTF_OpenFont(file.c_str(), static_cast<float>(pixels)),
              TTF_CloseFont);
    if (!font)
      throw sdl_error("TTF_OpenFont");
    it = faces.emplace(pixels, std::move(font)).first;
  }
  using Surf = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
  Surf raw(TTF_RenderText_Blended(it->second.get(), text.data(), text.size(),
                                  {255, 255, 255, 255}),
           SDL_DestroySurface);
  if (!raw)
    throw sdl_error("TTF_RenderText_Blended");
  Surf converted(SDL_ConvertSurface(raw.get(), SDL_PIXELFORMAT_RGBA32),
                 SDL_DestroySurface);
  if (!converted)
    throw sdl_error("SDL_ConvertSurface");
  Image img{converted->w, converted->h, {}};
  const auto pitch = std::size_t(img.width) * 4;
  img.rgba.resize(pitch * std::size_t(img.height));
  for (int row = 0; row < img.height; ++row)
    std::memcpy(img.rgba.data() + pitch * std::size_t(row),
                static_cast<const char *>(converted->pixels) +
                    std::ptrdiff_t(row) * converted->pitch,
                pitch);
  glyph.upload(gpu, img, true, false);
  return glyph;
}
void Fonts::sweep() {
  ++frame;
  if (frame % 30 == 0 || glyphs.size() > 512) {
    const unsigned idle = glyphs.size() > 512 ? 2 : 120;
    std::erase_if(glyphs, [this, idle](const auto &it) {
      return frame - it.second.last > idle;
    });
  }
}

void MirrorTargets::attach(Images &images, const Mirror &mirror) {
  auto &gpu = images.gpu;
  auto &color = images.cache[mirror.texture];
  color.mirror(gpu, mirror.width, mirror.height);
  color.last = images.frame;
  // Different panel sizes share depth storage across frames. A resize must
  // not disturb the previously rendered color of an unscheduled mirror.
  auto [it, fresh] = depths.try_emplace({mirror.width, mirror.height});
  if (fresh) {
    it->second = gpu.attachment("Mirror depth", mirror.width, mirror.height,
                                gpu.depth_format, BIND_DEPTH_STENCIL);
    if (depths.size() > 8) {
      auto oldest = depths.begin();
      if (oldest == it)
        ++oldest;
      depths.erase(oldest);
    }
  }
  gpu.bind_and_clear(color.target,
                     it->second->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL));
}
} // namespace openbus::render::diligent
