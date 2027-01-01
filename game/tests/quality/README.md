# OpenBus quality suite

The existing CTest tests cover independent libraries and synthetic fixtures. This suite adds executable-level data regression, screenshot comparisons, targeted source mutation and workload measurement. The original local baseline contains the pre-namespace source archive and executable binaries.

## Running

Run from the simulator root (`game/`). Python 3.10+, Pillow for visual tests, a built desktop executable and the local OMSI content directory are required for visual and GPU workloads. CPU tests require no installed content unless explicitly passed to the benchmark.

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

For Clang-cl, open Command Prompt from the simulator root (`game/`) and initialize the compiler environment. The same preset can configure isolated mutation builds.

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
build/dev-desktop/omsi-native --benchmark-kowloon --benchmark-sweep 25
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

After loading and an initial presentation, the benchmark runs the baseline settings for 600 seconds by default. `--benchmark-sweep SECONDS` selects the total duration for Kowloon or another visible automatic drive. VSync and the main frame-rate limit are disabled throughout benchmarking.

Driving and settings input are ignored. Close the window to cancel or dismiss
the final screen. The live overlay shows elapsed time and FPS, draw calls,
triangles and resident textures alongside the regular driving aids, including
the speed gauge and minimap. The final report shows those metrics for the complete run in Avg / P90 / P99 order. FPS average is measured
throughput, and FPS percentiles rank individual frame rates in ascending order.
Draw calls and triangles count the primary scene's material packets.
Mirror and shadow submissions add GPU work beyond those counts. Use a scene
report to inspect their separate packet and triangle counts.
The terminal receives the same report. The simulation follows interactive
fixed-tick timing. Compare
matching full runs on the same machine and renderer. Use the fixed-sample
benchmark for controlled same-tick comparisons.

For a different installation append `--game-dir PATH`.

## Visual coverage

The manifest covers map and vehicle cameras, lighting, climate, seasons, terrain, roads, texture and effects isolation, traffic, passenger viewpoints, articulation, signs, moving vehicles, menu pages, dashboard tools and selected Berlin rail and historical scenes. Layers are tested by hiding them in a fixed scene. Some layers may be inactive at a given camera or time. Review the scene JSON alongside the image before treating a scenario as proof of feature coverage. Use corresponding scene-specific assertions and additional captures as new features are introduced.

Each capture records the final PNG, scene report, command log, graphics device, workload counts and executable hash. Comparisons also verify the visible and culled counts, calls, triangles and mirror workload. For older references these values come from the preserved log. Diligent errors and dynamic heap warnings fail the run. A completed baseline is immutable. Use new output directories for every run. Keep reference assets locally. Optional new baselines require a visual review of differences and an explanation of the intended changes. Default thresholds allow a mean channel difference of 0.25 and at most 0.5% of pixels with a channel difference greater than 8. Tighten these for pixel-exact scenarios or use an explicitly documented tolerance for platform differences. The report shows both images and amplified differences. A failed command, missing capture, invalid dimensions, uniform image or missing baseline fails the run.

An extended suite asserts live onboard passenger, scheduled service, train and traffic counts, and adds a water view. Capture and compare it with --suite extended and distinct output/baseline directories. The standard suite and extended suite have separate immutable manifests.

### Check a drive with the rendering history intact

Use `--suite streaming` to catch regressions after a turn, tile change or texture eviction. Both executables need `--render-every-frame`. Keep the same content, adapter, driver, resolution and submission path. Set `REFERENCE` and `CANDIDATE` to the two desktop executable paths.

```sh
python3 -O tests/quality/run.py baseline --suite streaming --binary "$REFERENCE" \
  --game-dir "$OPENBUS_DIR" --renderer hardware --size 1280x720 --case '^kowloon-' \
  --output local-baselines/streaming-1
python3 -O tests/quality/run.py compare --suite streaming --binary "$CANDIDATE" \
  --game-dir "$OPENBUS_DIR" --renderer hardware --size 1280x720 --case '^kowloon-' \
  --baseline local-baselines/streaming-1 --output build/quality/streaming-1
```

Drop both case filters to include Berlin, Porto, London and Grundorf. Each checkpoint starts a fresh drive with the driving display and one tick per render. Most cases use staggered mirrors. `kowloon-both` updates both views every frame. Separate checkpoints cover temporal AA, wet glass, cascaded shadows, snow and auto exposure.

