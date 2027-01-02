# Purpose

OpenBus simulator, native tools, tests, documentation and release builds.

## Ownership

Paths and commands in this hierarchy are relative to `game/`. This directory owns CMake, build launchers, game integration and private build output. The repository root owns cross-project decisions and workflow files.

## Local Contracts

- Prefer the newest supported C++ language mode. Use portable standard-library features, clear function names, and concise function and inline comments explaining contracts, invariants and non-obvious algorithms. Preserve measured behavior and benchmark performance changes.
- Suppress Clang C++98 compatibility warnings in project and dependency builds while retaining other intended diagnostics. Use the shared `openbus_warning_options` for the standard `-Wall -Wextra -Wpedantic -Wconversion` groups. Pass these through `/clang:` on clang-cl to avoid unintentionally enabling `-Weverything`. Preserve exact floating-point equality where it represents authored values or identity.

- Preserve visual parity for performance changes. Expose substantial visual trade-offs as an optional named implementation alongside Vanilla. Prepare assets concurrently when safe and retain deterministic publication and initial terrain availability.
- Keep meshoptimizer optional with a Vanilla default. Compare order-preserving vertex preparation and conservative opaque-cache preparation under `OPENBUS_MESHOPT` before changing the default.

- Use synchronized host-frame and GPU timings with matching primary and reflected workloads to identify the limiting stage. Prioritize reducing CPU work when it remains the graphics bottleneck.
- Limit each performance investigation run to five minutes. Iterate with UI-on drives on Kowloon and other maps, include varying workloads and retain the captures, sample counts and tail timings that support decisions.
- Keep advanced graphics effects independently adjustable. Default to Balanced scenery detail and full automatic exposure. Other advanced effects start disabled. Compare matching synchronized CPU/GPU workloads with the default and enabled paths.
- Expose substantial graphics features as opt-in graphics preferences alongside the existing Vanilla path. Preserve native UI composition and authoritative simulation ticks when changing world resolution or presentation cadence.
- Keep operator screens consistent, readable and functional. Use Dear ImGui for desktop debug viewing. Preserve the Vanilla driving model alongside alternative civilian traffic behavior.
- Keep driving realism independently adjustable. Enable vehicle handling and indicator cancellation by default. Preserve original content behavior with the options disabled. Keep the driving overlay editor approachable through presets and pointer controls, with deeper editing and a reversible preview.
- Build pinned Dear ImGui for built-in desktop diagnostics by default. Keep `OPENBUS_ENABLE_IMGUI=OFF`, headless and alternate-provider builds independent of that dependency. SDL3 owns the native windows, input, audio and Vulkan surfaces.

When the user requests a durable behavior change, record it here or in the relevant child AGENTS.md

## Work Guidance

- Building the desktop game target also builds the map editor alongside it for launch from the main menu.

- Keep METAR downloads optional. Link WinHTTP on Windows and detect libcurl via pkg-config on Linux. Preserve offline simulation and synthetic tests.

