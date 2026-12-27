#include "gl_resources.hpp"

#include "platform/platform.hpp"
#include <fontconfig/fontconfig.h>

#include <atomic>
#include <barrier>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
#include <thread>

namespace openbus::render {
namespace {
std::runtime_error sdl_error(std::string_view operation) {
  return std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}
} // namespace

void setup_gl() {
  const auto attr = [](SDL_GLAttr name, int value) {
    if (!SDL_GL_SetAttribute(name, value))
      throw sdl_error("SDL_GL_SetAttribute");
  };
  attr(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  attr(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  attr(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  attr(SDL_GL_DOUBLEBUFFER, 1);
  attr(SDL_GL_DEPTH_SIZE, 24);
  attr(SDL_GL_RED_SIZE, 8);
  attr(SDL_GL_GREEN_SIZE, 8);
  attr(SDL_GL_BLUE_SIZE, 8);
}
namespace gl {
Context::Context(SDL_Window *w, bool vsync)
    : window(w), context(SDL_GL_CreateContext(w)) {
  if (!context)
    throw sdl_error("SDL_GL_CreateContext");
  if (!epoxy_is_desktop_gl() || epoxy_gl_version() < 33) {
    SDL_GL_DestroyContext(context);
    throw std::runtime_error("OMSI native requires OpenGL 3.3 core or higher");
  }
  SDL_GL_SetSwapInterval(vsync ? 1 : 0);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
}
Context::~Context() { SDL_GL_DestroyContext(context); }

namespace {
struct Shader {
  GLuint id;
  Shader(GLenum type, const char *src) : id(glCreateShader(type)) {
    glShaderSource(id, 1, &src, nullptr);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char log[4096]{};
      glGetShaderInfoLog(id, sizeof log, nullptr, log);
      glDeleteShader(id);
      throw std::runtime_error(std::string("GL shader compile failed: ") + log);
    }
  }
  ~Shader() { glDeleteShader(id); }
};
} // namespace
Program::Program(const char *vertex, const char *pixel) {
  Shader v(GL_VERTEX_SHADER, vertex), f(GL_FRAGMENT_SHADER, pixel);
  id = glCreateProgram();
  glAttachShader(id, v.id);
  glAttachShader(id, f.id);
  glLinkProgram(id);
  GLint ok = 0;
  glGetProgramiv(id, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[4096]{};
    glGetProgramInfoLog(id, sizeof log, nullptr, log);
    glDeleteProgram(id);
    throw std::runtime_error(std::string("GL shader link failed: ") + log);
  }
}

Geometry::Geometry(const std::shared_ptr<const Mesh> &mesh) : owner(mesh) {
  glGenVertexArrays(1, &vao);
  glGenBuffers(2, buffers);
  glBindVertexArray(vao);
  glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(mesh->vertices.size() * sizeof(Vertex)),
               mesh->vertices.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers[1]);
  glBufferData(
      GL_ELEMENT_ARRAY_BUFFER,
      static_cast<GLsizeiptr>(mesh->indices.size() * sizeof(std::uint32_t)),
      mesh->indices.data(), GL_STATIC_DRAW);
  const auto attribute = [](GLuint index, int n, std::size_t offset) {
    glVertexAttribPointer(index, n, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void *>(offset));
    glEnableVertexAttribArray(index);
  };
  attribute(0, 3, offsetof(Vertex, position));
  attribute(1, 3, offsetof(Vertex, normal));
  attribute(2, 2, offsetof(Vertex, u));
  glBindVertexArray(0);
}
Geometry::~Geometry() {
  glDeleteBuffers(2, buffers);
  glDeleteVertexArrays(1, &vao);
}

void Texture::upload(const Image &pixels, bool text, bool linear,
                     bool mipmaps) {
  validate(pixels);
  GLint max_dimension = 0;
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_dimension);
  if (pixels.width > max_dimension || pixels.height > max_dimension)
    throw std::runtime_error("texture exceeds device limit");
  if (!id)
    glGenTextures(1, &id);
  glBindTexture(GL_TEXTURE_2D, id);
  width = pixels.width;
  height = pixels.height;
  glTexImage2D(GL_TEXTURE_2D, 0, text || linear ? GL_RGBA8 : GL_SRGB8_ALPHA8,
               width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.rgba.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                  text ? GL_CLAMP_TO_EDGE : GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                  text ? GL_CLAMP_TO_EDGE : GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  has_mipmaps = false;
  set_mipmaps(!text && mipmaps);
  missing = false;
}
void Texture::set_mipmaps(bool enabled) {
  if (!id || render_target)
    return;
  glBindTexture(GL_TEXTURE_2D, id);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                  enabled ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, enabled ? 1000 : 0);
  if (enabled && !has_mipmaps) {
    glGenerateMipmap(GL_TEXTURE_2D);
    has_mipmaps = true;
  }
  if (epoxy_has_gl_extension("GL_EXT_texture_filter_anisotropic")) {
    float maximum = 1;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maximum);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
                    enabled ? std::min(8.f, maximum) : 1.f);
  }
}
Images::Images(ImageLoader loader) : load(std::move(loader)) {
  white.upload({1, 1, {255, 255, 255, 255}});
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
      t.upload(*local->second, false, linear, mipmaps);
      t.owner = local->second;
    }
  } else if (!t.id && !t.missing) {
    ++cold_loads;
    load_file(t, path, linear);
  }
  return t.id && !t.missing ? t : white;
}
void Images::load_file(Texture &t, const std::filesystem::path &path,
                       bool linear) {
  try {
    const auto img = load ? load(path) : nullptr;
    if (!img)
      throw std::runtime_error("image unavailable");
    t.upload(*img, false, linear, mipmaps);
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
        it != textures.end() && (it->second.id || it->second.missing))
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
      try {
        decoded[i].image = load(requests[first + i].path);
      } catch (...) {
        decoded[i].failure = std::current_exception();
      }
    }
  };
  // Keep the same workers through all batches and hold no more than four
  // decoded images at once. The two barriers publish the next batch and
  // its finished images without polling or concurrent OpenGL operations.
  const auto workers = std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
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
            texture.upload(*decoded[i].image, false, mode != 0, mipmaps);
          } catch (const std::exception &ex) {
            if (++errors <= 12)
              std::cerr << "Texture " << request.path << ": " << ex.what()
                        << '\n';
            texture.missing = true;
          }
        }
        decoded[i] = {};
      }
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
  white.set_mipmaps(enabled);
  for (auto *textures : {&cache, &linear_cache})
    for (auto &[path, texture] : *textures)
      texture.set_mipmaps(enabled);
}
void Images::clear() {
  cache.clear();
  linear_cache.clear();
  errors = 0;
  cold_loads = 0;
  prefetch_next = true;
}
void Images::sweep() {
  ++frame;
  if (frame % 60 == 0)
    for (auto *textures : {&cache, &linear_cache})
      std::erase_if(*textures, [this](const auto &it) {
        return frame - it.second.last > 300;
      });
}

