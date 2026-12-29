# Rendering performance and next investigations

**The open target is a complete host frame under 1 ms with the driving aids visible.** Start with Porto's primary view and Kowloon's wide mirror. A fast median can hide a slow simulation tick, a reflected view or a late upload. Keep the speed display, navigation map and presentation in the timed frame.

## Five-map reference

The Windows 11 comparison used a Ryzen 9 7900X3D, GeForce RTX 3080 Ti, Clang-cl Release, Diligent Vulkan and a 1366 × 768 drawable. Each case ran 48 warmup frames followed by 600 measured frames. All 3,000 host frames have matching GPU timings. The reference used the earlier renderer with driving aids enabled. The candidate used the updated renderer and HUD. Both used live roads, 500 m scenery, one 20 ms simulation tick per frame, 60 Hz player scripts, staggered two-frame mirrors with no FPS cap, 100 cars, 100 walkers, audio off and VSync off. Kowloon ran the automatic 8A service. The other cases exercised their starting cab views.

Times are milliseconds. Host time includes presentation. GPU work overlaps host work. The last column counts complete host frames strictly below 1 ms.

| Map | Reference median / p95 | Current median / p95 | Current p99 | GPU median / p95 | Under 1 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| HK West Kowloon | 5.305 / 6.943 | 1.024 / 1.539 | 2.658 | 0.587 / 1.224 | 255 / 600 |
| Grundorf | 2.172 / 2.825 | 0.855 / 1.113 | 1.361 | 0.329 / 0.377 | 504 / 600 |
| Berlin-Spandau | 3.709 / 4.810 | 0.944 / 1.253 | 1.691 | 0.443 / 0.841 | 399 / 600 |
| Grande Porto 2022 | 6.861 / 8.174 | 1.254 / 1.633 | 2.083 | 0.602 / 1.143 | 0 / 600 |
| London | 4.002 / 5.431 | 0.934 / 1.333 | 2.329 | 0.502 / 1.077 | 402 / 600 |

The primary and reflected workloads matched on every row. The strict comparison passed Kowloon, Grundorf and Berlin. It flagged Porto and London for two fewer overlay items on every frame. Those starts have no service line. The [driving header](../native/app/interface.cpp) omits the empty line badge and its placeholder text. Keep the original captures and record this difference when reviewing a new baseline. These figures describe one machine and a short route segment.

## What to measure next

1. **Porto primary submission.** A separate 1 km diagnostic view contained about 18,000 packets, 16,845 static packets and 380 depth-state changes. The planner could retain the sorted static order, yet the main thread still rebuilt many [indirect commands](../native/render/diligent/indirect.cpp). Measure argument assembly, descriptor changes, buffer uploads and driver calls separately. Try reusing larger spans across compatible passes. Verify first-instance indices, depth writes, glass order, day/night switches and texture-table rollover against the direct Vulkan path. A separate list of weak mesh owners gave no consistent improvement across four maps.
2. **Kowloon mirror planning.** A wide reflection can cost more than the driver's view. The [planner](../native/render/plan.cpp) now divides the visible work using previous interval costs. In two matched 1 km runs this reduced host p95 from 1.683 to 1.634 ms and from 1.665 to 1.625 ms. The longer run measured 5,370 frames with both mirrors every frame, 120 Hz interpolation, baked roads, dummy audio and CPU affinity 0–11. Trace collection, worker wait and packet ordering separately during a turn. Compare the wide and narrow synthetic views, then verify the exact sequence of stages, distance ties and shadow casters.
3. **Travel and late frames.** Separate frames advancing the 50 Hz simulation from interpolated frames. Cross those groups with the number of mirrors updated. Inspect the slowest rows in the local Perfetto Trace Processor for traffic synchronization, vehicle scripts, approaching trains, tile publication, audio preparation and texture uploads. Repeat the same bridge, junction and tile transition warm and cold. Record p99, worst row, consecutive misses and final GPU drain. Compare input-to-present latency as well as throughput before considering another frame in flight.
4. **Navigation and HUD.** In matched 2,130-frame drives with baked roads, route bounds reduced median UI preparation from 55 to 29 µs in Berlin and 28 to 18 µs in Kowloon. Porto stayed at 22 µs. Check tile boundaries, same-map service changes, sharp turns, perspective buildings, mirror clearance and high-DPI labels. Keep route, traffic and player markers live. Compare captured pixels before accepting any change to the default roads.
5. **Adaptive traffic.** Compare Vanilla and Adaptive with the same seeds, schedules and spawn targets. Measure queue discharge, headway distributions, hard braking, blocked junction time, pedestrian conflicts and bus punctuality alongside CPU cost. Prioritize merging, gap acceptance and yielding near stops. Run each model twice at both supported traffic cadences and compare [trajectory signatures](../tests/quality/traffic.cpp) within each configuration. Keep collision and signal decisions on completed simulation ticks.
6. **Graphics after the CPU target.** Check sustained timings with audio, the driving UI, actual mirror cadence and a moving camera on more than one machine. The Vulkan sampler already uses up to 8× anisotropy on eligible textures. Investigate a selectable limit and measure texture shimmer and bandwidth. For temporal upscaling and frame generation, first validate previous transforms for scenery, articulated buses, traffic and wheels, disocclusion, camera cuts and mirror history. Composite the HUD at output resolution. Evaluate DLSS, AMD FidelityFX Super Resolution, XeSS and MetalFX against available devices and backends. Report real rendered frames, generated frames and latency separately. These integrations remain future work.

## Reproduce the comparison

Use the [driving suite](../tests/quality/README.md) with a new output directory for each build. Keep each simulator process below five minutes. The following PowerShell example assumes `OPENBUS_DIR` points to the installed content.

```powershell
$exe = 'build/windows-clang-desktop/omsi-native.exe'
python tests/quality/run.py benchmark --suite driving --case 'ui$' --binary $exe --game-dir "$env:OPENBUS_DIR" --renderer hardware --size 1366x768 --warmup 48 --samples 600 --timeout 265 --output build/quality/ui-candidate
python tests/quality/run.py benchmark-compare --binary $exe --baseline build/quality/ui-reference --candidate build/quality/ui-candidate --output build/quality/ui-comparison.json
```

Create `ui-reference` first with the same command and reference executable. Use the [frame timing guide](profiling.md) for trace collection and SQL. Enable `OPENBUS_VULKAN_STATS=1` only for diagnosis. Use untraced Release builds for timing decisions, and keep diagnostic counters, CPU affinity, driver, camera, weather and content versions in the run notes. Recheck on Linux Vulkan and a second GPU before treating these figures as portable.
