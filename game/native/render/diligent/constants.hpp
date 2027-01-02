#pragma once

#include "render/frame.hpp"

#include <cstddef>
#include <cstdint>

namespace openbus::render::diligent {
// These are std140 GPU blocks, not serialized scene objects. A GLSL bool
// occupies a 32-bit word. Each vec3 starts at a 16-byte boundary and can
// share its fourth word with a scalar.
using Flag = std::int32_t;
using Float2 = std::array<float, 2>;
static_assert(sizeof(Point3) == 12 && sizeof(Color) == 16 &&
              sizeof(Mat4) == 64);

struct alignas(16) Lighting {
  Mat4 vp, light_vp;
  Point3 sun;
  float fog;
  Point3 sunlight;
  float wet;
  Point3 ambient;
  float headlights;
  Point3 overhead;
  float lamp_range;
  Point3 horizon;
  float lamp_inner;
  Point3 lamp_position;
  float lamp_outer;
  Point3 lamp_direction;
  Flag display_lighting;
  Point3 lamp_color;
  Flag shadows;
  Flag light_count, contact_count;
  alignas(16) std::array<Color, 20> light_position, light_color;
  std::array<Color, max_contact_shadows> contact_center, contact_shape,
      contact_strength;
  Point3 camera_origin;
  alignas(16) Color enhancement; // wetness, scattering, fog density, height
  float fog_ground, cascade_scale;
};
static_assert(offsetof(Lighting, light_position) == 272 &&
              offsetof(Lighting, camera_origin) == 2448 &&
              offsetof(Lighting, enhancement) == 2464 &&
              sizeof(Lighting) == 2496);

struct alignas(16) SurfaceParams {
  Color diffuse;
  Point3 specular;
  float power;
  Point3 emissive;
  float reflection;
  Color ground_region;
  Float2 slide, repeats;
  float bump, alpha_reference = cutout_reference;
  Flag layers, cutout;
  Flag blending, two_sided, receive_lamp, receive_map;
  Flag ground, use_border;
  // Explicit padding keeps byte comparisons of the material prefix stable.
  float size_fade = 1.f, padding = 0.f;
  alignas(16) Color border;
  // Additional instances append matrices directly after this one.
  Mat4 world;
};
constexpr unsigned max_surface_instances = 32;
constexpr auto surface_tail = (max_surface_instances - 1) * sizeof(Mat4);
static_assert(offsetof(SurfaceParams, layers) == 88 &&
              offsetof(SurfaceParams, size_fade) == 120 &&
              offsetof(SurfaceParams, world) == 144 &&
              sizeof(SurfaceParams) == 208);

struct alignas(16) ShadowParams {
  Mat4 transform;
  Float2 slide;
  float repeat_scale, opacity;
  Flag cutout, reverse_u, use_alpha_map, use_coverage;
  float alpha_reference = cutout_reference;
  Flag use_border;
  alignas(16) Color border;
};
static_assert(sizeof(ShadowParams) == 128);

struct alignas(16) MotionParams {
  Mat4 current_vp, previous_vp, current_world, previous_world;
  Float2 extent, slide;
  float repeat_scale, opacity, alpha_reference = cutout_reference;
  Flag cutout, reverse_u, use_alpha_map, use_coverage, use_border;
  Color border;
  Flag valid, transparent, blended, surface_flags;
  Float2 jitter;
  float size_fade = 1.f, padding = 0.f;
};
static_assert(offsetof(MotionParams, border) == 304 &&
              offsetof(MotionParams, size_fade) == 344 &&
              sizeof(MotionParams) == 352);

struct alignas(16) SkyParams {
  Mat4 moon_to_world;
  Point3 forward;
  float overcast;
  Point3 right;
  float seconds;
  Point3 up;
  float blend;
  Point3 zenith;
  float exposure;
  Point3 horizon;
  float moonlight;
  Point3 sunlight;
  float starlight;
  Point3 sun;
  Flag has_sky;
  Point3 moon;
  Flag has_sun;
  Point3 cloud_origin;
  Flag has_clouds;
  Flag solid_cloud;
  float scattering, cloud_opacity, cloud_scale;
};
static_assert(sizeof(SkyParams) == 224);

struct alignas(16) StarParams {
  Mat4 equator_to_clip;
  Float2 viewport;
  float scale;
};
static_assert(sizeof(StarParams) == 80);

struct alignas(16) ParticleParams {
  Mat4 vp;
  Point3 eye;
  float fog;
  alignas(16) Point3 right;
  alignas(16) Point3 up;
  alignas(16) Point3 horizon;
};
static_assert(sizeof(ParticleParams) == 128);

struct Sprite {
  Color center_radius, color_opacity;
  float angle, aspect;
};

struct alignas(16) FlareParams {
  Mat4 vp;
  Point3 center;
  alignas(16) Point3 right;
  alignas(16) Point3 up;
  alignas(16) Point3 light;
  Flag star;
};
static_assert(sizeof(FlareParams) == 128);

struct alignas(16) WeatherParams {
  Mat4 vp;
  Point3 eye;
  float seconds;
  Point3 vehicle_center;
  float light;
  Point3 vehicle_size;
  float aspect;
  Point3 vehicle_forward;
  float amount;
  Point3 wind;
  Flag snow;
  Flag has_sprite;
  float snow_effect, snow_size;
};
static_assert(sizeof(WeatherParams) == 160);

struct alignas(16) OverlayParams {
  Float2 origin, u, v, viewport;
  Color tint;
  Float2 extent;
  float radius;
  Flag mode;
  std::array<float, 4> panini{};
};
static_assert(sizeof(OverlayParams) == 80);
} // namespace openbus::render::diligent
