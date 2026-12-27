# Purpose

Synthetic and installed-content regression tests.

## Ownership

Owns tests/ and its unlisted descendants.

## Local Contracts

Keep default CTest offline with synthetic fixtures. Gate installation tests on explicit local content. Use temporary output directories. Python test verdicts must remain active with optimization enabled, or the test must explicitly reject optimized execution.

- `trace.cpp` and `trace_test.py` verify the tracing build with synthetic multithreaded calls, recursion, repeated exception unwinding, duration filtering, focused or detailed leaf instrumentation, qualified local/lambda labels, output naming and runtime capture suppression.

- Renderer and host regressions cover per-view primitive culling, mirror cadence and cap, stagger scheduling, dynamic sizing and cache reuse, GPU vertex/index storage and live mipmap settings.

- The host startup-menu regression uses a map fixture without vehicles or tiles, and exercises standalone preferences and driver selection. The OpenGL display regression compares frozen background reuse with a fresh render, including changing overlay content after presentation.

## Work Guidance

- Run native Linux and Windows presets. Include the Linux headless sanitizer preset in CI, with sanitizer errors treated as test failures. Skip only unavailable platform-specific fixtures and record the missing capability.

## Verification

- `ctest --preset desktop --output-on-failure`
- `ctest --test-dir build/trace-desktop -R function-trace --output-on-failure` when configured with `OPENBUS_ENABLE_TRACING=ON`

## Child DOX Index

- [quality/AGENTS.md](quality/AGENTS.md) covers Scenario data, visual comparisons, stress runs and mutation checks.
