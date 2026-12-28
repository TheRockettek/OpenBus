# Purpose

Operating-system services for the shared C++ simulator.

## Ownership

Owns native/platform/ and platform-specific filesystem, environment, process arguments, local time behavior and native window interoperation.

## Local Contracts

Keep Windows and Linux semantics aligned for root containment, temporary files, exclusive publication, file locks and Unicode paths. Preserve the original file when validation or publication fails.

- `trace.cpp` owns the uninstrumented function tracing runtime. Buffer complete calls per thread, filter durations below 1 µs before buffering, and defer JSON and symbol processing until shutdown where possible. Use `OPENBUS_TRACE_FILE` for the output override or `off` for capture suppression. The default output is `openbus-trace-<pid>.json` in the working directory.
- `trace_symbols.cmake` generates address-to-name maps beside traced executables. Preserve relocation-aware name resolution and independent thread timelines, including recovery from missing Clang exception-exit hooks. Use concise timeline labels that preserve lambda/local scopes and distinguish nested seasonal image overloads. Retain the entire demangled signature in event arguments.

- `trace_detail.hpp` marks high-frequency implementation boundaries that omit compiler instrumentation in focused builds. `OPENBUS_TRACE_DETAILED=ON` restores those hooks. Keep cold operations and meaningful parent timings visible.

- `diligent_desktop.cpp` translates SDL window properties into borrowed Win32, X11 or Wayland handles for the built-in desktop provider. It also selects the native UI font, honoring `OMSI_UI_FONT` before looking up a system font. Compile this bridge only into that provider. SDL owns the window and display connection.

## Work Guidance

- Use wide Windows APIs for filesystem operations. Keep content and command strings UTF-8 at the engine boundary.
- Keep platform headers independent of SDL and the graphics backend.

## Verification

- `ctest --preset desktop -R platform`
- `ctest --preset windows-desktop -R platform`
- In a tracing build, `ctest --test-dir build/trace-desktop -R function-trace --output-on-failure`

## Child DOX Index

None.
