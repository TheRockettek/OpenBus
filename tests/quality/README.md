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
python3 tests/quality/run.py baseline --binary local-baselines/original/omsi-native --game-dir "$OMSI_DIR" --output local-baselines/visual-v1
python3 tests/quality/run.py compare --binary build/dev-desktop/omsi-native --game-dir "$OMSI_DIR" --baseline local-baselines/visual-v1 --output build/quality/visual-1
python3 tests/quality/run.py benchmark --binary build/dev-desktop/omsi-native --game-dir "$OMSI_DIR" --output build/quality/bench-1
```

Choose scenarios with repeatable regular expression options such as --case weather --case berlin. The default offscreen renderer uses software OpenGL. Use --renderer hardware where offscreen GPU support exists. Choose a consistent --size, for example 1280x720, for release comparisons. Keep identical assets, Mesa or GPU driver, fonts, resolution and configuration for each comparison.

The headless and sanitize presets provide display-free and sanitizer builds in independent directories. Run CTest for each preset before releases.

On Windows use the `windows-desktop` preset, pass the `.exe` paths and capture a separate baseline. The runner uses the system SDL video driver and defaults to hardware rendering on Windows. Set a compatible software OpenGL implementation explicitly for software tests.

## Visual coverage

The manifest covers map and vehicle cameras, lighting, climate, seasons, terrain, roads, texture and effects isolation, traffic, passenger viewpoints, articulation, signs, moving vehicles, menu pages, dashboard tools and selected Berlin rail and historical scenes. Layers are tested by hiding them in a fixed scene. Some layers may be inactive at a given camera or time. Review the scene JSON alongside the image before treating a scenario as proof of feature coverage. Use corresponding scene-specific assertions and additional captures as new features are introduced.

Each capture records the final PNG, scene report, command log and executable hash. A completed baseline is immutable. Use new output directories for every run. Keep reference assets locally. Optional new baselines require a visual review of differences and an explanation of the intended changes. Default thresholds allow a mean channel difference of 0.25 and at most 0.5% of pixels with a channel difference greater than 8. Tighten these for pixel-exact scenarios or use an explicitly documented tolerance for platform differences. The report shows both images and amplified differences. A failed command, missing capture, invalid dimensions, uniform image or missing baseline fails the run.

An extended suite asserts live onboard passenger, scheduled service, train and traffic counts, and adds a water view. Capture and compare it with --suite extended and distinct output/baseline directories. The standard suite and extended suite have separate immutable manifests.

## Mutation and data

Data cases cover operators, signed arithmetic, stack order, string conversions, nested conditions and invalid inputs, plus an analytic terrain plane with border and normal checks. Mutation testing compiles one altered script or terrain implementation at a time in a disposable source copy and runs the existing script tests and data assertions. A killed mutant fails an assertion. A survivor, stale patch or compiler error fails the mutation run. Expand mutations into physics, timetable, traffic and renderer conditions as those modules change.

## Performance

The native profiler supplies CSV samples and SVG charts. The stress suite exercises CPU planner workloads and desktop rendering, large traffic and pedestrian targets up to 500 each, 64 scheduled buses, 16 trains, longer streaming ranges, mirrors, lighting, weather, collisions and layer toggles. Targets are upper bounds. Actual loaded entities depend on map infrastructure and available space. Inspect logs and sample draw counts to verify load before drawing conclusions. Use repeated runs on the same machine with the same renderer and scene setup for performance comparisons. Timing summaries include median and p95. Use the paired report to check every sample workload and the p95 frame-time change. The default acceptance limit is 10% and can be adjusted with --max-regression.

```sh
python3 tests/quality/run.py benchmark-compare --binary build/dev-desktop/omsi-native --baseline build/quality/bench-1 --candidate build/quality/bench-2 --output build/quality/bench-comparison.json
```

## Maintaining coverage

Each scenario needs a stable identifier, explicit launch parameters, a reproducible clock or seed, and a stated feature purpose. Add narrow regression assertions for defects as well as captures. Include normal and boundary inputs for parsers and scripts. Preserve fixture licenses and keep real game assets outside Git. Record failures and skipped coverage in release notes.
