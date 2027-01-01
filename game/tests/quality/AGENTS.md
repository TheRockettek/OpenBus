# Purpose

Scenario data, visual comparisons, stress runs and mutation checks.

## Ownership

Owns tests/quality/ and its unlisted descendants.

## Local Contracts

Follow README.md here. Read and write JSON manifests, reports and logs as explicit UTF-8 regardless of the process locale. Baselines are immutable. Keep actual images, mutants and measurements in private output.

## Work Guidance

- Keep map optimization flag sets consistent across captures and driving benchmarks. Record resolved flags and verify the hardware adapter. Compare off, CPU assembly and all options on matching workloads.

- Use driving enhancement scenarios to compare HDR/bloom/atmosphere, cascaded shadows, SMAA, TAA, AO/GI, rainfall surface and screen-space wetness, exposure and snow. Pair rain and snow runs with matching-weather controls. Keep GPU and host samples and compare default cases against the pre-change baseline.

- Select an explicit CMake toolchain preset for Windows mutation campaigns. Initialize the Clang-cl environment before selecting its preset.
- Report counts and longest consecutive runs of host frames over the 60, 120 and 240 Hz budgets. Reconstruct missing summaries from verified CSVs in memory. Keep the count and p95 comparison gates independent of these diagnostics.
- Exercise the texture priority and turn-read mutations against both Vulkan submission paths. Check clearance beyond the minimum preview and graded indicator decisions with the traffic mutations.
- `--suite streaming` reuses driving cases, including their mirror cadence and optional effects. Render every hidden frame and save the final PNG, scene report and complete simulation CSV. Verify the driving flags, render count and contiguous zero-based ticks. Compare exact pixels, scene, workload and trace against a reference made with the same capture mode.

- Use separate immutable capture references for each operating system, graphics driver and renderer.
- Compare mesh preparation modes with the same driving and fixed-view captures, retaining the selected `OPENBUS_MESHOPT` value, loaded geometry counts and synchronized timings.
- Record `--scenery-lod` in capture and driving manifests. Match simulation ticks, visibility and primary/reflected cadence for LOD comparisons; triangle counts intentionally change. Keep the ordinary strict workload comparator for parity checks and separately review triangle reductions, visual differences and geometry buffer capacity for LOD trials.

- Use the opt-in `maps` suite for fixed viewpoints in additional installations. Keep renderer changes explicit when comparing preserved provider captures. Verify primary and mirror workloads in every suite, reject graphics errors and heap pressure, and report synchronized benchmark throughput alongside frame timings.
- Use `benchmark --suite driving` for live driving aids, both road styles, perspective buildings, audio, diagnostics, range, crowd simulation, mirror cadence and distance, optional wall occlusion, stationary rendering, travel and interpolated display rates. Cap each simulator run at 300 seconds. Keep CPU and GPU samples paired by frame. Report p50, p95, p99, tick and mirror cadence, worst frames and whole frames under 1 ms. Compute time after simulation and before present per row, never by subtracting percentiles. Include present in the whole-frame goal. Compare like-for-like samples using `benchmark-compare`.
- Keep the installed-content-free `traffic-benchmark` repeatable across worker counts and report trajectory signatures alongside median and p95 step times. Publish moving bus and train footprints before timing the civilian solver in station and interchange cases. Compare identical models and update intervals for performance. Treat differences between Vanilla and Adaptive as different workloads.
- Exercise `plan-benchmark` with fixed, daylight, cab sway, settling with interleaved vehicle packets, narrow and wide mirrors, interleaved, driving and streaming scenes. Compare packet order, shadow and mirror signatures across cached and independent preparation. Include `render-repeatability` in renderer mutation checks.
- Compare `script-benchmark` arithmetic and control workloads with and without indexed locals. Preserve instruction counts, stack signatures, registers and variables. Include `script-repeatability` in core mutations.
- Maintain scenario IDs and expected values in the JSON manifests and the deterministic view matrix in view_cases.py.
- Keep the synthetic HUD profile in `overlay.omsp`. Compare the initial preview, active and hidden frames at the same tick. Verify instrument coverage and restrict preview differences to the unobstructed help badge.
- Expand each `ride` case to Vanilla, explicitly disabled and enabled variants. Require identical default and disabled images, wheel surveys and draw counts. Verify snowy braking, GN92 rear rider loads, the busy Grundorf departure, the Porto climb and a measured Berlin step with Junction slopes. Keep the depot and return clearance cameras at the service script rate and range. Check front axle displacement and the depot kerb in `driving_checks.py`.
- Generate `ride.html` with `ride_report.py` only after the response controls pass. Refer to local captures and measured results by relative paths. Keep the cross-build comparison in the separate `report.html`.
- Use `routes` with an isolated profile per run for full Berlin services. Compare the same calls and vehicle in Vanilla, Fitted and Fitted with Predictive AUTO. Preserve logs and JSON and report wheel warnings separately from AUTO overlaps. Require zero overlaps and unchanged per-stop passenger counts when adding Predictive. Retain errors and fail the command on an incomplete or regressed service.
- Pin historical 500 m, every-frame mirror and 50 Hz player script defaults for existing fixed scenarios, honoring explicit overrides and the capabilities of preserved binaries. The Kowloon sweep uses a 500 m baseline scenery range and otherwise follows current launch defaults.
- Pair distance and rotation captures with layer-off controls. Require nonempty subject contribution, verify scene counts and compare subject masks as well as full images. Keep analytic pixel oracles independent of installed-content screenshots.
- Use explicit test failures that remain active under optimized Python.
- Capture with an explicit executable and content root. Review image differences before creating a new baseline. An explicit situation directory may select relocated installed situation files within the content root; record the resolved scenario argument.
- Exercise cached axle rotation and profile policy separation in their respective rail and audio fixtures. Route every mutation to its relevant CMake targets and CTest cases. Verify unmodified and restored baselines, preserve exact anchors, and report compilation errors, timeouts, stale patches, platform skips and survivors separately. Never count invalid mutations as killed. Compare benchmark timings only with matching workloads.

- The installed-content Kowloon desktop sweep runs only the initial baseline workload with uncapped presentation. Use a bounded duration for performance investigations. Keep the `kowloon-cab` departure and vehicle selection aligned with the sweep defaults. Preserve matching workloads and machine configuration between comparisons.

## Verification

- `ctest --preset desktop -R "quality-data|quality-runner|display" --output-on-failure`
- `ctest --preset windows-clang-desktop -R "quality-data|quality-runner|display" --output-on-failure`
- Follow README.md for installed-content visual, mutation and stress checks.

## Child DOX Index

None.
