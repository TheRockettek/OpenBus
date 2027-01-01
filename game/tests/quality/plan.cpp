#include "render/plan.hpp"

#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace openbus;
using namespace openbus::render;

// Repeated placements, long roads with adjacent materials, glass and
// moving actors exercise view selection without a GPU or installed content.
std::shared_ptr<Mesh> model(unsigned sections, float width) {
  auto mesh = std::make_shared<Mesh>();
  mesh->materials.emplace_back().texture = "road";
  mesh->materials.emplace_back().texture = "glass";
  mesh->materials.back().blend = true;
  for (unsigned i = 0; i < sections; ++i) {
    const float x = width * (float(i) / float(sections) - .5f);
    const float end = x + width / float(sections);
    const auto start = static_cast<std::uint32_t>(mesh->vertices.size());
    mesh->vertices.push_back({{x, 0, 0}, {0, 0, -1}});
    mesh->vertices.push_back({{x, 5, 0}, {0, 0, -1}});
    mesh->vertices.push_back({{end, 0, 0}, {0, 0, -1}});
    mesh->indices.insert(mesh->indices.end(), {start, start + 1, start + 2});
    mesh->parts.push_back({start, 3, i % 5 == 3 ? 1u : 0u});
  }
  return mesh;
}

constexpr std::size_t buildings = 8192, actors = 400;
void populate(Frame &frame) {
  frame.width = 1366;
  frame.height = 768;
  frame.camera.aspect = float(frame.width) / float(frame.height);
  frame.environment.shadows = true;
  frame.mirror_min_pixels = 1;
  frame.mirrors = {{":mirror/0", {}, 256, 256}, {":mirror/1", {}, 512, 512}};
  const auto wall = model(1, 4), block = model(5, 10), road = model(12, 90);
  frame.draws.reserve(buildings + actors);
  for (std::size_t i = 0; i < buildings + actors; ++i) {
    auto &draw = frame.draws.emplace_back();
    const bool mobile = i >= buildings;
    const bool long_road = !mobile && i % 13 == 0;
    draw.mesh = long_road ? road : i % 4 == 1 ? block : wall;
    draw.source.layer = mobile ? Layer::Cars : long_road ? Layer::Roads : Layer::Scenery;
    draw.stage = mobile ? RenderStage::Vehicles
                        : long_road ? RenderStage::Splines : RenderStage::Scenery2;
    const Point3 origin{(float(i * 127 % 997) - 498) * .6f, 0,
                        (float(i * 51 % 859) - 429) * .9f};
    draw.world = Mat4::translation(origin);
    if (!long_road)
      draw.model_origin = origin;
  }
}

// Include packet identity, grouped ranges, blend order and shadow casters.
// Pointers, padding and machine-dependent wall times never enter the signature.
struct Result {
  std::uint64_t signature = 14695981039346656037ull;
  std::size_t main{}, reflected{}, casters{};
  bool operator==(const Result &) const = default;

  void record(const Frame &frame, const Plan &plan) {
    auto mix = [&](std::uint64_t value) {
      signature = (signature ^ value) * 1099511628211ull;
    };
    auto packet = [&](const Packet &p) {
      mix(static_cast<std::size_t>(p.draw - frame.draws.data()));
      mix(p.part->first_index);
      mix(p.part->index_count);
      mix(p.part->material);
      mix(std::bit_cast<std::uint32_t>(p.distance));
    };
    auto view = [&](const ViewPlan &v) {
      mix(v.updated);
      mix(v.visible);
      mix(v.culled);
      mix(v.triangles);
      for (const auto &pass : v.passes) {
        mix(static_cast<unsigned>(pass.stage));
        mix(pass.blend);
        mix(pass.count);
        for (const auto &p : v.packets(pass))
          packet(p);
      }
      return v.opaque.size() + v.transparent.size();
    };
    main += view(plan.main);
    for (const auto &mirror : plan.mirrors)
      reflected += view(mirror);
    casters += plan.casters.size();
    mix(plan.casters.size());
    for (const auto &p : plan.casters)
      packet(p);
  }
};

