# OpenBus quality suite

The existing CTest tests cover independent libraries and synthetic fixtures. This suite adds executable-level data regression, screenshot comparisons, targeted source mutation and workload measurement. The original local baseline contains the pre-namespace source archive and executable binaries.

## Running

Run from the repository root. Python 3.10+, Pillow for visual tests, a built desktop executable and the local OMSI content directory are required for visual and GPU workloads. CPU tests require no installed content unless explicitly passed to the benchmark.

```sh
cmake --preset desktop
cmake --build --preset desktop --parallel 4
ctest --preset desktop
python3 tests/quality/run.py data --core build/dev-desktop/omsi-core
python3 tests/quality/run.py mutation --output build/quality/mutation-1
```

Use the local installed content path in the following commands.

```sh
python3 tests/quality/run.py baseline --binary local-baselines/original/omsi-native --game-dir "$OPENBUS_DIR" --output local-baselines/visual-v1
python3 tests/quality/run.py compare --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --baseline local-baselines/visual-v1 --output build/quality/visual-1
python3 tests/quality/run.py benchmark --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --output build/quality/bench-1
```

Choose scenarios with repeatable regular expression options such as --case weather --case berlin. If your installation stores saved situations in a different directory, pass `--situation-dir old_Situations` (or its relative directory) to both capture and comparison. The manifest records the actual situation filename. Linux defaults to SDL offscreen rendering and selects a Vulkan software adapter with `OPENBUS_VULKAN_SOFTWARE=1`. Install Mesa lavapipe for that mode. Use `--renderer hardware` for GPU captures and verify the selected device in each log. Choose a consistent --size, for example 1280x720, for release comparisons. Keep identical assets, Mesa or GPU driver, fonts, resolution and configuration for each comparison.

Fixed quality scenarios retain the historical 500 m streaming range, every-frame mirrors, unlimited mirror cadence and 50 Hz player scripts unless the case specifies an override. The runner explicitly supplies supported controls to keep earlier references reproducible. New interactive drives default to a 1,000 m range; the visible Kowloon sweep uses 500 m. Both use 50 Hz traffic, 60 Hz player scripts and alternating two-frame mirrors capped at 60 Hz each by default.

The headless and sanitize presets provide display-free and sanitizer builds in independent directories. Run CTest for each preset before releases.

On Windows use the `windows-clang-desktop` preset (or `windows-desktop` from MSYS2 UCRT64), pass the `.exe` paths and capture a separate baseline. The runner uses the system SDL video driver and defaults to hardware rendering on Windows. For software tests, install a Vulkan software adapter and pass `--renderer software`.

For Clang-cl, open Command Prompt from the repository root and initialize the compiler environment. The same preset can configure isolated mutation builds.

```bat
call windows_clang_env.bat
cmake --preset windows-clang-desktop
cmake --build --preset windows-clang-desktop --parallel 8
ctest --preset windows-clang-desktop --output-on-failure
python tests/quality/run.py data --core build/windows-clang-desktop/omsi-core.exe
python tests/quality/run.py mutation --preset windows-clang-headless --output build/quality/windows-mutants
```

Use `--preset windows-clang-desktop` for desktop/render mutation campaigns. To reuse an existing pinned DiligentCore checkout, pass `--cmake-arg=-DFETCHCONTENT_SOURCE_DIR_DILIGENTCORE=C:/path/to/diligentcore-src`. Pass one `--cmake-arg` per additional CMake setting. For MSYS2 UCRT64 select `windows-headless` or `windows-desktop` from that shell.

## Kowloon automatic-drive benchmark

Run the visible desktop benchmark with installed HK West Kowloon and the Dennis_Eniro500 content.

```sh
build/dev-desktop/omsi-native --benchmark-kowloon
```

The scenario starts at 13:20 from entry point 6 (Whampoa Garden Bus Terminus),
line 8A Tsim Sha Tsui (Circular), zero-based tour 1 and trip 14, using ATE_MKI_voith with Replay
paint and the installed West Kowloon depot from Dennis_Enviro500MMC. It uses
the cab camera, automatic driving, and targets of 100 road vehicles, 100
pedestrians and 50 scheduled buses. The baseline scenery range is 500 m; use `--range METRES` to override it. Passenger demand is 20% to shorten station stops; use `--passenger-factor PCT` to override it. Display and simulation settings otherwise
start from native defaults.

