# Measure a frame and compare renderers

A frame is a view of the simulation at a particular tick. A tick advances the vehicle and world by 20 ms. A frame can show the same state more than once or follow several ticks. The host records these two counts separately. This matters when changing the renderer, testing a busy route or measuring an expensive mirror pass.

Use the live display for a quick check. Use the fixed sequence for a repeatable test. For geometry and pass conventions read the [renderer contract](rendering.md). For service completion and passenger accounting use [the route checks](validation.md).

See [Performance investigations](performance-investigations.md) for the five-map comparison, remaining CPU costs and proposed follow-up experiments.

## Watch the running desktop

- **F9** switches on the current FPS estimate, draw counters and available mirror previews. In the interactive loop, the host smooths instantaneous FPS over successive frames. Counters describe the last render. Preview images add interface work.
- **Shift + F9** opens a separate graph without pausing the bus. The shortcut works while driving with no other panel active. Either overlay works with the normal HUD off. Use `--diagnostics` or `--frame-chart` to select one at startup.
- Built-in desktops create a read-only Dear ImGui overlay on first use. SDL still handles driving input. **Ctrl + F9** opens the separate paused [scene inspector](inspector.md). Builds configured with `OPENBUS_ENABLE_IMGUI=OFF` retain the original diagnostic overlay.
- The interval graph retains up to 120 start-to-start times in milliseconds. The newest bar is at the right. The ImGui graph scales to 1.25 times P95 rounded up to a whole millisecond, with a minimum range of 1 ms. Guides mark 1 ms, 60 Hz and 30 Hz when they fit. Amber means an interval longer than 1/30 s. Tall spikes stop at the top. **Peak** still counts the full interval.
- P50, P95, the maximum and the observation count cover the same rolling window. Intervals include waits, frame limiting, synchronization, input, drawing and simulation between views. Minimizing the window breaks the interval. For a hidden capture use `--frame-chart --frames 121` to populate the history before the final picture.
- **Host** runs from the sampled frame start through present. **GPU** measures rendering through command submission on the graphics timeline. The overlay shows the newest completed pair, which can be several frames old. It skips a measurement if the query slots are busy. A dash indicates missing timing data. Fixed benchmarks own their own queries, so use their CSV for matched samples.
- The last two rows are vehicle data. The engine label follows a requested start, starter contact, stopping, running or power state. Delay is the elapsed time before the starter contact, latched when the edge is sent. It is distinct from engine spin-up time. Air 1 and 2 are the observed reservoir values in bar. A dash means the corresponding script value was absent. Air pressure, spring brakes and electrical interlocks can affect whether a bus can move after it starts. Use the [bus guide](vehicle.md) for the model controls.
- For an unattended check, read `ignition_power`, `starting`, `stopping`, `cranking`, `key_time_s`, `starter_delay_s`, `tank_1_bar` and `tank_2_bar` at shutdown. A reservoir value of −1 means unavailable. These are observations of script state. The time channel in a native save remains the fixed simulation clock.

## Record a reference sequence

Use an optimized build. Keep the executable, content, map, date, seed, screen scale and camera constant during one comparison. This example starts the D92 in Grundorf. It enables three cab mirrors with the default bus model. Each command writes below the local build directory.

```sh
mkdir -p build/validation
./omsi-linux --headless --autodrive --no-traffic --camera cab \
  --size 640x360 --no-audio --warmup 2 --benchmark 12 --benchmark-step 2 \
  --benchmark-csv build/validation/planner.csv \
  --benchmark-report build/validation/planner.svg \
  --save build/validation/planner.omsi

./omsi-linux --hidden --autodrive --no-traffic --camera cab \
  --size 640x360 --no-audio --warmup 2 --benchmark 12 --benchmark-step 2 \
  --benchmark-csv build/validation/desktop.csv \
  --benchmark-report build/validation/desktop.svg \
  --save build/validation/desktop.omsi

./omsi-linux --compare-frames build/validation/planner.csv build/validation/desktop.csv
cmp build/validation/planner.omsi build/validation/desktop.omsi
```

The first run builds the scene, interface and per-view draw lists in process without a window or device. The second draws **every** frame, including warmup, through the active renderer. For the normal Linux desktop, leave `--hidden` off to watch it. In a terminal without a graphical session, the built-in Diligent provider can be tested by prefixing the graphics command with `env SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true` where Mesa supports the offscreen driver. Verify the printed renderer name. A software renderer measures that software path.

