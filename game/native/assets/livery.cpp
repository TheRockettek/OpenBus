#include "livery.hpp"
#include "model.hpp"

#include <algorithm>
#include <sstream>

namespace openbus::assets {
namespace {
namespace fs = std::filesystem;

void catalogue(detail::ModelData &data, const detail::ChangeGroup &group,
               const fs::path &file,
               std::unordered_map<std::string, std::size_t> &names) {
  std::istringstream input(read_text(file));
  std::string line;
  std::size_t number = 0;
  const auto next = [&]() {
    if (!std::getline(input, line))
      throw std::runtime_error("truncated CTI record at " +
                               std::to_string(number));
    ++number;
    return detail::trim(line);
  };
  Livery *current = nullptr;
  while (std::getline(input, line)) {
    ++number;
    if (!line.starts_with('['))
      continue;
    const auto tag = key(detail::trim(line));
    if (tag == "[item]") {
      const auto name = next(), slot = key(next()), source = next();
      current = nullptr;
      const auto targets = group.slots.find(slot);
      if (name.empty() || targets == group.slots.end())
        continue;
      const auto [where, fresh] =
          names.emplace(key(name), data.liveries.size());
      if (fresh) {
        auto &entry = data.liveries.emplace_back();
        entry.name = name;
        entry.group = group.name;
      }
      current = &data.liveries[where->second];
      // Resolve relative to the declaring .cti. Many repaint packages
      // put one skin inside a subdirectory of the catalogue directory.
      const auto image =
          data.cache->content.find(file.parent_path(), platform::path(source));
      std::error_code ec;
      if (image.empty() || !fs::is_regular_file(image, ec)) {
        data.cache->warn(file.string() + ": missing livery texture " + source);
        continue;
      }
      for (const auto &material : targets->second)
        current->textures[material] = image;
    } else if (tag == "[setvar]") {
      const auto variable = key(next()), token = next();
      if (!current || variable.empty())
        continue;
      try {
        current->variables[variable] =
            numeric(token.substr(0, token.find_first_of(" \t")));
      } catch (const std::invalid_argument &) {
        data.cache->warn(file.string() + ":" + std::to_string(number) +
                         ": invalid livery value");
      }
    }
  }
}

void collect(detail::ModelData &data) {
  for (const auto &group : data.changes) {
    const auto directory = data.cache->content.find(group.owner, group.folder);
    if (directory.empty())
      continue;
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(directory, ec);
         !ec && it != fs::directory_iterator{}; it.increment(ec)) {
      if (key(it->path().extension().string()) != ".cti")
        continue;
      const auto path = data.cache->content.find(it->path());
      if (!path.empty() && fs::is_regular_file(path, ec))
        files.push_back(path);
    }
    std::sort(files.begin(), files.end());
    std::unordered_map<std::string, std::size_t> names;
    for (const auto &file : files) {
      try {
        catalogue(data, group, file, names);
      } catch (const std::exception &e) {
        data.cache->warn(file.string() + ": " + e.what());
      }
    }
  }
  std::erase_if(data.liveries, [](const Livery &item) {
    return item.textures.empty() && item.variables.empty();
  });
}

const fs::path *matching(const Livery &livery, const fs::path &source) {
  if (source.empty())
    return nullptr;
  const auto name = key(platform::utf8(source.filename()));
  if (const auto it = livery.textures.find(name); it != livery.textures.end())
    return &it->second;
  if (key(source.extension().string()) != ".dds")
    return nullptr;
  // A secondary channel may have resolved from a .bmp or .tga to a DDS
  // during model loading. Accept only an unambiguous stem match.
  const auto stem = key(platform::utf8(source.stem()));
  const fs::path *found = nullptr;
  for (const auto &[candidate, file] : livery.textures) {
    if (platform::utf8(platform::path(candidate).stem()) != stem)
      continue;
    if (found && *found != file)
      return nullptr;
    found = &file;
  }
  return found;
}
} // namespace