The `kowloon-cab` case in the maps suite uses the same departure, vehicle,
and livery for fixed-view captures. Capture a matching reference for this
scenario in a new baseline directory when comparing with earlier builds.

After loading and an initial presentation, five consecutive 120-second phases
run in the same session. Each variant begins with the baseline settings.

| Phase | Configuration |
|---|---|
| 1 | Default (Vanilla road traffic, 50 Hz) |
| 2 | 250 m render distance |
| 3 | 128 px mirror maximum, every two frames |
| 4 | Sun shadows, local lights, flares, headlight projection and ground lighting disabled |
| 5 | Interpolated 25 Hz road traffic |

Driving and settings input are ignored. Close the window to cancel or dismiss
the final screen. The live overlay shows elapsed time and FPS, draw calls,
triangles and resident textures alongside the regular driving aids, including
the speed gauge and minimap. The final report shows those metrics for each
phase and the complete run in Avg / P90 / P99 order. FPS average is measured
throughput, and FPS percentiles rank individual frame rates in ascending order.
Draw calls and triangles count the primary scene's material packets.
Mirror and shadow submissions add GPU work beyond those counts. Use a scene
report to inspect their separate packet and triangle counts.
The terminal receives the same report. The simulation follows interactive
fixed-tick timing, so consecutive phases can visit different scenery. Compare
matching full runs on the same machine and renderer. Use the fixed-sample
benchmark for controlled same-tick comparisons.

For a short installed-content smoke run, append `--benchmark-sweep 25`. For
a different installation append `--game-dir PATH`.

## Visual coverage

The manifest covers map and vehicle cameras, lighting, climate, seasons, terrain, roads, texture and effects isolation, traffic, passenger viewpoints, articulation, signs, moving vehicles, menu pages, dashboard tools and selected Berlin rail and historical scenes. Layers are tested by hiding them in a fixed scene. Some layers may be inactive at a given camera or time. Review the scene JSON alongside the image before treating a scenario as proof of feature coverage. Use corresponding scene-specific assertions and additional captures as new features are introduced.

Each capture records the final PNG, scene report, command log, graphics device, workload counts and executable hash. Comparisons also verify the visible and culled counts, calls, triangles and mirror workload. For older references these values come from the preserved log. Diligent errors and dynamic heap warnings fail the run. A completed baseline is immutable. Use new output directories for every run. Keep reference assets locally. Optional new baselines require a visual review of differences and an explanation of the intended changes. Default thresholds allow a mean channel difference of 0.25 and at most 0.5% of pixels with a channel difference greater than 8. Tighten these for pixel-exact scenarios or use an explicitly documented tolerance for platform differences. The report shows both images and amplified differences. A failed command, missing capture, invalid dimensions, uniform image or missing baseline fails the run.

An extended suite asserts live onboard passenger, scheduled service, train and traffic counts, and adds a water view. Capture and compare it with --suite extended and distinct output/baseline directories. The standard suite and extended suite have separate immutable manifests.

### Additional maps

`--suite maps` covers twelve installed add-on maps beyond Grundorf and Berlin-Spandau. The cases include Kowloon and Numazu cab views, central London, Hamburg in rain, Chicago at dusk, X10 at night, autumn foliage in Yorkshire and overlapping road surfaces at Massy. See [scenarios.json](scenarios.json) for the exact map names, clocks, cameras and spawn points. Choose the same subset in both runs when only some maps are installed.

```sh
python3 tests/quality/run.py baseline --suite maps --size 1280x720 --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --output local-baselines/maps-v1
python3 tests/quality/run.py compare --suite maps --size 1280x720 --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --baseline local-baselines/maps-v1 --output build/quality/maps-1
```

`--case 'london|kowloon|hamburg'` selects a smaller run. Keep each capture directory immutable. Review `report.html` and its amplified differences before accepting a baseline.

## Mutation and data

Data cases cover operators, signed arithmetic, stack order, string conversions, nested conditions and invalid inputs, plus an analytic terrain plane with border and normal checks. Mutation testing compiles one altered implementation at a time in a disposable source copy and runs selected CTest cases. A killed mutant causes at least one of the intended tests to fail. Survivors, stale patches, compiler errors, missing tests and timeouts fail the mutation run.

## Performance

