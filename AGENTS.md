# DOX framework

- DOX is highly performant AGENTS.md hierarchy installed here
- Agent must follow DOX instructions across any edits

## Core Contract

- AGENTS.md files are binding work contracts for their subtrees
- Work products, source materials, instructions, records, assets, and durable docs must stay understandable from the nearest applicable AGENTS.md plus every parent AGENTS.md above it

## Read Before Editing

1. Read the root AGENTS.md
2. Identify every file or folder you expect to touch
3. Walk from the repository root to each target path
4. Read every AGENTS.md found along each route
5. If a parent AGENTS.md lists a child AGENTS.md whose scope contains the path, read that child and continue from there
6. Use the nearest AGENTS.md as the local contract and parent docs for repo-wide rules
7. If docs conflict, the closer doc controls local work details, but no child doc may weaken DOX

Do not rely on memory. Re-read the applicable DOX chain in the current session before editing.

## Update After Editing

Every meaningful change requires a DOX pass before the task is done.

Update the closest owning AGENTS.md when a change affects:

- purpose, scope, ownership, or responsibilities
- durable structure, contracts, workflows, or operating rules
- required inputs, outputs, permissions, constraints, side effects, or artifacts
- user preferences about behavior, communication, process, organization, or quality
- AGENTS.md creation, deletion, move, rename, or index contents

Update parent docs when parent-level structure, ownership, workflow, or child index changes. Update child docs when parent changes alter local rules. Remove stale or contradictory text immediately. Small edits that do not change behavior or contracts may leave docs unchanged, but the DOX pass still must happen.

## Hierarchy

- Root AGENTS.md is the DOX rail: project-wide instructions, global preferences, durable workflow rules, and the top-level Child DOX Index
- Child AGENTS.md files own domain-specific instructions and their own Child DOX Index
- Each parent explains what its direct children cover and what stays owned by the parent
- The closer a doc is to the work, the more specific and practical it must be

## Child Doc Shape

- Create a child AGENTS.md when a folder becomes a durable boundary with its own purpose, rules, responsibilities, workflow, materials, or quality standards
- Work Guidance must reflect the current standards of the project or user instructions; if there are no specific standards or instructions yet, leave it empty
- Verification must reflect an existing check; if no verification framework exists yet, leave it empty and update it when one exists

Default section order:

- Purpose
- Ownership
- Local Contracts
- Work Guidance
- Verification
- Child DOX Index

## Style

- Keep docs concise, current, and operational
- Document stable contracts, not diary entries
- Put broad rules in parent docs and concrete details in child docs
- Prefer direct bullets with explicit names
- Do not duplicate rules across many files unless each scope needs a local version
- Delete stale notes instead of explaining history
- Trim obvious statements, repeated rules, misplaced detail, and warnings for risks that no longer exist

## Closeout

1. Re-check changed paths against the DOX chain
2. Update nearest owning docs and any affected parents or children
3. Refresh every affected Child DOX Index
4. Remove stale or contradictory text
5. Run existing verification when relevant
6. Report any docs intentionally left unchanged and why

## User Preferences

- Keep the root README focused on OpenBus, its capabilities, setup, usage and developer documentation. Maintain agent workflow instructions in AGENTS.md.
- Use OpenBus names for project-owned variables, functions and comments; retain OMSI when referring to the original game or its formats. Do not use or document legacy project variable names.
- Prefer the newest supported C++ language mode. Use portable standard-library features, clear function names, and concise function and inline comments explaining contracts, invariants and non-obvious algorithms. Preserve measured behavior and benchmark performance changes.
- Suppress Clang C++98 compatibility warnings in project and dependency builds while retaining other intended diagnostics. Use the shared `openbus_warning_options` for the standard `-Wall -Wextra -Wpedantic -Wconversion` groups. Pass these through `/clang:` on clang-cl to avoid unintentionally enabling `-Weverything`. Preserve exact floating-point equality where it represents authored values or identity.

- Preserve visual parity for performance changes. Expose substantial visual trade-offs as an optional named implementation alongside Vanilla. Prepare assets concurrently when safe and retain deterministic publication and initial terrain availability.
- Keep meshoptimizer optional with a Vanilla default. Compare order-preserving vertex preparation and conservative opaque-cache preparation under `OPENBUS_MESHOPT` before changing the default.

- Use synchronized host-frame and GPU timings with matching primary and reflected workloads to identify the limiting stage. Prioritize reducing CPU work when it remains the graphics bottleneck.
- Limit each performance investigation run to five minutes. Iterate with UI-on drives on Kowloon and other maps, include varying workloads and retain the captures, sample counts and tail timings that support decisions.
- Keep all advanced graphics effects independently opt-in with strength or quality controls and disabled by default. Compare matching synchronized CPU/GPU workloads with the default and enabled paths.
- Expose substantial graphics features as opt-in graphics preferences alongside the existing Vanilla path. Preserve native UI composition and authoritative simulation ticks when changing world resolution or presentation cadence.
- Keep operator screens consistent, readable and functional. Use Dear ImGui for desktop debug viewing. Preserve the Vanilla driving model alongside alternative civilian traffic behavior.
- Make added driving realism independently opt-in. Preserve original content behavior with the options disabled. Keep the driving overlay editor approachable through presets and pointer controls, with deeper editing and a reversible preview.
- Build pinned Dear ImGui for built-in desktop diagnostics by default. Keep `OPENBUS_ENABLE_IMGUI=OFF`, headless and alternate-provider builds independent of that dependency. SDL3 owns the native windows, input, audio and Vulkan surfaces.

When the user requests a durable behavior change, record it here or in the relevant child AGENTS.md

## Maintenance requirements

- Keep METAR downloads optional. Link WinHTTP on Windows and detect libcurl via pkg-config on Linux. Preserve offline simulation and synthetic tests.

