# Purpose

Operating-system services for the shared C++ simulator.

## Ownership

Owns native/platform/ and platform-specific filesystem, environment, process arguments, local time behavior and native window interoperation.

## Local Contracts

- Keep the blocking multiplayer exchange on the caller's network worker. Request peer timestamps with `X-OpenBus-Timing: 1` on both platforms. Use WinHTTP or optional libcurl, timeouts, no redirects and bounded replies. Report the validated endpoint and transport error or HTTP status. Never log the private session token, driver payload or response body.

Keep Windows and Linux semantics aligned for root containment, temporary files, exclusive publication, file locks and Unicode paths. Resolve existing Windows paths through the underlying file or directory handle before containment checks, including symbolic links and junctions. Preserve the original file when validation or publication fails.

- Resolve common Windows paths with a single handle-name query into a stack buffer and fall back to the required-length allocation for long paths.
- On Windows, guard atomic replacement against transient sharing and access errors with at most six retries (2–64 ms delays). Repeat the supplied validation before every attempt. Leave unguarded and exclusive publication single-attempt. Never remove an existing destination to work around a lock.
- `FrameThread` selects a shared L3 for the active Windows desktop host and its frame workers only. Require a single processor group, at least six physical cores on a cache twice as large as the next and no restricted, parked or reserved members. Respect process and thread assignments. Use thread CPU sets, release the selection on scope exit and fall back to normal scheduling on failure. `OPENBUS_FRAME_CACHE=0` disables this preference.

- `trace.cpp` owns the uninstrumented function tracing runtime. Buffer complete calls per thread, filter durations below 1 µs before buffering, and defer JSON formatting until shutdown. Focused captures read the symbol map once at startup and use an immutable address bitset to omit outlined standard-library, third-party and compiler utilities before reading the clock. Preserve children of excluded calls. Detailed captures retain those calls and resolve names at shutdown. Use `OPENBUS_TRACE_FILE` for the output override or `off` for capture suppression. The default output is `openbus-trace-<pid>.json` in the working directory.
- `OPENBUS_TRACE_SPANS_PER_FRAME` limits repeated spans shorter than 100 µs per function and thread within desktop frame windows (default 8 in focused builds, 0 means unlimited and is the detailed-build default). Retain longer spans and all spans outside frame windows. Report the suppressed count in JSON.
- `OPENBUS_TRACE_EVERY_N_FRAMES` optionally records selected desktop frame windows across threads, starting with the first frame. Omit calls crossing a window boundary; default `1` covers all frames. Headless tools have no sampling windows.
- `trace_symbols.cmake` generates address-to-name maps beside traced executables. Preserve relocation-aware name resolution and independent thread timelines, including recovery from missing Clang exception-exit hooks. Use concise timeline labels that preserve lambda/local scopes, deduced return types, templated operators and distinctive seasonal image overloads. Retain the entire demangled signature in event arguments.
- Reject empty symbol maps. Read maps using C stdio so late trace finalization remains independent of C++ locale teardown.

- `trace_detail.hpp` marks high-frequency implementation boundaries that omit compiler instrumentation in focused builds. `OPENBUS_TRACE_DETAILED=ON` restores those hooks. Use `OPENBUS_TRACE_BOUNDARY` to preserve important stage names against inlining in tracing builds. Keep cold operations and meaningful parent timings visible.

- `diligent_desktop.cpp` translates SDL window properties into borrowed Win32, X11 or Wayland handles for the built-in desktop provider. It selects the native UI font using `OPENBUS_UI_FONT` before looking up a system font. Compile this bridge only into that provider. SDL owns the window and display connection.

- `steam.cpp` initializes an optional desktop Steam session as OMSI 2 (252530), keeps it alive until the desktop exits, and continues when Steam is unavailable. `OPENBUS_STEAM_API_PATH` explicitly selects a redistributable library. Windows uses wide library paths and looks beside the executable, then for the 64-bit Steamworks SDK in its development checkout or adjacent `OpenBusTest` checkout, then the normal loader search. Report the Windows loader error when unavailable. Prefer the flat Steamworks initializer for detailed failure diagnostics, with the legacy safe initializer as a fallback.

## Work Guidance

- Fetch bounded HTTPS reports only from the NOAA station endpoint using four uppercase alphanumeric station codes and timeouts.

- Use wide Windows APIs for filesystem operations. Keep content and command strings UTF-8 at the engine boundary.
- Keep platform headers independent of SDL and the graphics backend.

## Verification

- `ctest --preset desktop -R platform`
- `ctest --preset windows-desktop -R platform`
- In a tracing build, `ctest --test-dir build/trace-desktop -R function-trace --output-on-failure`

## Child DOX Index

None.