The suite verifies the render count and consecutive ticks, then compares the final image, draw workload, scene report and full tick trace. Pixel tolerances default to zero. Inspect `report.html` for differences. Use the separate driving benchmark for timings.

### Overlay and driving responses

Use the same desktop build, GPU and installed content for both passes. The overlay cases use the synthetic [overlay profile](overlay.omsp). The ride cases require Berlin-Spandau with the D92, Grundorf with the default bus and MAN GN92, and Grande Porto 2022 with the Caetano e.CityGold. Select `--case '^(berlin|grundorf)'` in both ride commands if Porto is unavailable.

```sh
exe=build/dev-desktop/omsi-native
python3 -O tests/quality/run.py baseline --binary "$exe" --game-dir "$OPENBUS_DIR" \
  --suite visual --case '^ui-(hud-|wheel-contact)' --output local-baselines/hud-1
python3 -O tests/quality/run.py compare --binary "$exe" --game-dir "$OPENBUS_DIR" \
  --suite visual --case '^ui-(hud-|wheel-contact)' --baseline local-baselines/hud-1 --output build/quality/hud-1
python3 -O tests/quality/run.py baseline --binary "$exe" --game-dir "$OPENBUS_DIR" \
  --suite ride --output local-baselines/ride-1
python3 -O tests/quality/run.py compare --binary "$exe" --game-dir "$OPENBUS_DIR" \
  --suite ride --baseline local-baselines/ride-1 --output build/quality/ride-1
```

The `ui-hud-preview` case includes the active and hidden controls. All three start at tick zero with `--capture-initial`. The runner requires visible instruments and permits the preview to change pixels only in the centred help strip, clear of the instruments. It also checks the size and location of that strip. Repeat with distinct output directories and `--size 480x270`, `1024x768` and `2560x1080` for compact, 4:3 and wide displays. Inspect the editor, custom text and wheel table captures at each size.

The `ride` suite creates a Vanilla control, an explicit off control and an enabled variant for each scenario. Matching any variant selects its whole group. The disabled image, wheel table, movement and workload must equal Vanilla. The enabled variant is compared to its own reference, with zero pixel tolerance by default. Each group writes a `*-comparison.json` file with per-wheel data, load and speed changes and the number of pixels affected. An enabled image can intentionally differ from Vanilla.

Open `ride.html` in the output directory. Drag the slider or use the arrow keys to compare Vanilla with the selected response. Check wheel loads, speeds and rear-section rider counts alongside the images. Follow **Measurements** for the full survey and **Off control** for the unchanged image. In compare mode, `report.html` shows each variant against the earlier executable.

| Scenario | Purpose |
| --- | --- |
| `berlin-junction` | Replays the [D92 crossing](berlin-junction.drive). At tick 400 Vanilla must span at least 0.8 m in road height. Fitted junction slopes must reduce the range to 25 mm or less and carry load on all four wheels. |
| `berlin-depot-clearance` | Checks the depot departure at tick 10,631. Predictive AUTO must move the front axle left by at least 12 cm and reduce the 15 cm kerb step to at most 2 cm. |
| `berlin-return-clearance` | Compares the right turn into a stop at tick 43,086. Checks lateral movement at the same speed, distance and rider count. |
| `grundorf-snow-braking` | Replays [snow braking](snow-braking.drive) with only tyre response enabled. Checks scripted road state, wheel support on the road and a higher remaining speed at tick 640. |
| `grundorf-articulated` | Isolates passenger balance on a moving GN92. Checks rider counts in the rear section and a load shift at its axle. |
| `grundorf-load` | Combines all three responses on a busy rainy departure. Requires at least 35 riders. |
| `porto-108` | Replays the [uphill approach](../world/porto108.drive) from a fixed camera between the retaining walls. |

The two clearance cases use the service checks' 60 Hz scripts, seed 1 and 1,000 m streaming distance. The legacy 50 Hz graphics setting puts the bus short of the depot pole at this tick. Measure the displacement along the original front axle. Use the body sweep to check for contact. Individual mirrors can extend beyond that body.

For older binaries that predate the new switches, compare the previous visual cases with `--case '^(?!ui-(hud-|wheel-contact|settings-general|inspector)).+'`. Review the deliberate additions to General Settings and the scene inspector separately. Keep old captures intact.

### Full Berlin service comparisons

Use a desktop or headless executable with the installed Berlin-Spandau map and D92. The runner creates a new output folder and private settings for each drive. The five cases cover line 5 in both directions, a depot departure, a two-trip 13N night service and line 137 using the historical 3 June 1991 map. Filter by case ID with `--case berlin-depot` for a shorter check.

