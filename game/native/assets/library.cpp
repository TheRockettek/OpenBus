#include "detail.hpp"
#include "log.hpp"
#include "masonry.hpp"
#include "platform/platform.hpp"

namespace openbus::assets::detail {

thread_local FileInput::Block FileInput::spare;

FileInput::FileInput(const fs::path &path) {
  std::ifstream stream(path, std::ios::binary | std::ios::ate);
  if (!stream)
    throw std::runtime_error("cannot open asset");
  const auto size = stream.tellg();
  if (size < 0 || size > 256 * 1024 * 1024)
    throw std::runtime_error("asset outside 256 MiB limit");
  length = static_cast<std::size_t>(size);
  if (spare.data && spare.capacity >= length)
    std::swap(block, spare);
  else {
    block.capacity = length <= (8u << 20) ? std::bit_ceil(length) : length;
    block.data = std::make_unique_for_overwrite<std::uint8_t[]>(block.capacity);
  }
  if (!stream.seekg(0).read(reinterpret_cast<char *>(block.data.get()), size))
    throw std::runtime_error("failed to read asset");
}

FileInput::~FileInput() {
  // Keep one modest scratch block per thread. A large import must not
  // leave its peak allocation resident for the remainder of the session.
  if (block.capacity <= (8u << 20) && block.capacity > spare.capacity)
    spare = std::move(block);
}

std::string trim(std::string_view s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos)
    return {};
  return std::string(
      s.substr(first, s.find_last_not_of(" \t\r\n") + 1 - first));
}

std::string decode_name(std::string_view name) {
  // Older exporters use a Pascal string in the Windows ANSI code page.
  while (!name.empty() && !name.back())
    name.remove_suffix(1);
  if (name.find('\0') != std::string_view::npos)
    throw std::runtime_error("NUL inside asset name");
  if (std::all_of(name.begin(), name.end(),
                  [](unsigned char c) { return c < 128; }))
    return trim(name);
  try {
    from_utf8(name);
    return trim(name);
  } catch (const std::invalid_argument &) {
    constexpr std::u16string_view cp1252 = u"€?‚ƒ„…†‡ˆ‰Š‹Œ?Ž??‘’“”•–—˜™š›œ?žŸ";
    static_assert(cp1252.size() == 32);
    Text converted;
    for (char raw : name) {
      const auto c = static_cast<unsigned char>(raw);
      converted +=
          c >= 128 && c < 160 ? cp1252[c - 128] : static_cast<char16_t>(c);
    }
    return trim(to_utf8(converted));
  }
}

namespace {
fs::path find_texture(const Content &content, fs::path directory,
                      const fs::path &name) {
  auto text = platform::utf8(name);
  std::replace(text.begin(), text.end(), '\\', '/');
  if (text.empty() || text.find('\0') != std::string::npos)
    return {};
  auto file = platform::path(text);
  // An exporter can retain the author's absolute project path. Search for
  // that basename inside this installation only.
  if (file.is_absolute() || text.find(':') != std::string::npos)
    file = file.filename();
  if (file.empty())
    return {};
  auto dds = file;
  dds.replace_extension(".dds");
  const auto search = [&](const fs::path &base,
                          std::initializer_list<fs::path> names) {
    for (const auto &pick : names) {
      std::error_code ec;
      const auto result = content.find(base, pick);
      if (!result.empty() && fs::is_regular_file(result, ec))
        return result;
    }
    return fs::path{};
  };

  auto owner = directory;
  for (auto p = directory;
       !p.empty() && p != content.root() && p != p.parent_path();
       p = p.parent_path()) {
    if (key(platform::utf8(p.filename())) == "model") {
      owner = p.parent_path();
      break;
    }
  }
  const auto find = [&](std::initializer_list<fs::path> names) {
    if (auto t = search(owner / "Texture", names); !t.empty())
      return t;
    if (auto t = search(directory, names); !t.empty())
      return t;
    if (owner != directory) {
      if (auto t = search(directory / "Texture", names); !t.empty())
        return t;
    }
    if (owner != content.root())
      return search(content.root() / "Texture", names);
    return fs::path{};
  };
  if (auto t = find({dds, file}); !t.empty())
    return t;
  // Try exporter aliases only after all ordinary locations miss.
  const auto ext = key(platform::utf8(file.extension()));
  if (ext == ".tga")
    return find({file.replace_extension(".bmp")});
  if (ext.size() == 4 && ext.front() == '.' &&
      ext.find_first_not_of("0123456789", 1) == std::string::npos &&
      key(platform::utf8(file.stem().extension())) == ".dds")
    return find({file.replace_extension()});
  return {};
}
} // namespace