The native profiler supplies CSV samples and SVG charts. The stress suite exercises CPU planner workloads and desktop rendering, large traffic and pedestrian targets up to 500 each, 64 scheduled buses, 16 trains, longer streaming ranges, mirrors, lighting, weather, collisions and layer toggles. Targets are upper bounds. Actual loaded entities depend on map infrastructure and available space. Inspect logs and sample draw counts to verify load before drawing conclusions. Use repeated runs on the same machine with the same renderer and scene setup for performance comparisons. Timing summaries include median and p95. Compare synchronized throughput as well, since the final GPU drain is outside individual frame times. Use the paired report to check every sample workload and the p95 frame-time change. The default acceptance limit is 10% and can be adjusted with --max-regression.

```sh
python3 tests/quality/run.py benchmark-compare --binary build/dev-desktop/omsi-native --baseline build/quality/bench-1 --candidate build/quality/bench-2 --output build/quality/bench-comparison.json
```

## Maintaining coverage

Each scenario needs a stable identifier, explicit launch parameters, a reproducible clock or seed, and a stated feature purpose. Add narrow regression assertions for defects as well as captures. Include normal and boundary inputs for parsers and scripts. Preserve fixture licenses and keep real game assets outside Git. Record failures and skipped coverage in release notes.

## Rendering order, distance and rotation matrix

The `views` suite is independent of the original visual and extended baselines. It generates deterministic paired captures from installed Grundorf and Berlin-Spandau content. The matrix contains 128 subject views and 128 otherwise identical layer-off controls. A mask identifies pixels contributed by the subject layer. This proves the selected subject actually affects the screenshot, even when it occupies only a small part of the frame.

- The D92 double decker is sampled at eight azimuths and four distances (12, 25, 60 and 120 metres). Its true world heading also changes in four cases, and a further twelve cases cover low, high and telephoto views. The unobstructed orbits hide scenery and parked models, while the context orbits retain real foliage and object occlusion.
- D86, SD85, EN92 and GN92 variants are sampled at four angles and two distances. The scene report must identify the expected body source. The D92 and D86 require complete authored bodies. The SD85 currently has partial geometry, and EN92 and GN92 currently use generated bodies. These cases preserve and expose existing compatibility gaps.
- Fixed scenery cameras orbit the Grundorf shelter, sign and roads, and the Spandau depot and street at two distances and four angles per location. These views exercise foliage, glazing, overlays, building and vehicle geometry, ground/road overlap and changes in visibility. Masks cover the selected layer in the view, including nearby objects.
- The default desktop display CTest additionally uses independent analytic pixel expectations for opaque depth, alpha sorting, authored vehicle material order, alpha cutouts, and near/far/side-plane culling and re-entry. It repeats ordering checks across eight world/camera headings and four distances. It requires no game data.

```sh
python3 tests/quality/run.py baseline --suite views --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --output local-baselines/views-v1
python3 tests/quality/run.py compare --suite views --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --baseline local-baselines/views-v1 --output build/quality/views-1
# Focus on one matrix subset; controls are selected automatically.
python3 tests/quality/run.py compare --suite views --case '^d92-d120' --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --baseline local-baselines/views-v1 --output build/quality/d92-far
```

Open `views.html` in each output directory for full scenes, layer-off controls and contribution masks. Comparison also produces `report.html`, amplified differences, `comparison.json` and per-case execution logs. The runner verifies scene schema, expected body source, actual layer presence or absence, nonempty render plans and minimum visible mask area. The baseline records screenshots, masks and scene-report SHA-256 hashes, platform, machine architecture and graphics provider and adapter. Candidate render counts must match the baseline. Comparison defaults to pixel exact for `views`; explicit tolerance flags can relax global image differences after review. Mask overlap must remain at least 97% and at most 1% of subject pixels may change beyond the pixel threshold, protecting distant and small subjects from whole-image dilution. Keep the content installation and fonts immutable during comparisons. The runner fingerprints names, byte sizes and modification times across the relevant map and asset trees before and after capture, and rejects a changed inventory when comparing. It records this metadata locally, without hashing every installed asset byte or recording system font files.

A passing comparison detects changes relative to the accepted reference. Inspect the baseline for correctness before accepting it, especially genuinely hidden objects and currently substituted vehicle geometry. The synthetic display tests independently specify expected ordering and visibility, and the runner's own tests verify that malformed data, missing layers, and disappearing small subjects fail. CTest invokes the runner tests under Python optimization to prevent accidentally removing test verdicts.