The two warmup draws visit ticks 2 and 4. The 12 output rows visit ticks 6, 8, …, 28, covering the last 0.48 seconds of a 0.56 second drive. A reference check on the installed data matched all 12 sets of frame counts. The first pair contained 551 scene draws, 156 visible instances, 259 main-view calls, 115,583 main triangles and 464,826 triangles across three mirrors. These are examples from one revision. A changed light, mesh, overlay or traffic setting can change the counts. Recreate the baseline for each revision.

For a longer run, warm the vehicle or reach a specific stop before measuring. The following compares a static camera at the saved tick and a moving sequence from that tick.

```sh
./omsi-linux --headless --autodrive --frames 3100 \
  --save build/validation/at-stop.omsi

./omsi-linux --resume build/validation/at-stop.omsi --hidden --camera cab \
  --no-audio --warmup 16 --benchmark 120 --benchmark-step 0 \
  --benchmark-report build/validation/fixed.svg

./omsi-linux --resume build/validation/at-stop.omsi --hidden --camera cab \
  --no-audio --warmup 16 --benchmark 120 --benchmark-step 1 \
  --benchmark-report build/validation/driving.svg
```

The fixed test repeats scene construction and rendering at the same simulation tick. It can still allocate resources or update a diagnostic overlay. The moving sequence applies 136 more ticks to the saved drive. A menu or paused sheet deliberately holds simulation time. Interactive startup does not create a journey until the selected service or situation is accepted. Static interactive menus block on SDL events and redraw when needed. Finite capture and benchmark modes retain scene construction and diagnostics for repeatable comparisons. To profile idle menus, use the interactive launch (without a frame count or benchmark), hold the menu for a measured interval, and close it normally so the trace is written. Compare actual render calls, startup latency, idle process CPU time and resident memory over matching intervals. A sound callback runs on its own clock. Prefer `--no-audio` for repeatable graphics comparisons. To investigate audio costs explicitly, enable audio on both desktop runs and keep the output driver, mix format, voice settings and listener position the same.

### Check the effect of a turn on texture loading

A finite `--hidden` run normally advances the simulation and draws just the last frame. Add `--render-every-frame` to build up the same texture cache, mirror cadence and previous views as a displayed sequence. The run still writes one final image. It prints `rendered_frames` so you can verify the sequence length. The option works independently of the timing overlay.

```sh
./omsi-linux --hidden --no-audio --render-every-frame --frames 900 \
  --driving-aids --camera cab --autodrive --map Grundorf \
  --trace build/validation/turn.csv --capture build/validation/turn.png
```