namespace {
std::string font_file() {
  if (auto file = platform::environment_path("OMSI_UI_FONT"); !file.empty())
    return platform::utf8(file);
#ifdef _WIN32
  const auto windows = platform::environment_path("WINDIR");
  for (const auto *name : {"arial.ttf", "segoeui.ttf", "tahoma.ttf"}) {
    const auto file = windows / "Fonts" / name;
    if (std::filesystem::is_regular_file(file))
      return platform::utf8(file);
  }
#endif
  using FcHandle = std::unique_ptr<FcConfig, decltype(&FcConfigDestroy)>;
  using Pattern = std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)>;
  FcHandle config(FcInitLoadConfigAndFonts(), FcConfigDestroy);
  if (!config)
    throw std::runtime_error("cannot load Fontconfig");
  Pattern pattern(
      FcNameParse(reinterpret_cast<const FcChar8 *>(
          "Arial,Liberation Sans,sans-serif:weight=regular:charset=2190 2191 "
          "2192 2193 00df 00e4 2039 203a")),
      FcPatternDestroy);
  if (!pattern ||
      !FcConfigSubstitute(config.get(), pattern.get(), FcMatchPattern))
    throw std::runtime_error("cannot select UI font");
  FcDefaultSubstitute(pattern.get());
  FcResult result;
  Pattern match(FcFontMatch(config.get(), pattern.get(), &result),
                FcPatternDestroy);
  FcChar8 *file = nullptr;
  if (!match ||
      FcPatternGetString(match.get(), FC_FILE, 0, &file) != FcResultMatch)
    throw std::runtime_error(
        "install a sans-serif font or set OMSI_UI_FONT to a TTF file");
  return reinterpret_cast<const char *>(file);
}
} // namespace
Fonts::Fonts() : file(font_file()) {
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
  if (glyph.id)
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
  glyph.upload(img, true);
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

ViewBuffer::ViewBuffer() { glGenFramebuffers(1, &fbo); }
ViewBuffer::~ViewBuffer() {
  glDeleteFramebuffers(1, &fbo);
  for (auto &[size, depth] : depths)
    glDeleteRenderbuffers(1, &depth);
}
void ViewBuffer::attach(Images &images, const Mirror &target) {
  if (target.texture.empty() || target.width <= 0 || target.height <= 0 ||
      target.width > 4096 || target.height > 4096)
    throw std::invalid_argument("invalid mirror target");
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  if (width != target.width || height != target.height) {
    width = target.width;
    height = target.height;
    // Reuse a single framebuffer and a depth buffer per attachment size.
    // Alternating mirror resolutions must not allocate depth storage each pass.
    auto [it, fresh] = depths.try_emplace({width, height}, 0);
    if (fresh) {
      glGenRenderbuffers(1, &it->second);
      glBindRenderbuffer(GL_RENDERBUFFER, it->second);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width,
                            height);
      if (depths.size() > 8) {
        auto old = depths.begin();
        if (old == it)
          ++old;
        glDeleteRenderbuffers(1, &old->second);
        depths.erase(old);
      }
    }
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, it->second);
  }
  auto &color = images.cache[target.texture];
  color.render_target = true;
  if (!color.id || color.width != width || color.height != height) {
    if (!color.id)
      glGenTextures(1, &color.id);
    color.width = width;
    color.height = height;
    color.missing = false;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, color.id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, width, height, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    // A mirror is complete at its only level even when the material
    // selects an edge or border sampler with mipmap filtering.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  }
  color.last = images.frame;
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         color.id, 0);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    throw std::runtime_error("mirror buffer unavailable");
}

DepthBuffer::DepthBuffer() {
  glGenTextures(1, &depth);
  glBindTexture(GL_TEXTURE_2D, depth);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
               GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE,
                  GL_COMPARE_REF_TO_TEXTURE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
                         depth, 0);
  glDrawBuffer(GL_NONE);
  glReadBuffer(GL_NONE);
  const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (status != GL_FRAMEBUFFER_COMPLETE) {
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &depth);
    throw std::runtime_error("shadow buffer unavailable");
  }
}
DepthBuffer::~DepthBuffer() {
  glDeleteFramebuffers(1, &fbo);
  glDeleteTextures(1, &depth);
}
} // namespace gl
} // namespace openbus::render
