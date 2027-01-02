#pragma once

#include "camera.hpp"

namespace openbus::app {

// Local to one camera session. Only explicit weather/clock changes and
// running fixed ticks outlive the return to the original driving view.
struct PhotoMode {
  std::optional<Cameras> previous;
  render::PhotoFilter filter;
  Atmosphere weather;
  float sensor = 6, width = 54.12f, height = 25.58f, iso = 800, shutter = .02f;
  float gate = 2, collision = 1, focal = 35, shift_x = 0, shift_y = 0,
        aperture = 4;
  float roll = 0, curve_min = 2, curve_max = 11, exposure = 0;
  float bloom = 0, threshold = .8f, scatter = 4, panini = 0, squeeze = .5f;
  float opacity = 1, cloud_scale = 1, scattering = 0, fog = 0;
  float clock = 0, speed = 0, travel = 1;
  float resolution = 0, player_driver = 1;
  int output_height() const;
  bool hidden = false, grid = false, capture = false;
  std::string status, entry;
  int page = 0, row = 0;

  void open(Session &, Cameras &);
  void close(Cameras &);
  void apply(render::Frame &) const;
  void draw(render::Frame &, const Session &) const;
  void move(int pages, int rows);
  void adjust(Session &, float direction);
  void commit(Session &);
  void click(Session &, float x, float y, int w, int h);
  void wheel(Session &, float x, float y, int w, int h, float delta,
             float step);
  void drag(Session &, float x, float step);
  void release_pointer();
  void fly(Cameras &, const Session &, Point3, float, bool);
  void focus_bus(const Session &, const Cameras &);

private:
  struct Drag {
    float origin, pixels, initial, step;
    int steps = 0;
    float offset = 0;
  };
  std::optional<Drag> dragging;
  float wheel_remainder = 0;
  std::shared_ptr<world::CollisionIndex> scenery;
  std::size_t revision{};
  struct Field {
    std::string_view name;
    float &value;
    float low, high, step;
    std::span<const char *const> choices{};
  };
  std::vector<Field> fields();
  void change(Session &, float value);
};
} // namespace openbus::app