Use the [streaming comparison](../tests/quality/README.md#L90) for matched checkpoints. To investigate an outlier separately, set `OPENBUS_VULKAN_STATS=1`. The `Vulkan ahead` records include decoded bytes and `side=1` during the peripheral pass. Compare these with `Vulkan upcoming` uploads, uncached `Vulkan texture` decodes and `Vulkan cold` worker waits. A texture can return from the recycling queue without another upload. Leave the extra logging off for timing runs.

### Compare with the driving display visible

Use the [driving suite](../tests/quality/README.md) for the same matrix on Kowloon, Grundorf, Berlin, Porto and London. Use a new directory for each build and keep each simulator process under five minutes. For example, on Windows with the content directory in `OPENBUS_DIR`:

```powershell
python tests/quality/run.py benchmark --suite driving --case 'ui$' --binary build/windows-clang-desktop/omsi-native.exe --game-dir "$env:OPENBUS_DIR" --renderer hardware --size 1366x768 --warmup 48 --samples 600 --timeout 265 --output build/quality/ui-a
```

The UI cases advance one tick per presentation with staggered mirrors. Select `--case 'audio$'` for interpolated 120 Hz driving with cached roads and dummy audio. Keep projection, traffic counts, audio, mirror range, cadence and resolution fixed between builds. Check each frame's primary and reflected workload. For periodic traces choose a sample interval that visits both odd and even frames, such as 7 with two-frame mirrors.

Check `frame_budgets` in `results.json` or the benchmark comparison for counts and runs over the 60, 120 and 240 Hz host time budgets. Inspect `slowest_frames` at the same route ticks in both runs. These uncapped measurements include presentation time. They do not measure missed monitor refreshes or input latency.

For an on-screen drive, put `--benchmark-kowloon` first and use `--benchmark-sweep 60` to override the launcher's ten-minute duration. The visible benchmark runs one uncapped automatic 8A drive at the selected settings. It shows averages, P90 and P99 for FPS and scene counts until the window closes. Use sampled runs for millisecond timings and synchronized throughput.

On Windows, the desktop host and frame workers can share the larger L3 cache on processors with unequal cache sizes. The preference needs one processor group, at least six physical cores on the larger cache, a 2× size difference, and no competing affinity, CPU set or reserved core restrictions. It uses [Windows thread CPU sets](https://learn.microsoft.com/en-us/windows/win32/procthread/cpu-sets) and releases the selection when the worker exits. Use `--verbose` to check selection or set `OPENBUS_FRAME_CACHE=0` before launch to compare with normal scheduling. Record the choice along with any process affinity.

## Controls and output files

| Flag | Meaning |
|---|---|
| `--benchmark N` | Measure 1 through 100,000 complete draws. End at the requested count, even with the automatic driver. The interactive frame limiter and requested vsync are disabled for this mode |
| `--warmup N` | Produce 0 through 10,000 unmeasured draws first. Default 8. Use zero to include first-use costs after session construction |
| `--benchmark-step N` | Apply 0 through 100 simulation ticks per draw, default 1. Applies during warmup too. A frozen panel blocks simulation |
| `--benchmark-hz N` | Simulate 1–1,000 presentations per second without sleeping. Interpolate between completed poses after advancing the 50 Hz accumulator. Warmup contributes to phase. Choose either this flag or `--benchmark-step` |
| `--headless` | Use the CPU planner. `--inspect-frame` additionally constructs and validates a final frame outside the timer |
| `--hidden` | Use a hidden desktop window. SDL video and a working graphics backend are still required |
| `--benchmark-csv FILE.csv` | Save one row per measured frame, plus a header |
| `--benchmark-report FILE.svg` | Save a self-contained timing chart. No external fonts, images, script or network references are embedded |
| `--compare-frames A.csv B.csv` | Standalone file comparison with no installation or display required. A is the baseline. B is the candidate |

The auxiliary flags require a sample count. The comparison takes exactly two files and runs by itself. A measurement excludes `--frames`, `--verify-trip`, `--input-setup` and `--capture`. PNG readback forces a different synchronization path. Collect the corresponding picture separately by resuming the final save with `--hidden --capture build/validation/final.png`. Use the same viewport and camera. In a desktop measurement Esc or a window close cancels the run.

Use a writable, existing directory outside the installation and timetable project store. The standard [output checks](architecture.md) reject conflicting names, symlinks and extra hard links. A non-empty existing destination must have the correct native timing header. Each export uses its own temporary sibling and atomic rename. A failure of the second export can leave the first one available. The CSV and chart include timings and counters. The chart also contains the backend label. They omit the adapter name, absolute content path, driver profile and source assets. Retain your exact invocation and the terminal renderer string when collecting results for a review.

## How to read a measurement

The host uses a monotonic clock. Times are written in milliseconds with six decimal places in CSV. Formatting precision does not specify clock precision. Read the diagram and the raw rows together, especially on small runs. One late frame can dominate the mean.

| Value | Interval or count |
|---|---|
| `benchmark_frames`, `warmup`, `steps` | Recorded draws, excluded draws and requested ticks per draw |
| `display_hz` | Virtual presentation frequency when selected. Use differences in the tick column to see which samples include simulation work |
| `timing` | `planner` for CPU draw lists or `desktop` for the selected provider |
| `synchronized` | 1 for the CPU run or a device that drained before and after measurement. A provider with no idle-wait operation reports 0 |
| `wall_ms` | Measured loop wall time, including host overhead between samples and the final device drain where available |
| `final_drain_ms` | Host time for the last idle wait. Zero for the CPU planner |
| `throughput_fps` | 1,000 times measured draws divided by `wall_ms`. With no idle wait, queued work can continue beyond the measured region |
| `timing_stage`, `samples` | Named interval and the number of valid samples. Missing stages produce no summary row |
| `mean_ms`, `p50_ms`, `p95_ms`, `p99_ms`, `max_ms` | Arithmetic average, nearest-rank percentiles and largest single duration |

For each percentile, sort the available samples in ascending order. Select the item at one-based index `ceil(p × N / 100)`. With 12 samples P95 and P99 both select sample 12 in the sorted list. With 100 measured samples P50 selects sample 50. A blank field is absent. Zero is a measured duration which can occur at the resolution of the clock. The live interval graph uses the same rank convention.

### CSV field order

The first line is the schema. All fields are numeric or blank below that line. Use a decimal point and line feeds. The comparison reader accepts the native schema and up to 100,000 rows in a regular file no larger than 64 MiB.

| Fields | Definition |
|---|---|
| `sample`, `tick` | One-based measured draw number, then the absolute simulation tick after advancing. A resumed run includes the earlier ticks in this second number |
| `width`, `height` | Actual drawable dimensions in pixels. On a high-DPI desktop these can differ from the requested logical size |
| `simulation_ms` | Event polling in the timed desktop loop, fixed updates and driver state preparation. A zero-step draw still has host overhead |
| `scene_ms` | Viewport, season cache changes, visible world and fleet preparation, material bindings, script displays and the rest of frame construction |
| `audio_ms` | Desktop audio-scene update, including nearby emitters and listener state, if the player opened. Background sound mixing can be concurrent |
| `ui_ms` | Interface construction and recording of scene sizes. Always includes host bookkeeping, even if the HUD is hidden |
| `render_ms` | Host duration of `Device::render` including timer submission, draw planning, resource creation and any driver waits inside the call. The CPU path records only the shared planner and counters |
| `present_ms` | Desktop time after render through presentation and return from the drawing callback, including release of frame references |
| `frame_ms` | Host duration from the beginning of that sample through its last recorded host stage |
| `graphics_ms` | Optional interval on the graphics timeline spanning the render call. The provider can omit it on any frame |
| `draws` | Input scene instances before view-dependent culling |
| `visible`, `culled` | Main-view visibility results |
| `calls`, `triangles` | Opaque plus transparent primitive packets and their triangle count in the main view. Excludes overlays, the shadow pass and mirrors |
| `mirrors`, `mirror_triangles` | Secondary views actually updated and total triangles submitted to them. A primitive visible in multiple mirrors contributes more than once |
| `meshes`, `textures` | Resident backend objects reported at the end of the render. CPU planning reports zero |
| `missing_textures` | Provider texture error counter. Check the terminal for content diagnostics |
| `lights`, `particles`, `overlays` | Sizes of those arrays on the submitted frame. Individual passes can select a subset |

For a single row, the sum of the first six host stages equals `frame_ms` within rounding. Graphics work overlaps these stages. Adding `graphics_ms` double-counts time. The host can also prepare a new frame while a previous draw is in flight. A graphics interval can exceed the duration between host submissions. Under software rendering the graphics timeline measures the driver's software implementation. Even on a physical GPU a query can include idle intervals between commands.

The SVG uses up to 512 bins in arrival order. Bin `i` covers rows from zero-based `floor(i × N / bins)` through, and excluding, `floor((i + 1) × N / bins)`. The mint height is the bin's average host frame duration. A gold mark shows its peak. Every measured sample belongs to exactly one bin. Stage bars compare each mean with the mean host frame and saturate at full width. The numeric table gives the complete value. Percentiles and peaks use the original samples.

## Capture native function timings

Use a separate build with `OPENBUS_ENABLE_TRACING=ON` to record the CPU function timeline for the simulator and native tools. Both desktop and headless builds support this option with GCC or Clang and the default static project libraries. The normal build omits the instrumentation and tracing runtime entirely.

```sh
./build-trace.sh
OPENBUS_TRACE_FILE=build/session-trace.json ./build/trace-desktop/omsi-native --menu
ctest --test-dir build/trace-desktop -R function-trace --output-on-failure
```

Exit normally and open the JSON at [Perfetto](https://ui.perfetto.dev/). Each complete event contains a compact qualified function label, the complete demangled C++ signature under `args.signature`, process and thread IDs, a monotonic start timestamp and duration in microseconds. Calls shorter than 1 µs are discarded before buffering. The default output is `openbus-trace-<pid>.json` in the working directory. `OPENBUS_TRACE_FILE` selects an explicit output path, and `OPENBUS_TRACE_FILE=off` suppresses capture while retaining the compiler hooks in an instrumented build. On Windows set the same environment variable in the launching shell. Choose a writable location outside installed content.

To reduce trace volume for desktop frames, set `OPENBUS_TRACE_EVERY_N_FRAMES` to a positive integer. For example, `OPENBUS_TRACE_EVERY_N_FRAMES=60 OPENBUS_TRACE_FILE=build/sampled.json ./build/trace-desktop/omsi-native --menu` captures the first frame and every 60th frame after it. The default is `1`, which covers every frame and includes startup and shutdown. Invalid values print a diagnostic and use the default.

For intervals greater than one, only selected desktop frame windows are captured across all threads. Calls that cross a window boundary are omitted, as are startup, shutdown, loading outside a frame, and work between frames. Desktop frame windows cover the simulation and presentation loop, finite-frame runs, benchmark iterations, and menu redraws; they count loop iterations even when a window is hidden or no image is presented. Some initial and loading screens are outside those windows. Frame sampling does not provide windows for headless runs or other native tools, so leave the variable unset for those captures. Compiler hooks remain active during skipped frames, although timestamping and event buffering are avoided.

Focused tracing limits repeated short calls within desktop frame windows. For each recorded function on each thread, it records the first 8 qualifying calls shorter than 100 µs per frame. Recorded functions lasting at least 100 µs remain visible. The limit resets at each frame and does not apply outside frame windows. A bounded tracking table can retain extra calls when heavily contended. The JSON field `openbusSuppressedRepeatedSpans` reports the number omitted by this limit. Omitted calls still contribute to their recorded parent duration, but individual invocation counts and sums are incomplete.

Set `OPENBUS_TRACE_SPANS_PER_FRAME` to change the limit, or to `0` to retain every qualifying call within the selected detail level. Detailed builds default to `0`. An explicit setting also applies to detailed builds. Invalid values use the build default. This limit and frame sampling are independent. The repeated-span limit does not eliminate compiler hook and clock overhead on short calls, and actual capture size depends on the workload.

Keep the generated `.symbols` file next to its matching executable to resolve local and external C++ function names after relocation. Focused tracing reads this map when capture initializes and uses an address bitset to skip outlined standard-library utilities, compiler helpers and selected hot value-type functions before timestamping. Project calls made inside these functions retain their own spans. If the map is unavailable, events use hexadecimal addresses and symbol-based filtering is unavailable. The native libraries, hosts and tools inherit compiler instrumentation automatically. Focused tracing also excludes selected high-frequency implementation details at compile time. GCC excludes system headers, inline scene math and selected hot value-type and packet helpers. Clang instruments after inlining and keeps frame pointers to recover from exception unwinding, which can omit exit events for throwing functions. Prebuilt dependencies and GPU execution are outside the CPU function timeline. The stack supports up to 2,048 simultaneous instrumented call entries per thread.

Use the default focused trace for loading and frame investigations. It retains the image-format decoders, O3D section reads, procedural texture generation, asset cache misses, texture uploads, frame validation and simulation stages. `Planner::prepare_draws`, `Planner::primary_view`, `Planner::mirror_view`, `Planner::order_packets` and `Planner::Worker::wait_for_view` distinguish geometry preparation, per-view culling, packet ordering and main-thread synchronization. `Renderer::render_primary`, `Renderer::render_mirrors`, `Renderer::draw_world` and `Renderer::submit_world` distinguish per-view rendering, CPU material preparation and batch submission. `Images::decode_file` identifies actual file decoding on the calling or worker thread, while `Images::load_file` includes synchronous cache lookup and GPU upload. Binary reader primitives, individual texels and DDS blocks, per-cell junction cuts/emissions, individual VM operations and stack moves, per-bound frustum tests, uniform setters and ordinary texture cache lookups contribute to their enclosing operation without their own hooks. The label formatter preserves local class and lambda scopes and templated operators, including functions with deduced return types. The seasonal image wrapper has its own label so it can be distinguished from the underlying image load.

For a targeted investigation that needs the excluded implementation details, configure another build:

```sh
cmake --preset desktop -B build/trace-detail -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_ENABLE_TRACING=ON -DOPENBUS_TRACE_DETAILED=ON
cmake --build build/trace-detail --parallel 4
```

The profiler uses fixed-size thread-local timing buffers and batches compact records to temporary storage. JSON conversion normally occurs during orderly shutdown. Detailed traces also resolve names at shutdown. A forced termination can leave an incomplete capture. Instrumented functions still execute entry/exit hooks, and recorded functions incur clock reads even below the duration filter. Use an ordinary build and the matched frame benchmark for baseline performance measurements.

### Query captures locally on Windows

Keep the official native [Perfetto Trace Processor](https://perfetto.dev/docs/reference/trace-processor-cli) executable at `build/perfetto/trace_processor_shell.exe`. The [official download manifest](https://get.perfetto.dev/trace_processor) lists the native Windows x64 release URL and SHA-256 checksum for verification. The following commands run from the simulator root (`game/`) using the v60 CLI.

```powershell
$tp = '.\build\perfetto\trace_processor_shell.exe'
& $tp query --format markdown .\build\session-trace.json 'SELECT name, COUNT(*) AS calls, ROUND(SUM(dur)/1e6, 2) AS inclusive_ms FROM slice WHERE dur > 0 GROUP BY name ORDER BY inclusive_ms DESC LIMIT 20;'
```

Use `INCLUDE PERFETTO MODULE slices.self_dur;` and join `slice_self_dur` on `id` for self duration. Batch related queries in a SQL file with `& $tp query -f .\build\queries.sql .\build\session-trace.json`.

For repeated analysis of a large capture, keep the imported trace in a local server session. Run the server in one terminal and issue queries from a second terminal using the same `$tp` definition. Stop the server with Ctrl+C when finished.

```powershell
& $tp server http --ip-address 127.0.0.1 --port 9001 .\build\session-trace.json
# In a second terminal:
& $tp query --remote 127.0.0.1:9001 --format markdown 'SELECT COUNT(*) AS slices FROM slice;'
```

### Interpret aggregated traces

Perfetto slice durations are expressed in nanoseconds in SQL. Divide by 1,000,000 for milliseconds. Inclusive duration includes recorded children, so nested wrappers and repeated calls can sum to more than the elapsed session. Use self duration and the complete `args.signature` to distinguish work from its call chain. The 1 µs filter removes only short recorded events. In a detailed build, their entry and exit hooks still execute and can distort the apparent self duration of a hot loop.

Inspect cold texture loads separately from steady rendering. Compare the regular build and a focused trace on the same scene before treating a decoder or planner as a performance bottleneck. The renderer exposes `Images::load_file`, `Texture::upload`, `Renderer::render_primary`, `Renderer::render_mirrors` and `Renderer::shadow_map` separately. `validate_frame` separates repeated frame validation from cached mesh bounds and per-view packet selection. CPU submission times are distinct from the optional GPU elapsed-query times in the frame benchmark.

A hidden D92 cab load in Grundorf on the Radeon 760M at 1280 × 720 with traffic and sound disabled produced 994,847 events in a full capture (228.33 MiB). The focused build produced a median 37,823 events (10.51 MiB) across three captures, reducing median capture wall time to 1.06 s from 21.84 s for the original full capture. The regular executable took 0.61 s. A separate 180-frame warmed run with matching draw counts measured median frame times of 4.47 ms in the regular build and 7.26 ms with focused capture enabled. Use focused traces for attribution and regular benchmarks for absolute performance.


## Mirror resolution comparison

Use the same optimized executable, resolution, camera, map, scene settings and mirror update interval in both runs. For example:

```sh
./build/dev-desktop/omsi-native --hidden --camera cab --size 1280x720 \
  --no-audio --no-traffic --no-ui --mirror-size 1024 --no-dynamic-mirrors \
  --warmup 30 --benchmark 120 --benchmark-step 0 --benchmark-csv build/mirrors-fixed.csv
./build/dev-desktop/omsi-native --hidden --camera cab --size 1280x720 \
  --no-audio --no-traffic --no-ui --mirror-size 1024 --dynamic-mirrors \
  --warmup 30 --benchmark 120 --benchmark-step 0 --benchmark-csv build/mirrors-dynamic.csv
```

The Radeon 760M hardware comparison used three alternating 120-frame runs per configuration in the D92 cab on Grundorf. Main draw counts and mirror triangle counts matched. At a 1,024-pixel cap, median frame time changed from 7.27 ms to 4.82 ms and p95 from 9.90 ms to 6.15 ms. Median GPU time changed from 6.37 ms to 3.44 ms. The visible cab capture was pixel-identical between fixed and dynamic resolution. The two offscreen mirror targets were 64 × 64 while the visible target remained 1,024 × 1,024.

At the default 256-pixel cap median frame time changed from 5.37 ms to 5.08 ms and p95 from 6.86 ms to 6.36 ms. The llvmpipe software renderer was slower with mixed target sizes in the same workload, so use `--no-dynamic-mirrors` when measuring that provider. These figures are machine- and scene-specific. Capture fresh results with the same renderer and settings before comparing another build.

## Compare two builds before changing an engine

1. Run the **same command** in both builds with different output paths. Use the same provider first to estimate variation. Then substitute the new provider. Preserve the build type, simulation settings and content. Record any mirror, shadow or audio features that the candidate omits.
2. Run `--compare-frames baseline.csv candidate.csv`. It checks row numbering, numeric ranges, host-time sums, monotonically nondecreasing ticks, count of samples, viewport and frame counters. A malformed input returns 1. A count mismatch returns 2, prints up to ten differing fields in row order and reports the total differences. Sample 0 in a difference denotes the file-wide number of rows.
3. A match returns 0. The comparison ignores resident mesh and texture counts because cache layouts can differ. For each stage available in both files it prints the two sample counts, each P50 and P95, and candidate minus baseline milliseconds. Negative deltas indicate shorter sampled durations. Check the sample counts before interpreting a delta. Timers can be unavailable on some draws.
4. Check the saved journeys with `cmp`. Matching counts alone cannot establish the same transforms, shader output, material states, visible pixels, sound or vehicle behavior. Compare the cab, exterior, night and rain captures from the [graphics checklist](rendering.md) and run the [content tests](validation.md).
5. For a deliberate workload change such as removing mirrors, expect differing counters. Keep each report and inspect the change in draw volume before interpreting raw throughput. No automatic performance pass threshold is applied.

## Provider implementation

The host owns [Benchmark](../native/app/benchmark.hpp) and calls the same [measurement code](../native/app/benchmark.cpp) from the [CPU loop](../native/app/main.cpp) and the [desktop loop](../native/app/desktop.cpp). A replacement backend can use the existing [device interface](../native/render/frame.hpp) without implementing any timing operations. The [normals provider](../examples/normals/) is an example. To add device timing later, implement two optional methods.

1. `wait_idle()` drains pending work at each edge of the measurements. Return true when the guarantee holds. The default returns false. This operation occurs outside individual render calls and includes the final drain in wall time.
2. `timer()` returns an owning pointer to a reusable `RenderTimer` or an empty pointer. Each valid timer has `begin()`, `end()`, `ready()` and `elapsed_ns()`. The host begins the interval just before recording the render, ends it before presentation, polls for availability without blocking and reads nanoseconds only when a result is ready or the session has ended. Keep all provider operations on the calling graphics thread.
3. The host reserves up to eight timers. Frame `i` uses slot `i mod 8`, with `i` zero based. If the previous result there is late, the new frame has no graphics interval. The old query remains associated with the original row. After the final idle wait any remaining queries are read. The timer objects are destroyed before the device. Exception unwinding must release a partially recorded query.
4. The [Diligent context](../native/render/diligent/context.cpp) requests optional duration queries. It converts each completed `QueryDataDuration` to nanoseconds using its frequency. It drains the immediate context with `WaitForIdle` at measurement boundaries. The regular driving loop creates no duration queries. A driver without duration support still reports CPU and wall timings.

[Unit tests](../tests/app/benchmark.cpp) supply a provider whose timers become available only at the final wait, a provider with no timing support and a CPU sequence. They cover delayed row assignment, non-overlapping stage arithmetic, nearest ranks, label escaping and ring wraparound. [Installed tests](../tests/app/benchmarks.py) verify the measured tick sequence, static resume, cab mirrors, CSV rejection, SVG parsing and byte identity of saves from both paths when desktop support is enabled.

### Relationship to the original application

The local [form explorer](../recovered/forms.html#Tform_benchmark) identifies a timing window with a chart, radio groups, scale and scroll controls. In the reference build the show handler at `00808974` and several control handlers call `00807834`. The Ghidra MCP decompilation dispatches on the group at offset `0x394` to `008078a4` or `00807e24`. The [second form](../recovered/forms.html#Tform_bench2result) has a Save Picture dialog. Its button handler at `008012e8` selects a destination, constructs an image, calls `008014d0` and writes the result. See the [recovery guide](recovery.md) to inspect those addresses.

The native report follows the simulation, frame and provider boundaries in this codebase. Its stage names, 120-interval view, sampling policy, file formats and percentiles are native choices. The Delphi call categories, priority filters and original timer semantics have no one-to-one mapping in the report. Use the data for controlled comparisons between native runs.
