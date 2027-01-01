#pragma once

#include <map>
#include <span>
#include <string>
#include <string_view>

namespace openbus::app {

// Keep SDL out of presentation. Input resolves overrides only on profile
// changes.
struct ControlHints {
  struct Shortcut {
    std::string_view action, primary, alternate{}, third{};
    int shift = 0;
  };
  static std::span<const Shortcut> defaults();
  std::map<std::string_view, std::string> labels;
  ControlHints();
  std::string format(std::string_view pattern) const;
};
} // namespace openbus::app
