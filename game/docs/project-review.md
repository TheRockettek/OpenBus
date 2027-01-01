# Project review — December 2026

Review date: 27 December 2026. Source revision: `26906b7` (Windows platform refactor). Scope includes native simulator and asset readers, script VM, host, world and traffic, audio, editor and timetable, platform layer, rendering, build, release tooling and tests. The purpose is to identify improvements for the next development cycle, including the planned Diligent backend.

## Testing follow-up

The first implementation cycle addresses the testing findings and preserves the simulator's existing rendering behaviour. The new [quality testing guide](../tests/quality/README.md) explains the deterministic view matrix and how to run it against the preserved local reference.

| Review finding | Testing progress |
| --- | --- |
| S01 | Replaced removable data and wheel-feedback assertions with explicit failures. Added runner tests under optimized Python. The calibration GLB check already explicitly refuses optimized execution. |
| S06 | Added a mandatory headless sanitizer CI configuration with non-recovering sanitizer errors. Dedicated parser fuzz targets and the input-budget improvements remain future work. |
| M02 | Linux CI now runs desktop, headless and sanitizer configurations. Windows CI includes Pillow for runner image checks. The cross-compiled Windows display test passed under Wine with software Vulkan. Physical Windows graphics and peripherals still require native validation. |
| M03 | Preserved a new 256-capture baseline in the ignored local-baselines directory, with its reference executable, scene reports, 128 contribution masks, asset inventory metadata fingerprint, image hashes and device identity. Byte-level hashing of every resolved asset and system font fingerprinting remain follow-up work. |
| M04 | Expanded the initial 19 mutations to 107 across 25 domains. All 107 compiled and were detected by the final isolated campaign. Regression assertions were added in response to surviving mutations, and the restored baseline passed. |

The installed-content matrix covers five vehicles, including expected generated or partial bodies, azimuths at 45-degree increments, viewing distances of 12 to 120 metres, four actual bus headings, elevated, low and telephoto views, foliage occlusion, shelters, signs, roads, static depot buses, buildings and street scenery. The independent display test verifies actual pixel colours for depth, alpha order, authored material sequence and cutout behaviour across distance and rotation, plus near, far and side-plane visibility.

Verification on 27 December 2026: 45/45 Linux desktop, 41/41 Linux headless and 41/41 Linux sanitizer tests passed. All 256 new captures matched their repeat pixel-for-pixel, with identical contribution masks and scene counts. The previous 76 standard and six extended captures remained pixel-exact. A deliberately altered five-pixel distant vehicle was rejected even with the original whole-image tolerances because 3.25% of its visible contribution changed. All 198 data cases passed under optimized Python and the installed wheel-feedback test also passed. The Windows analytic display test was cross-compiled and run under Wine, which is distinct from native hardware verification.

Local private reference: `local-baselines/views-v1/views.html`. The matching executable is in `local-baselines/views-v1-reference/`. Review the [repeat visual report](../build/quality/views-v1-repeat/report.html), [small-subject negative test](../build/quality/views-v1-negative/report.html), [render mutation results](../build/quality/render-mutations-v1/results.json) and [sanitizer results](../build/quality/sanitize-review.log). Installed content, captures and binaries remain in ignored directories.

### Comprehensive mutation expansion

The subsequent testing cycle expanded the curated catalog from 19 to 107 mutations. The first display-free campaign evaluated 72 new changes, detected 51 and identified 21 survivors. The second campaign included the original tests and additional geometry, navigation, portrait, audio and wheel cases. It detected 101 of 107. In the final campaign, all 107 compiled and failed at least one selected test. All 28 selected unmodified tests also passed before the campaign and after restoration.

