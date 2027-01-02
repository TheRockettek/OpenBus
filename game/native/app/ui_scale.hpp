#pragma once

#include <algorithm>

namespace openbus::app {
// Drawing and input use the same drawable dimensions, including after a resize.
inline thread_local int interface_scale_percent = 0;
inline void set_interface_scale(int percent) {
    interface_scale_percent = percent == 0 ? 0 : std::clamp(percent, 50, 150);
}

// Offset the base layout's growth above 1080p. Round the ratio to a
// whole percentage so Auto matches the equivalent manual setting.
inline int automatic_interface_scale(int width, int height) {
    const int lines = std::clamp(std::min(width, height), 1080, 2160);
    return (1080 * 100 + lines / 2) / lines;
}
inline float interface_scale(int width, int height) {
    const int percent = interface_scale_percent ? interface_scale_percent
                                               : automatic_interface_scale(width, height);
    return static_cast<float>(percent) / 100.f;
}
} // namespace openbus::app
