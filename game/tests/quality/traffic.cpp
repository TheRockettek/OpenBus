#include "world/traffic.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace openbus;
using namespace openbus::world;

namespace {
struct Scenario {
  const char *name;
  unsigned cars, people;
  float spacing;
  bool crossings;
  unsigned buses{}, trains{};
};

// Fixed road lengths keep the sampled geometry comparable at different
// densities. Long empty stretches exercise the wide-area spatial index.
Tile grid(const Scenario &s) {
  Tile tile;
  for (int i = -8; i <= 8; ++i) {
    const float x = static_cast<float>(i) * s.spacing;
    for (int axis = 0; axis < 2; ++axis)
      for (int kind = 0; kind < 2; ++kind) {
        Path lane;
        lane.object_id = 1;
        lane.index = static_cast<int>(tile.paths.size());
        lane.spline = !s.crossings;
        lane.kind = kind;
        lane.width = kind ? 1.5f : 3.4f;
        lane.direction = kind ? 2 : i & 1;
        const float offset = x + (kind ? 4.f : 0.f);
        const float extent = std::max(350.f, s.spacing * 9);
        for (int j = -20; j <= 20; ++j) {
          const float along = extent * static_cast<float>(j) / 20.f;
          lane.points.push_back(axis ? Point3{along, 0, offset}
                                     : Point3{offset, 0, along});
        }
        tile.paths.push_back(std::move(lane));
      }
  }
  return tile;
}

// Publish moving service footprints before the measured step. This includes
// the same collision and following work as an installed timetable without
// charging route lookup or vehicle construction to the civilian solver.
void services(Traffic &traffic, const Scenario &s, unsigned tick,
              std::vector<Agent> &buses, std::vector<Agent> &rail) {
  const float seconds = .02f * static_cast<float>(tick);
  for (unsigned i = 0; i < s.buses; ++i) {
    auto &bus = buses[i];
    bus.id = 100000 + i;
    bus.kind = 2;
    bus.speed = 5.f + static_cast<float>(i % 5);
    bus.length = 12;
    bus.width = 2.5f;
    const auto lane = static_cast<int>(i % 16) - 8;
    const float x = static_cast<float>(lane) * s.spacing;
    const float z = bus.speed * seconds - 130.f +
                    15.f * static_cast<float>(i % 7) + (i >= 16 ? 155.f : 0.f);
    bus.transform = Mat4::translation({x, 0, (lane & 1) ? -z : z});
    if (lane & 1)
      bus.transform = bus.transform * Mat4::scale({-1, 1, -1});
  }
  for (unsigned i = 0; i < s.trains; ++i) {
    const float z =
        (static_cast<float>(i) - .5f * static_cast<float>(s.trains - 1)) *
            s.spacing * 3 +
        9;
    for (unsigned j = 0; j < 8; ++j) {
      auto &car = rail[i * 8 + j];
      car.id = 200000 + i * 8 + j;
      car.kind = 3;
      car.speed = 13;
      car.length = 18;
      car.width = 3;
      const float x = car.speed * seconds - 30.f - 19.f * static_cast<float>(j);
      car.transform =
          Mat4::translation({x, 0, z}) * Mat4::rotation({0, 1, 0}, 1.57079633f);
    }
  }
  traffic.set_buses(buses);
  traffic.set_rail(rail, {});
}

// Hash each published sample field explicitly. Never include padding or
// clocks. Compare signatures within a toolchain and seeded scenario.
void record(std::uint64_t &signature, const Agent &a) {
  const auto mix = [&](std::uint64_t value) {
    signature = (signature ^ value) * 1099511628211ull;
  };
  mix(a.id);
  mix(a.object_id);
  mix(static_cast<unsigned>(a.path));
  mix(static_cast<unsigned>(a.blinker));
  mix(a.stopped);
  if (a.braking)
    mix(1);
  mix(a.priority_warning);
  mix(std::bit_cast<std::uint32_t>(a.speed));
  mix(std::bit_cast<std::uint32_t>(a.horn_distance));
  mix(std::bit_cast<std::uint64_t>(a.travelled));
  for (auto value : a.transform.m)
    mix(std::bit_cast<std::uint32_t>(value));
}

std::uint64_t measure(const Scenario &s, bool parallel, unsigned ticks,
                      TrafficModel model, unsigned interval) {
  Traffic traffic(17);
  traffic.set_model(model);
  traffic.set_update_interval(interval);
  traffic.set_parallel_preparation(parallel);
  traffic.add(grid(s), {});
  const auto player = Mat4::translation({0, 0, 50});
  traffic.step(0, player);
  const float radius = std::max(240.f, 8 * s.spacing);
  std::vector<double> samples;
  std::vector<Agent> buses(s.buses), rail(s.trains * 8);
  std::size_t actors = 0, stops = 0, slowing = 0;
  double speeds = 0;
  std::uint64_t signature = 14695981039346656037ull;
  constexpr auto warmup = 25u;
  for (unsigned i = 0; i < ticks + warmup; ++i) {
    if (s.buses || s.trains)
      services(traffic, s, i, buses, rail);
    if (i % 150 == 0)
      traffic.spawn(s.cars, s.people, {}, radius);
    const auto start = std::chrono::steady_clock::now();
    traffic.step(.02f, player);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (i < warmup)
      continue;
    samples.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
    if (traffic.agents().size() < (s.cars + s.people) / 2)
      throw std::runtime_error("insufficient traffic for benchmark");
    for (const auto &a : traffic.agents()) {
      if (!std::isfinite(a.speed + a.travelled) || a.speed < 0)
        throw std::runtime_error("invalid traffic motion");
      record(signature, a);
      if (a.kind == 0) {
        ++actors;
        speeds += a.speed;
        stops += a.stopped ? 1u : 0u;
        slowing += a.braking && !a.stopped ? 1u : 0u;
      }
    }
  }
  if (!actors || speeds <= 0)
    throw std::runtime_error("no moving vehicles");
  std::ranges::sort(samples);
  std::cout << s.name << ',' << parallel << ',' << ticks << ',' << actors
            << ',' << stops << ',' << speeds / static_cast<double>(actors)
            << ',' << signature << ',' << samples[(ticks - 1) / 2] << ','
            << samples[(95 * ticks + 99) / 100 - 1] << ','
            << (model == TrafficModel::Vanilla ? "vanilla" : "adaptive")
            << ',' << interval << ',' << slowing << ',' << buses.size()
            << ',' << rail.size() << '\n';
  return signature;
}
} // namespace

