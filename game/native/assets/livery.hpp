#pragma once

#include "assets.hpp"

#include <unordered_map>

namespace openbus::assets {
// One presentation owns this cache and its immutable model catalogues.
// Livery entries and their texture paths must outlive all uses of the cache.
class LiveryCache {
  using Path = std::filesystem::path;
  struct MeshPaint {
    std::weak_ptr<const Mesh> owner;
    std::vector<std::pair<std::size_t, const Path *>> changes;
  };
  struct Paint {
    std::unordered_map<const Mesh *, MeshPaint> meshes;
    std::unordered_map<Path, const Path *> channels;
  };
  std::unordered_map<const Livery *, Paint> paints;

public:
  void apply(Instance &, const Livery &);
};
} // namespace openbus::assets