- Preserve a reproducible baseline for visual and behavioral comparisons. Use data-driven regressions, targeted mutation checks and repeatable graphics and AI benchmarks for subsequent development.
- Keep native function tracing opt-in through `OPENBUS_ENABLE_TRACING` (default OFF). Tracing builds record completed calls of at least 1 µs in Perfetto-compatible JSON, with generated symbol maps alongside executables. Focused desktop traces limit repeated short spans per function and thread within a frame, retain slow project spans, and provide an unlimited setting. Aggregate high-frequency leaves, standard library implementations and compiler utilities into their callers by default. Preserve named CPU preparation, submission and worker synchronization boundaries and a detailed build option for investigating the excluded calls. Keep normal builds free of instrumentation.
- Analyze completed Perfetto captures locally with SQL through the native Trace Processor. On Windows, keep the executable at `build/perfetto/trace_processor_shell.exe`. Batch queries or reuse a loopback session for large captures, and inspect raw JSON only when diagnosing import or instrumentation problems.
- `build.sh` and `build-trace.sh` configure separate Release desktop builds under `build/dev-desktop` and `build/trace-desktop`, explicitly selecting the tracing state. `build-benchmark.sh` runs the traced, single-phase uncapped Kowloon benchmark. All accept CMake build arguments, respect `CMAKE_BUILD_PARALLEL_LEVEL` (default 4) and use the optional MangoHud Vulkan layer by default on X11 only. Honor an explicit `MANGOHUD` setting.
- Windows `build.bat`, `build-trace.bat` and `build-benchmark.bat` use the experimental Clang-cl and vcpkg preset and `windows_clang_env.bat`, with separate normal and traced Release build directories. The helper enables Git long paths for the process environment to fetch DiligentCore. They forward build arguments and respect `CMAKE_BUILD_PARALLEL_LEVEL`; by default use 75% of logical processors, rounded down with a minimum of one, or 12 if unavailable. Preserve the UCRT64 presets as an alternative.
- Windows Clang-cl tracing builds retain the linked COFF symbol table for `llvm-nm` using LLD. Normal builds retain their existing link options.
- `build.bat` opens the main menu explicitly with `--menu` after a successful build and respects saved graphics preferences, including VSync. Preserve its CMake build argument forwarding.
- Keep Clang profile-guided optimization opt-in through `OPENBUS_PGO` in a separate Release build. Train against representative driving cases without tracing, merge only matching profiles and compare the optimized build with the uninstrumented reference. Keep compiler profiles and ThinLTO caches under ignored build output.
- Keep CMake 3.20+, C++23 source compatibility and the display-free build working on Linux and Windows. Select C++26 automatically when the compiler and CMake advertise support, with explicit 23 and 26 modes for reproducibility. Preserve public CLI and content formats or document migrations.
- Treat installed game files as read-only. Keep builds, captures and local analysis in ignored output. Never package game data, private recovery exports or user profiles.
- Scope every change to an observable requirement. Add a regression for changed behavior, run affected tests and the default suite, document compatibility gaps and report skipped checks. Review visual differences before accepting a new baseline. Compare performance on the same machine with matching workloads.
- Use tests/quality/README.md for the baseline workflow. The game retains ownership of unlisted paths including private build, analysis, recovered and local-baselines trees.

- Keep preserved reference snapshots and comparison captures under ignored build/ or local-baselines/. Maintain source, documentation, test fixtures and the Git index independently of generated outputs.

- Use the existing simulator component boundaries under native/ and test directories under tests/. Keep scenario manifests and quality automation under tests/quality/. Require deterministic reproductions and diagnostics for changes to rendering, physics, traffic or script behavior.
- Use CMakePresets.json desktop, headless, sanitize, windows-desktop and windows-headless configurations to isolate development builds. Build and test both desktop and headless configurations for shared API changes. Performance review uses median and p95 sample times with the matching draw counts and machine configuration.

- Use Diligent Engine with Vulkan for the built-in Linux and Windows desktop provider. Keep DiligentCore, shader tools and graphics drivers optional for headless and alternate-provider builds. Preserve pre-migration comparison images and compare multiple maps before accepting visual changes.
- Keep NVIDIA NGX, AMD FidelityFX 3 and Intel XeSS Windows x64 SDKs as explicit local CMake paths (`OPENBUS_DLSS_SDK`, `OPENBUS_FSR3_SDK`, `OPENBUS_XESS_SDK`). Leave vendor binaries and SDK trees in ignored build output and respect each SDK license. Ordinary and headless builds must work without these SDKs.
- `omsi-linux` forwards arguments to the desktop preset executable in `build/dev-desktop` with `build/omsi-native` as a fallback for manual builds.

- Keep operating-system differences in native/platform/. Preserve native Linux and Windows CI builds. Treat graphics baselines as platform and renderer specific and exercise native hardware before releases.

- Design simulation state as authoritative fixed-tick state that can eventually run on a local or remote server. Presentation consumes completed state snapshots, with interpolation independent of collision and gameplay decisions.

## Verification

- Run the configured desktop and headless CTest presets from this directory.
- Run `python tools/manual.py --check` after regenerating the manual.

## Child DOX Index

- [native/AGENTS.md](native/AGENTS.md) covers the native simulator, content readers and tools.
- [tests/AGENTS.md](tests/AGENTS.md) covers Synthetic and installed-content regression tests.
- [tools/AGENTS.md](tools/AGENTS.md) covers Offline documentation, analysis, packaging and profiling utilities.
- [docs/AGENTS.md](docs/AGENTS.md) covers Operator and implementation manual.
- [wiki/AGENTS.md](wiki/AGENTS.md) covers Offline content author reference.
- [examples/AGENTS.md](examples/AGENTS.md) covers Runnable scripts, input recordings and alternate backend.
