#include "detail.hpp"

#include <charconv>

namespace openbus::assets::detail {
namespace {

// Both encodings share one token interface. Binary integer/float lists are
// consumed one element at a time, keeping memory independent of list size.
class Tokens {
  Reader r;
  bool binary = false, wide = false;
  std::uint32_t remaining = 0;
  bool floats = false;
  double scalar = 0;

  std::string_view text_token() {
    const auto s = std::string_view(
        reinterpret_cast<const char *>(r.data.data()), r.data.size());
    while (r.left()) {
      const auto i = r.pos;
      const char c = s[i];
      if (c == '{' || c == '}')
        return r.text(1);
      if (c == ',' || c == ';' || static_cast<unsigned char>(c) <= ' ') {
        ++r.pos;
        continue;
      }
      if (c == '#' || s.substr(i, 2) == "//") {
        const auto end = s.find_first_of("\r\n", i + 1);
        r.pos = std::min(end, s.size());
        continue;
      }
      if (s.substr(i, 2) == "/*") {
        const auto end = s.find("*/", i + 2);
        if (end == s.npos)
          fail("unclosed X comment");
        r.pos = end + 2;
        continue;
      }
      if (c == '"') {
        const auto end = s.find('"', i + 1);
        if (end == s.npos)
          fail("unclosed X string");
        r.pos = end + 1;
        quoted = true;
        return s.substr(i + 1, end - i - 1);
      }
      const auto end = s.find_first_of(" \t\r\n{};,\"", i + 1);
      r.pos = std::min(end, s.size());
      return s.substr(i, r.pos - i);
    }
    return {};
  }

  std::string_view binary_token() {
    while (r.left() || remaining) {
      if (remaining) {
        --remaining;
        if (floats && wide) {
          const auto low = r.u32();
          const auto high = r.u32();
          scalar = std::bit_cast<double>(low | (std::uint64_t(high) << 32));
        } else if (floats)
          scalar = r.real();
        else
          scalar = r.u32();
        return "@scalar";
      }
      const auto code = r.u16();
      switch (code) {
      case 1:
      case 2: {
        auto name = r.text(r.u32());
        if (code == 2) {
          quoted = true;
          r.take(2); // binary strings include their terminator token
        }
        while (!name.empty() && name.back() == '\0')
          name.remove_suffix(1);
        if (name.empty() && !quoted)
          fail("empty binary X identifier");
        return name;
      }
      case 3:
        scalar = r.u32();
        return "@scalar";
      case 5:
        r.take(16);
        return "@guid";
      case 6:
      case 7:
        remaining = r.u32();
        floats = code == 7;
        if (remaining > r.left() / (floats && wide ? 8 : 4))
          fail("truncated X list");
        break;
      case 10:
        return "{";
      case 11:
        return "}";
      case 19:
      case 20:
        break;
      case 31:
        return "template";
      default:
        if ((code >= 12 && code <= 18) || (code >= 40 && code <= 53))
          return "@type";
        fail("unknown binary X token");
      }
    }
    return {};
  }

public:
  std::string_view token;
  bool quoted = false;

  explicit Tokens(Bytes bytes) : r{bytes} {
    if (r.text(4) != "xof ")
      fail("missing X signature");
    const auto version = r.text(4);
    if (version != "0302" && version != "0303")
      fail("unsupported X version");
    const auto encoding = r.text(4);
    binary = encoding == "bin ";
    if (!binary && encoding != "txt ")
      fail("unsupported or compressed X encoding");
    const auto bits = r.text(4);
    wide = bits == "0064";
    if (!wide && bits != "0032")
      fail("unsupported X precision");
    advance();
  }

  [[noreturn]] void fail(const std::string &message) const {
    throw std::runtime_error(message + " near byte " + std::to_string(r.pos));
  }

