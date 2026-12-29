# Purpose

Synthetic and installed-content regression tests.

## Ownership

Owns tests/ and its unlisted descendants.

## Local Contracts

Keep default CTest offline with synthetic fixtures. Verify resolved symbolic links that leave and stay within a data directory when link creation is supported. Gate installation tests on explicit local content. Use temporary output directories. Construct Unicode filesystem test paths with UTF-8 literals or platform::path. Python test verdicts must remain active with optimization enabled, or the test must explicitly reject optimized execution.

- `trace.cpp` and `trace_test.py` verify the tracing build with synthetic multithreaded calls, recursion, repeated exception unwinding, duration filtering, focused or detailed leaf and utility instrumentation, project children inside excluded library frames, qualified local/lambda labels, deduced return types and templated operators, output naming, runtime capture suppression, frame sampling across threads, repeated-span limits, slow-span retention and unlimited capture. Exercise file-stream initialization before shutdown and validate full demangled signatures for both C++ ABIs.

- Check static index batching across gaps, blend and material changes, independent mirror and shadow visibility, and single-part road bounds. Compare instanced scenery against separate draws across a tint change and a full transform array.
- Renderer and host regressions cover per-view primitive culling, mirror cadence and cap, stagger scheduling, dynamic sizing and cache reuse, GPU vertex/index storage and live mipmap settings.
- `display-test` covers Diligent offscreen rendering, dense packet buffer growth and reuse, pitched readback, resizing, timer reuse and immutable sampler views. Use `display-test --window` on a Vulkan-capable display to exercise the swap chain. Linux CTest selects a software Vulkan adapter.

- The host startup-menu regression uses a map fixture without vehicles or tiles, and exercises standalone preferences and driver selection. The Diligent display regression compares frozen background reuse with a fresh render, including changing overlay content after presentation.

- Verify accepted and explicitly saved preferences across interactive launches using an isolated configuration directory, including CLI precedence and fixed-workload defaults.

- The Diligent display regression checks depth ordering of surfaces separated by 0.2 mm as primary and mirror cameras translate and rotate far from the world origin.
- Installed cab regressions check projected mirror counts in normal and wide views with explicit every-frame uncapped mirror settings. Use a map view for complete rail formations. Exercise detached trailers with their local physical door numbers.

- Asset regressions verify keyed O3D vertex decoding and plain-file sentinels, shared texture identity and animation history across hidden parts. The Diligent display tests check linear and color variants independently alongside material and view state transitions.
- `assets-jpeg` exercises a synthetic JPEG decode when TurboJPEG is available, including dimensions and RGBA channels.

- Asset regressions cover signature-identified JPEGs with arbitrary extensions and missing BMP palette entries. Host and catalog tests cover playable vehicle filtering, compact HOF names, accented timetable and map filenames, legacy track terminal transfers and the batched renderer preference. Vehicle tests verify scheduled matrix board refresh without changing electrical controls. Render tests verify large-stage distance ties, optional geometry grouping order, barriers and per-draw constants against separate draws.

- Render regressions cover shared immutable draw materials with isolated debug filtering and parallel cold image decoding, including generated images, duplicate paths, missing files, streamed scene revisions and color-space variants. Planner regressions cover large primary primitive culling with retained shadows, identical serial and busy parallel view packet order, and skipped mirror worker reuse. The host fixture exercises initial and prospective tile loading and publication at the normal demand boundary.
- The Diligent display regression checks bounded decoded file reuse across GPU eviction and color spaces, least-recently-used replacement, scene reset and cached batch publication.

- Traffic regressions compare serial, worker-prepared and session-worker solver outcomes at high population, including replenishment and articulated footprints at both update intervals, ten-second cyclic wait recovery with a surviving vehicle that resumes driving and separated retirements for simultaneous deadlocks, and check half-rate motion, interpolation across replenishment, reset behavior, continuous spline seams, closed branches and crossing clearance with separated segments and grazing opposing turns.

- Host option regressions verify the Kowloon sweep scenario, duration override and incompatible execution modes. Installed desktop controls verify that settings sweeps start with the speed gauge and minimap visible.

- Check projected mirror visibility, independent primary and reflected size culling, passenger doorway completion, and automatic focus-loss behavior in the respective host, planner, passenger and desktop fixtures.
- Installed desktop controls verify scenery-before-player draw order and retained player geometry across subsequent frame construction. Planner checks cover cached primitive radii under changing world scale.
- The host streaming fixture compares reused static draw prefixes against independent frames across unchanged frames, camera region selection, complexity changes, dynamic suffix removal and streaming revisions. The planner fixture checks retained world bounds across camera and dynamic motion, newly enabled mirror and shadow work, copied frames, replacement stamps, layer filtering and planner reset.

- Verify cold-start and minimap preference defaults and serialization, rotated markers, perspective building faces, arrival timing labels, and removal requests in the host and desktop control fixtures.
- Verify top-down minimap rejection of distant paths and retention of both strokes for paths crossing the entire map viewport.

- Asset and host regressions cover scenery bounds across hidden meshes, offset origins, unknown animation envelopes, reflected visibility, retained shadows and UK LED signal phase channels, map light influence, ICU400 script opacity and blind selection. Navigation regressions cover the lateral berth target for a long vehicle on a late lane change, short station links, and distinct terminal transfer geometry.

- Verify rear-only exit availability, accepted-transfer exit selection, Kowloon fare-point approach and middle-door alighting, legacy and modern AI depot/HOF roster parsing, and free-texture retention across sign material light states. The optional installed Kowloon journey verifies all five 8P calls with a 250 m scenery range.
- Verify independent 10 Hz audio script defaults, elapsed time integration, same-tick redraw suppression, optional near and signal transition promotion, player 25/60 Hz execution with 50 Hz native time and retained passenger requests, cadence preference serialization and journal previews through version 11.

- `steam_test.py` checks the optional Steam session app ID, shutdown lifecycle, flat initialization diagnostics and failure fallback with a synthetic library. On Windows, verify local and adjacent SDK discovery, explicit override precedence and Unicode library paths. Keep the synthetic library uninstrumented in tracing builds.

## Work Guidance

- Run native Linux and Windows presets. Include the Linux headless sanitizer preset in CI, with sanitizer errors treated as test failures. Skip only unavailable platform-specific fixtures and record the missing capability.

## Verification

- `ctest --preset desktop --output-on-failure`
- `ctest --preset windows-clang-desktop --output-on-failure` and `ctest --preset windows-clang-headless --output-on-failure`
- `ctest --test-dir build/trace-desktop -R function-trace --output-on-failure` when configured with `OPENBUS_ENABLE_TRACING=ON`

## Child DOX Index

- [quality/AGENTS.md](quality/AGENTS.md) covers Scenario data, visual comparisons, stress runs and mutation checks.
