#pragma once

#include "interface.hpp"

namespace openbus::app {

// An optional passive desktop overlay. The device must outlive this view.
// The chart samples interactive frames only, never benchmark query scopes.
class DebugView {
public:
  struct Readings {
    const FrameHistory &history;
    const render::Stats &last;
    bool stats;
    float fps;
    int tick;
    std::size_t agents;
    EngineReadings engine;
    bool services{};
  };
  struct Sample {
    std::uint64_t host_ns{}, graphics_ns{};
  };

  DebugView();
  ~DebugView();
  void draw(render::Frame &frame, const Readings &readings);
  void begin(render::Device &device, std::uint64_t start_ns);
  void submitted();
  void presented(std::uint64_t now_ns);
  Sample latest() const;

private:
  struct Impl;
  std::unique_ptr<Impl> data;
};
} // namespace openbus::app
