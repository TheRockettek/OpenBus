#pragma once

#include <cstdint>
#include <span>

namespace openbus::platform {
struct CacheDomain {
  std::uint64_t processors;
  std::uint32_t bytes;
  unsigned cores;
};

// Prefer an asymmetric L3 only when the frame workers can share at least
// six physical cores. An existing processor restriction takes precedence.
constexpr std::uint64_t frame_cache(std::span<const CacheDomain> caches,
                                    std::uint64_t allowed, std::uint64_t system) {
  if (allowed != system)
    return 0;
  CacheDomain best{};
  std::uint32_t next{};
  for (const auto &cache : caches) {
    if (cache.bytes > best.bytes) {
      next = best.bytes;
      best = cache;
    } else if (cache.bytes > next)
      next = cache.bytes;
  }
  return next && best.bytes >= 2ULL * next && best.cores >= 6 &&
                 (best.processors & allowed) == best.processors
             ? best.processors
             : 0;
}

// Select a shared last-level cache only for the lifetime of a frame thread.
// Unsupported hosts and explicit CPU assignments keep the system policy.
class FrameThread {
  bool selected{};
  [[maybe_unused]] bool host{};

public:
  enum class Role { Worker, Host };
  explicit FrameThread(Role role = Role::Worker) noexcept;
  ~FrameThread();
  FrameThread(const FrameThread &) = delete;
  FrameThread &operator=(const FrameThread &) = delete;
  bool active() const { return selected; }
};
} // namespace openbus::platform
