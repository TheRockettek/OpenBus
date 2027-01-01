#pragma once

#include "context.hpp"
#include "render/plan.hpp"

#include <SDL3_ttf/SDL_ttf.h>
#include <limits>
#include <list>

namespace openbus::render::diligent {
// Immutable geometry and dynamic per-draw/instance streams use the same
// allocation checks, with different upload and lifetime rules.
BufferHandle buffer(const Context &, const char *name, dg::BIND_FLAGS,
                    std::size_t bytes, const void *immutable = nullptr);
OPENBUS_TRACE_LEAF void write_buffer(const Context &, dg::IBuffer *,
                                     const void *, std::size_t);

struct Geometry {
  std::weak_ptr<const Mesh> owner;
  BufferHandle vertices, indices;
  Geometry(const Context &, const std::shared_ptr<const Mesh> &);
};

enum class Sampling : unsigned { Repeat, Edge, Mask, Count };

class Samplers {
  static constexpr auto count = static_cast<unsigned>(Sampling::Count);
  std::array<Handle<dg::ISampler>, count> base, filtered;

public:
  Handle<dg::ISampler> comparison;
  explicit Samplers(const Context &, int anisotropy = 8);
  dg::ISampler *get(Sampling mode, bool mipmaps) const {
    return (mipmaps ? filtered : base)[static_cast<unsigned>(mode)];
  }
};

struct Texture {
  TextureHandle image;
  Handle<dg::ITextureView> target;
  std::weak_ptr<const Image> owner;
  std::uint64_t last{};
  bool missing = false, file = false;
  void upload(const Context &, const Image &pixels, bool linear, bool mipmaps);
  void mirror(const Context &, int width, int height);
  void set_mipmaps(const Context &, bool enabled);
  void reset_views() { views = {}; }
  OPENBUS_TRACE_LEAF dg::ITextureView *view(const Samplers &,
                                            Sampling = Sampling::Repeat);

private:
  std::array<Handle<dg::ITextureView>, static_cast<unsigned>(Sampling::Count)>
      views;
  bool filtered = false;
};

struct Images {
  const Context &gpu;
  Samplers samplers;
  // One path can be used simultaneously for sRGB color and linear data.
  std::unordered_map<std::filesystem::path, Texture> cache, linear_cache;
  Texture white;
  ImageLoader load;
  ImageResidency residency;
  std::uint64_t frame = 0;
  std::uint64_t file_generation = 0;
  std::size_t errors = 0;
  bool mipmaps = true;
  bool parallel_loading = false;
  int prefetch_frames = 1;
  std::size_t cold_loads = 0;
  std::uint64_t scenery_revision = 0;
  Images(const Context &, ImageLoader);
  Images(const Context &, ImageLoader, std::size_t decode_budget,
         std::size_t staging_cap = std::numeric_limits<std::size_t>::max());
  ~Images();
  void set_read_ahead(ImageLoader);
  void stage_upcoming(const Frame &);
  // Reports pending speculative reads. Rendering never waits for them.
  OPENBUS_TRACE_BOUNDARY bool read_ahead(const Frame &, const Planner &);
  OPENBUS_TRACE_LEAF Texture &get(const Frame &, const std::filesystem::path &,
                                  bool linear = false);
  OPENBUS_TRACE_LEAF dg::ITextureView *view(const Frame &f,
                                            const std::filesystem::path &path,
                                            Sampling mode = Sampling::Repeat,
                                            bool linear = false) {
    return get(f, path, linear).view(samplers, mode);
  }
  void load_file(Texture &, const std::filesystem::path &, bool linear);
  bool skip_prefetch(const Frame &);
  void prefetch(const Frame &, const Plan &);
  void clear();
  void sweep(const Frame * = nullptr);
  void finish_world() { reserved_names = nullptr; }
  bool stable_files(const Frame &f) const { return reserved_names == &f; }
  void set_mipmaps(bool enabled);
  void set_anisotropy(int requested);
  int anisotropy = 8;
  std::size_t size() const { return cache.size() + linear_cache.size(); }

private:
  // Borrow stable nodes from the device-owned path maps. An exact native
  // spelling hit avoids normalizing a full installation path on every view.
  struct File {
    const std::filesystem::path *path{};
    Texture *texture{};
  };
  using Index = std::array<File, 4096>;
  std::unique_ptr<std::array<Index, 2>> files =
      std::make_unique<std::array<Index, 2>>();
  const Frame *reserved_names{};
  OPENBUS_TRACE_LEAF Texture *lookup_file(const std::filesystem::path &, bool linear,
                                          bool create);
  OPENBUS_TRACE_LEAF Texture &installed(const std::filesystem::path &, bool);
  struct Reader;
  std::unique_ptr<Reader> reader;
  // Keep speculative uploads separate from both demanded texture maps.
  // The device thread owns both FIFOs and promotes files on demand.
  struct Staged {
    std::filesystem::path path;
    Texture texture;
    std::size_t bytes;
    bool linear, retired;
  };
  std::list<Staged> staged, recycled;
  std::unordered_map<std::filesystem::path, std::list<Staged>::iterator> staged_index;
  std::size_t staged_bytes = 0, recycled_bytes = 0;
  const std::size_t stage_limit;
  static constexpr std::size_t max_staged = 768;
  void clear_staged();
  bool make_room(std::size_t bytes, bool retired);
  void stage(const std::filesystem::path &, Texture &&, std::size_t,
             bool linear, bool retired = false);
  bool adopt(const std::filesystem::path &, bool linear);
  // File pixels can outlive a GPU upload, independently of either color space.
  // Only the device thread accesses this bounded least-recently-used cache.
  struct DecodedFile {
    std::filesystem::path path;
    std::shared_ptr<const Image> pixels;
  };
  std::list<DecodedFile> recent;
  std::unordered_map<std::filesystem::path, std::list<DecodedFile>::iterator> decoded_index;
  std::size_t decoded_bytes = 0;
  const std::size_t decode_budget;
  std::shared_ptr<const Image> cached_decode(const std::filesystem::path &);
  void remember_decode(const std::filesystem::path &, const std::shared_ptr<const Image> &);
  OPENBUS_TRACE_BOUNDARY std::shared_ptr<const Image> decode_file(const std::filesystem::path &) const;
};

struct Fonts {
  const Context &gpu;
  std::string file;
  using Font = std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)>;
  std::map<int, Font> faces;
  std::map<std::pair<int, std::string>, Texture> glyphs;
  std::uint64_t frame = 0;
  explicit Fonts(const Context &);
  Fonts(const Fonts &) = delete;
  ~Fonts();
  Texture &get(std::string_view text, float size);
  void sweep();
};

struct MirrorTargets {
  std::map<std::pair<int, int>, TextureHandle> depths;
  void attach(Images &, const Mirror &);
};
} // namespace openbus::render::diligent
