#pragma once

namespace openbus::render {

// Optional world effects. A zero strength disables the corresponding effect.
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
  bool screen_space() const {
    return taa > 0 || ao > 0 || screen_wetness > 0 || gi > 0;
  }
  bool operator==(const GraphicsEffects &) const = default;
};

} // namespace openbus::render
