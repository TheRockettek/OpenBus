#include "resources.hpp"
#include "log.hpp"
#include "platform/platform.hpp"

#include <SDL3/SDL_cpuinfo.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <exception>
#include <iomanip>
#include <iostream>
#include <new>
#include <semaphore>
#include <stdexcept>
#include <thread>
#include <unordered_set>

namespace openbus::render::diligent {
using namespace Diligent;
namespace {
constexpr std::size_t image_budget(int ram_mib) {
  return (ram_mib >= 12288 ? 256u : 128u) << 20;
}
constexpr std::size_t staging_budget(Uint64 bytes, bool discrete) {
  // Only expand the residency window where spare VRAM is more likely.
  const bool large = discrete && bytes >= (Uint64{8} << 30);
  const auto share = large ? 16u : discrete ? 32u : 64u;
  return static_cast<std::size_t>(std::clamp<Uint64>(
      bytes / share, 16u << 20, (large ? 512u : 256u) << 20));
}
static_assert(staging_budget(0, false) == 16u << 20);
static_assert(staging_budget(Uint64{4} << 30, true) == 128u << 20);
static_assert(staging_budget(Uint64{12} << 30, true) == 512u << 20);
static_assert(staging_budget(Uint64{32} << 30, false) == 256u << 20);
static_assert(image_budget(0) == 128u << 20 &&
              image_budget(16384) == 256u << 20);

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

Samplers::Samplers(const Context &gpu, int requested) {
  const auto anisotropy =
      std::min<Uint32>(static_cast<Uint32>(std::clamp(requested, 1, 16)),
                       gpu.device->GetAdapterInfo().Sampler.MaxAnisotropy);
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
  file = missing = false;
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
  file = missing = filtered = false;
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

// One bounded batch at a time. Only this worker calls the captured loader.
// It never borrows the frame, accesses GPU state or mutates the decode LRU.
struct Images::Reader {
  struct Request {
    std::filesystem::path path;
    std::shared_ptr<const Image> pixels;
  };
  const ImageLoader load;
  std::array<Request, 4> batch;
  std::size_t count{}, draw{}, part{}, channel{}, mirrors{};
  std::size_t turn_budget{};
  bool peripheral{};
  std::vector<Frustum> views;
  std::unordered_set<std::filesystem::path> seen;
  std::shared_ptr<const Frame::StaticPrefix> prefix;
  Point3 center{}, forward{};
  std::counting_semaphore<2> start{0};
  std::binary_semaphore ready{0};
  std::jthread worker;

  explicit Reader(ImageLoader loader)
      : load(std::move(loader)),
        worker([this](std::stop_token stop) { run(stop); }) {}
  ~Reader() {
    worker.request_stop();
    start.release();
  }
  OPENBUS_TRACE_BOUNDARY void decode(std::stop_token stop) {
    for (std::size_t i = 0; i < count; ++i) {
      if (stop.stop_requested())
        return;
      try {
        batch[i].pixels = load(batch[i].path);
      } catch (const std::exception &) {
        // The normal demand path owns missing-file diagnostics and retry.
      }
    }
  }
  OPENBUS_TRACE_LEAF void run(std::stop_token stop) {
    for (;;) {
      start.acquire();
      if (stop.stop_requested())
        return;
      decode(stop);
      ready.release();
    }
  }
};

Images::~Images() = default;

void Images::set_read_ahead(ImageLoader loader) {
  reader.reset();
  clear_staged();
  if (!loader)
    return;
  try {
    reader = std::make_unique<Reader>(std::move(loader));
  } catch (const std::system_error &) {
    // A host without spare worker threads still loads every demanded image.
  }
}

void Images::clear_staged() {
  staged_index.clear();
  staged.clear();
  recycled.clear();
  staged_bytes = recycled_bytes = 0;
}

namespace {
std::size_t staging_budget(const Context &gpu) {
  // A host-visible device heap (including resizable BAR) is counted as
  // unified by the Vulkan provider, even on discrete adapters.
  const auto &adapter = gpu.device->GetAdapterInfo();
  const auto local = adapter.Memory.LocalMemory + adapter.Memory.UnifiedMemory;
  return staging_budget(local, adapter.Type == ADAPTER_TYPE_DISCRETE);
}
} // namespace

// Keep upcoming uploads ahead of recycled files. A recently retired
// texture may replace an older retiree in the same spare space.
bool Images::make_room(std::size_t bytes, bool retired) {
  if (bytes > stage_limit ||
      (retired && staged_bytes - recycled_bytes > stage_limit - bytes))
    return false;
  while (staged_bytes > stage_limit - bytes ||
         staged_index.size() >= max_staged) {
    if (retired && recycled.empty())
      return false;
    auto &queue = recycled.empty() ? staged : recycled;
    const auto &old = queue.front();
    staged_index.erase(old.path);
    staged_bytes -= old.bytes;
    if (old.retired)
      recycled_bytes -= old.bytes;
    queue.pop_front();
  }
  return true;
}

void Images::stage(const std::filesystem::path &path, Texture &&texture,
                   std::size_t bytes, bool linear, bool retired) {
  auto &queue = retired ? recycled : staged;
  queue.push_back({path, std::move(texture), bytes, linear, retired});
  try {
    staged_index.emplace(path, std::prev(queue.end()));
  } catch (...) {
    queue.pop_back();
    throw;
  }
  staged_bytes += bytes;
  if (retired)
    recycled_bytes += bytes;
}

namespace {
// Include every mip level, including long, one-pixel-wide textures.
std::size_t texture_bytes(unsigned width, unsigned height, bool mips) {
  auto bytes = std::size_t(width) * height * 4;
  if (mips)
    while (width > 1 || height > 1) {
      width = std::max(1u, width / 2);
      height = std::max(1u, height / 2);
      bytes += std::size_t(width) * height * 4;
    }
  return bytes;
}
} // namespace

void Images::stage_upcoming(const Frame &f) {
  if (!parallel_loading || !load || !stable_files(f) || f.upcoming.empty())
    return;
  for (const auto &[path, pixels, linear] :
       std::span(f.upcoming)
           .first(std::min<std::size_t>(2, f.upcoming.size()))) {
    if (!pixels || path.empty() || path.native().front() == ':' ||
        lookup_file(path, linear, false) || staged_index.contains(path))
      continue;
    try {
      validate(*pixels);
      const auto bytes =
          texture_bytes(static_cast<unsigned>(pixels->width),
                        static_cast<unsigned>(pixels->height), mipmaps);
      if (!make_room(bytes, false))
        continue;
      Texture texture;
      texture.upload(gpu, *pixels, linear, mipmaps);
      stage(path, std::move(texture), bytes, linear);
      static const bool report = SDL_getenv("OPENBUS_VULKAN_STATS") != nullptr;
      if (report)
        std::clog << "Vulkan upcoming frame=" << frame << " bytes=" << bytes
                  << " staged=" << staged_bytes << " limit=" << stage_limit
                  << " file=" << std::quoted(platform::utf8(path.filename()))
                  << '\n';
    } catch (const std::exception &) {
      // Ordinary demand loading owns all diagnostics and fallback behavior.
    }
  }
}

bool Images::adopt(const std::filesystem::path &path, bool linear) {
  if (staged_index.empty())
    return false;
  const auto found = staged_index.find(path);
  if (found == staged_index.end() || found->second->linear != linear)
    return false;
  auto staged_file = found->second;
  auto &texture = (linear ? linear_cache : cache)[path];
  texture = std::move(staged_file->texture);
  texture.file = true;
  texture.last = frame;
  staged_bytes -= staged_file->bytes;
  if (staged_file->retired)
    recycled_bytes -= staged_file->bytes;
  (staged_file->retired ? recycled : staged).erase(staged_file);
  staged_index.erase(found);
  if (!linear && residency)
    residency(path, true);
  return true;
}

bool Images::read_ahead(const Frame &f, const Planner &planner) {
  if (!reader)
    return false;
  auto &r = *reader;
  if (r.count) {
    if (!r.ready.try_acquire())
      return true;
    for (std::size_t i = 0; i < r.count; ++i) {
      const auto &request = r.batch[i];
      if (request.pixels) {
        const auto bytes = request.pixels->rgba.size();
        r.turn_budget -= std::min(r.turn_budget, bytes);
        remember_decode(request.path, request.pixels);
        static const bool report =
            SDL_getenv("OPENBUS_VULKAN_STATS") != nullptr;
        if (report)
          std::clog << "Vulkan ahead frame=" << frame
                    << " side=" << r.peripheral << " bytes=" << bytes
                    << " file="
                    << std::quoted(platform::utf8(request.path.filename()))
                    << '\n';
      }
      r.batch[i] = {};
    }
    r.count = 0;
  }
  const auto &prefix = f.static_prefix;
  if (!prefix || prefix->owner != &f || prefix->data != f.draws.data() ||
      prefix->count > f.draws.size())
    return false;

  // Finish the primary and mirror sweep before restarting on movement.
  // Peripheral work can always yield to a fresh view.
  const auto delta = f.camera.position - r.center;
  const auto turn = f.camera.forward - r.forward;
  if (r.prefix != prefix ||
      ((r.peripheral || r.draw == prefix->count) &&
       (dot(delta, delta) > 24 * 24 || dot(turn, turn) > .035f ||
        r.mirrors != f.mirrors.size()))) {
    // Charge all successful speculative reads against one allowance per
    // prefix. Repeated turns must not continually refill a busy cache.
    if (r.prefix != prefix)
      r.turn_budget = (decode_budget / 4) * 3;
    r.peripheral = false;
    r.prefix = prefix;
    r.center = f.camera.position;
    r.forward = f.camera.forward;
    r.mirrors = f.mirrors.size();
    r.draw = r.part = r.channel = 0;
    r.seen.clear();
  }
  if (r.draw == prefix->count && !r.peripheral && r.turn_budget) {
    r.peripheral = true;
    r.draw = 0;
  }
  if (r.peripheral && !r.turn_budget)
    r.draw = prefix->count;
  if (r.draw == prefix->count && f.upcoming.empty())
    return false;
  const bool reserved =
      stable_files(f) && std::ranges::all_of(f.mirrors, [](const auto &m) {
        return !m.texture.empty() && m.texture.native().front() == ':';
      });
  const auto request = [&](const std::filesystem::path &path, bool linear) {
    if (path.empty() || path.native().front() == ':' ||
        lookup_file(path, linear, false) || decoded_index.contains(path) ||
        staged_index.contains(path) ||
        (!reserved &&
         (f.images.contains(path) ||
          std::ranges::any_of(
              f.mirrors, [&](const auto &m) { return path == m.texture; }))) ||
        !r.seen.insert(path).second)
      return;
    r.batch[r.count++].path = path;
  };
  // Reserve half the batch for the static sweep so even many moving
  // vehicles cannot starve distant scenery. The loader only borrows paths
  // copied into its own batch and never publishes a failed read.
  const auto hints = r.peripheral || r.draw == prefix->count
                         ? r.batch.size()
                         : r.batch.size() / 2;
  for (const auto &hint : f.upcoming) {
    if (r.count == hints)
      break;
    if (!hint.pixels)
      request(hint.file, hint.linear);
  }
  if (r.draw < prefix->count && !r.peripheral) {
    r.views.clear();
    r.views.emplace_back(f.camera);
    for (const auto &mirror : f.mirrors)
      r.views.emplace_back(mirror.camera);
  }
  const auto in_range = [&](const Bounds &bound) {
    constexpr float margin = 180.f;
    if (r.peripheral) {
      // Anticipate either exit at a junction. Cap the forward hemisphere
      // independently of extended viewing distances on large maps.
      const auto offset = bound.center - f.camera.position;
      const float range =
          std::min(900.f, f.camera.far_plane + margin) + bound.radius;
      return dot(offset, offset) <= range * range &&
             dot(offset, f.camera.forward) >= -bound.radius;
    }
    return std::ranges::any_of(r.views, [&](const auto &view) {
      return view.visible(bound.center, bound.radius + margin);
    });
  };
  for (int budget = 256;
       budget > 0 && r.draw < prefix->count && r.count < r.batch.size();) {
    const auto &draw = f.draws[r.draw];
    --budget;
    if (in_range(planner.draw_bounds(r.draw))) {
      const auto &parts = draw.mesh->parts;
      while (r.part < parts.size() && budget > 0 && r.count < r.batch.size()) {
        --budget;
        const Packet packet{&draw, &parts[r.part], 0};
        if (r.channel == 0) {
          request(packet.material().texture, false);
          r.channel = 1;
          if (r.count == r.batch.size())
            break;
        }
        const auto &b = packet.layers();
        if (r.channel == 1) {
          request(b.coverage_mask, true);
          r.channel = 2;
          if (r.count == r.batch.size())
            break;
        }
        if (!b.night_map.empty() && packet.night_enabled(f.environment))
          request(b.night_map, false);
        r.channel = 0;
        ++r.part;
      }
      if (r.part < parts.size())
        break;
    }
    r.part = r.channel = 0;
    ++r.draw;
  }
  if (r.count)
    r.start.release();
  return r.count || r.draw < prefix->count ||
         (!r.peripheral && r.turn_budget && prefix->count);
}

Images::Images(const Context &context, ImageLoader loader)
    : Images(context, std::move(loader), image_budget(SDL_GetSystemRAM())) {}

Images::Images(const Context &context, ImageLoader loader, std::size_t budget,
               std::size_t staging_cap)
    : gpu(context), samplers(gpu), load(std::move(loader)),
      stage_limit(std::min(staging_cap, staging_budget(context))),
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

Texture *Images::lookup_file(const std::filesystem::path &path, bool linear,
                             bool create) {
  const auto &name = path.native();
  // Mix bytes just before the common extension. Collisions and alternate
  // separators always fall back to the authoritative filesystem path map.
  const auto bytes = name.size() * sizeof(std::filesystem::path::value_type);
  const auto end = bytes > 16
                       ? bytes - 4 * sizeof(std::filesystem::path::value_type)
                       : bytes;
  const auto count = std::min<std::size_t>(8, end);
  std::uint64_t bits{};
  std::memcpy(&bits, reinterpret_cast<const char *>(name.data()) + end - count,
              count);
  auto &index = (*files)[linear];
  const auto key = (bits ^ name.size()) * 0x9e3779b97f4a7c15ull;
  auto &entry = index[key >> (64 - std::countr_zero(index.size()))];
  if (!entry.path || entry.path->native() != name) {
    auto &textures = linear ? linear_cache : cache;
    auto it = create ? textures.try_emplace(path).first : textures.find(path);
    if (it == textures.end())
      return nullptr;
    entry = {&it->first, &it->second};
  }
  return entry.texture;
}

Texture &Images::installed(const std::filesystem::path &path, bool linear) {
  auto &texture = *lookup_file(path, linear, true);
  texture.last = frame;
  if (!texture.image && !texture.missing && !adopt(path, linear)) {
    ++cold_loads;
    load_file(texture, path, linear);
  }
  return texture.image && !texture.missing ? texture : white;
}

// Resolve generated images by owner identity and installed images by their
// path and color space. Missing files use the same white fallback per mode.
Texture &Images::get(const Frame &f, const std::filesystem::path &path,
                     bool linear) {
  if (path.empty())
    return white;
  if (reserved_names == &f && path.native().front() != ':')
    return installed(path, linear);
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
  using Clock = std::chrono::steady_clock;
  static const bool report = SDL_getenv("OPENBUS_VULKAN_STATS") != nullptr;
  const auto start = report ? Clock::now() : Clock::time_point{};
  try {
    auto img = cached_decode(path);
    const bool cached = bool(img);
    if (!img)
      img = decode_file(path);
    if (!img)
      throw std::runtime_error("image unavailable");
    const auto decoded = report ? Clock::now() : start;
    t.upload(gpu, *img, linear, mipmaps);
    t.file = true;
    if (!linear && residency && !path.empty() && path.native().front() != ':')
      residency(path, true);
    remember_decode(path, img);
    if (report) {
      const auto end = Clock::now();
      using Us = std::chrono::microseconds;
      std::clog << "Vulkan texture frame=" << frame << " cached=" << cached
                << " decode_us="
                << std::chrono::duration_cast<Us>(decoded - start).count()
                << " upload_us="
                << std::chrono::duration_cast<Us>(end - decoded).count()
                << " pixels=" << img->width << 'x' << img->height
                << " file=" << std::quoted(platform::utf8(path.filename()))
                << '\n';
    }
  } catch (const std::exception &ex) {
    if (++errors <= 12)
      log::write(log::Level::Warn, "graphics",
                 "Texture " + platform::utf8(path) + ": " + ex.what());
    t.missing = true;
  }
}
// Decide before submitting any pass. New misses count towards the next frame.
bool Images::skip_prefetch(const Frame &f) {
  if (f.draws.empty())
    return true;
  if (!parallel_loading || !load ||
      (!prefetch_frames && cold_loads < 4 &&
       scenery_revision == f.scenery_revision)) {
    cold_loads = 0;
    return true;
  }
  return false;
}

// Decode the cold textures needed by selected views in bounded batches.
// Only the context thread publishes and uploads textures, in stable order.
void Images::prefetch(const Frame &f, const Plan &plan) {
  if (skip_prefetch(f))
    return;
  // A cold batch can come from just one of two staggered mirrors. Keep
  // checking until that view is next due, even if the other one is warm.
  const int interval =
      f.mirrors.empty() ? 1 : std::clamp(f.mirror_settings.interval, 1, 4);
  if (cold_loads >= 4)
    prefetch_frames = interval;
  prefetch_frames = std::max(0, prefetch_frames - 1);
  scenery_revision = f.scenery_revision;
  cold_loads = 0;
  using Path = std::filesystem::path;
  struct Request {
    Path path;
    unsigned modes;
  };
  std::vector<Request> requests;
  std::unordered_map<Path, std::size_t> seen;
  const bool reserved =
      stable_files(f) && std::ranges::all_of(f.mirrors, [](const auto &m) {
        return !m.texture.empty() && m.texture.native().front() == ':';
      });
  const auto add = [&](const Path &path, bool linear = false) {
    if (path.empty())
      return;
    if ((!reserved || path.native().front() == ':') &&
        (f.images.contains(path) ||
         std::ranges::any_of(f.mirrors,
                             [&](const auto &m) { return m.texture == path; })))
      return;
    // A streamed tile usually adds a few files to thousands of resident
    // packets. Share the ordinary exact-spelling index without inserting
    // misses or extending the lifetime of an unsubmitted texture.
    if (const auto *t = lookup_file(path, linear, false);
        t && (t->image || t->missing))
      return;
    if (reserved && adopt(path, linear))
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
  prefetch_frames = interval;
  using Clock = std::chrono::steady_clock;
  using Us = std::chrono::microseconds;
  static const bool report = SDL_getenv("OPENBUS_VULKAN_STATS") != nullptr;
  // Pipeline four decodes with ordered publication. Recycling a slot as
  // soon as its pixels are uploaded keeps the other workers busy even when
  // one image is expensive. Only this thread touches either cache or the GPU.
  struct Slot {
    std::shared_ptr<const Image> image;
    std::exception_ptr failure;
    const Path *file{};
    Us decode_time{};
    std::counting_semaphore<2> start{0}; // one request and a possible shutdown
    std::binary_semaphore ready{0};
    std::jthread worker; // joins before its semaphores are destroyed
  };
  std::array<Slot, 4> slots;
  const auto decode = [this](Slot &slot) {
    const auto start = report ? Clock::now() : Clock::time_point{};
    try {
      slot.image = decode_file(*slot.file);
    } catch (...) {
      slot.failure = std::current_exception();
    }
    if (report)
      slot.decode_time = std::chrono::duration_cast<Us>(Clock::now() - start);
  };
  const auto all_cached =
      std::ranges::all_of(requests, [&](const auto &request) {
        return decoded_index.contains(request.path);
      });
  const auto width =
      all_cached ? 1u : std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
  if (width > 1) {
    for (unsigned i = 0; i < width; ++i) {
      try {
        slots[i].worker =
            std::jthread([&slot = slots[i], decode](std::stop_token stop) {
              std::stop_callback wake(stop, [&] { slot.start.release(); });
              for (;;) {
                slot.start.acquire();
                if (stop.stop_requested())
                  return;
                decode(slot);
                slot.ready.release();
              }
            });
      } catch (const std::system_error &) {
        break; // Remaining slots load on the device thread.
      }
    }
  }
  const auto issue = [&](std::size_t i) {
    auto &slot = slots[i % width];
    slot.file = &requests[i].path;
    slot.failure = {};
    slot.decode_time = {};
    slot.image = cached_decode(*slot.file);
    if (slot.image)
      slot.ready.release();
    else if (slot.worker.joinable())
      slot.start.release();
    else {
      decode(slot);
      slot.ready.release();
    }
  };
  for (unsigned i = 0; i < width; ++i)
    issue(i);
  for (std::size_t i = 0; i < requests.size(); ++i) {
    const auto &request = requests[i];
    auto &slot = slots[i % width];
    const auto start = report ? Clock::now() : Clock::time_point{};
    slot.ready.acquire();
    const auto decoded = report ? Clock::now() : start;
    // Both GPU color spaces can use the same decoded pixels.
    for (unsigned mode = 0; mode < 2; ++mode) {
      if (!(request.modes & (1u << mode)))
        continue;
      auto &texture = (mode ? linear_cache : cache)[request.path];
      texture.last = frame;
      try {
        if (slot.failure)
          std::rethrow_exception(slot.failure);
        if (!slot.image)
          throw std::runtime_error("image unavailable");
        texture.upload(gpu, *slot.image, mode != 0, mipmaps);
        texture.file = true;
        if (!mode && residency && request.path.native().front() != ':')
          residency(request.path, true);
        remember_decode(request.path, slot.image);
      } catch (const std::exception &ex) {
        if (++errors <= 12)
          log::write(log::Level::Warn, "graphics",
                     "Texture " + platform::utf8(request.path) + ": " +
                         ex.what());
        texture.missing = true;
      }
    }
    if (report && slot.image) {
      const auto end = Clock::now();
      std::clog << "Vulkan cold frame=" << frame << " wait_us="
                << std::chrono::duration_cast<Us>(decoded - start).count()
                << " decode_us=" << slot.decode_time.count() << " upload_us="
                << std::chrono::duration_cast<Us>(end - decoded).count()
                << " pixels=" << slot.image->width << 'x' << slot.image->height
                << " file="
                << std::quoted(platform::utf8(request.path.filename())) << '\n';
    }
    slot.image.reset();
    if (i + width < requests.size())
      issue(i + width);
    if ((i + 1) % width == 0 || i + 1 == requests.size())
      gpu.loading_heartbeat();
  }
}

void Images::set_mipmaps(bool enabled) {
  if (mipmaps == enabled)
    return;
  mipmaps = enabled;
  ++file_generation;
  clear_staged();
  for (auto *textures : {&cache, &linear_cache})
    for (auto &[path, texture] : *textures)
      texture.set_mipmaps(gpu, enabled);
}
void Images::set_anisotropy(int requested) {
  if (anisotropy == requested)
    return;
  anisotropy = requested;
  samplers = Samplers(gpu, requested);
  ++file_generation;
  clear_staged();
  white.reset_views();
  for (auto *textures : {&cache, &linear_cache})
    for (auto &[path, texture] : *textures)
      texture.reset_views();
}
void Images::clear() {
  reader.reset();
  residency = {};
  clear_staged();
  ++file_generation;
  reserved_names = nullptr;
  for (auto &index : *files)
    index.fill({});
  cache.clear();
  linear_cache.clear();
  errors = 0;
  cold_loads = 0;
  prefetch_frames = 1;
  decoded_index.clear();
  recent.clear();
  decoded_bytes = 0;
}
void Images::sweep(const Frame *f) {
  ++frame;
  // The desktop producer reserves ':' for generated images. Independent
  // frames may supply arbitrary names and always retain lookup precedence.
  reserved_names =
      f && std::ranges::all_of(f->images,
                               [](const auto &image) {
                                 return !image.first.empty() &&
                                        image.first.native().front() == ':';
                               })
          ? f
          : nullptr;
  if (frame % 60 == 0) {
    for (auto &index : *files)
      index.fill({});
    for (auto *textures : {&cache, &linear_cache}) {
      const auto initial = textures->size();
      for (auto it = textures->begin(); it != textures->end();) {
        auto &[path, texture] = *it;
        if (frame - texture.last <= 300) {
          ++it;
          continue;
        }
        const bool linear = textures == &linear_cache;
        if (texture.file && !path.empty() && path.native().front() != ':') {
          if (!linear && residency)
            residency(path, false);
          // A turn can bring a retired image back into view. Recycle it
          // only in spare staging space, never displacing an upcoming file.
          if (parallel_loading && residency && !staged_index.contains(path)) {
            const auto &desc = texture.image->GetDesc();
            const auto bytes =
                texture_bytes(desc.Width, desc.Height, desc.MipLevels > 1);
            if (make_room(bytes, true)) {
              try {
                stage(path, std::move(texture), bytes, linear, true);
              } catch (const std::bad_alloc &) {
                // Eviction can still proceed without a spare cache entry.
              }
            }
          }
        }
        it = textures->erase(it);
      }
      if (initial != textures->size())
        ++file_generation;
    }
  }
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
    // SDL_ttf's basic shaper shifts the second glyph of a kerned pair
    // without advancing the rest of the run. In "Top" this leaves a gap
    // before p. Keep full pair kerning when HarfBuzz shapes the run.
    int harfbuzz = 0;
    TTF_GetHarfBuzzVersion(&harfbuzz, nullptr, nullptr);
    if (!harfbuzz)
      TTF_SetFontKerning(font.get(), false);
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