The survivor investigations produced specific regressions for shared path prefixes, lexical escapes and case-folded symlinks, protected O3D keys, premultiplied DDS colours, moving vehicle doors and kneeling, fractional rainfall, invalid rail crossing windows, same-cell nearest collisions, interpolated rail positions, queue direction and speed, partial door exits, project map and date conflicts, duplicate timetable labels, missing situation fields, benchmark workload and timing checks, equal-distance overlapping surfaces, portrait dimensions and audio comparison ordinals. The initial fare overpayment-guard deletion was replaced with a distinct exact-change cost mutant because the independent `Combinations::count` check also rejects negative change; a direct noncanonical-currency test exercises the cost calculation.

The runner now selects individual domains and mutation IDs, fingerprints the disposable source snapshot, validates unique anchors, checks both pristine and restored test baselines, and distinguishes actual test failures from stale anchors, compilation failures, timeouts and platform skips. A manual mutation workflow publishes the reports separately from quick CI. The selected mutation score is evidence about these specific changes. Unmutated code and other possible defects require additional coverage as the simulator grows.

The final Linux desktop (45 tests), headless (41 tests) and sanitizer (41 tests) suites passed, along with 14 updated Windows targets cross-compiled and executed through Wine. GitHub-hosted execution of the new manual workflow and physical Windows hardware tests remain unverified in this local review.

Inspect the [final mutation report](../build/quality/mutation-expansion-final/report.html), [domain summary](../build/quality/mutation-expansion-final/summary.json), [original survivor report](../build/quality/mutation-expansion-initial/report.html), [intermediate campaign](../build/quality/mutation-expansion-recheck/report.html), and [ordinary verification logs](../build/quality/mutation-expansion-verification/). The [mutation testing guide](../tests/quality/README.md) contains commands for targeted and complete campaigns.

## Assessment

The existing separation between the simulator, content readers, renderer, editor and platform services is a foundation worth preserving. The renderer already has a backend-independent frame and draw planner, and the content policy limits writes to external user files. Test fixtures cover many individual subsystems. The largest opportunities are to harden file publication, make resource consumption predictable with third-party content, strengthen regression gates, and reduce the cost of repeated world rendering and traffic proximity checks.

Community maps, vehicles, scripts, textures and saves should be treated as input that can be corrupt or deliberately resource-intensive. The simulator runs with the privileges of the logged-in user. The main security concerns identified here are availability, integrity of local files, and reliability of parsers. This is a source review and targeted test exercise. It does not establish the absence of memory-safety vulnerabilities or certify a release.

Priority definitions:

- **High** — fix before making a broadly distributed build or undertaking a large renderer migration where the issue would invalidate the regression gates.
- **Medium** — schedule in the next development cycle with a regression test.
- **Low** — incremental improvement, usually appropriate when touching the relevant component.

Evidence labels distinguish a reproduced defect, a code-backed risk, and a measured performance opportunity. Proposed changes are a backlog for subsequent implementation.

## Security and robustness

### S01 — Data tests can silently pass under optimized Python

**High, reproduced.**

The quality runner uses Python assertions for expected VM results, required error exits, terrain elevations and normals. The out-of-bounds map calls themselves are inside assertions. Python optimization removes these checks. This also weakens mutation testing, which calls the same function.

On this review, a temporary executable that returned success for every request and emitted only `number=0`, `elevation_m=0` and `normal=0 1 0` was accepted by `python3 -O tests/quality/run.py data --core <temporary-executable>` with “Passed 198 data cases”. The ordinary invocation failed on the expected result of `-7 2 %`.

Replace assertion-based test verdicts with explicit checks that raise a failure regardless of interpreter flags. Audit other Python tests for the same pattern and ensure subprocess execution is independent of assertions. Add a deliberately failing test double to CI under both interpreter modes. Require mutation testing to reject invalid baseline results.

