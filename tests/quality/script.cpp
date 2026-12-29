#include "omsi.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <iostream>
#include <stdexcept>

using namespace openbus;

namespace {
// Keep the instruction mix and number of independent channels fixed. The
// first workload stresses stack traffic, the second adds calls and branches.
Program dashboard(bool controls) {
  Program program;
  std::string frame = "{frame}\n";
  for (unsigned i = 0; i < 192; ++i) {
    const auto name = "gauge_" + std::to_string(i);
    frame += "(L.L." + name + ") (L.S.timegap) 0.5 * + 64 % s0 ";
    if (controls)
      frame += "(M.L.switch) (M.V.sample) ";
    else
      frame += "0.8 * 1 + 0 max 40 min 2 / 1.5 + ";
    frame += "(S.L." + name + ") l0 20 > (S.L.warning)\n";
  }
  frame += "{end}\n{macro:switch}\n12 > {if} l0 4 - {else} l0 2 + {endif}\n"
           "0.9 * 1 + 0 max 40 min\n{end}";
  program.add_script(frame, "dashboard");
  return program;
}

struct Result {
  Machine vm;
  std::uint64_t signature = 14695981039346656037ull;
};

Result sample(const Program &program, std::string_view name, bool indexed, unsigned count) {
  using Clock = std::chrono::steady_clock;
  Result result;
  auto &vm = result.vm;
  if (indexed)
    vm.locals.enable_index();
  vm.system["timegap"] = 1.f / 60;
  vm.callback = [](std::string_view key, Machine &machine) {
    if (key != "sample")
      return false;
    machine.locals["feedback"] = machine.stack[0];
    return true;
  };
  std::vector<double> elapsed;
  elapsed.reserve(count);
  constexpr unsigned warmup = 8;
  for (unsigned i = 0; i < count + warmup; ++i) {
    const auto start = Clock::now();
    vm.run(program, "frame");
    const auto end = Clock::now();
    if (i >= warmup)
      elapsed.push_back(std::chrono::duration<double, std::milli>(end - start).count());
    for (const float v : vm.stack)
      result.signature = (result.signature ^ std::bit_cast<std::uint32_t>(v)) * 1099511628211ull;
  }
  if (!vm.unhandled.empty() || !vm.locals.contains("gauge_191") || vm.executed < count * 192u)
    throw std::runtime_error("incomplete script workload");
  std::ranges::sort(elapsed);
  std::cout << name << ',' << indexed << ',' << count << ',' << vm.executed << ','
            << result.signature << ',' << elapsed[(count - 1) / 2] << ','
            << elapsed[(95 * count + 99) / 100 - 1] << '\n';
  return result;
}
} // namespace

int main(int argc, char **argv) try {
  const bool verify = argc == 2 && std::string_view(argv[1]) == "--verify";
  if (!verify && argc != 1)
    throw std::invalid_argument("usage: script-benchmark [--verify]");
  const unsigned count = verify ? 32 : 1200;
  std::cout << "case,indexed,samples,instructions,signature,p50_ms,p95_ms\n";
  for (const bool controls : {false, true}) {
    const auto program = dashboard(controls);
    const auto name = controls ? "controls" : "arithmetic";
    const auto plain = sample(program, name, false, count);
    const auto hot = sample(program, name, true, count);
    const auto &a = plain.vm, &b = hot.vm;
    if (a.stack != b.stack || a.cache != b.cache || a.locals != b.locals ||
        a.executed != b.executed || plain.signature != hot.signature)
      throw std::runtime_error("indexed script execution diverged");
  }
  return 0;
} catch (const std::exception &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
