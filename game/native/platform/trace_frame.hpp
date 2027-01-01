#pragma once

namespace openbus::trace {
#ifdef OPENBUS_TRACE_FRAMES
// Frame scopes are entered on the desktop thread. Nested scopes share the
// enclosing frame; worker threads follow the same capture window.
bool begin_frame() noexcept __attribute__((no_instrument_function));
void end_frame(bool outer) noexcept __attribute__((no_instrument_function));
class FrameScope {
public:
  FrameScope() noexcept __attribute__((no_instrument_function)) : outer_(begin_frame()) {}
  ~FrameScope() __attribute__((no_instrument_function)) { end_frame(outer_); }
  FrameScope(const FrameScope &) = delete;
  FrameScope &operator=(const FrameScope &) = delete;
private:
  bool outer_;
};
#else
class FrameScope {};
#endif
}
