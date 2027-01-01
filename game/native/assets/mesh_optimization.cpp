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

MeshLods::Levels simplify_mesh_lods(const Mesh &source) {
  MeshLods::Levels levels{};
#ifdef OPENBUS_MESHOPTIMIZER
  if (source.indices.size() < 384 || source.vertices.empty())
    return levels;
  Mesh base = source;
  // Exact welding allows exporters with per-face vertices to simplify while
  // retaining attribute seams. Each material boundary stays locked.
  optimize_vertex_locality(base);
  const auto *positions = &base.vertices.front().position.x;
  const auto *attributes = &base.vertices.front().normal.x;
  constexpr float weights[]{.5f, .5f, .5f, 1.f, 1.f};
  constexpr float ratios[]{.6f, .3f, .1f};
  constexpr float errors[]{.005f, .015f, .04f};
  const float scale =
      meshopt_simplifyScale(positions, base.vertices.size(), sizeof(Vertex));
  if (!std::isfinite(scale) || scale <= 0)
    return levels;
  std::size_t previous = base.indices.size();
  for (std::size_t level = 0; level < levels.size(); ++level) {
    auto mesh = std::make_shared<Mesh>();
    mesh->materials = base.materials;
    float error = 0;
    for (const auto &part : base.parts) {
      const auto first = mesh->indices.size();
      mesh->indices.resize(first + part.index_count);
      const auto *indices = base.indices.data() + part.first_index;
      auto *output = mesh->indices.data() + first;
      std::size_t count = part.index_count;
      if (count >= 96) {
        const auto target = std::max<std::size_t>(
            3, static_cast<std::size_t>(static_cast<float>(count / 3) *
                                        ratios[level]) *
                   3);
        float result_error = 0;
        const auto simplified = meshopt_simplifyWithAttributes(
            output, indices, count, positions, base.vertices.size(),
            sizeof(Vertex), attributes, sizeof(Vertex), weights, 5, nullptr,
            target, errors[level], meshopt_SimplifyLockBorder, &result_error);
        if (simplified && std::isfinite(result_error)) {
          count = simplified;
          error = std::max(error, result_error * scale);
        } else {
          std::copy_n(indices, count, output);
        }
      } else if (count) {
        std::copy_n(indices, count, output);
      }
      mesh->indices.resize(first + count);
      mesh->parts.push_back({static_cast<std::uint32_t>(first),
                             static_cast<std::uint32_t>(count), part.material});
    }
    // Avoid additional storage for negligible reductions or identical levels.
    if (mesh->indices.empty() ||
        mesh->indices.size() >= previous - previous / 10)
      continue;
    mesh->vertices.resize(base.vertices.size());
    const auto used = meshopt_optimizeVertexFetch(
        mesh->vertices.data(), mesh->indices.data(), mesh->indices.size(),
        base.vertices.data(), base.vertices.size(), sizeof(Vertex));
    mesh->vertices.resize(used);
    previous = mesh->indices.size();
    levels[level] = {std::move(mesh), error};
  }
#else
  (void)source;
#endif
  return levels;
}
} // namespace detail
} // namespace openbus::assets