static fs::path variant(const Content &content, const fs::path &base,
                        const fs::path &folder) {
  if (folder.empty())
    return {};
  // A DDS summer tree can have only a TGA counterpart in the winter folder.
  auto name = base.filename();
  const auto extension = key(name.extension().string());
  for (const auto &ext : {std::string(".dds"), extension, std::string(".tga"),
                          std::string(".bmp"), std::string(".png"),
                          std::string(".jpg"), std::string(".jpeg")}) {
    name.replace_extension(ext);
    const auto result = content.find(folder, name);
    std::error_code ec;
    if (!result.empty() && fs::is_regular_file(result, ec))
      return result;
  }
  return {};
}

fs::path Cache::texture(const fs::path &source, const fs::path &name) {
  if (name.empty())
    return {};
  const auto folder = source.parent_path();
  {
    std::lock_guard lock(mutex);
    const auto &table = textures[folder];
    if (const auto it = table.find(name); it != table.end())
      return it->second;
  }
  const auto result = find_texture(content, folder, name);
  std::lock_guard lock(mutex);
  return textures[folder].emplace(name, result).first->second;
}

// Seasonal and night variants depend only on installed asset paths.
fs::path Cache::texture_variant(const fs::path &base,
                                std::string_view directory) {
  const std::string name(directory);
  {
    std::lock_guard lock(mutex);
    if (const auto found = variants.find(base); found != variants.end())
      if (const auto value = found->second.find(name);
          value != found->second.end())
        return value->second;
  }
  const auto parent = base.parent_path();
  fs::path folder;
  bool known = false;
  {
    std::lock_guard lock(mutex);
    if (const auto found = variant_folders.find(parent);
        found != variant_folders.end())
      if (const auto value = found->second.find(name);
          value != found->second.end()) {
        folder = value->second;
        known = true;
      }
  }
  if (!known) {
    folder = content.find(parent, directory);
    std::lock_guard lock(mutex);
    folder =
        variant_folders[parent].emplace(name, std::move(folder)).first->second;
  }
  auto result = variant(content, base, folder);
  std::lock_guard lock(mutex);
  return variants[base].emplace(name, std::move(result)).first->second;
}

void Cache::warn(const std::string &message) {
  std::lock_guard lock(mutex);
  if (reported.insert(message).second)
    warnings.push_back(message);
}

