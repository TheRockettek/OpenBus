#include "detail.hpp"

#include <type_traits>

#ifdef OPENBUS_MESHOPTIMIZER
#include <meshoptimizer.h>
#endif

namespace openbus::assets {

bool meshoptimizer_available() noexcept {
#ifdef OPENBUS_MESHOPTIMIZER
  return true;
#else
  return false;
#endif
}

namespace detail {
#ifdef OPENBUS_MESHOPTIMIZER
namespace {
// Exact binary equivalence must include the complete normal and UV seams.
static_assert(std::is_trivially_copyable_v<Vertex>);
static_assert(sizeof(Vertex) == 8 * sizeof(float));

void reorder_vertices(Mesh &mesh) {
  std::vector<unsigned int> remap(mesh.vertices.size());
  auto next = meshopt_optimizeVertexFetchRemap(
      remap.data(), mesh.indices.data(), mesh.indices.size(),
      mesh.vertices.size());
  // Keep unused unique vertices as well. Bounds, picking and collision can
  // consume the original asset independently of the rendered triangles.
  for (auto &index : remap)
    if (index == ~0u)
      index = static_cast<unsigned int>(next++);
  // The collision fallback initializes its bounds from the first source
  // vertex before visiting the referenced triangle list.
  if (remap.front() != 0)
    std::swap(remap.front(), *std::find(remap.begin(), remap.end(), 0u));
  std::vector<Vertex> vertices(mesh.vertices.size());
  meshopt_remapVertexBuffer(vertices.data(), mesh.vertices.data(),
                            mesh.vertices.size(), sizeof(Vertex), remap.data());
  meshopt_remapIndexBuffer(mesh.indices.data(), mesh.indices.data(),
                           mesh.indices.size(), remap.data());
  mesh.vertices.swap(vertices);
}
} // namespace
#endif

void optimize_vertex_locality(Mesh &mesh) {
#ifdef OPENBUS_MESHOPTIMIZER
  if (mesh.vertices.empty() || mesh.indices.empty())
    return;
  std::vector<unsigned int> remap(mesh.vertices.size());
  const auto unique = meshopt_generateVertexRemap(
      remap.data(), static_cast<const unsigned int *>(nullptr),
      mesh.vertices.size(), mesh.vertices.data(), mesh.vertices.size(),
      sizeof(Vertex));
  if (unique < mesh.vertices.size()) {
    std::vector<Vertex> vertices(unique);
    meshopt_remapVertexBuffer(vertices.data(), mesh.vertices.data(),
                              mesh.vertices.size(), sizeof(Vertex),
                              remap.data());
    meshopt_remapIndexBuffer(mesh.indices.data(), mesh.indices.data(),
                             mesh.indices.size(), remap.data());
    mesh.vertices.swap(vertices);
  }
  reorder_vertices(mesh);
#else
  (void)mesh;
#endif
}

bool optimize_opaque_cache(Mesh &mesh) {
#ifdef OPENBUS_MESHOPTIMIZER
  bool changed = false;
  std::vector<std::uint32_t> reordered;
  for (const auto &part : mesh.parts) {
    if (part.index_count < 96)
      continue;
    auto *first = mesh.indices.data() + part.first_index;
    reordered.resize(part.index_count);
    meshopt_optimizeVertexCache(reordered.data(), first, part.index_count,
                                mesh.vertices.size());
    if (std::equal(reordered.begin(), reordered.end(), first))
      continue;
    // Avoid replacing already efficient authored ordering. This FIFO
    // model is a selection heuristic; hardware still needs benchmarking.
    constexpr unsigned cache_size = 32;
    const auto before = meshopt_analyzeVertexCache(
        first, part.index_count, mesh.vertices.size(), cache_size, 0, 0);
    const auto after =
        meshopt_analyzeVertexCache(reordered.data(), part.index_count,
                                   mesh.vertices.size(), cache_size, 0, 0);
    if (after.vertices_transformed >= before.vertices_transformed)
      continue;
    std::copy(reordered.begin(), reordered.end(), first);
    changed = true;
  }
  if (changed)
    reorder_vertices(mesh);
  return changed;
#else
  (void)mesh;
  return false;
#endif
}
} // namespace detail
} // namespace openbus::assets
