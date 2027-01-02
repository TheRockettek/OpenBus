#pragma once

namespace openbus::render {

// Optional world effects. A zero strength disables the corresponding effect.
struct PhotoFilter {
  bool enabled = false;
  float gain = 1, contrast = 1, saturation = 1, brightness = 0;
  float warmth = 0, tint = 0, shadows = 0, highlights = 0;
  float focus = 0, distance = 12, near_start = 1, near_end = 8;
  float far_start = 16, far_end = 60, near_blur = 12, far_blur = 12;
  float coc = 0, blades = 7, roundness = 1, clipping = 0, anamorphism = 0;
  float motion = 0, minimum = 1, maximum = 64, tolerance = .05f;
  float vignette = 0, smoothness = .5f, shape = 1, center_x = .5f, center_y = .5f;
  float red = 0, green = 0, blue = 0;
  float grain = 0, response = .5f, grain_type = 0, crop = 1;
  bool operator==(const PhotoFilter &) const = default;
};

struct GraphicsEffects {
  bool hdr = false;
  float exposure = 0, bloom = 0, bloom_threshold = .8f, bloom_radius = 4;
  float wetness = 0, scattering = 0, height_fog = 0, fog_height = 30;
  float snow = 0, snow_size = 1;
  bool cascades = false;
  float cascade_extent = 24;
  float taa = 0, ao = 0, ao_radius = 1.5f, screen_wetness = 0,
        reflection_range = 18;
  float gi = 0, gi_radius = 3, auto_exposure = 0, exposure_speed = 1.5f;
  bool smaa = false;
  float smaa_threshold = .1f;
  int smaa_steps = 16;
  float panini = 0, panini_squeeze = .5f;
  int scenery_lod = 0; // Vanilla, Conservative, Balanced, Aggressive
  PhotoFilter photo{};
  bool screen_space() const {
    return photo.enabled || taa > 0 || ao > 0 || screen_wetness > 0 || gi > 0;
  }
  bool operator==(const GraphicsEffects &) const = default;
};

} // namespace openbus::render
