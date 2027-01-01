#include "detail.hpp"

namespace openbus::assets::detail {
namespace {

struct Header {
  std::uint8_t version{}, flags{};
  std::uint32_t key{0xffffffffu};
};

Header check_header(Reader &r) {
  if (r.u16() != 0x1984)
    throw std::runtime_error("missing O3D signature");
  const auto version = r.u8();
  if (version < 1 || version > 7)
    throw std::runtime_error("unsupported O3D version");
  Header header{version};
  if (version >= 3) {
    const auto flags = r.u8();
    header.flags = flags;
    if (version >= 4)
      header.key = r.u32();
    if ((flags & ~3u) != 0)
      throw std::runtime_error("unsupported O3D flags");
  }
  return header;
}

void read_vertices(Reader &r, Mesh &mesh, const Header &header) {
  const bool wide = header.version >= 3;
  const auto count = r.integer(wide);
  if (count > max_vertices)
    throw std::runtime_error("O3D vertex limit exceeded");
  r.require(32u * count);
  mesh.vertices.resize(count);
  const bool decoded =
      header.version >= 4 && header.key != 0xffffffffu && header.key != 0xffffu;
  const bool alternate = (header.flags & 2u) != 0;
  const auto vertex_count = static_cast<std::uint16_t>(count % 65000u);
  auto product_salt =
      static_cast<std::uint16_t>(header.key + header.version - 4u);
  product_salt = static_cast<std::uint16_t>(
      (static_cast<std::uint32_t>(product_salt) + (alternate ? 381u : 0u)) %
      65000u);
  std::uint8_t salt = 0;
  for (auto &v : mesh.vertices) {
    // Plain exporters can leave NaNs in unused slots. Defer position
    // validation until faces are known. Keyed positions feed arithmetic.
    v.position = decoded ? r.point()
                         : Point3{std::bit_cast<float>(r.u32()),
                                  std::bit_cast<float>(r.u32()),
                                  std::bit_cast<float>(r.u32())};
    v.normal = r.point();
    v.u = r.real();
    v.v = r.real();
    if (decoded) {
      if (header.key == 0)
        product_salt = alternate ? 304u : 0u;
      product_salt = static_cast<std::uint16_t>(
          (static_cast<std::uint32_t>(salt) * vertex_count +
           static_cast<std::uint32_t>(vertex_count) * product_salt) %
          8000u);
      float integral;
      const auto x = std::modf(v.position.x, &integral);
      const auto y = std::modf(v.position.y, &integral);
      const auto z = std::modf(v.position.z, &integral);
      salt = static_cast<std::uint8_t>(
          static_cast<unsigned>(std::fabs(x * y * z) * 600.0f));
      if (product_salt < 1000u)
        std::swap(v.position.x, v.position.y);
      else if (product_salt < 3000u)
        std::swap(v.position.x, v.position.z);
      else if (product_salt > 7000u)
        std::swap(v.position.y, v.position.z);
      if (product_salt % 4u == 0)
        v.normal.x = -v.normal.x;
      if (product_salt % 6u == 0)
        v.normal.y = -v.normal.y;
      if (product_salt % 7u == 0)
        v.normal.z = -v.normal.z;
      if (product_salt < 600u)
        std::swap(v.normal.y, v.normal.z);
      else if (product_salt > 4500u)
        std::swap(v.normal.x, v.normal.y);
      if (product_salt % 5u == 0) {
        const float offset = static_cast<float>(product_salt % 100u);
        v.u -= offset * offset / 10000.0f;
      }
      if (product_salt % 3u == 0) {
        const float offset = static_cast<float>(product_salt % 50u);
        v.v -= offset * offset / 2500.0f;
      }
    }
    v.normal = normalized(v.normal);
  }
}

void read_faces(Reader &r, Mesh &mesh, std::vector<std::uint32_t> &materials,
                bool wide, bool long_indices) {
  const auto count = r.integer(wide);
  if (count > max_faces)
    throw std::runtime_error("O3D face limit exceeded");
  r.require(count * (long_indices ? 14u : 8u));
  mesh.indices.reserve(3u * count);
  materials.reserve(count);
  for (std::uint32_t f = 0; f < count; ++f) {
    for (int i = 0; i < 3; ++i) {
      const auto vertex = r.integer(long_indices);
      if (vertex >= mesh.vertices.size())
        throw std::runtime_error("O3D vertex index out of range");
      mesh.indices.push_back(vertex);
    }
    materials.push_back(r.u16());
  }
}

void read_materials(Reader &r, Mesh &mesh) {
  const auto count = r.u16();
  r.require(45u * count);
  mesh.materials.resize(count);
  for (auto &material : mesh.materials) {
    for (auto &f : material.diffuse)
      f = r.real();
    material.specular = r.point();
    material.emissive = r.point();
    material.power = r.real();
    material.name = decode_name(r.text(r.u8()));
    material.texture = platform::path(material.name);
    material.blend = material.diffuse[3] < 1;
  }
}

// Exporters can repeat the same vertex's influence for adjacent faces. Keep
// one weight per (bone, vertex) pair. Some files retain extra records for
// vertices removed by the exporter. Never use those records as array indices.
std::shared_ptr<Skin> read_weights(Reader &r, std::size_t vertex_count,
                                   bool long_indices) {
  auto skin = std::make_shared<Skin>();
  const auto groups = r.u16();
  std::size_t records = 0;
  for (unsigned i = 0; i < groups; ++i) {
    auto &bone = skin->bones.emplace_back();
    bone.name = key(decode_name(r.text(r.u8())));
    // Version 4 human and version 7 vehicle files still store a 16-bit
    // count here. This field is independent of the mesh's vertex count.
    const auto count = r.u16();
    records += count;
    if (records > max_faces * 3)
      throw std::runtime_error("O3D weight count too large");
    r.require(count * (long_indices ? 8u : 6u));
    std::unordered_map<std::uint32_t, std::size_t> slots;
    for (std::uint32_t j = 0; j < count; ++j) {
      const auto index = r.integer(long_indices);
      const float amount = r.real();
      if (index >= vertex_count) {
        ++skin->unused_weights;
        continue;
      }
      const auto [slot, fresh] = slots.try_emplace(index, bone.weights.size());
      if (fresh)
        bone.weights.push_back({index, amount});
      else
        bone.weights[slot->second].amount = amount;
    }
  }
  return skin;
}

// A few ordinary street files contain finite coordinates above 1e22 m.
// A single such patch overflows squared distances and breaks culling of the
// entire scene. Preserve only the unaffected triangles and their material,
// vertex and skin relationships. This applies to object-local metres.
std::pair<std::size_t, std::size_t> prune_positions(Mesh &mesh, Skin *skin) {
  const auto unusable = [](const Vertex &v) {
    const auto [x, y, z] = v.position;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
      return true;
    return std::max({std::abs(x), std::abs(y), std::abs(z)}) > 1.0e7f;
  };
  if (std::none_of(mesh.vertices.begin(), mesh.vertices.end(), unusable))
    return {};
  constexpr auto absent = std::numeric_limits<std::uint32_t>::max();
  const auto before = mesh.vertices.size(), indices = mesh.indices.size();
  std::vector<std::uint32_t> remap(before, absent);
  std::uint32_t v = 0, out = 0;
  for (std::size_t old = 0; old < before; ++old) {
    if (unusable(mesh.vertices[old]))
      continue;
    remap[old] = v;
    mesh.vertices[v++] = mesh.vertices[old];
  }
  mesh.vertices.resize(v);
  for (auto &part : mesh.parts) {
    const auto first = part.first_index, last = first + part.index_count;
    part.first_index = out;
    for (auto i = first; i < last; i += 3) {
      const auto a = remap[mesh.indices[i]], b = remap[mesh.indices[i + 1]],
                 c = remap[mesh.indices[i + 2]];
      if (a == absent || b == absent || c == absent)
        continue;
      mesh.indices[out++] = a;
      mesh.indices[out++] = b;
      mesh.indices[out++] = c;
    }
    part.index_count = out - part.first_index;
  }
  if (!out)
    throw std::runtime_error("no O3D faces within position limits");
  mesh.indices.resize(out);
  std::erase_if(mesh.parts,
                [](const Primitive &part) { return !part.index_count; });
  if (skin)
    for (auto &bone : skin->bones) {
      skin->unused_weights += std::erase_if(bone.weights, [&](const Weight &w) {
        return remap[w.index] == absent;
      });
      for (auto &w : bone.weights)
        w.index = remap[w.index];
    }
  return {before - v, (indices - out) / 3};
}

} // namespace

void batch(Mesh &mesh, std::span<const std::uint32_t> materials) {
  if (materials.size() > max_faces ||
      mesh.indices.size() != 3 * materials.size())
    throw std::runtime_error("triangle count mismatch");
  if (mesh.materials.empty())
    mesh.materials.emplace_back();
  std::vector<std::uint32_t> counts(mesh.materials.size());
  for (auto m : materials) {
    if (m >= counts.size())
      throw std::runtime_error("material index out of range");
    counts[m] += 3;
  }
  std::uint32_t cursor = 0;
  for (std::uint32_t i = 0; i < counts.size(); ++i) {
    const auto n = counts[i];
    if (!n)
      continue;
    mesh.parts.push_back({cursor, n, i});
    counts[i] = cursor;
    cursor += n;
  }
  if (mesh.parts.size() <= 1)
    return;
  std::vector<std::uint32_t> ordered(mesh.indices.size());
  for (std::size_t i = 0; i < materials.size(); ++i) {
    auto &out = counts[materials[i]];
    std::copy_n(mesh.indices.data() + i * 3, 3, ordered.data() + out);
    out += 3;
  }
  mesh.indices.swap(ordered);
}

Imported read_o3d(const fs::path &path) {
  // Validate the fixed header before loading the complete file.
  std::array<std::uint8_t, 8> header{};
  std::ifstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("cannot open O3D");
  file.read(reinterpret_cast<char *>(header.data()), header.size());
  Reader prefix{Bytes(header).first(static_cast<std::size_t>(file.gcount()))};
  check_header(prefix);

  const FileInput input(path);
  const auto buffer = input.bytes();
  Reader r{buffer};
  const auto header_info = check_header(r);
  const bool wide = buffer[2] >= 3;
  const bool long_indices = wide && (buffer[3] & 1u);
  auto mesh = std::make_shared<Mesh>();
  Mat4 origin;
  std::vector<std::uint32_t> materials;
  if (r.u8() != 0x17)
    throw std::runtime_error("missing O3D vertices");
  read_vertices(r, *mesh, header_info);
  if (r.u8() != 0x49)
    throw std::runtime_error("missing O3D triangles");
  read_faces(r, *mesh, materials, wide, long_indices);
  bool has_materials = false, has_origin = false;
  std::shared_ptr<Skin> skin;
  while (r.left()) {
    const auto section = r.u8();
    if (section == 0x26 && !has_materials) {
      read_materials(r, *mesh);
      has_materials = true;
    } else if (section == 0x79 && !has_origin) {
      for (float &f : origin.m)
        f = r.real();
      has_origin = true;
    } else if (section == 0x54 && !skin) {
      skin = read_weights(r, mesh->vertices.size(), long_indices);
    } else
      throw std::runtime_error("unknown or repeated O3D section at " +
                               std::to_string(r.pos - 1));
  }
  // Some single-material exports still reference a second slot. Keep
  // those triangles with the sole authored material and report the repair.
  std::size_t fallback_faces = 0;
  if (mesh->materials.size() == 1)
    for (auto &slot : materials)
      if (slot == 1) {
        slot = 0;
        ++fallback_faces;
      }
  batch(*mesh, materials);
  const auto [removed_vertices, removed_faces] =
      prune_positions(*mesh, skin.get());
  return {std::move(mesh),  origin,        std::move(skin),
          removed_vertices, removed_faces, fallback_faces};
}

} // namespace openbus::assets::detail