Geometry Cache::mesh(const fs::path &path) {
  {
    std::lock_guard lock(mutex);
    if (const auto it = meshes.find(path); it != meshes.end())
      return it->second;
  }
  Imported imported;
  std::vector<std::size_t> missing;
  std::size_t original_vertices = 0;
  try {
    const auto ext = key(path.extension().string());
    if (ext == ".o3d")
      imported = read_o3d(path);
    else if (ext == ".x")
      imported = read_x(path);
    else
      throw std::runtime_error("unsupported mesh type");
    if (imported.fallback_faces)
      warn(platform::utf8(path) + ": used sole O3D material for " +
           std::to_string(imported.fallback_faces) +
           " faces referencing missing slot 1");
    if (imported.removed_faces)
      warn(platform::utf8(path) + ": omitted " +
           std::to_string(imported.removed_vertices) +
           " out-of-range O3D vertices and " +
           std::to_string(imported.removed_faces) + " faces");
    const bool farego =
        ext == ".o3d" &&
        key(platform::utf8(path.parent_path().filename())) == "farego";
    for (std::size_t i = 0; i < imported.mesh->materials.size(); ++i) {
      auto &material = imported.mesh->materials[i];
      if (material.texture.empty())
        continue;
      const auto authored = material.texture;
      material.texture = texture(path, authored);
      if (farego && !material.texture.empty()) {
        // These JPEGs contain the entire LCD page, including the button ink.
        // Match the text backlight without lighting the page a second time.
        const auto page = key(material.name);
        if (page == "rgb.jpg" ||
            (page.starts_with("ibis") && page.ends_with(".jpg"))) {
          material.diffuse = {0, 0, 0, material.diffuse[3]};
          material.specular = {};
          material.emissive = {.59f, .59f, .59f};
        }
      }
      if (!material.texture.empty() && material.diffuse[3] != 0)
        continue;
      const auto name = platform::utf8(authored);
      const auto slash = name.find_last_of("/\\");
      const auto control =
          key(slash == std::string::npos ? name : name.substr(slash + 1)) ==
          "null.bmp";
      if (material.texture.empty()) {
        if (control) {
          // Invisible mouse target planes are picked through their
          // geometry and should not obscure the panel beneath.
          material.diffuse[3] = 0;
          material.blend = true;
          material.alpha_test = true;
        } else
          missing.push_back(i);
      } else if (!control) {
        // O3D and X exporters can leave diffuse A at zero for a
        // fully visible textured surface. The material manager takes
        // alpha from the texture stage. Explicit model colour, mode
        // and opacity rules are applied afterwards in ModelData.
        material.diffuse[3] = 1;
        material.blend = false;
      }
    }
    if (optimization != MeshOptimization::Vanilla && !imported.skin &&
        imported.mesh->vertices.size() >= 64 &&
        imported.mesh->indices.size() >= 96) {
      original_vertices = imported.mesh->vertices.size();
      optimize_vertex_locality(*imported.mesh);
    }
  } catch (const std::exception &error) {
    throw std::runtime_error(platform::utf8(path) + ": " + error.what());
  }
  const bool rigid = !imported.skin;
  Geometry geometry{std::move(imported.mesh), imported.origin,
                    std::move(imported.skin), std::move(missing), rigid};
  std::lock_guard lock(mutex);
  const auto [entry, inserted] = meshes.emplace(path, geometry);
  if (inserted && original_vertices) {
    ++mesh_stats.meshes;
    mesh_stats.source_vertices += original_vertices;
    mesh_stats.vertices += geometry.mesh->vertices.size();
  }
  return entry->second;
}

std::shared_ptr<const Mesh>
Cache::opaque_mesh(const std::shared_ptr<const Mesh> &source) {
  {
    std::lock_guard lock(mutex);
    if (const auto it = opaque_meshes.find(source.get());
        it != opaque_meshes.end())
      return it->second;
  }
  auto candidate = std::make_shared<Mesh>(*source);
  const bool changed = optimize_opaque_cache(*candidate);
  const std::shared_ptr<const Mesh> result = changed ? candidate : source;
  std::lock_guard lock(mutex);
  const auto [entry, inserted] = opaque_meshes.emplace(source.get(), result);
  if (inserted && changed) {
    ++mesh_stats.cache_meshes;
    mesh_stats.cache_triangles += source->indices.size() / 3;
    mesh_stats.cache_vertices += source->vertices.size();
  }
  return entry->second;
}

std::shared_ptr<const MeshLods>
Cache::mesh_lods(const std::shared_ptr<const Mesh> &source) {
  if (!meshoptimizer_available() || source->indices.size() < 384)
    return {};
  std::shared_ptr<const MeshLods> result;
  {
    std::lock_guard lock(mutex);
    auto &entry = generated_lods[source.get()];
    if (!entry)
      entry = std::make_shared<MeshLods>([source] {
        try {
          return simplify_mesh_lods(*source);
        } catch (const std::exception &error) {
          log::write(log::Level::Warn, "assets",
                     std::string("generated scenery LOD failed: ") +
                         error.what());
          return MeshLods::Levels{};
        }
      });
    result = entry;
  }
  // Eager preparation knows which meshes actually simplify. Keep the cached
  // empty result, but avoid visiting those placements in every colour view.
  if (prepare_lods &&
      std::ranges::none_of(result->levels(),
                           [](const auto &level) { return bool(level.mesh); }))
    return {};
  return result;
}

} // namespace openbus::assets::detail