Evidence: [quality data checks](../tests/quality/run.py#L46), [mutation runner](../tests/quality/run.py#L229).

### S02 — Publication can replace a file that changed after validation

**High, code-backed risk for concurrent local writers.**

Native save and settings publication checks the destination and the first line of an existing file, then stages and publishes with replacement enabled. The final callback verifies the destination's path and file type, but does not recheck its identity or header. A destination that was initially absent can be replaced with an unrelated file by another process before publication. The timetable workbench independently reads the old manifest and later publishes its replacement; two editors can lose an update.

Use the existing exclusive publication primitive for new files. Use a directory lock for cooperating writers and capture an expected file identity or revision for replacements. Revalidate at publication with appropriate native handle-based operations. Report conflicts instead of silently overwriting newer work. Preserve atomic staging and cleanup on failure. Test concurrent creation, replacement after validation, two timetable editors, stale revisions, and interrupted writes. A peer process with write access to the directory remains part of the OS-level threat model.

Evidence: [user file writer](../native/app/user_files.cpp#L37), [atomic writer](../native/platform/platform.cpp#L272), [timetable publication](../native/timetable/files.cpp#L221).

### S03 — Output alias detection and direct writes need further hardening

**Medium, code-backed risk.**

Output checks reject paths under installed content, symlinks, hard-linked files and timetable project paths. However, session conflict detection compares canonical paths using ordinary path equality and a set. On a case-insensitive Windows volume, differently cased names for a file that does not yet exist can denote the same output. Existing file aliases and per-directory case sensitivity need explicit treatment. Trace output uses a direct stream open after initial validation, leaving a window in which its destination can change.

Consolidate output identity checks into the platform layer, compare existing paths by file identity where possible, and resolve prospective names using filesystem case rules. Use safe exclusive opens or atomic publication for reports and captures, and specify deliberate overwrite behaviour for user-selected exports. Add Windows tests for case aliases, junctions/reparse points, hard links, and output/input identity. Include path-component changes during publication in the test plan. These are review findings requiring native filesystem tests to establish the exact reachable cases.

Evidence: [session output checks](../native/app/session.cpp#L149), [output validation](../native/app/options.cpp#L1031), [trace creation](../native/app/session.cpp#L420).

### S04 — Aggregate resource limits are needed for community content

**High, code-backed availability risk.**

Existing limits include a 16 MiB text file, a 256 MiB binary asset, four million vertices and faces per mesh, and a VM execution budget of one million instructions per invocation. These limits help substantially. A vehicle script section can reference 2,048 files, so a per-file cap does not bound the combined token count, loaded assets or per-frame VM work. Large sets of valid assets can also exceed practical memory limits. A journey can request replay of up to 20 million ticks, with a synchronous loop and progress callback.

Introduce a shared load budget that tracks input bytes, decoded bytes, vertices, faces, script instructions, nested data and elapsed work across the entire load. Give the user a meaningful diagnostic identifying the file and exceeded budget. Expose safe resource presets for large maps. Give restore a cancellation path and progress estimates, and investigate versioned checkpoints that reduce replay work while retaining deterministic verification. Add tests with small synthetic budgets so exhaustion paths are exercised without large allocations.

Evidence: [text input limit](../native/text.cpp#L101), [script file count](../native/program.cpp#L663), [VM budget](../native/omsi.hpp#L94), [asset reader](../native/assets/library.cpp#L11), [geometry limits](../native/assets/detail.hpp#L54), [journey replay](../native/app/journey.cpp#L607).

### S05 — Explicit UTF-8 input bypasses validation

**Medium, code-backed input consistency defect.**

The text reader validates ordinary UTF-8 via conversion and converts UTF-16 byte-order-marked input. UTF-8 input with a byte order mark returns the raw remainder directly. Consequently malformed UTF-8 with a BOM can reach callers despite the normal UTF-8 validation path.

Validate BOM-marked UTF-8 through the same strict converter. Keep the legacy Windows-1252 fallback for unmarked files, and define whether explicitly marked invalid input fails with a diagnostic. Cover truncated sequences, overlong encodings, embedded NULs, UTF-16 surrogate errors, and legacy Western European characters on both platforms.

Evidence: [text reader](../native/text.cpp#L101).

### S06 — Malformed-input testing needs a dedicated gate

**High, review coverage gap.**

Handwritten binary readers, recursive text formats, and third-party image/audio decoders are a significant input surface. Existing fixtures and local sanitizer configurations are helpful, but the CI workflow does not exercise the sanitizer preset or a continuous parser-fuzzing corpus. No new memory corruption defect was demonstrated during this review.

Start with file-based fuzz targets for script compilation, terrain, O3D and X meshes, texture decoders, object/spline configuration, timetable and save readers. Run bounded ASan/UBSan builds on Linux, preserve minimized synthetic crash inputs, and require parser regression tests for fixes. Use structure-aware seeds and malformed lengths, indices, extreme floats, recursive references and truncated bytes. Verify that failures are bounded and cannot write outside test-owned directories. Keep the corpus free of installed commercial game data.

Evidence: [asset readers](../native/assets/), [world readers](../native/world/), [test suites](../tests/), [sanitizer configuration](../CMakePresets.json).

### S07 — CI and dependency provenance

**Medium, code-backed supply-chain exposure.**

The current workflow uses floating container and runner labels, rolling system packages, and version-tagged third-party actions. It does not set a workflow-level least-privilege token permission. Builds can therefore change with toolchain and dependency updates, which complicates diagnosis and provenance.

Pin third-party actions to reviewed commits, make `contents: read` the workflow default, and add job timeouts. Record compiler, dependency, OS and package versions for build artifacts. Use a pinned release build environment alongside a regularly updated compatibility job. The Windows runtime package resolves DLL imports and includes license material, which is a useful start. Add a runtime manifest of exact dependency versions and file hashes, source revision and build settings. Review redistribution obligations against the actual included binaries as part of release preparation.

Evidence: `.github/workflows/build.yml`, [Windows packaging](../tools/package_windows.py), [build guide](build.md).

## Maintainability and test infrastructure

### M01 — Make fresh-checkout commands consistent

**Medium, code-backed integration defect.**

The top-level `omsi-linux` script launches `build/omsi-native`, while the desktop preset writes to `build/dev-desktop`. Its diagnostic suggests a separate legacy build invocation. A developer following the preset can therefore build successfully and still encounter a missing executable through the launcher.

Align the default launcher with the documented preset, provide a deliberate override for alternate builds, and retain compatibility with existing installations where practical. Test the README quick start from an empty build tree. Keep existing command-line naming compatibility while the internal C++ namespace remains `openbus`.

Evidence: [launcher](../omsi-linux), [presets](../CMakePresets.json), [build guide](build.md).

### M02 — Complete the CI matrix

**High, test coverage gap.**

Linux CI builds the desktop preset. Windows CI builds desktop and headless UCRT64 presets with graphics tests disabled on the hosted runner. The project has a headless and a sanitizer preset, but neither is currently a Linux CI gate. Installed-content tests are conditional on access to a local content installation.

Add Linux headless and sanitizer jobs and retain the desktop job. Add a Windows native graphics smoke test on a runner with a known usable driver, with a separate native input, sound, and filesystem test pass. Test first-run, DPI/resize, device disconnect, non-ASCII paths, standard user installation and packaged execution. Keep installed-data suites private and opt-in, and add distributable original synthetic fixtures for a small set of integrated visual tests.

Evidence: `.github/workflows/build.yml`, [CMake presets](../CMakePresets.json), [CTest wiring](../CMakeLists.txt#L54).

### M03 — Make baselines independently reproducible

**High, code-backed reproducibility gap.**

The visual suite records a binary SHA-256, case list, content root, renderer label, image size and captured image hashes. Comparison validates artifacts and settings. It does not fingerprint the content tree or resolved inputs, OS, graphics driver, renderer version, font set or toolchain. The same content root can be modified while keeping the same path. Local baseline directories are deliberately ignored by Git.

Record the content and dependency identity, ideally with a manifest of resolved file hashes rather than redistributing the files. Include device/API/driver, fonts, executable revision, deterministic seed, configuration and capture policy. Keep immutable baseline bundles in an access-controlled artifact store or backup, with deliberate reviewer approval for baseline changes. Retain exact comparisons for the reference software environment and separate tolerances for other platforms. Include image differences and semantic scene reports so a screenshot with a missing feature cannot pass solely because the feature occupies few pixels.

Evidence: [baseline metadata](../tests/quality/run.py#L119), [comparison](../tests/quality/run.py#L185), [quality guide](../tests/quality/README.md).

### M04 — Broaden mutation testing and make failures actionable

**Medium, code-backed coverage gap.**

The ten maintained mutations cover arithmetic, comparisons, logical operators, and terrain geometry. All ten replacement anchors still match exactly once in the reviewed source. The runner isolates each mutation in a temporary build tree and distinguishes build failures, stale mutations and survivors. The suite does not yet target most systems.

After S01, extend mutations to content path validation, parser bounds, timetable revisions, script stack and error handling, traffic right of way, mesh transforms, collision checks, lighting and save replay. Run only the relevant test targets for each preselected mutation. Require valid compilation and record the test that killed the mutation. Schedule mutation runs separately from fast pull-request checks.

Evidence: [mutation definitions](../tests/quality/mutations.json), [mutation runner](../tests/quality/run.py#L229).

### M05 — Reduce coupling in large implementation units

**Medium, maintainability opportunity.**

The project is already divided into domain libraries. Several individual implementation files have nevertheless grown beyond 1,200 lines, including vehicle physics (2,041), scheduled traffic (1,560), input (1,466), traffic (1,296), and audio mixer (1,326). Large implementation files alone do not establish poor design, but make ownership, incremental compilation, and isolated testing harder when responsibilities change together.

Use subsystem boundaries and characterization tests before splitting. Candidate seams are vehicle drivetrain/braking, scheduled-bus state transitions, traffic movement and neighbour lookup, audio decode/mix/output, and desktop input mapping. Keep public interfaces stable and avoid unrelated formatting changes in behavioural patches. Centralize repeated build warning and dependency settings where feasible. Expand platform implementation files by operating system as the platform boundary grows.

Evidence: [vehicle](../native/vehicle/), [traffic](../native/world/traffic.cpp), [audio](../native/audio/mixer.cpp), [host](../native/app/).

### M06 — Keep the Diligent migration bounded

**Medium, architectural recommendation.**

The existing renderer interface, frame representation, shared planner and OpenGL backend provide a useful reference. Before adopting Diligent Engine, freeze the reference captures and the corresponding source and dependency fingerprints. Pin the selected upstream revision and exercise a minimal desktop sample on Linux and Windows before wiring the simulator.

Keep render resource ownership and device lifecycle backend-specific. Keep camera, culling, materials, mirror policy and simulation in shared code. Add capability and resource lifetime tests, including resize, texture replacement and device recreation. Compare semantic draw counts, shadows, alpha modes, fog, texture orientation, lighting and mirror views against the reference. Preserve a headless build that does not require graphics SDKs. Remove the reference provider only after parity has been demonstrated and accepted.

Implementation follow-up. The [Diligent Vulkan provider](rendering.md#diligent-vulkan-provider) now consumes the shared plan. The original findings below describe the reviewed revision.

Evidence: [renderer contract](rendering.md), [backend interface](../native/render/backend.hpp), [frame](../native/render/frame.hpp), [planner](../native/render/plan.cpp).

## Performance opportunities

### Recorded baseline

These are historical medians from the preserved local `local-baselines/performance-v1/results.json` software-rendered benchmark, not newly timed measurements. The reference capture size is 640 by 360. Timings describe this machine and workload; they are not predictions for hardware graphics or Diligent.

| Scenario | Frame (ms) | Simulation (ms) | Render (ms) |
| --- | ---: | ---: | ---: |
| Mirrors enabled | 274.32 | 0.89 | 271.94 |
| Mirrors disabled | 38.02 | 0.85 | 35.94 |
| CPU traffic 0 | 0.37 | 0.08 | 0.05 |
| CPU traffic 100 | 0.95 | 0.40 | 0.08 |
| CPU traffic 500 | 3.82 | 2.77 | 0.12 |
| CPU streaming | 1.39 | 0.17 | 0.22 |

The mirror pair has identical recorded main-view triangle and draw-call medians (120,251 and 268). The comparison demonstrates the cost of the extra views in that configuration. Traffic scenario names describe configured density targets; actual active counts depend on the map and available paths. Record achieved density alongside timing.

### P01 — Mirror refresh policy

**High, measured opportunity; small-to-medium implementation.**

The OpenGL backend renders each mirror world and effects pass on every frame, including background. The measured mirror-on case had approximately 7.2 times the frame cost of its matching mirror-off case. Mirror work is a clear target for graphics optimization, particularly on weaker GPUs.

Add configurable per-mirror resolution and update cadence, prioritize driver's visible mirrors, update immediately after a camera change or teleport, and bound the age of cached reflections. Keep an always-update reference mode for deterministic visual captures. Move scheduling into backend-neutral logic where practical. Existing shared sun shadow work should continue to be reused. Measure main and mirror passes separately on physical GPUs before changing defaults.

Evidence: [mirror render loop](../native/render/diligent/device.cpp), [benchmark scenarios](../tests/quality/scenarios.json).

### P02 — Traffic neighbour search

**High, measured opportunity; medium implementation.**

Traffic movement and junction checks repeatedly scan the population. Proximity filtering happens after visiting each candidate, so this part of the work grows quadratically when many agents are present. The headless stress case at the largest target spent 2.77 ms in simulation compared with 0.075 ms for the zero-target case.

Introduce a spatial grid or lane-based occupancy index. Query only cells or lanes within the existing braking and crossing horizon. Reuse computed body bounds where they remain valid. Because the current simulation updates agents in order, preserve the timing of occupancy updates and deterministic candidate ordering; replay and traffic behaviour must remain equivalent. Benchmark actual active populations and time spent in spawn, crossing and avoidance. Include pedestrians, buses, rail vehicles and trailers in correctness checks.

Evidence: [spawn checks](../native/world/traffic.cpp#L528), [crossing checks](../native/world/traffic.cpp#L606), [neighbour scan](../native/world/traffic.cpp#L907).

### P03 — Bound asset cache residency

**Medium, code-backed opportunity.**

Asset models and mesh geometry are retained by strong references in the library cache. The graphics provider can delete resources when their owners expire, but a strong CPU-side cache may prevent that during long journeys across many tiles. Images already have weak cache entries.

Instrument hit rates, CPU resident bytes, GPU resident bytes, pending uploads and eviction counts. Measure a long drive through distinct tiles followed by a return to an earlier area. Add a configurable byte-budgeted eviction policy for unused geometry and model entries if measurements show unbounded growth. Retain assets referenced by active vehicles and scenes. Make reloading deterministic and account for shared ownership when estimating memory.

Evidence: [asset cache](../native/assets/detail.hpp#L81), [renderer resource sweep](../native/render/diligent/resources.cpp).

### P04 — Reduce redundant graphics state changes

**Medium, code-backed opportunity; suitable for the new backend.**

The current OpenGL draw path binds vertex arrays and textures during submission. Uniform locations are already cached. A per-frame count of actual state transitions would establish how much redundant work is being performed across main, shadow and mirror passes.

Cache the currently bound resources and pipeline state within a pass, invalidating at framebuffer or interface transitions. Group compatible opaque packets where this preserves render semantics and useful depth ordering. Preserve sorted transparent submissions and material layer behaviour. For Diligent, prefer immutable pipeline states and reusable resource bindings with correct lifetime tracking. Use explicit counters and visual regression tests to justify changes.

Evidence: [current submission](../native/render/diligent/device.cpp), [resource binding](../native/render/diligent/pipelines.cpp), [pipeline cache](../native/render/diligent/pipelines.hpp).

### P05 — Content lookup and streaming costs

**Low, code-backed hypothesis.**

Content resolution already indexes directory entries and canonicalizes paths. Directory matching holds a mutex and folds names, and repeated resolution traverses path components. On Windows, newly appearing files can trigger directory refreshes. Repeated lookup or streaming may make this a hotspot on large maps, though the review has no isolated timing to establish that.

Count directory scans, canonicalization calls, cache hits and time per tile load. If repeated successful paths dominate, cache resolved paths within a read-only content generation, with explicit invalidation on refresh. Preserve containment and symlink checks where needed. Measure from a cold and a warmed cache and compare tile-loading latency before changing the resolution policy.

Evidence: [directory lookup](../native/content.cpp#L38), [content resolution](../native/content.cpp#L93).

### P06 — Benchmark quality and representative workloads

**High, measurement infrastructure.**

The benchmark comparison verifies count equality across sampled frames and compares frame p95 against a threshold. A single run is vulnerable to scheduling noise. Main-view `calls` and `triangles` alone understate multipass rendering, while the CSV already contains mirror triangle counts.

Record actual active traffic categories, mirror and shadow submissions, CPU pass timings, GPU timestamps where supported, texture uploads, peak memory and cold/warm streaming latency. Keep a reference workload for strict count comparisons, and allow intentional workload changes only with a reviewed expectation update. Run alternating reference/candidate repetitions with enough samples to estimate variance. Use fixed environments for gating, with both software and physical graphics devices. Add startup and long-duration benchmarks. Verify expected workload magnitude so a disabled feature cannot improve a benchmark unnoticed.

Evidence: [benchmark comparison](../tests/quality/run.py#L276), [native benchmark recording](../native/app/benchmark.cpp), [planner statistics](../native/render/plan.cpp#L47).

## Recommended order of work

| Stage | Work | Acceptance evidence |
| --- | --- | --- |
| 1 | S01, M01, M02, M03 | Data checks fail in both Python modes, fresh launcher works, CI matrix and baseline provenance established |
| 2 | S02, S03, S04, S05, S06, S07 | File concurrency and alias tests, bounded malformed-content tests, sanitizer gates, documented package manifest |
| 3 | P06, M04 | Reliable workload counters, repeatable timings, expanded mutation results |
| 4 | P01, P02, P03 | Measured improvements on unchanged workloads, deterministic replay and visual comparisons |
| 5 | M06, P04, P05, M05 | Backend parity and native hardware verification, targeted refactoring guided by profiles |

The first three stages contain several small independent changes that can be maintained alongside backend preparation. Keep each behavioural change isolated with its own relevant verification and update the corresponding guide and ownership instructions as necessary.

## Verification performed

- Inspected the current committed source revision and its project instructions, CMake configuration, CI workflow, source distribution inventory, and quality runner. The worktree was clean at review start.
- Ran the existing Release headless CTest build at `/tmp/openbus-namespace-build` against the project source. All 40 registered tests passed, including the ordinary 198-case data suite. This was a rerun of the existing build.
- Reproduced S01 using a temporary intentionally incorrect executable. Optimized Python reported all 198 cases passed; normal Python correctly rejected it.
- Checked all 10 mutation replacement anchors against current source. Each matches exactly once. A new complete mutation build was outside this review.
- Counted 76 visual scenarios, six extended scenarios and 17 benchmark scenarios in the maintained scenario definition. Reviewed preserved benchmark measurements and current statistics implementation. No new graphics timings or installed-content captures were produced.
- Reviewed the Windows CI configuration and existing platform boundaries. Native Windows graphics and peripheral verification remains a release task.

Reference material: [validation](validation.md), [coverage](coverage.md), [architecture](architecture.md), [profiling](profiling.md), [asset handling](assets.md), [build and install](build.md).
