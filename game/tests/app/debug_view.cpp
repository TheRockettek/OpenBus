#include "app/debug_view.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::app;

void check(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}

void panels() {
  FrameHistory history;
  std::uint64_t stamp = 1;
  history.observe(stamp);
  for (std::uint64_t i = 1; i <= 140; ++i) {
    stamp += i * 1000000;
    history.observe(stamp);
  }
  auto [median, p95, peak] = history.summary();
  check(median == 80 && p95 == 134 && peak == 140,
        "wrapped frame distribution");

  render::Stats stats{15, 70, 105, 12345, 30, 48, 0, 1, 3000};
  DebugView::Readings data{
      history, stats, true, 100, 50, 200, {"Running", 0, 9, 9}};
  render::Frame frame;
  frame.width = 1366;
  frame.height = 768;
  frame.mirrors.push_back({":mirror/0", {}, 128, 128});
  frame.mirrors.push_back({":mirror/1", {}, 128, 128});
  const auto verify = [&](std::size_t mirrors) {
    const auto &mesh = frame.ui.mesh;
    check(mesh && !mesh->indices.empty(), "missing diagnostic geometry");
    mesh->validate(frame.width, frame.height);
    std::size_t images = 0, glyphs = 0;
    for (const auto &batch : mesh->batches) {
      if (batch.atlas) {
        render::validate(*batch.atlas);
        ++glyphs;
      } else {
        check(batch.image == frame.mirrors.at(images++).texture,
              "mirror order");
      }
    }
    check(images == mirrors && glyphs, "diagnostic batches");
  };
  std::shared_ptr<const render::OverlayMesh> held;
  std::vector<std::uint8_t> pixels;
  {
    DebugView view;
    view.draw(frame, data);
    verify(2);
    held = frame.ui.mesh;
    pixels = held->batches.front().atlas->rgba;
    history.visible = true;
    for (int i = 0; i < 24; ++i) {
      frame.ui.mesh.reset();
      frame.width = i % 2 ? 480 : 3840;
      frame.height = i % 2 ? 270 : 2160;
      data.stats = (i % 3) == 0;
      view.draw(frame, data);
      verify(data.stats ? 2 : 0);
      check(frame.ui.mesh != held, "published drawing was modified");
    }
  }
  held->validate(1366, 768);
  check(held->batches.front().atlas->rgba == pixels,
        "published atlas was modified");
}

struct Query final : render::RenderTimer {
  mutable bool busy{};
  bool ended{};
  std::uint64_t result{};
  void begin() override {
    check(!busy, "query reused before completion");
    busy = true;
    ended = false;
    result = 0;
  }
  void end() override {
    check(busy && !ended, "unmatched GPU query");
    ended = true;
  }
  bool ready() const override { return ended && result; }
  std::uint64_t elapsed_ns() const override {
    check(ready(), "read would block the driver");
    busy = false;
    return result;
  }
};

struct Device final : render::Device {
  std::vector<Query *> timers;
  bool enabled = true;
  std::unique_ptr<render::RenderTimer> timer() override {
    if (!enabled)
      return {};
    auto query = std::make_unique<Query>();
    timers.push_back(query.get());
    return query;
  }
  render::Stats render(const render::Frame &) override { return {}; }
  Image capture() const override { return {}; }
  void present() override {}
  std::string adapter() const override { return {}; }
  void reset_cache() override {}
};

void measurements() {
  Device device;
  DebugView view;
  const auto frame = [&](std::uint64_t n) {
    view.begin(device, 100 * n);
    view.submitted();
    view.presented(101 * n);
  };
  for (unsigned i = 1; i < 12; ++i)
    frame(i);
  check(device.timers.size() == 6 && !view.latest().host_ns,
        "unbounded timing queries");
  device.timers[4]->result = 2000;
  frame(12);
  check(view.latest().host_ns == 5 && view.latest().graphics_ns == 2000,
        "unpaired results");
  device.timers[0]->result = 1000;
  frame(13);
  check(view.latest().host_ns == 5 && view.latest().graphics_ns == 2000,
        "stale GPU result");
  device.timers[4]->result = 3000;
  frame(14);
  check(view.latest().host_ns == 12 && view.latest().graphics_ns == 3000,
        "recycled query");

  device.enabled = false;
  DebugView host;
  host.begin(device, 100);
  host.submitted();
  host.presented(300);
  check(host.latest().host_ns == 200 && !host.latest().graphics_ns,
        "host timing without GPU timer");
}
} // namespace

int main() try {
  panels();
  measurements();
  std::cout
      << "Diagnostics, clipping, snapshots and asynchronous timing passed\n";
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