const std::vector<Livery> &Model::liveries() const {
  std::call_once(data_->catalogued, [&] { collect(*data_); });
  return data_->liveries;
}

bool Model::has_scenery_textures() const {
  return std::any_of(data_->changes.begin(), data_->changes.end(),
                     [](const auto &group) {
                       return group.mode == 0 && key(group.name) == "werbung";
                     });
}

void Model::apply_scenery_textures(std::span<Instance> parts,
                                   std::uint32_t placement,
                                   std::uint32_t seed) const {
  if (parts.empty() || data_->changes.empty())
    return;
  // The shelter controller chooses one Werbung item on initialization.
  // Select from the installed catalogue and keep it stable across views,
  // material-state changes and tile reloads. Other controllers may use
  // explicit variables or a timed selection and retain their base images.
  for (const auto &group : data_->changes) {
    if (group.mode != 0 || key(group.name) != "werbung")
      continue;
    const auto &choices = liveries();
    const auto eligible = [&](const Livery &item) {
      return item.group == group.name && !item.textures.empty();
    };
    const auto count = static_cast<std::size_t>(
        std::count_if(choices.begin(), choices.end(), eligible));
    if (!count)
      continue;
    const auto value = placement * 0x9e3779b9u + seed;
    auto choice = (value ^ (value >> 16)) % count;
    for (const auto &item : choices) {
      if (!eligible(item))
        continue;
      if (!choice) {
        for (auto &part : parts)
          apply_livery(part, item);
        break;
      }
      --choice;
    }
  }
}

namespace {
void replacements(const Mesh &mesh, const Livery &livery, auto replace) {
  const auto &originals = mesh.materials;
  for (std::size_t i = 0; i < originals.size(); ++i) {
    const auto &m = originals[i];
    const auto it = livery.textures.find(key(m.name));
    const auto *texture =
        it != livery.textures.end() ? &it->second : matching(livery, m.texture);
    if (texture)
      replace(i, texture);
  }
}

void replace_channels(Instance &instance, auto match) {
  for (auto &b : instance.bindings) {
    for (auto *path : {&b.light_map, &b.night_map, &b.environment,
                       &b.environment_mask, &b.bump_map, &b.transparency})
      if (const auto *texture = match(*path))
        *path = *texture;
    for (auto &path : b.extra_light_maps)
      if (const auto *texture = match(path))
        path = *texture;
  }
}
} // namespace

void apply_livery(Instance &instance, const Livery &livery) {
  if (!instance.mesh || livery.textures.empty())
    return;
  replacements(*instance.mesh, livery,
               [&](std::size_t i, const fs::path *texture) {
                 if (instance.materials.empty())
                   instance.materials = instance.mesh->materials;
                 instance.materials.at(i).texture = *texture;
               });
  replace_channels(
      instance, [&](const fs::path &path) { return matching(livery, path); });
}

void LiveryCache::apply(Instance &instance, const Livery &livery) {
  if (!instance.mesh || livery.textures.empty())
    return;
  auto &paint = paints[&livery];
  auto &mesh = paint.meshes[instance.mesh.get()];
  if (mesh.owner.expired()) {
    mesh.changes.clear();
    replacements(*instance.mesh, livery,
                 [&](std::size_t i, const Path *texture) {
                   mesh.changes.emplace_back(i, texture);
                 });
    mesh.owner = instance.mesh;
  }
  if (!mesh.changes.empty() && instance.materials.empty())
    instance.materials = instance.mesh->materials;
  for (const auto &[index, texture] : mesh.changes)
    instance.materials.at(index).texture = *texture;
  // Light channels can change independently every tick. Cache the result of
  // the filename and DDS stem search, never the animated channel selection.
  replace_channels(instance, [&](const Path &path) -> const Path * {
    if (path.empty())
      return nullptr;
    if (auto it = paint.channels.find(path); it != paint.channels.end())
      return it->second;
    return paint.channels.emplace(path, matching(livery, path)).first->second;
  });
}

} // namespace openbus::assets