  void advance() {
    quoted = false;
    token = binary ? binary_token() : text_token();
  }
  bool eof() const { return token.empty() && !quoted; }
  bool is(std::string_view t) const { return !quoted && token == t; }
  std::string name() {
    if (eof() || is("{") || is("}"))
      fail("expected X name");
    auto out = decode_name(token);
    advance();
    return out;
  }
  void expect(std::string_view expected) {
    if (!is(expected))
      fail("expected '" + std::string(expected) + "'");
    advance();
  }
  std::string open() {
    auto identifier = is("{") ? std::string{} : name();
    expect("{");
    return identifier;
  }
  void skip() {
    open();
    for (unsigned depth = 1; depth; advance()) {
      if (eof())
        fail("unclosed X section");
      if (is("{"))
        ++depth;
      else if (is("}"))
        --depth;
    }
  }
  float real() {
    float out = 0;
    if (binary) {
      if (!is("@scalar"))
        fail("expected X scalar");
      out = static_cast<float>(scalar);
      if (!std::isfinite(out))
        fail("non-finite X float");
    } else {
      try {
        out = numeric(token);
      } catch (const std::invalid_argument &) {
        fail("bad X number");
      }
    }
    advance();
    return out;
  }
  std::uint32_t count(std::uint32_t limit) {
    std::uint32_t out = 0;
    if (binary) {
      if (!is("@scalar") || !(scalar >= 0 && scalar <= limit) ||
          std::trunc(scalar) != scalar)
        fail("invalid X count");
      out = static_cast<std::uint32_t>(scalar);
    } else {
      if (token.empty())
        fail("missing X count");
      const auto end = token.data() + token.size();
      const auto [p, ec] = std::from_chars(token.data(), end, out);
      if (ec != std::errc{} || p != end || out > limit)
        fail("bad X count or index");
    }
    advance();
    return out;
  }
  Point3 point() { return {real(), real(), real()}; }
};

struct Corner {
  std::uint32_t point, normal;
};
struct Face {
  std::uint32_t start, count, material;
};
struct Frame {
  std::size_t parent = 0;
  Mat4 transform;
};
struct Source {
  std::size_t frame = 0;
  std::vector<Vertex> vertices;
  std::vector<Point3> normals;
  std::vector<Face> faces;
  std::vector<Corner> corners;
  std::vector<Material> materials;
  std::unordered_map<std::size_t, std::string> references;
};

struct XFile {
  explicit XFile(Bytes data) : t(data) {}
  Tokens t;
  std::vector<Frame> frames{{}};
  std::vector<Source> sources;
  std::unordered_map<std::string, Material> named;
  std::uint32_t total_vertices = 0, total_faces = 0, total_normals = 0,
                total_materials = 0;

  Material material() {
    const auto id = t.open();
    Material m;
    m.name = id;
    for (float &c : m.diffuse)
      c = t.real();
    m.power = t.real();
    m.specular = t.point();
    m.emissive = t.point();
    m.blend = m.diffuse[3] < 1;
    while (!t.is("}")) {
      if (key(t.name()) == "texturefilename") {
        t.open();
        m.name = t.name();
        m.texture = platform::path(m.name);
        t.expect("}");
      } else
        t.skip();
    }
    t.advance();
    if (!id.empty())
      named[id] = m;
    return m;
  }

  void material_list(Source &s) {
    t.open();
    const auto n = t.count(max_materials - total_materials);
    total_materials += n;
    const auto count = t.count(max_faces);
    if (count && count != 1 && count != s.faces.size())
      t.fail("X face/material count mismatch");
    for (std::uint32_t i = 0; i < count; ++i) {
      const auto id = t.count(n ? n - 1 : 0);
      if (count == 1) {
        for (auto &f : s.faces)
          f.material = id;
      } else
        s.faces[i].material = id;
    }
    while (!t.is("}")) {
      if (s.materials.size() >= n)
        t.fail("unexpected extra X material");
      if (t.is("{")) {
        t.advance();
        s.references.emplace(s.materials.size(), t.name());
        t.expect("}");
        s.materials.emplace_back();
      } else {
        if (key(t.name()) != "material")
          t.fail("expected X material");
        s.materials.push_back(material());
      }
    }
    if (s.materials.size() != n)
      t.fail("missing X material");
    t.advance();
  }

  void normals(Source &s) {
    t.open();
    const auto count = t.count(max_vertices - total_normals);
    total_normals += count;
    s.normals.resize(count);
    for (auto &normal : s.normals)
      normal = t.point();
    if (t.count(max_faces) != s.faces.size())
      t.fail("X normal/face count mismatch");
    if (!count && !s.faces.empty())
      t.fail("missing X normals");
    for (const auto &f : s.faces) {
      if (t.count(max_vertices) != f.count)
        t.fail("X normal corner count mismatch");
      for (std::uint32_t i = 0; i < f.count; ++i)
        s.corners[f.start + i].normal = t.count(count - 1);
    }
    t.expect("}");
  }

  void mesh(std::size_t frame) {
    if (sources.size() >= max_materials)
      t.fail("too many X meshes");
    t.open();
    auto &s = sources.emplace_back();
    s.frame = frame;
    const auto count = t.count(max_vertices - total_vertices);
    total_vertices += count;
    s.vertices.resize(count);
    for (auto &vertex : s.vertices)
      vertex.position = t.point();
    const auto face_count = t.count(max_faces - total_faces);
    if (!count && face_count)
      t.fail("X faces without vertices");
    s.faces.reserve(face_count);
    for (std::uint32_t i = 0; i < face_count; ++i) {
      const auto n = t.count(max_faces - total_faces + 2);
      if (n < 3)
        t.fail("X polygon has fewer than three corners");
      total_faces += n - 2;
      s.faces.push_back({static_cast<std::uint32_t>(s.corners.size()), n, 0});
      for (std::uint32_t j = 0; j < n; ++j)
        s.corners.push_back({t.count(count - 1), 0});
    }
    while (!t.is("}")) {
      const auto tag = key(t.name());
      if (tag == "meshmateriallist")
        material_list(s);
      else if (tag == "meshnormals")
        normals(s);
      else if (tag == "meshtexturecoords") {
        t.open();
        if (t.count(max_vertices) != count)
          t.fail("X vertex/UV count mismatch");
        for (auto &v : s.vertices) {
          v.u = t.real();
          v.v = t.real();
        }
        t.expect("}");
      } else
        t.skip();
    }
    t.advance();
  }