struct Scenario {
  const char *name;
  bool moving{}, stagger{}, stream{}, interleaved{}, daylight{}, sway{}, narrow{}, wide{}, settling{};
};
Result measure(Scenario mode, bool reuse, unsigned frames, bool early = false) {
  using Clock = std::chrono::steady_clock;
  Frame f;
  populate(f);
  if (mode.wide) {
    // The convex mirror can dominate packet ordering while the driver
    // faces a relatively empty street. Include opaque runs and glass.
    const auto facade = model(8, 14);
    for (std::size_t i = 0; i < buildings; ++i) {
      auto &d = f.draws[i];
      if (i % 3)
        d.mesh = facade;
      if (i % 6) {
        d.world.m[14] = -std::abs(d.world.m[14]) - 12.f;
        d.model_origin = d.world.point({});
      }
    }
    f.mirrors[0].camera.vertical_fov = 120;
    f.mirrors[1].camera.vertical_fov = 32;
  }
  Planner planner;
  std::vector<double> elapsed;
  Result result;
  constexpr unsigned warmup = 8;
  for (unsigned i = 0; i < warmup + frames; ++i) {
    const float t = float(i);
    // Even tiny movements must refresh exact packet distances. A changing
    // light direction alone should leave a stationary colour view intact.
    const float sway = mode.sway ? .00035f * std::sin(.07f * t) : 0.f;
    // After a few identical frames, change just the height. Static arrays
    // may stay in order, but moving groups and every distance remain live.
    const float height = mode.settling ? float(i / 5 % 3) * .002f : sway;
    const Point3 eye{0, 2 + height, mode.moving ? t * .1f : 0.f};
    if (mode.daylight)
      f.environment.sun = normalized({std::sin(.009f * t), .6f, std::cos(.009f * t)});
    f.camera.position = eye;
    f.camera.forward = {mode.moving ? std::sin(.01f * t) * .45f : 0.f, 0, 1};
    for (std::size_t j = 0; j < f.mirrors.size(); ++j) {
      auto &mirror = f.mirrors[j].camera;
      mirror.position = eye;
      if (mode.narrow) {
        mirror.position.z += .1f * t;
        mirror.vertical_fov = 12;
      }
      mirror.forward = {j ? .45f : -.45f, 0, -1};
      if (mode.wide)
        mirror.forward.x += .12f * std::sin(.009f * t);
    }
    for (std::size_t j = buildings; j < f.draws.size(); ++j) {
      auto &d = f.draws[j];
      d.world.m[12] = float(j % 13) * 4 - 24 + .05f * t;
      if (mode.interleaved) {
        d.stage = j % 3 ? RenderStage::Scenery2 : RenderStage::Splines;
        d.world.m[14] = 12 + std::fmod(float(j % 83) * 4 + .31f * t, 300.f);
      }
      d.model_origin = d.world.point({});
    }
    if (!i || (mode.stream && i % 12 == 0)) {
      f.draws[i % buildings].world.m[14] += 25;
      if (reuse)
        f.static_prefix = std::make_shared<const Frame::StaticPrefix>(
            &f, f.draws.data(), buildings);
    }
    const std::array<std::uint8_t, 2> updates{
        std::uint8_t(!mode.stagger || !(i % 2)), std::uint8_t(!mode.stagger || i % 2)};
    const auto begin = Clock::now();
    const auto &plan = early ? planner.prepare_world(f, updates, [](auto) {}, [](auto) {})
                             : planner.prepare(f, updates);
    const auto end = Clock::now();
    if (i >= warmup) {
      elapsed.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
      result.record(f, plan);
    }
  }
  if (!result.main || !result.reflected || !result.casters)
    throw std::runtime_error("incomplete planner workload");
  std::ranges::sort(elapsed);
  std::cout << mode.name << ',' << reuse << ',' << early << ',' << frames << ',' << result.main
            << ',' << result.reflected << ',' << result.casters << ',' << result.signature
            << ',' << elapsed[(50 * frames - 1) / 100] << ',' << elapsed[(95 * frames - 1) / 100] << '\n';
  return result;
}
} // namespace

int main(int argc, char **argv) try {
  const bool verify = argc == 2 && std::string_view(argv[1]) == "--verify";
  if (argc != 1 && !verify)
    throw std::invalid_argument("usage: plan-benchmark [--verify]");
  std::cout << "case,reuse,early,frames,primary,reflected,casters,signature,p50_ms,p95_ms\n";
  for (const auto &s : {Scenario{.name="fixed"},
                        Scenario{.name="daylight", .stagger=true, .daylight=true},
                        Scenario{.name="sway", .stagger=true, .sway=true},
                        Scenario{.name="settling", .interleaved=true, .settling=true},
                        Scenario{.name="narrow", .stagger=true, .narrow=true},
                        Scenario{.name="wide", .moving=true, .daylight=true, .wide=true},
                        Scenario{.name="interleaved", .stagger=true, .interleaved=true},
                        Scenario{.name="driving", .moving=true, .stagger=true},
                        Scenario{.name="streaming", .moving=true, .stream=true}}) {
    const auto frames = verify ? 18u : 600u;
    const auto reference = measure(s, false, frames);
    if (measure(s, true, frames) != reference)
      throw std::runtime_error("retained scene changed the planned workload");
    if (measure(s, true, frames, true) != reference)
      throw std::runtime_error("early shadow planning changed the planned workload");
  }
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
