#pragma once

#include "scene.hpp"

#include <numbers>
#include <span>
#include <unordered_map>

namespace openbus::assets::detail {
void batch(Mesh& mesh, std::span<const std::uint32_t> materials);
}

namespace openbus::assets::geometry {

// Local geometric primitives shared by optional scenery and vehicle substitutes.
// Colors are 0xRRGGBB. Each material is emitted once, grouped at finish().
using Color = unsigned;
constexpr Point3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
constexpr float turn = 2 * std::numbers::pi_v<float>;

struct Builder {
    std::shared_ptr<Mesh> mesh = std::make_shared<Mesh>();
    std::vector<std::uint32_t> selection;
    std::unordered_map<Color, std::uint32_t> palette;
    void (*decorate)(Material&, Color) = nullptr;

    std::uint32_t material(Color rgb, const std::string& name = {}) {
        auto [slot, fresh] = palette.try_emplace(rgb, static_cast<std::uint32_t>(mesh->materials.size()));
        if (fresh) {
            auto& m = mesh->materials.emplace_back();
            m.name = name.empty() ? "standin" : name;
            for (unsigned i = 0; i < 3; ++i)
                m.diffuse[i] = static_cast<float>((rgb >> (16 - i * 8)) & 255) / 255.0f;
            if (decorate) decorate(m, rgb);
        }
        return slot->second;
    }

    void polygon(Point3 a, Point3 b, Point3 c, Point3 normal, Color color, const Point3* d = nullptr) {
        const auto first = static_cast<std::uint32_t>(mesh->vertices.size());
        auto n = normalized(cross(b - a, c - a));
        if (dot(n, n) == 0) return;
        const bool flip = dot(n, normal) < 0;
        if (flip) n = -n;
        mesh->vertices.push_back({a, n, 0, 1});
        mesh->vertices.push_back({b, n, 0, 0});
        mesh->vertices.push_back({c, n, 1, 0});
        const auto triangle = [&](unsigned i, unsigned j) {
            if (flip) std::swap(i, j);
            mesh->indices.insert(mesh->indices.end(), {first, first + i, first + j});
            selection.push_back(material(color));
        };
        triangle(1, 2);
        if (d) {
            mesh->vertices.push_back({*d, n, 1, 1});
            triangle(2, 3);
        }
    }

    void quad(Point3 a, Point3 b, Point3 c, Point3 d, Point3 n, Color color) {
        polygon(a, b, c, n, color, &d);
    }
    void panel(Point3 center, Point3 horizontal, Point3 vertical, Point3 normal, Color color) {
        quad(center - horizontal - vertical, center - horizontal + vertical,
             center + horizontal + vertical, center + horizontal - vertical, normal, color);
    }
    void box(Point3 p, Point3 size, Color color) {
        const Point3 u = x * (size.x * 0.5f), v = y * (size.y * 0.5f), w = z * (size.z * 0.5f);
        for (float side : {-1.f, 1.f}) {
            panel(p + side * u, w, v, side * x, color);
            panel(p + side * v, u, w, side * y, color);
            panel(p + side * w, u, v, side * z, color);
        }
    }
    void post(Point3 a, Point3 b, float radius, Color color, unsigned sides = 8) {
        const auto axis = normalized(b - a);
        const auto u = normalized(cross(axis, std::abs(axis.x) < 0.9f ? x : z)) * radius;
        const auto v = cross(axis, u);
        auto prev = u;
        for (unsigned i = 1; i <= sides; ++i) {
            const float angle = turn * static_cast<float>(i) / static_cast<float>(sides);
            const auto next = u * std::cos(angle) + v * std::sin(angle);
            quad(a + prev, b + prev, b + next, a + next, prev + next, color);
            polygon(a, a + prev, a + next, -axis, color);
            polygon(b, b + prev, b + next, axis, color);
            prev = next;
        }
    }
    void disk(Point3 center, float radius, Color color, unsigned sides = 16) {
        auto prev = x * radius;
        for (unsigned i = 1; i <= sides; ++i) {
            const float angle = turn * static_cast<float>(i) / static_cast<float>(sides);
            const auto next = (x * std::cos(angle) + y * std::sin(angle)) * radius;
            polygon(center, center + prev, center + next, -z, color);
            prev = next;
        }
    }
    void face_forward(float z_offset = 0) {
        for (auto& v : mesh->vertices) {
            v.position.z = z_offset - v.position.z;
            v.normal.z = -v.normal.z;
        }
        for (std::size_t i = 0; i < mesh->indices.size(); i += 3)
            std::swap(mesh->indices[i + 1], mesh->indices[i + 2]);
    }
    std::shared_ptr<const Mesh> finish() {
        if (selection.empty()) return {};
        detail::batch(*mesh, selection);
        return mesh;
    }
};

} // namespace openbus::assets::geometry
