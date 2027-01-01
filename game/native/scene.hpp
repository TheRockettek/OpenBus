#pragma once

#include "terrain.hpp"

#include <cmath>
#include <memory>
#include <functional>
#include <mutex>
#include <optional>

namespace openbus {

// OMSI simulation coordinates, metres. Right is +X, up +Y, forward +Z.
// A graphics backend converts handedness, clip depth and winding at its boundary.
constexpr Point3 operator+(Point3 a, Point3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
constexpr Point3 operator-(Point3 a, Point3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
constexpr Point3 operator-(Point3 a) { return {-a.x,-a.y,-a.z}; }
constexpr Point3 operator*(Point3 a, float k) { return {a.x*k,a.y*k,a.z*k}; }
constexpr Point3 operator*(float k, Point3 a) { return a*k; }
constexpr Point3 operator/(Point3 a, float k) { return {a.x/k,a.y/k,a.z/k}; }
constexpr Point3& operator+=(Point3& a, Point3 b) { return a=a+b; }
constexpr Point3& operator-=(Point3& a, Point3 b) { return a=a-b; }
constexpr Point3& operator*=(Point3& a, float k) { return a=a*k; }
constexpr float dot(Point3 a, Point3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
constexpr Point3 cross(Point3 a, Point3 b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
inline float length(Point3 a) { return std::sqrt(dot(a,a)); }
inline Point3 normalized(Point3 a, Point3 fallback = {}) {
    const auto n=length(a);
    return n > 1e-12f && std::isfinite(n) ? a/n : fallback;
}

struct Mat4 {
    // Column-major matrix applied to column vectors. A * B applies B first.
    std::array<float,16> m{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    static constexpr Mat4 identity() { return {}; }
    static constexpr Mat4 translation(Point3 p) {
        Mat4 t;
        t.m[12]=p.x; t.m[13]=p.y; t.m[14]=p.z;
        return t;
    }
    static constexpr Mat4 scale(Point3 p) {
        Mat4 t;
        t.m[0]=p.x; t.m[5]=p.y; t.m[10]=p.z;
        return t;
    }
    static Mat4 quaternion(std::array<float,4> q) {
        const auto [x,y,z,w]=q;
        const float d=x*x+y*y+z*z+w*w;
        if (!(d>1e-12f) || !std::isfinite(d)) return {};
        const float k=2.0f/d;
        return {{1-k*(y*y+z*z), k*(x*y+w*z), k*(x*z-w*y), 0,
                 k*(x*y-w*z), 1-k*(x*x+z*z), k*(y*z+w*x), 0,
                 k*(x*z+w*y), k*(y*z-w*x), 1-k*(x*x+y*y), 0,
                 0,0,0,1}};
    }
    static Mat4 rotation(Point3 axis, float radians) {
        const Point3 v=normalized(axis)*std::sin(radians/2);
        return quaternion({v.x,v.y,v.z,std::cos(radians/2)});
    }
    constexpr Point3 vector(Point3 v) const {
        return {m[0]*v.x+m[4]*v.y+m[8]*v.z,
                m[1]*v.x+m[5]*v.y+m[9]*v.z,
                m[2]*v.x+m[6]*v.y+m[10]*v.z};
    }
    constexpr Point3 point(Point3 p) const { return vector(p)+Point3{m[12],m[13],m[14]}; }
};
constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 t;
    for (std::size_t c=0;c<16;c+=4)
        for (std::size_t r=0;r<4;++r)
            t.m[c+r]=a.m[r]*b.m[c]+a.m[4+r]*b.m[c+1]+a.m[8+r]*b.m[c+2]+a.m[12+r]*b.m[c+3];
    return t;
}

struct Vertex {
    Point3 position{}, normal{};
    float u=0, v=0;
};
// TMapRenderPriority with the work inside TMRP_Surfaces and between
// TMRP_3 and TMRP_4 made explicit. These values are for scheduling only.
enum class RenderStage : std::uint8_t {
    PreSurface, Terrain, Water, Splines, Surface, OnSurface,
    Scenery1, Scenery2, Scenery3, People, Vehicles, Scenery4, Cab
};
struct Material {
    std::string name;
    std::filesystem::path texture;
    std::array<float,4> diffuse{1,1,1,1};
    Point3 specular{}, emissive{};
    float power=0;
    bool double_sided=false, alpha_test=false, blend=false;
    bool operator==(const Material&) const = default;
};
struct MaterialBinding {
    std::filesystem::path light_map, night_map, environment, environment_mask, bump_map, transparency;
    std::string texture_variable, light_texture_variable;
    int text_index = -1, script_index = -1, script_alpha_index = -1;
    float light = 0, reflection = 0, bump = 0;
    float u_offset = 0, v_offset = 0;
    bool depth_write = true, depth_test = true, clamp = false, night_active = false;
    // Terrain layers share UVs in whole-tile coordinates.
    std::filesystem::path detail_map, coverage_mask;
    float texture_scale = 1, detail_scale = 1;
    Point3 night_emission{}; // additive linear RGB after sunset
    int night_mode = 0; // 0,1 follow darkness. 2 homes, 3 shops, 4 schools.
    // Optional straight RGBA8 outside the UV domain. Overrides edge clamp.
    std::optional<std::array<std::uint8_t,4>> border;
    // Reverse authored U before the slide and repeat transform. Used by
    // mirror glass that already reflects the image in its source UVs.
    bool reverse_u=false;
    // Further active [matl_lightmap] layers in file order. The game
    // shader supports four independently switched light maps in all.
    std::vector<std::filesystem::path> extra_light_maps;
    bool operator==(const MaterialBinding&) const = default;
};

struct Primitive {
    std::uint32_t first_index=0, index_count=0, material=0;
};
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Material> materials;
    std::vector<Primitive> parts;
};
// Render-only variants, shared by every eligible placement of an asset.
// Generate once even when several independent views first request them.
struct MeshLods {
    struct Level {
        std::shared_ptr<const Mesh> mesh;
        float error{}; // simplifier error in model units
    };
    using Levels = std::array<Level,3>;
    explicit MeshLods(std::function<Levels()> generator) : build(std::move(generator)) {}
    const Levels& levels() const {
        std::call_once(once, [this] { variants = build(); build = {}; });
        return variants;
    }
private:
    mutable std::once_flag once;
    mutable std::function<Levels()> build;
    mutable Levels variants;
};
struct Image {
    int width=0,height=0;
    // Top-left origin. Straight-alpha RGBA8, tightly packed.
    std::vector<std::uint8_t> rgba;
};

} // namespace openbus
