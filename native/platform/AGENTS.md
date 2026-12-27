# Purpose

Operating-system services for the shared C++ simulator.

## Ownership

Owns native/platform/ and platform-specific filesystem, environment, process arguments and local time behavior.

## Local Contracts

Keep Windows and Linux semantics aligned for root containment, temporary files, exclusive publication, file locks and Unicode paths. Preserve the original file when validation or publication fails.

- `trace.cpp` owns the uninstrumented function tracing runtime. Buffer complete calls per thread, filter durations below 1 µs before buffering, and defer JSON and symbol processing until shutdown where possible. Use `OPENBUS_TRACE_FILE` for the output override or `off` for capture suppression. The default output is `openbus-trace-<pid>.json` in the working directory.
- `trace_symbols.cmake` generates address-to-name maps beside traced executables. Preserve relocation-aware name resolution and independent thread timelines, including recovery from missing Clang exception-exit hooks.

## Work Guidance

- Use wide Windows APIs for filesystem operations. Keep content and command strings UTF-8 at the engine boundary.
- Keep platform headers independent of SDL and the graphics backend.

## Verification

- `ctest --preset desktop -R platform`
- `ctest --preset windows-desktop -R platform`
- In a tracing build, `ctest --test-dir build/trace-desktop -R function-trace --output-on-failure`

## Child DOX Index

None.