- Preserve a reproducible baseline for visual and behavioral comparisons. Use data-driven regressions, targeted mutation checks and repeatable graphics and AI benchmarks for subsequent development.
- Keep native function tracing opt-in through `OPENBUS_ENABLE_TRACING` (default OFF). Tracing builds record completed calls of at least 1 µs in Perfetto-compatible JSON, with generated symbol maps alongside executables. Focused desktop traces limit repeated short spans per function and thread within a frame, retain slow project spans, and provide an unlimited setting. Aggregate high-frequency leaves, standard library implementations and compiler utilities into their callers by default. Preserve named CPU preparation, submission and worker synchronization boundaries and a detailed build option for investigating the excluded calls. Keep normal builds free of instrumentation.
- Analyze completed Perfetto captures locally with SQL through the native Trace Processor. On Windows, keep the executable at `build/perfetto/trace_processor_shell.exe`. Batch queries or reuse a loopback session for large captures, and inspect raw JSON only when diagnosing import or instrumentation problems.
- `build.sh` and `build-trace.sh` configure separate Release desktop builds under `build/dev-desktop` and `build/trace-desktop`, explicitly selecting the tracing state. `build-benchmark.sh` runs the traced, single-phase uncapped Kowloon benchmark. All accept CMake build arguments, respect `CMAKE_BUILD_PARALLEL_LEVEL` (default 4) and use the optional MangoHud Vulkan layer by default on X11 only. Honor an explicit `MANGOHUD` setting.
- Windows `build.bat`, `build-trace.bat` and `build-benchmark.bat` use the experimental Clang-cl and vcpkg preset and `windows_clang_env.bat`, with separate normal and traced Release build directories. The helper enables Git long paths for the process environment to fetch DiligentCore. They forward build arguments and respect `CMAKE_BUILD_PARALLEL_LEVEL`; by default use 75% of logical processors, rounded down with a minimum of one, or 12 if unavailable. Preserve the UCRT64 presets as an alternative.
- Windows Clang-cl tracing builds retain the linked COFF symbol table for `llvm-nm` using LLD. Normal builds retain their existing link options.
- `build.bat` opens the main menu explicitly with `--menu` after a successful build and respects saved graphics preferences, including VSync. Preserve its CMake build argument forwarding.
- Keep Clang profile-guided optimization opt-in through `OPENBUS_PGO` in a separate Release build. Train against representative driving cases without tracing, merge only matching profiles and compare the optimized build with the uninstrumented reference. Keep compiler profiles and ThinLTO caches under ignored build output.
- Root owns build options, launchers, cross-domain integration and release decisions. Keep CMake 3.20+, C++23 source compatibility and the display-free build working on Linux and Windows. Select C++26 automatically when the compiler and CMake advertise support, with explicit 23 and 26 modes for reproducibility. Preserve public CLI and content formats or document migrations.
- Treat installed game files as read-only. Keep builds, captures and local analysis in ignored output. Never package game data, private recovery exports or user profiles.
- Scope every change to an observable requirement. Add a regression for changed behavior, run affected tests and the default suite, document compatibility gaps and report skipped checks. Review visual differences before accepting a new baseline. Compare performance on the same machine with matching workloads.
- Use tests/quality/README.md for the baseline workflow. Root retains ownership of unlisted paths including private build, analysis, recovered and local-baselines trees.

- Keep preserved reference snapshots and comparison captures under ignored build/ or local-baselines/. Maintain source, documentation, test fixtures and the Git index independently of generated outputs.

- Use the existing simulator component boundaries under native/ and test directories under tests/. Keep scenario manifests and quality automation under tests/quality/. Require deterministic reproductions and diagnostics for changes to rendering, physics, traffic or script behavior.
- Use CMakePresets.json desktop, headless, sanitize, windows-desktop and windows-headless configurations to isolate development builds. Build and test both desktop and headless configurations for shared API changes. Performance review uses median and p95 sample times with the matching draw counts and machine configuration.

- Use Diligent Engine with Vulkan for the built-in Linux and Windows desktop provider. Keep DiligentCore, shader tools and graphics drivers optional for headless and alternate-provider builds. Preserve pre-migration comparison images and compare multiple maps before accepting visual changes.
- Keep NVIDIA NGX, AMD FidelityFX 3 and Intel XeSS Windows x64 SDKs as explicit local CMake paths (`OPENBUS_DLSS_SDK`, `OPENBUS_FSR3_SDK`, `OPENBUS_XESS_SDK`). Leave vendor binaries and SDK trees in ignored build output and respect each SDK license. Ordinary and headless builds must work without these SDKs.
- `omsi-linux` forwards arguments to the desktop preset executable in `build/dev-desktop` with `build/omsi-native` as a fallback for manual builds.

- Keep operating-system differences in native/platform/. Preserve native Linux and Windows CI builds. Treat graphics baselines as platform and renderer specific and exercise native hardware before releases.

- Design simulation state as authoritative fixed-tick state that can eventually run on a local or remote server. Presentation consumes completed state snapshots, with interpolation independent of collision and gameplay decisions.

## Child DOX Index

- [native/AGENTS.md](native/AGENTS.md) covers the native simulator, content readers and tools.
- [tests/AGENTS.md](tests/AGENTS.md) covers Synthetic and installed-content regression tests.
- [tools/AGENTS.md](tools/AGENTS.md) covers Offline documentation, analysis, packaging and profiling utilities.
- [docs/AGENTS.md](docs/AGENTS.md) covers Operator and implementation manual.
- [wiki/AGENTS.md](wiki/AGENTS.md) covers Offline content author reference.
- [examples/AGENTS.md](examples/AGENTS.md) covers Runnable scripts, input recordings and alternate backend.