The renderer mutation suite builds the independent planner and display tests, then changes one rendering condition at a time in an isolated source copy. It covers reversed stage order, reversed equal-distance source order, near-first blending, sorting authored submeshes independently, ignored no-Z-write, disabled authored blend depth writes, centre-only frustum culling, disabled primary, mirror and light-volume primitive culling, forced depth writes, disabled cutouts, changed depth ties, disabled depth tests, mirror and world inversion, stale packet offsets and stale mipmap sampling. The test log records the failing CTest. The Linux display test uses offscreen software Vulkan. A fresh desktop mutation build also needs the [Diligent build dependencies](../../docs/build.md#diligentcore-and-shader-builds). Run it separately from the quick test gate.

```sh
python3 tests/quality/run.py mutation --suite render --output build/quality/render-mutants
```

The runner accepts `Diligent` and `Graphics device` adapter lines and recognizes `OpenGL` in preserved reference runs. It sets both software driver selectors when running a software comparison. Use `--allow-device-change` only for an intentional same-platform cross-provider comparison, with explicit image tolerances if needed. Device differences are recorded and all subject masks and scene-count checks still apply. Normal reference comparisons require matching devices.


## Cross-subsystem mutation campaigns

The catalog contains 117 curated mutations across 25 domains: ten script and terrain cases, nineteen renderer cases, 82 display-free system cases and six desktop audio and virtual-wheel cases. Each manifest group declares the exact build targets and CTest names for its mutations. Existing simulator source is copied to an isolated tree with its tests and examples; the working tree is never patched. The runner builds and verifies the selected unmodified tests first, then applies one source change, compiles the affected targets, checks the selected tests, and restores the original source bytes after every mutation. At completion it rebuilds and reruns the restored baseline. Both LF and CRLF checkouts are supported. A deliberately selected operating-system-specific mutation can be marked as a platform skip.

```sh
# Inventory only (no build or output directory required)
python3 tests/quality/run.py mutation --suite all --list
# Display-free system campaigns, optionally filtered by domain or mutation ID
python3 tests/quality/run.py mutation --suite systems --output build/quality/systems-v1
python3 tests/quality/run.py mutation --suite systems --case '^traffic$' --case '^rail$' --output build/quality/traffic-rail-v1
# SDL audio and virtual wheel campaigns
python3 tests/quality/run.py mutation --suite desktop --output build/quality/desktop-mutants-v1
# All groups, including the original core and the render checks
python3 tests/quality/run.py mutation --suite all --jobs 6 --output build/quality/mutations-all-v1
```

`--jobs` controls parallel compilation. `--build-timeout` and `--test-timeout` are per-command upper bounds in seconds. The initial build and restored verification are included in the selected campaign. No commercial assets or physical devices are required. Desktop groups require SDL and the normal desktop build dependencies; the render group requires a working graphics context. Linux display tests use offscreen software Vulkan. The systems suite does not require graphics or SDL. A Linux-only anchor for the POSIX colon-file fixture is recorded as `skipped-platform` on other systems.

The output contains `manifest.json` with selected mutation anchors and snapshot provenance, `baseline.log`, per-mutation logs, incremental `results.json`, `summary.json`, a readable `report.html`, and `restored.log`. A valid score is killed / (killed + survived). Errors, stale anchors, timeouts, skipped platforms and targets that did not rebuild are reported separately. Only a successfully built mutant with a real failing CTest is counted as killed. Review survivors for an observable behaviour difference: add a targeted test, reassign the relevant CTest, or document and replace an equivalent mutation. Do not remove a survivor solely to improve the score.

The systems catalog covers content and filesystem integrity, O3D and DDS readers, vehicle dynamics and controls, traffic and collision rules, rail motion, passenger transfers, ticketing, timetable and editor persistence, saved state and driver records, input calibration, situations, benchmark validation, navigation/calendar rules, tutorial pages, render layer masks and spline geometry. The desktop catalog covers audio mixing and virtual wheel lifecycle. All campaigns use synthetic fixtures.

The separate **Mutation testing** GitHub Actions workflow can be started manually with any suite. It publishes synthetic campaign reports even when a survivor or infrastructure failure makes the job fail. Routine build-and-test CI continues to use the fast unmutated test matrix.