```sh
python3 -O tests/quality/run.py routes --binary build/dev-headless/omsi-native \
  --game-dir "$OPENBUS_DIR" --output build/quality/berlin-services
```

Open `routes.html` in the output directory. Each group uses seed 1, the matched departure, solid body diagnostics and a complete service. The three runs use Vanilla, `--junction-grades`, then `--junction-grades --auto-clearance`. The checks require identical vehicles, timetables and call sequences, route length within 1%, complete contact samples, passenger accounting and a parked finish. Both fitted runs must have no wheel events, a peak step below 18 cm and maximum absolute travel below 35 cm. Junction fitting must introduce no additional body overlap on any tile. Predictive steering must clear all static overlaps and preserve passenger counts at every stop.

Keep the audit JSON, logs, manifest and report together. When a service needs review, inspect the recorded tile, local position and peak tick. The default run can legitimately flag road discontinuities. Use the [D92 crossing](berlin-junction.drive) in the ride suite for a much shorter fixed-camera check of one of these joins.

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

### UI-on driving

```sh
python3 tests/quality/run.py benchmark --suite driving --binary build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --renderer hardware --size 1366x768 --warmup 48 --samples 600 --timeout 265 --output build/quality/drive-1
```

Repeat into another directory and use `benchmark-compare` as above. The driving cases include five cab views with driving aids (`--case 'ui$'`) and five interpolated 120 Hz drives with baked roads and SDL dummy audio (`--case 'audio$'`). The extra Kowloon cases cover both mirrors every frame, stationary rendering, four simulation ticks per frame, top-down baked roads, 120 Hz without audio, a 1 km scenery range with separate 350 m mirror and opaque wall variants, perspective buildings, ImGui diagnostics, Adaptive traffic and display-free planning with 500 cars and 500 pedestrians requested. Use `--case` to select installed maps. Each process has its own timeout up to 300 seconds. Keep the binary, driver, renderer, affinity, seed, range, mirror schedule and sample counts identifiable.

For map comparisons use the same cases with `--map-optimizations off`, `cpu` and `all` in separate output directories. The CPU configuration enables seven options. All adds GPU draw assembly. Use `OPENBUS_VULKAN_INTEGRATED=1` with the hardware renderer for an integrated GPU run. Compare against the same adapter with the same mesh mode and verify the reported device. Leave Vulkan statistics unset during timings.

For mesh preparation comparisons, repeat the same UI-on driving and fixed-view capture cases with `OPENBUS_MESHOPT=vanilla`, `vertex` and `cache`. The run manifest records the environment value. The results include loaded vertex bytes saved, separately prepared opaque variants and allocated desktop geometry buffer capacity. Total adapter memory also includes textures, render targets and driver allocations.

For generated scenery LODs, repeat with `--scenery-lod 0`, `1`, `2` and `3` using the same executable and mesh preparation mode. Compare tick, visible and reflected cadence row by row, with primary and mirror triangle counts reported separately. The strict `benchmark-compare` and visual comparison report changed geometry as a workload difference; use capture pairs and their pixel differences for deliberate LOD quality evaluation.

The optional graphics effect cases in the driving suite select HDR/bloom/atmosphere (`kowloon-enhanced-lighting`), cascades, SMAA, TAA, AO/GI, wet ground and reflected wetness, snow and metered exposure. Each rain and snow comparison has a matching-weather reference case. Use `--case` with the named cases, and include `kowloon-ui` and `grundorf-ui` for a default-path comparison. Preserve the 180-sample captures and compare repeat runs when the p95 threshold is exceeded.

The normal reference advances one tick per frame with staggered mirrors every two frames, a 500 m range, 60 Hz player scripts, 100 cars and 100 pedestrians. `--benchmark-hz 120` advances the virtual clock at 120 presentations per second and interpolates between 50 Hz simulation states. It does not sleep. Travel at four ticks per frame with 1,530 samples after 20 warmup frames crosses the first major scenery changes on Kowloon.

Read `frame_ms` for total host time, `graphics_ms` for GPU timing and `paired_frame_ms` for the host frames with available GPU results. `after_simulation_ms` subtracts simulation on each measured row, including scene construction, UI, audio when enabled, rendering and presentation in the remainder. Do not add overlapping GPU and CPU times. Review median, p95, p99, consecutive frames at or above 1 ms, worst frame identities and counts grouped by tick and mirror cadence in `results.json`. A sub-millisecond median alone is insufficient for sustained sub-millisecond delivery. Comparisons verify each CSV hash and reconstruct missing timing summaries for older references in memory.