  void scope(std::size_t frame, unsigned depth) {
    if (depth > 128)
      t.fail("X frame nesting limit exceeded");
    while (!t.eof() && !t.is("}")) {
      const auto tag = key(t.name());
      if (tag == "frame") {
        t.open();
        if (frames.size() >= max_vertices)
          t.fail("too many X frames");
        frames.push_back({frame, {}});
        scope(frames.size() - 1, depth + 1);
        t.expect("}");
      } else if (tag == "frametransformmatrix") {
        t.open();
        for (auto &v : frames[frame].transform.m)
          v = t.real();
        t.expect("}");
      } else if (tag == "mesh")
        mesh(frame);
      else if (tag == "material")
        material();
      else
        t.skip();
    }
  }

  void append(Source &s, Mesh &mesh, std::vector<std::uint32_t> &selections) {
    const auto &transform = frames[s.frame].transform;
    const auto x = transform.vector({1, 0, 0}), y = transform.vector({0, 1, 0}),
               z = transform.vector({0, 0, 1});
    const float determinant = dot(x, cross(y, z));
    for (auto &v : s.vertices)
      v.position = transform.point(v.position);
    for (auto &n : s.normals) {
      // Inverse transpose, normalized. Multiplication by the sign of
      // the determinant preserves reflected frames without division.
      const Point3 normal =
          cross(y, z) * n.x + cross(z, x) * n.y + cross(x, y) * n.z;
      n = normalized(determinant < 0 ? -normal : normal);
    }
    for (const auto &[slot, name] : s.references) {
      const auto it = named.find(name);
      if (it == named.end())
        t.fail("unresolved named X material " + name);
      s.materials.at(slot) = it->second;
    }
    if (s.materials.empty())
      s.materials.emplace_back();
    const auto base = static_cast<std::uint32_t>(mesh.materials.size());
    if (base + s.materials.size() > max_materials)
      t.fail("X material limit exceeded");
    mesh.materials.insert(mesh.materials.end(), s.materials.begin(),
                          s.materials.end());

    std::unordered_map<std::uint64_t, std::uint32_t> unique;
    const auto first = mesh.vertices.size();
    const auto index = [&](std::uint32_t i) {
      const auto [point, normal] = s.corners[i];
      const auto k = (std::uint64_t(point) << 32) | normal;
      const auto [slot, fresh] =
          unique.emplace(k, static_cast<std::uint32_t>(mesh.vertices.size()));
      if (fresh) {
        if (mesh.vertices.size() >= max_vertices)
          t.fail("too many split X vertices");
        auto &vertex = mesh.vertices.emplace_back(s.vertices[point]);
        if (!s.normals.empty())
          vertex.normal = s.normals.at(normal);
      }
      return slot->second;
    };
    for (const auto &face : s.faces) {
      const auto a = index(face.start);
      for (std::uint32_t i = 2; i < face.count; ++i) {
        auto b = index(face.start + i - 1), c = index(face.start + i);
        auto &va = mesh.vertices[a];
        auto &vb = mesh.vertices[b];
        auto &vc = mesh.vertices[c];
        const auto normal =
            cross(vb.position - va.position, vc.position - va.position);
        if (s.normals.empty()) {
          const auto n = determinant < 0 ? -normal : normal;
          va.normal += n;
          vb.normal += n;
          vc.normal += n;
          if (determinant < 0)
            std::swap(b, c);
        } else if (dot(normal, va.normal + vb.normal + vc.normal) < 0)
          std::swap(b, c);
        mesh.indices.insert(mesh.indices.end(), {a, b, c});
        selections.push_back(base + face.material);
      }
    }
    if (s.normals.empty())
      for (std::size_t i = first; i < mesh.vertices.size(); ++i)
        mesh.vertices[i].normal =
            normalized(mesh.vertices[i].normal, {0, 1, 0});
  }

  Imported load() {
    scope(0, 0);
    if (!t.eof())
      t.fail("unexpected closing X brace");
    if (sources.empty())
      t.fail("X file lacks mesh data");
    for (std::size_t i = 1; i < frames.size(); ++i)
      frames[i].transform =
          frames[frames[i].parent].transform * frames[i].transform;
    auto mesh = std::make_shared<Mesh>();
    std::vector<std::uint32_t> selections;
    for (auto &s : sources)
      append(s, *mesh, selections);
    batch(*mesh, selections);
    return {std::move(mesh), frames[sources.front().frame].transform};
  }
};

} // namespace

Imported read_x(const fs::path &path) {
  const FileInput input(path);
  return XFile(input.bytes()).load();
}

} // namespace openbus::assets::detail
