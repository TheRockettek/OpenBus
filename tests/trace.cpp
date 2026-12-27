#include <atomic>
#include <chrono>
#include <thread>
#include "platform/trace_detail.hpp"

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

int main() {
  trace_excluded_leaf();
  trace_label_scope();
  std::thread first(trace_worker);
  std::thread second(trace_worker);
  trace_worker();
  first.join();
  second.join();
}