`frame_budgets` reports how often total host time exceeded 1000 / Hz milliseconds at 60, 120 and 240 Hz. Look at `over` for the count and `longest_run` for the longest uninterrupted stretch. For example, a ten-frame hitch in a long sequence can sit above p99. The comparison includes the maximum for each timed stage. These diagnostics leave the workload and p95 gates unchanged.

When the CSV includes presentation timings, `before_present_ms` reports host time through rendering. `paired_before_present_ms` limits that distribution to the frames with GPU measurements. `scene_to_submit_ms` also removes the simulation stage, leaving scene preparation, audio, UI and rendering. These measures isolate the cost of a long present call. Other host stages can still include GPU waits. Keep the full frame and synchronized throughput for acceptance.

### Synthetic timing

Run `script-benchmark` from the build root for 1,200 samples after eight warmup frames per mode. It drives 192 numeric channels and a second workload with branches, macros and callbacks. The two runs for each workload must match with indexed locals enabled and disabled. The signature and instruction count include warmup. Use `--verify` for a shorter comparison.

Run `plan-benchmark` from the build root without arguments for 600 measured frames per variant. It compares the ordered main, reflected and shadow workloads of independent, retained and early shadow and mirror publication for fixed views, moving sunlight, cab sway, settling with moving vehicles, narrow and wide mirrors, interleaved moving objects, driving and streaming. Each variant must preserve exact packet distances, draw order and merged ranges. Run `native/world/traffic-benchmark` under the build root with and without `--adaptive` and `--half-rate` to measure junctions, crowded or sparse roads, a station with four buses and eight rail cars and an interchange with 32 buses and 24 rail cars. The sample covers the civilian solver after publishing the moving service footprints. Look for matching signatures between serial and parallel execution of each workload. Both executables support `--verify` for the shorter CTest checks.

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

The renderer mutation suite builds the independent planner and display tests, then changes one rendering condition at a time in an isolated source copy. It covers reversed stage order, reversed equal-distance source order, near-first blending, delayed static groups, stale indirect texture slots, sorting authored submeshes independently, ignored no-Z-write, disabled authored blend depth writes, centre-only frustum culling, disabled primary, mirror and light-volume primitive culling, forced depth writes, disabled cutouts, changed depth ties, disabled depth tests, mirror and world inversion, stale packet offsets, stale mipmap sampling, disabled FSR 1 resolve and ignored spatial edge smoothing. The test log records the failing CTest. The Linux display test uses offscreen software Vulkan. A fresh desktop mutation build also needs the [Diligent build dependencies](../../docs/build.md#diligentcore-and-shader-builds). Run it separately from the quick test gate.

```sh
python3 tests/quality/run.py mutation --suite render --output build/quality/render-mutants
```

The runner accepts `Diligent` and `Graphics device` adapter lines and recognizes `OpenGL` in preserved reference runs. It sets both software driver selectors when running a software comparison. Use `--allow-device-change` only for an intentional same-platform cross-provider comparison, with explicit image tolerances if needed. Device differences are recorded and all subject masks and scene-count checks still apply. Normal reference comparisons require matching devices.


## Cross-subsystem mutation campaigns

Use `--suite systems --case vehicle-response --case cabin-balance --case hud-editor --case route-audit --case platform` to target tyre, spring, section load, template, numeric range, survey and file replacement faults. Run the offline tests with `ctest -R "vehicle-response|passengers|hud-editor|route-audit|platform"`. Windows additionally exercises locks and repeated validation. The [route audit guide](../../docs/inspector.md#audit-a-route) explains how to investigate an installed service with `--route-audit` and `--verify-trip`.

The four mutation suites cover scripts and terrain, rendering, display-free systems, and desktop audio and virtual wheels. Run the catalog checks after editing the manifests. Each manifest group declares the exact build targets and CTest names for its mutations. Existing simulator source is copied to an isolated tree with its tests and examples. The runner builds and verifies the selected unmodified tests first, then applies one source change, compiles the affected targets, checks the selected tests, and restores the original source bytes after every mutation. At completion it rebuilds and reruns the restored baseline. Both LF and CRLF checkouts are supported. A deliberately selected operating-system-specific mutation can be marked as a platform skip.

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