int main(int argc, char **argv) try {
  bool verify = false;
  TrafficModel model = TrafficModel::Vanilla;
  unsigned interval = 1;
  for (int i = 1; i < argc; ++i) {
    const std::string_view option(argv[i]);
    if (option == "--verify")
      verify = true;
    else if (option == "--adaptive")
      model = TrafficModel::Adaptive;
    else if (option == "--half-rate")
      interval = 2;
    else
      throw std::invalid_argument("usage: traffic-benchmark [--verify] [--adaptive] [--half-rate]");
  }
  std::cout << "case,parallel,ticks,car_samples,stopped,mean_car_mps,signature,"
               "p50_ms,p95_ms,model,interval,braking,buses,rail_cars\n";
  for (const auto &s : {Scenario{"junctions", 100, 100, 28, true},
                        Scenario{"station", 100, 100, 28, true, 4, 1},
                        Scenario{"crowd", 500, 500, 22, false},
                        Scenario{"interchange", 500, 500, 22, false, 32, 3},
                        Scenario{"sparse", 200, 100, 240, false}}) {
    const auto steps = verify ? 40u : 800u;
    const auto serial = measure(s, false, steps, model, interval);
    if (serial != measure(s, true, steps, model, interval))
      throw std::runtime_error("parallel traffic changed the trajectory");
  }
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
