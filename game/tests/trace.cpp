#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>
#include "platform/trace_detail.hpp"
#include "platform/trace_frame.hpp"
#include <cstring>

using namespace std::chrono_literals;

[[gnu::noinline]] void trace_fast() {
  std::atomic_signal_fence(std::memory_order_seq_cst);
}

[[gnu::noinline]] void trace_leaf() {
  const auto end = std::chrono::steady_clock::now() + 2us;
  while (std::chrono::steady_clock::now() < end)
    trace_fast();
}

[[gnu::noinline]] void trace_recursive(unsigned depth) {
  if (depth)
    trace_recursive(depth - 1);
  trace_leaf();
}

[[gnu::noinline]] void trace_throw() {
  trace_leaf();
  throw 42;
}

[[gnu::noinline]] void trace_worker() {
  for (int i = 0; i < 1100; ++i)
    trace_leaf();
  trace_recursive(3);
  for (int i = 0; i < 2100; ++i) {
    try {
      trace_throw();
    } catch (int) {
      trace_leaf();
    }
  }
}

[[gnu::noinline]] OPENBUS_TRACE_LEAF void trace_excluded_leaf() {
  const auto end = std::chrono::steady_clock::now() + 10us;
  while (std::chrono::steady_clock::now() < end)
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

[[gnu::noinline]] void trace_utility_child() {
  std::this_thread::sleep_for(1ms);
}

// Stand in for outlined library code even on compilers that omit std headers.
namespace Concurrency {
[[gnu::noinline]] void trace_utility() { trace_utility_child(); }
}

namespace trace_labels {
template<class T> [[gnu::noinline]] decltype(auto) trace_decltype(T value) {
  std::this_thread::sleep_for(1ms);
  return value;
}
struct Value {};
template<class T> [[gnu::noinline]] int operator<<(Value, T value) {
  std::this_thread::sleep_for(1ms);
  return value;
}
}

[[gnu::noinline]] int trace_utility_parent() {
  Concurrency::trace_utility();
  return trace_labels::trace_decltype(3) + (trace_labels::Value{} << 4);
}

[[gnu::noinline]] void trace_label_scope() {
  struct Local {
    [[gnu::noinline]] void operator()() const {
      const auto end = std::chrono::steady_clock::now() + 10us;
      while (std::chrono::steady_clock::now() < end)
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
  };
  Local{}();
  const auto lambda = [](auto duration) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(duration);
    while (std::chrono::steady_clock::now() < end)
      std::atomic_signal_fence(std::memory_order_seq_cst);
  };
  lambda(10);
}

[[gnu::noinline]] void trace_sample_main() { trace_leaf(); }
[[gnu::noinline]] void trace_sample_worker() { trace_leaf(); }
[[gnu::noinline]] void trace_outside_frame() { trace_leaf(); }
[[gnu::noinline]] void trace_cross_boundary(bool outer) {
  trace_leaf();
  openbus::trace::end_frame(outer);
}

[[gnu::noinline]] void trace_repeated() {
  const auto end = std::chrono::steady_clock::now() + 3us;
  while (std::chrono::steady_clock::now() < end)
    std::atomic_signal_fence(std::memory_order_seq_cst);
}
[[gnu::noinline]] void trace_slow_repeated() {
  const auto end = std::chrono::steady_clock::now() + 150us;
  while (std::chrono::steady_clock::now() < end)
    std::atomic_signal_fence(std::memory_order_seq_cst);
}
[[gnu::noinline]] void trace_repeat_work() {
  for (int i = 0; i < 32; ++i) trace_repeated();
  for (int i = 0; i < 6; ++i) trace_slow_repeated();
}

int main(int argc, char **argv) {
  // Exercise the C++ file-stream locale before the late trace finalizer runs.
  // The symbol reader must remain usable after runtime locale teardown.
  {
    std::ifstream executable(argv[0], std::ios::binary);
    if (executable.get() == std::char_traits<char>::eof())
      return 1;
  }
  if (argc > 1 && std::strcmp(argv[1], "repeat") == 0) {
    for (int i = 0; i < 2; ++i) {
      openbus::trace::FrameScope frame;
      std::thread worker(trace_repeat_work);
      trace_repeat_work();
      worker.join();
    }
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "sampling") == 0) {
    trace_outside_frame();
    for (int i = 0; i < 6; ++i) {
      openbus::trace::FrameScope frame;
      {
        openbus::trace::FrameScope nested;
        trace_sample_main();
      }
      std::thread worker(trace_sample_worker);
      worker.join();
    }
    trace_outside_frame();
    const bool outer = openbus::trace::begin_frame();
    trace_cross_boundary(outer);
    return 0;
  }
  trace_excluded_leaf();
  if (trace_utility_parent() != 7)
    return 2;
  trace_label_scope();
  std::thread first(trace_worker);
  std::thread second(trace_worker);
  trace_worker();
  first.join();
  second.join();
}