namespace openbus::assets {

namespace {
MeshOptimization configured_mesh_optimization() {
  const auto mode =
      platform::utf8(platform::environment_path("OPENBUS_MESHOPT"));
  if (mode.empty() || mode == "0" || mode == "vanilla")
    return MeshOptimization::Vanilla;
  if (mode == "1" || mode == "vertex")
    return MeshOptimization::VertexLocality;
  if (mode == "cache")
    return MeshOptimization::OpaqueCache;
  throw std::invalid_argument(
      "OPENBUS_MESHOPT must be vanilla, vertex or cache");
}
} // namespace

Library::Library(const Content &content)
    : Library(content, configured_mesh_optimization()) {}

Library::Library(const Content &content, bool prepare_lods) : Library(content) {
  data_->cache->prepare_lods = prepare_lods;
  if (prepare_lods && !meshoptimizer_available())
    log::write(log::Level::Warn, "assets",
               "meshoptimizer unavailable; using authored scenery LODs");
}

Library::Library(const Content &content, MeshOptimization optimization) {
  if (optimization != MeshOptimization::Vanilla && !meshoptimizer_available()) {
    log::write(log::Level::Warn, "assets",
               "meshoptimizer unavailable; using Vanilla meshes");
    optimization = MeshOptimization::Vanilla;
  }
  data_ = std::make_shared<detail::LibraryData>(content, optimization);
}

MeshOptimizationStats Library::mesh_optimization_stats() const {
  std::lock_guard lock(data_->cache->mutex);
  return data_->cache->mesh_stats;
}

std::shared_ptr<const Mesh> Library::mesh(const Path &file) {
  const auto path = data_->cache->content.require(file);
  const auto result = data_->cache->mesh(path);
  for (const auto index : result.unresolved)
    data_->cache->warn(platform::utf8(path.parent_path()) +
                       ": missing texture " +
                       result.mesh->materials[index].name);
  return result.mesh;
}

std::shared_ptr<const Model> Library::model(const Path &file) {
  auto &cache = *data_->cache;
  const auto path = cache.content.require(file);
  {
    std::lock_guard lock(cache.mutex);
    const auto it = data_->models.find(path);
    if (it != data_->models.end())
      return it->second;
  }
  auto result = std::shared_ptr<const Model>(
      new Model(detail::read_model(data_->cache, path)));
  std::lock_guard lock(cache.mutex);
  return data_->models.emplace(path, std::move(result)).first->second;
}

std::shared_ptr<const Image> Library::image(const Path &file) {
  if (file == detail::parking_texture)
    return detail::parking_image();
  if (platform::utf8(file).starts_with(":standin/"))
    if (auto image = detail::surface_image(file))
      return image;
  auto &cache = *data_->cache;
  const auto path = cache.content.require(file);
  {
    std::lock_guard lock(cache.mutex);
    const auto it = cache.images.find(path);
    if (it != cache.images.end())
      if (auto existing = it->second.lock())
        return existing;
  }
  // Decode outside the lock so other asset requests can proceed. Recheck
  // on publication because another caller may have decoded the same file.
  std::shared_ptr<const Image> image;
  try {
    image = std::make_shared<Image>(detail::read_image(path));
  } catch (const std::exception &error) {
    throw std::runtime_error(platform::utf8(path) + ": " + error.what());
  }
  std::lock_guard lock(cache.mutex);
  auto &slot = cache.images[path];
  if (auto existing = slot.lock())
    return existing;
  slot = image;
  return image;
}

Library::Path Library::texture(const Path &source, const Path &name) const {
  return data_->cache->texture(data_->cache->content.require(source), name);
}

std::optional<Glyph> Library::glyph(std::string_view font, char16_t character) {
  return detail::find_glyph(*data_->cache, *this, font, character);
}

void Library::override_mesh(const Path &file, std::shared_ptr<const Mesh> mesh,
                            Mat4 origin) {
  if (!mesh)
    throw std::invalid_argument("null mesh replacement");
  for (const auto index : mesh->indices)
    if (index >= mesh->vertices.size())
      throw std::invalid_argument("replacement vertex index out of range");
  for (const auto &part : mesh->parts) {
    if (part.first_index > mesh->indices.size() ||
        part.index_count > mesh->indices.size() - part.first_index ||
        part.index_count % 3 || part.material >= mesh->materials.size())
      throw std::invalid_argument("invalid replacement draw range");
  }
  auto &cache = *data_->cache;
  const auto path = cache.content.require(file);
  std::lock_guard lock(cache.mutex);
  if (!cache.meshes.emplace(path, detail::Geometry{std::move(mesh), origin})
           .second)
    throw std::logic_error("mesh already cached or replaced");
}

std::vector<std::string> Library::warnings() const {
  std::lock_guard lock(data_->cache->mutex);
  return data_->cache->warnings;
}

} // namespace openbus::assets
