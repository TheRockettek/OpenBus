#pragma once

#include <algorithm>

namespace openbus::app {
// The desktop thread publishes one preference for both drawing and hit testing.
inline thread_local float interface_scale = 1.f;
inline void set_interface_scale(int percent) {
    interface_scale = static_cast<float>(std::clamp(percent, 75, 150)) / 100.f;
}
} // namespace openbus::app
