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

## Traffic, live map and texture reuse

The reference was OpenBus `f8083f7`. The candidate exits a traffic clearance check at the first obstruction, shares projected endpoints between adjacent top-down map segments and keeps recently retired textures in spare upload space. After the primary and mirror sweeps, the reader looks for textures that a turn could reveal. This can decode extra files. The CPU and GPU cache limits, active texture lifetime, simulation ticks, view distances and mirror schedule stayed the same.

Windows 11, Ryzen 9 7900X3D, GeForce RTX 3080 Ti with driver 621.47, Clang-cl 23.1 Release, Diligent Vulkan 1.4, no tracing. Both builds ran the [driving suite](../tests/quality/README.md) with seed 17, driving aids on, VSync off, 100 cars and 100 walkers requested, 60 Hz player scripts, staggered two-frame mirrors and no mirror FPS cap. The table uses 1280 × 720 and logical CPUs 0–11. The reference ran first in pass 1 and second in pass 2. Times are median / p95 / p99 milliseconds. Host time includes presentation. GPU work overlaps the host.

The three Kowloon 8A cases use 150 warmup frames and 6,800 measured frames per build per pass. Cab and the four other cities use live roads, one tick per frame and 500 m range. Travel uses baked roads and four ticks per frame to cover 27,800 ticks including warmup. The 1 km case uses baked roads, 120 Hz interpolation and SDL dummy audio. Audio is off elsewhere in this table. The other cities use 180 warmup and 3,900 measured frames each.

| Case and pass | Host reference | Host candidate | GPU reference | GPU candidate |
| --- | --- | --- | --- | --- |
| Cab 1 | 1.027 / 1.417 / 1.926 | 1.002 / 1.383 / 1.796 | 0.537 / 0.692 / 0.724 | 0.539 / 0.687 / 0.721 |
| Travel 1 | 1.904 / 2.668 / 5.274 | 1.839 / 2.540 / 3.728 | 0.695 / 0.878 / 1.000 | 0.690 / 0.830 / 0.958 |
| 1 km 1 | 0.802 / 1.320 / 1.897 | 0.798 / 1.306 / 1.840 | 0.588 / 0.625 / 0.680 | 0.593 / 0.630 / 0.691 |
| Cab 2 | 1.010 / 1.438 / 1.924 | 1.003 / 1.393 / 1.809 | 0.540 / 0.693 / 0.724 | 0.540 / 0.691 / 0.724 |
| Travel 2 | 1.920 / 2.667 / 5.180 | 1.860 / 2.527 / 3.716 | 0.696 / 0.869 / 1.023 | 0.691 / 0.820 / 0.961 |
| 1 km 2 | 0.793 / 1.320 / 1.879 | 0.804 / 1.315 / 1.919 | 0.599 / 0.631 / 0.689 | 0.592 / 0.631 / 0.694 |
| Grundorf 1 | 0.807 / 1.089 / 1.272 | 0.778 / 1.040 / 1.234 | 0.327 / 0.361 / 0.369 | 0.326 / 0.359 / 0.368 |
| Berlin 1 | 0.853 / 1.110 / 1.254 | 0.886 / 1.168 / 1.338 | 0.418 / 0.460 / 0.485 | 0.418 / 0.461 / 0.511 |
| Porto 1 | 1.096 / 1.374 / 1.585 | 1.055 / 1.340 / 1.558 | 0.578 / 0.603 / 0.633 | 0.578 / 0.604 / 0.636 |
| London 1 | 0.882 / 1.275 / 1.757 | 0.859 / 1.263 / 1.715 | 0.480 / 0.575 / 0.601 | 0.478 / 0.575 / 0.598 |
| Grundorf 2 | 0.815 / 1.108 / 1.293 | 0.778 / 1.035 / 1.194 | 0.323 / 0.365 / 0.373 | 0.328 / 0.346 / 0.364 |
| Berlin 2 | 0.878 / 1.124 / 1.266 | 0.863 / 1.094 / 1.235 | 0.417 / 0.461 / 0.490 | 0.417 / 0.463 / 0.493 |
| Porto 2 | 1.099 / 1.412 / 1.620 | 1.054 / 1.319 / 1.535 | 0.578 / 0.603 / 0.637 | 0.578 / 0.603 / 0.638 |
| London 2 | 0.885 / 1.262 / 1.679 | 0.857 / 1.240 / 1.683 | 0.478 / 0.575 / 0.600 | 0.479 / 0.574 / 0.598 |

Kowloon travel p99 fell 29.3% and 28.3%. Throughput including the final GPU drain rose from 496.4 to 519.3 and from 493.1 to 516.1 frames/s. The 1 km results were mixed. Berlin p95 rose 5.2% in pass 1 and fell 2.6% in pass 2. In Porto, median UI time fell from 104 to 83 µs in both passes. The GPU median stayed at 0.578 ms. Porto still exceeds 1 ms for a typical complete host frame.

### Long frames on the 8A drive

Each row covers one Travel run above. Overruns use the unrounded frame budget of 1000 / Hz milliseconds. Parentheses give the longest consecutive run. The counts measure host time in an uncapped benchmark.

| Build and pass | Over 120 Hz budget | Over 240 Hz budget | Worst host frame (ms) |
| --- | ---: | ---: | ---: |
| Reference 1 | 8 (1) | 106 (8) | 10.524 |
| Candidate 1 | 4 (1) | 56 (3) | 11.069 |
| Reference 2 | 11 (1) | 110 (10) | 12.136 |
| Candidate 2 | 5 (1) | 58 (1) | 10.116 |

At tick 3,716, host time fell from 7.73 to 2.48 ms and from 9.72 to 2.34 ms. At tick 16,700 it fell from 8.47 to 1.72 ms and from 8.34 to 1.65 ms. Tile publication still produces spikes. At tick 4,940, one pass rose from 9.20 to 11.07 ms and the other fell from 11.01 to 9.94 ms.

A separate `OPENBUS_VULKAN_STATS=1` Travel pair on this machine used 150 warmup and 5,520 measured frames. The number of loads that had to decode a file on demand fell from 253 to 42. The sum of synchronous uncached decode time and waits for uncached worker results fell from 221.14 to 40.96 ms. Worker decodes are identified by a positive decoder time in microseconds. The extra work is visible too. Successful reads ahead rose from 261 to 346, including 157 in the new peripheral pass. Upcoming uploads rose from 460 to 599. Demand uploads fell from 621 to 457. These instrumented figures explain where work moved. The timing tables use separate runs with logging off.

### Different workloads

The display-free `kowloon-crowd` planner requested 500 cars and 500 pedestrians. With four ticks per frame, 150 warmup and 2,300 measured frames per build per pass, host median / p95 fell from 5.572 / 6.827 to 4.778 / 5.695 ms and from 5.579 / 6.849 to 4.793 / 5.711 ms. The candidate ran second and then first. This is a CPU measurement.

With both mirrors every frame at 1280 × 720, host p95 rose 0.5%, 0.3% and 0.8% over three 2,300-frame passes after 150 warmup frames. A 33.12 ms candidate frame at tick 322 took 0.78 ms on the GPU. The same tick took 1.27 and 1.68 ms in the repeats, which both peaked at 5.29 ms. The first spike remains unexplained. With `OPENBUS_VULKAN_INDIRECT=0`, the separate 4,400-frame pass after 150 warmup frames changed host p95 by −1.0% in the cab, +1.1% in Travel and −10.7% in Porto.

At 1920 × 1080 the same machine used the normal OpenBus thread preferences without an external affinity mask. Each of the five live cab cases, Travel and the Kowloon 120 Hz audio case used 180 warmup and 3,600 measured frames per build in each order. The audio case used 500 m range and a baked minimap. Host p95 improved both times in Travel, the audio case, Grundorf, Porto and London. The changes in the Kowloon cab and Berlin reversed sign. Travel times below are median / p95 / p99 milliseconds.

| Case and pass | Host reference | Host candidate | GPU reference | GPU candidate |
| --- | --- | --- | --- | --- |
| Travel 1 | 1.937 / 2.552 / 4.620 | 1.865 / 2.534 / 3.933 | 0.939 / 1.047 / 1.145 | 0.946 / 1.065 / 1.172 |
| Travel 2 | 1.946 / 2.600 / 5.115 | 1.860 / 2.450 / 3.815 | 0.937 / 1.051 / 1.153 | 0.945 / 1.061 / 1.161 |

The full [driving suite](../tests/quality/scenarios.json) ran twice at 1280 × 720 with opposite build order. Beyond the cases above, each audio case used 180 warmup and 2,400 measured frames. Additional cadence, traffic and camera cases used 150 / 2,300, the occlusion, short mirror and diagnostics variants 150 / 2,100, and lighting and weather 120 / 1,440. Across the 33 cases, host median improved both times in 21. Host p95 fell in both runs for 16, changed direction for 11 and rose both times for 6. The latter were stationary, both mirrors, occlusion, enhanced lighting, enhanced snow and temporal AA. Temporal AA had the largest repeated increase at +5.1% and +1.6%. These are directions of change on one machine. Small changes are sensitive to scheduling.

Including the additional mirror, direct submission and 1080p runs, the comparison covered 84 drive pairs. All 238,380 sampled frames per build agreed on the 17 non-timing CSV fields, including tick, primary and mirror triangles, calls, textures and overlay counts. There were 233,780 matched GPU timings per build and 4,600 display-free planner samples.

A separate trial marked each draw visited by the main and mirror sweeps so the peripheral pass could skip it. Across two 2,300-frame comparisons with 150 warmup frames per case, dual-mirror throughput changed by −4.8% and +1.8% relative to the candidate. Temporal AA throughput fell 5.1% and 2.1%. The candidate omits these markers.

### Behaviour and image checks

The separate traffic benchmark ran five synthetic populations on the same machine with 25 warmup and 800 measured ticks per case. All 40 combinations of population, traffic model, update interval and serial or parallel preparation matched their reference trajectory and counters twice. Tick p95 fell in 37 of 40 serial runs and 31 of 40 runs with parallel preparation enabled.

One exception was Adaptive traffic updating every other tick at a junction. With parallel preparation enabled, p95 rose from 52 to 76 µs and from 51 to 73 µs. Six more half-rate Adaptive comparisons with alternating build order and the same tick counts preserved all 60 trajectory signatures. The median of those six p95 measurements rose from 64.9 to 72.9 µs at the junction and fell from 669.9 to 627.9 µs in the crowd. The installed Kowloon Adaptive case improved host p95 in both passes.

The [streaming checks](../tests/quality/README.md#L90) rendered every frame up to 16 checkpoints, including a turn in rain, both mirrors, cascaded shadows, temporal AA, snow and auto exposure. Five more checks used direct submission at 1280 × 720 and six used normal submission at 1920 × 1080. The reference for these checks alone added the same hidden capture switch to `f8083f7`. The timed drives used the original executable. The 27 final images, scenes and 106,014 ticks of simulation traces matched exactly.

At 1280 × 720 another 86 standard scenes, 12 map views, six extended cases, 21 driving response captures and ten moving checkpoints also matched. Those ten checkpoints compared a further 28,237 ticks. In total, all 162 image pairs had zero changed pixels. This checks the sampled views on one Windows GPU. It does not establish frame delivery latency or parity on another driver.

## Driving overlay and wheel diagnostics

The reference was OpenBus `912813c`. The comparison build included the overlay editor, wheel survey and optional driving responses. Both used the default overlay with Vanilla responses and the audit disabled. This measures normal driving overhead. The [ride captures](../tests/quality/README.md) evaluate intentional physical differences separately.

Windows 11, Ryzen 9 7900X3D, GeForce RTX 3080 Ti, Clang-cl Release and Diligent Vulkan at 1280 × 720. The `driving` suite used 500 m range, 100 cars and walkers each, 60 Hz player scripts, uncapped staggered two-frame mirrors, no audio and VSync off. The first pass ran 60 warmup and 360 measured frames per build on each of `kowloon-ui`, `kowloon-travel`, `grundorf-ui` and `porto-ui`. Whole-frame p95 changes were +8.87%, −5.21%, −7.36% and −1.88% respectively. Each pair matched primary and reflected workloads.

The Kowloon 8A repeats below used 150 warmup and 1,800 measured host/GPU pairs per build per row. The cab case advanced one tick per frame with live roads. Travel advanced four with the baked minimap. The candidate ran first in pair 1 and second in pair 2. Times are p50 / p95 / p99 milliseconds, including presentation on the host. GPU work can overlap the host.

| Case | Host reference | Host candidate | GPU reference | GPU candidate |
| --- | --- | --- | --- | --- |
| Cab 1 | 0.868 / 1.221 / 1.686 | 0.882 / 1.215 / 1.648 | 0.521 / 0.619 / 0.819 | 0.522 / 0.613 / 0.815 |
| Cab 2 | 0.883 / 1.206 / 1.661 | 0.887 / 1.215 / 1.640 | 0.521 / 0.622 / 0.850 | 0.520 / 0.621 / 0.826 |
| Travel 1 | 1.902 / 2.766 / 5.021 | 1.894 / 2.712 / 6.714 | 0.670 / 0.908 / 1.094 | 0.674 / 0.917 / 1.158 |
| Travel 2 | 1.900 / 2.726 / 5.379 | 1.848 / 2.646 / 5.106 | 0.627 / 0.921 / 1.114 | 0.641 / 0.923 / 1.128 |

The end-frame counts matched in both pairs. Cab reported 2,092 draw calls and 496,050 primary and 551,191 reflected triangles. Travel reported 8,216 calls and 1,460,492 primary and 367,028 reflected triangles. Cab p95 changed by −0.47% and +0.75% in the repeats. The first short-run increase did not recur. The first travel p99 rose by 1.693 ms and the second fell by 0.273 ms. The variable tail warrants longer matched samples before attributing a speed change to the driving code.

### Final Vanilla check

All five realism controls stayed at Vanilla for this comparison with `912813c`. The machine, settings and routes are the same as in the preceding investigation. The first eight rows use 150 warmup and 1,800 synchronized samples per build. The reference ran first in pass 1 and second in pass 2. The two long cab rows use 240 warmup and 6,600 measured frames with the candidate first in pass 1. All times are p50 / p95 / p99 in milliseconds.

| Case and pass | Host reference | Host candidate | GPU reference | GPU candidate |
| --- | --- | --- | --- | --- |
| Kowloon cab 1 | 0.858 / 1.164 / 1.630 | 0.848 / 1.228 / 1.567 | 0.525 / 0.623 / 0.823 | 0.525 / 0.621 / 0.813 |
| Kowloon cab 2 | 0.857 / 1.180 / 1.532 | 0.884 / 1.248 / 1.615 | 0.523 / 0.616 / 0.811 | 0.523 / 0.681 / 0.822 |
| Kowloon travel 1 | 1.877 / 2.647 / 4.643 | 1.897 / 2.640 / 4.910 | 0.632 / 0.916 / 1.065 | 0.606 / 0.899 / 1.071 |
| Kowloon travel 2 | 1.882 / 2.648 / 4.776 | 1.892 / 2.650 / 4.901 | 0.597 / 0.885 / 1.046 | 0.612 / 0.913 / 1.077 |
| Grundorf 1 | 0.765 / 1.009 / 1.162 | 0.767 / 1.003 / 1.168 | 0.311 / 0.360 / 0.368 | 0.314 / 0.360 / 0.367 |
| Grundorf 2 | 0.800 / 1.085 / 1.240 | 0.778 / 1.033 / 1.221 | 0.312 / 0.335 / 0.361 | 0.315 / 0.353 / 0.361 |
| Porto 1 | 1.132 / 1.442 / 1.664 | 1.133 / 1.463 / 1.666 | 0.585 / 0.610 / 0.869 | 0.587 / 0.604 / 0.847 |
| Porto 2 | 1.153 / 1.477 / 1.697 | 1.134 / 1.433 / 1.616 | 0.588 / 0.605 / 0.787 | 0.588 / 0.606 / 0.785 |
| Long cab 1 | 0.968 / 1.362 / 1.825 | 0.977 / 1.400 / 1.887 | 0.537 / 0.689 / 0.859 | 0.538 / 0.689 / 0.860 |
| Long cab 2 | 0.995 / 1.453 / 1.975 | 0.976 / 1.444 / 1.883 | 0.538 / 0.690 / 0.840 | 0.538 / 0.691 / 0.844 |

All tick and workload counters matched across 27,600 samples per build, including the primary and reflected triangles. Both shorter Kowloon cases finished with the counts reported above. Grundorf ended at 233 calls and 117,019 primary and 287,427 reflected triangles. Porto ended at 4,707 calls and 809,868 primary and 69,582 reflected triangles. The longer Kowloon cab drive reached 8,250 calls and 1,459,417 primary and 372,363 reflected triangles.

The shorter Kowloon cab samples showed host p95 increases of 5.53% and 5.69%. UI p95 rose from 0.079 to 0.098 ms and from 0.077 to 0.097 ms. GPU p95 was nearly unchanged in the first pass and rose 10.47% in the reverse order. On the longer drives host p95 changed by +2.80% and −0.67%. UI p95 changed from 0.090 to 0.094 ms and from 0.115 to 0.113 ms. Throughput changed by −0.93% and +0.96%. The changes vary with the sample window and run order. Retain the shorter cab case when investigating frame-time variation. These measurements do not isolate a persistent editor or simulation cost.

### Predictive AUTO clearance

The same build compared Vanilla and Predictive steering on Kowloon 8A with `--collisions` in both runs. Only `--no-auto-clearance` versus `--auto-clearance` changed. The machine, camera, UI, traffic, script and mirror settings matched the shorter drives above. Each row includes 150 warmup and 1,800 synchronized samples per mode. Vanilla ran first in pass 1 and second in pass 2. Times are p50 / p95 / p99 in milliseconds.

| Case and pass | Host Vanilla | Host Predictive | GPU Vanilla | GPU Predictive |
| --- | --- | --- | --- | --- |
| Kowloon cab 1 | 0.857 / 1.219 / 1.647 | 0.885 / 1.225 / 1.519 | 0.525 / 0.627 / 0.822 | 0.525 / 0.626 / 0.833 |
| Kowloon travel 1 | 1.898 / 2.514 / 4.352 | 1.921 / 2.587 / 4.400 | 0.599 / 0.883 / 1.055 | 0.605 / 0.889 / 1.038 |
| Kowloon cab 2 | 0.916 / 1.259 / 1.654 | 0.880 / 1.232 / 1.643 | 0.523 / 0.624 / 0.818 | 0.524 / 0.648 / 0.813 |
| Kowloon travel 2 | 1.894 / 2.592 / 4.147 | 1.867 / 2.525 / 4.214 | 0.646 / 0.884 / 1.082 | 0.625 / 0.864 / 1.067 |

All 7,200 samples per mode matched in tick and workload. Cab ended with the same 2,092 calls and primary and reflected counts as before. Travel ended at 8,219 calls and 1,459,780 primary and 367,868 reflected triangles. The difference from the earlier travel counts reflects enabling Solid contacts in both controls. Travel simulation p95 moved from 1.307 to 1.345 ms and from 1.316 to 1.301 ms. The [Berlin checks](../tests/quality/README.md#L143) measure actual course corrections separately, where the new vehicle pose intentionally changes the view.

## Opt-in lighting, weather and screen-space effects

The Windows Clang-cl Release build used the RTX 3080 Ti at 1366 ? 768 with driving aids enabled, one 20 ms tick per frame, 500 m scenery, staggered two-frame mirrors with no FPS cap, audio and VSync disabled. Kowloon ran the automatic 8A service with the driving manifest's traffic targets. Grundorf used the starting cab. Each run recorded 48 warmup and 180 paired host/GPU samples. The pre-change and final default runs had exact per-sample agreement in ticks, visible and culled draws, primary triangles and calls, mirror triangles and overlay counts.

| Map / default | Pre-change host median / p95 / p99 (ms) | Final host median / p95 / p99 (ms) | Pre-change GPU median / p95 (ms) | Final GPU median / p95 (ms) |
| --- | ---: | ---: | ---: | ---: |
| Kowloon | 1.051 / 1.443 / 8.355 | 1.079 / 1.667 / 5.629 | 0.585 / 0.720 | 0.544 / 0.749 |
| Grundorf | 0.829 / 1.105 / 1.361 | 0.850 / 1.123 / 1.450 | 0.351 / 0.410 | 0.357 / 0.413 |

Kowloon's host p95 increased 15.5% in the isolated final default run, triggering the 10% comparison review threshold. Its host median rose 2.6% and GPU median decreased 7.0%. The second final sweep recorded 1.082 / 1.611 / 5.333 ms host median / p95 / p99 for Kowloon and 0.840 / 1.150 / 1.361 ms on Grundorf. GPU timing varied across the sweeps. Preserve both results and investigate the Kowloon host tail in a longer controlled run. Separate enhanced surface, sky, precipitation and overlay programs remove enhancement-only shader branches from the Vanilla path.

The final enhancement sweep used the same workloads. The rain and snow pairs used matching authored weather rather than comparing with dry daylight. Each row has 180 paired samples.

| Case | Host median / p95 (ms) | GPU median / p95 (ms) | Median primary calls | Median reflected triangles |
| --- | ---: | ---: | ---: | ---: |
| Kowloon default | 1.082 / 1.611 | 0.771 / 1.744 | 1,414 | 436,506 |
| HDR, bloom, scattering, height fog | 1.110 / 1.968 | 1.092 / 1.518 | 1,414 | 436,506 |
| Cascaded shadows | 1.104 / 1.849 | 0.677 / 1.227 | 1,414 | 436,506 |
| SMAA | 1.104 / 1.722 | 0.980 / 1.677 | 1,414 | 436,506 |
| TAA | 3.160 / 4.049 | 0.812 / 1.485 | 1,414 | 436,506 |
| AO and screen-space GI | 1.201 / 2.446 | 0.780 / 2.356 | 1,414 | 436,506 |
| Kowloon rain reference | 1.260 / 1.696 | 0.670 / 0.964 | 1,403 | 436,558 |
| Enhanced surface wetness | 1.271 / 1.806 | 0.628 / 0.930 | 1,403 | 436,558 |
| Screen-space wetness | 1.669 / 2.279 | 0.825 / 1.023 | 1,403 | 436,558 |
| Grundorf default | 0.840 / 1.150 | 0.355 / 0.415 | 233 | 145,526 |
| Automatic exposure | 0.834 / 1.110 | 0.367 / 0.426 | 233 | 145,526 |
| Grundorf snow reference | 0.967 / 1.271 | 0.347 / 0.418 | 233 | 145,526 |
| Enhanced snowfall | 0.967 / 1.215 | 0.357 / 0.418 | 233 | 145,526 |

The intermediate implementation submitted an extra motion/depth pass for every screen-space effect. AO/GI's Kowloon host median was 3.013 ms and screen-space wetness was 3.247 ms. Sampling the main depth attachment directly for AO/GI and omitting motion history construction for wet reflections reduced their final medians to 1.201 and 1.669 ms. Native TAA remains CPU-limited by the additional moving-object geometry submission. A final wet-cab follow-up preserved opaque depth behind blended glass in wet-reflection-only views. It recorded 1.710 / 2.235 ms host and 1.227 / 2.293 ms GPU median / p95 for Kowloon wet reflections, with matching rain-reference host 1.257 / 1.827 ms and GPU 1.033 / 1.887 ms. Its default host medians / p95 were 1.088 / 1.577 ms on Kowloon and 0.839 / 1.257 ms on Grundorf, illustrating the tail variability. Sky, shadow and native UI quality retain their authored default settings.

The local captures, SVG timing charts and paired CSV data are retained under `build/quality/enhancements-before`, `enhancements-phase1-default`, `enhancements-phase1-enabled`, `enhancements-phase2`, `enhancements-final`, `enhancements-final-default-repeat`, `enhancements-vanilla-variants-default`, `enhancements-vanilla-variants-enabled` and `enhancements-wet-cab-final`. The default comparison report is in `enhancements-vanilla-variants-comparison`. The `enhancements-final-visual-candidate/preserved-comparison.json` comparison verified 11 preserved Grundorf and Berlin images, including rain, snow, fog, sunrise and night, with zero changed pixels and matching workloads. Each original successful image was checked against its recorded SHA-256 because the earlier full capture suite was incomplete. No original baseline was replaced. The 960 ? 540 enabled-effect captures under `enhancements-captures` also include the exterior cascade and reflection controls, the full effect combination, and both settings tabs. The corrected wet-cab view changed 26,605 pixels against the matching rain reference. The exterior cascade view changed 43,006 pixels against its clear-weather control. These are visible effects at the tested camera positions.

## World render scale and spawn-policy smoke comparison

The Windows Clang-cl Release build ran hardware Vulkan on the GeForce RTX 3080 Ti at a 1280 x 720 output. Each case used 20 warmup frames and 120 measured frames with four fixed ticks per frame (11.2 simulated seconds including warmup). Driving aids were enabled, audio and VSync disabled, 500 m range, all mirrors every frame with no mirror FPS cap. Kowloon used the 8A automatic service with 100 cars, 100 walkers, 50 scheduled bus targets and 20% passenger demand. Grundorf used the automatic tutorial service with 24 cars, 20 walkers and eight scheduled bus targets. The hidden hardware captures avoid desktop compositor variability. All five runs completed in under four wall-clock seconds each.

| Map / option | Host median / p95 / p99 (ms) | GPU median / p95 / p99 (ms) | Median primary calls | Median mirror triangles | Host frames under 1 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Kowloon 100% | 1.542 / 4.586 / 8.153 | 0.735 / 0.953 / 1.143 | 2,123 | 866,787 | 0 / 120 |
| Kowloon 75% | 1.590 / 4.860 / 7.916 | 0.646 / 0.848 / 0.949 | 2,123 | 866,787 | 0 / 120 |
| Kowloon Adaptive + seamless | 1.643 / 4.164 / 8.236 | 0.689 / 0.942 / 1.040 | 2,084 | 887,936 | 0 / 120 |
| Grundorf 100% | 0.901 / 1.177 / 1.354 | 0.309 / 0.339 / 0.393 | 232 | 184,672 | 83 / 120 |
| Grundorf 75% | 0.943 / 1.219 / 1.467 | 0.262 / 0.292 / 0.351 | 232 | 184,672 | 68 / 120 |

The 100% and 75% pairs match every recorded tick, primary draw count and triangle count, mirrored view and triangle count, and overlay count. GPU p95 fell by about 11% in Kowloon and 14% in Grundorf; host p95 rose slightly in both single runs. The traffic case changes the workload, with 179 agents at the final tick versus 194 in Vanilla. Its timing is a separate smoke measurement. Matched native, 75% and supersampled screenshots were reviewed for main scene alignment, mirror orientation and native UI placement. Keep `build/quality/graphics-traffic-options/manifest.json`, the five CSVs, diagnostic records and six PNG captures for reproduction. These short runs support correctness and a GPU-time observation, and longer matching runs are needed to assess host throughput and traffic outcomes.

### FSR 1 and spatial edge smoothing

A separate isolated Release build added the pinned FSR 1 EASU and RCAS pipeline and the contrast-gated edge filter. The final binary and SHA-256, exact case arguments, eight 120-sample CSVs and image captures are in `build/quality/graphics-traffic-options/spatial-final/`. These are the same two map workloads and hardware settings as the preceding comparison. The four modes on each map match every recorded primary and reflected workload and UI count.

| Map / option | Host median / p95 / p99 (ms) | GPU median / p95 / p99 (ms) |
| --- | ---: | ---: |
| Kowloon native | 1.677 / 5.242 / 14.170 | 0.712 / 0.955 / 1.066 |
| Kowloon linear 75% | 1.759 / 5.094 / 8.656 | 0.657 / 1.022 / 1.103 |
| Kowloon FSR 1 75% | 1.823 / 4.992 / 8.596 | 0.679 / 0.883 / 1.018 |
| Kowloon spatial edge smoothing | 1.814 / 5.302 / 8.605 | 0.722 / 0.936 / 1.228 |
| Grundorf native | 0.941 / 1.167 / 1.387 | 0.328 / 0.357 / 0.413 |
| Grundorf linear 75% | 0.971 / 1.232 / 1.478 | 0.262 / 0.291 / 0.347 |
| Grundorf FSR 1 75% | 0.958 / 1.234 / 1.401 | 0.301 / 0.327 / 0.387 |
| Grundorf spatial edge smoothing | 1.039 / 1.521 / 2.061 | 0.332 / 0.361 / 0.421 |

The FSR1 captures show the expected spatial sharpening and preserved native-resolution overlay. The 125% UI captures enlarge the anchored route header, gauges and minimap without changing the world. Other workspace build processes ran during portions of this short comparison, so use the timings as a feature smoke check with synchronized GPU data. Repeat with an otherwise idle host and longer representative travel before making throughput claims.

## Vulkan temporal SDK smoke comparison

Windows Clang-cl Release on the Ryzen 9 7900X3D and GeForce RTX 3080 Ti, 1280 x 720 output, used the same Kowloon and Grundorf driving workloads as the spatial comparison. Each of ten cases used 20 warmup and 120 measured real frames, four fixed simulation ticks per frame, the native driving HUD, per-frame mirrors and uncapped presentation. The spatial reference used 100% scale; the three native SDKs used the 67% render-scale selection. All rows match the per-frame ticks, primary and mirrored geometry counts, lights, particles and overlays. Generation cases used visible swapchain presentation; the other cases used offscreen targets.

| Map / option | Host p50 / p95 / p99 (ms) | GPU p50 / p95 / p99 (ms) |
| --- | ---: | ---: |
| Kowloon native | 1.607 / 7.793 / 13.832 | 0.685 / 0.919 / 1.060 |
| Kowloon DLSS | 3.691 / 6.122 / 10.056 | 1.325 / 1.538 / 1.760 |
| Kowloon FSR 3 | 3.852 / 6.574 / 10.954 | 1.039 / 1.234 / 1.426 |
| Kowloon XeSS | 3.796 / 6.030 / 10.877 | 1.310 / 1.560 / 1.734 |
| Kowloon XeSS + FSR 3 FG (visible) | 10.016 / 13.024 / 16.005 | 1.716 / 1.978 / 2.138 |
| Grundorf native | 0.959 / 1.218 / 1.363 | 0.329 / 0.354 / 0.415 |
| Grundorf DLSS | 1.304 / 1.650 / 1.794 | 0.841 / 0.870 / 0.926 |
| Grundorf FSR 3 | 1.360 / 1.634 / 1.874 | 0.539 / 0.566 / 0.623 |
| Grundorf XeSS | 1.313 / 1.722 / 2.000 | 0.824 / 0.862 / 0.908 |
| Grundorf XeSS + FSR 3 FG (visible) | 3.374 / 3.904 / 4.255 | 1.311 / 1.604 / 1.721 |

The SDK log confirms genuine evaluation of all three upscalers; each visible generation run presented 139 generated frames in addition to the 140 real frames, including warmup. The first frame resets history. DLSS-G reported unavailable on this adapter while DLSS SR continued. Reviewed eight real-frame images for orientation, visible scenery, mirrors and native HUD alignment. Retain `build/temporal-sdk/final-validation/manifest.json`, the ten paired CSVs, SDK logs and PNGs. These short cases demonstrate SDK execution and matching simulation workloads. Generation pacing adds host presentation delay and the visible-versus-hidden comparison includes compositor and swapchain work. Longer drives, motion-artifact evaluation, latency measurement and DLSS-G-capable hardware remain necessary for performance conclusions.

## Panini widescreen projection

Windows Clang-cl Release, Diligent Vulkan, Ryzen 9 7900X3D and RTX 3080 Ti. The 2560 x 1080 hidden drives used 500 m scenery, 30 cars, 30 walkers, five scheduled buses, driving aids, audio off, one simulation tick per frame, 15 warmup frames and 90 measured frames. Panini used 75% strength and 50% vertical squeeze. All measured frames had GPU timings. Match primary and reflected workloads by tick and packet counts before comparing. Grundorf had six mismatched mirror workloads under the default wall-clock mirror FPS cap, so its comparison uses the 84 matching rows. All 90 Kowloon rows matched.

| Map and projection | Paired samples | Host median / p95 / p99 (ms) | GPU median / p95 / p99 (ms) |
|---|---:|---:|---:|
| Grundorf Vanilla | 84 | 0.707 / 0.904 / 0.998 | 0.539 / 0.585 / 0.644 |
| Grundorf Panini | 84 | 0.705 / 0.916 / 1.161 | 0.540 / 0.585 / 0.644 |
| Kowloon Vanilla | 90 | 1.043 / 1.401 / 8.764 | 1.040 / 1.161 / 2.017 |
| Kowloon Panini | 90 | 1.043 / 1.389 / 8.895 | 1.045 / 1.164 / 2.017 |

The short paired runs show similar GPU cost. The Grundorf host tail increased, with no matching GPU tail change. The two-frame installed cab captures preserve the scene reports byte-for-byte, with mirrors and native UI visible. Retain the images, commands, logs and per-frame CSVs under the ignored `build/quality/panini-review/` directory. The screenshots were reviewed for framing; the optional vendor temporal SDK paths remain unverified on compatible hardware.

## Imported mesh locality

Windows Clang-cl Release, Diligent Vulkan, Ryzen 9 7900X3D and RTX 3080 Ti, with meshoptimizer 1.1. The 1366 x 768 driving suite used native driving UI, 500 m scenery, 100 cars and walkers, staggered mirrors, uncapped presentation and one 20 ms simulation tick per frame. Audio and VSync were disabled. Each case used 80 warmup and 1,200 measured paired host/GPU samples. All comparisons matched simulation ticks and primary and reflected scene workloads. Repeat runs used the same isolated executable in cache, vertex and Vanilla order.

| Map and preparation | Host median / p95 / p99 (ms) | GPU median / p95 (ms) | Source vertex bytes removed |
| --- | ---: | ---: | ---: |
| Kowloon Vanilla | 0.961 / 1.353 / 1.961 | 0.557 / 0.889 | 0 |
| Kowloon vertex | 0.969 / 1.351 / 2.106 | 0.554 / 0.857 | 360,576 |
| Kowloon cache | 0.976 / 1.377 / 2.159 | 0.555 / 0.894 | 360,576 |
| Grundorf Vanilla | 0.892 / 1.114 / 1.336 | 0.325 / 0.374 | 0 |
| Grundorf vertex | 0.887 / 1.121 / 1.339 | 0.325 / 0.373 | 149,120 |
| Grundorf cache | 0.885 / 1.120 / 1.237 | 0.324 / 0.373 | 149,120 |

The vertex mode removed 11,268 of 421,338 candidate vertices in Kowloon and 4,660 of 105,195 in Grundorf. Cache mode additionally prepared 37 and 5 opaque scenery variants respectively, accepting triangle reordering only where the simulated vertex cache improves. All modes retained the same allocated geometry buffer capacity during the drives (96 MiB in Kowloon and 48 MiB in Grundorf). In a fixed Kowloon cab view with direct drawing, allocated geometry buffers fell from 17,343,248 to 17,171,952 bytes with either optimization. These counters measure geometry allocations only. The fixed-view comparisons of the Kowloon cab, Grundorf cab and Grundorf exterior were pixel-identical to Vanilla, as were the direct Kowloon comparisons.

The timings show no consistent throughput improvement. Vanilla remains the default. An earlier, shorter sweep overlapped other builds and had more variable tail timings. Retain the final commands, manifests, paired CSVs and comparison JSONs under `build/quality/meshopt-final-*`. Use `OPENBUS_MESHOPT=vanilla`, `vertex` or `cache` before each launch with the driving suite below, selecting `^(kowloon-ui|grundorf-ui)$`, 80 warmup frames and 1,200 samples.

## Generated distant scenery LODs

Windows 11, Ryzen 9 7900X3D, RTX 3080 Ti, Clang-cl Release, Diligent Vulkan and meshoptimizer 1.1. Each 1366 x 768 UI-on driving case used 80 warmup and 1,200 synchronized host/GPU samples, 500 m scenery, 100 cars and walkers, one 20 ms simulation tick per frame, staggered two-frame mirrors and uncapped presentation. Audio and VSync were disabled. Vertex preparation was Vanilla. The final executable ran Aggressive, Balanced, Conservative and Vanilla in that order. All 10,800 candidate rows matched their reference on ticks, draw population, visibility, culled draws, packet calls, mirror update counts, lights, particles and overlays. Triangle reductions below use sums over all corresponding sampled frames.

| Map and scenery LOD | Primary / mirror triangle reduction | Host median / p95 / p99 (ms) | GPU median / p95 / p99 (ms) |
| --- | ---: | ---: | ---: |
| Kowloon Vanilla | 0% / 0% | 0.707 / 1.037 / 1.765 | 0.557 / 0.720 / 0.835 |
| Kowloon Conservative | 10.02% / 2.40% | 0.695 / 1.011 / 1.635 | 0.555 / 0.712 / 0.843 |
| Kowloon Balanced | 11.11% / 3.30% | 0.845 / 1.206 / 1.831 | 0.556 / 0.685 / 0.890 |
| Kowloon Aggressive | 11.41% / 3.61% | 0.786 / 1.169 / 1.782 | 0.559 / 0.780 / 0.987 |
| Grundorf Vanilla | 0% / 0% | 0.655 / 0.816 / 0.966 | 0.323 / 0.339 / 0.348 |
| Grundorf Conservative | 0.08% / 0.05% | 0.654 / 0.810 / 0.914 | 0.324 / 0.339 / 0.349 |
| Grundorf Balanced | 0.13% / 0.05% | 0.751 / 0.947 / 1.183 | 0.325 / 0.341 / 0.350 |
| Grundorf Aggressive | 0.13% / 0.05% | 0.685 / 0.888 / 1.044 | 0.325 / 0.342 / 0.355 |
| Porto Vanilla | 0% / 0% | 0.958 / 1.244 / 1.789 | 0.591 / 0.612 / 0.685 |
| Porto Conservative | 2.03% / 0% | 1.031 / 1.362 / 2.079 | 0.591 / 0.617 / 0.694 |
| Porto Balanced | 2.19% / 0% | 0.969 / 1.154 / 1.562 | 0.590 / 0.611 / 0.684 |
| Porto Aggressive | 2.22% / 0% | 1.035 / 1.327 / 1.808 | 0.597 / 0.617 / 0.685 |

An earlier planner implementation invalidated static visibility on camera changes. The final implementation applies variant selection after publishing original ordered packets, and eager preparation omits meshes with no useful reduction. Conservative Kowloon host p95 was 1.001 ms against 1.010 ms in the preceding cached-planner sweep and 1.011 ms against 1.037 ms in the final sweep. Balanced reduced Kowloon GPU p95 but increased host frame time. Simulation timings varied across sweeps, and another simulator process was active during portions of the investigation. The data support a geometry reduction and a small potential GPU benefit, with no consistent overall throughput gain. Vanilla remains the default. Allocated geometry buffer capacity stayed at 96 MiB, 48 MiB and 80 MiB respectively across the three drives.

The 1280 x 720 fixed Kowloon cab and elevated city captures at all three generated levels were pixel-identical to Vanilla. The elevated view reduced 620,192 triangles to 543,964 in Aggressive mode. In Grande Porto's elevated view, Conservative, Balanced and Aggressive changed 0.0036%, 0.0040% and 0.0073% of pixels respectively, with the last mode changing approximately 28 pixels by more than eight colour levels. Grundorf exterior was pixel-identical. The direct Vulkan elevated Kowloon pair was pixel-identical with allocated geometry declining from 12,429,776 to 12,109,812 bytes. These are geometry allocations only. Review continuous motion and transitions on additional models before expanding eligibility or changing defaults.

Retain the commands, paired CSVs, comparison JSON, images and scene reports under `build/quality/lod-release-*` and the preceding `lod-cached-*` runs. Use the driving suite below with `--case '^(kowloon-ui|grundorf-ui|porto-ui)$'`, `--warmup 80`, `--samples 1200` and `--scenery-lod 0..3`. Elevated fixed cameras use `--look-at bus 0 32 -65 0 5 130 65` for Kowloon and `--look-at bus 0 25 -50 0 4 120 65` for Porto.

## Map performance options on integrated and discrete Vulkan

Windows 11, Ryzen 9 7900X3D, Clang-cl Release, NVIDIA GeForce RTX 3080 Ti (32.0.16.2147) and integrated AMD Radeon Graphics (32.0.21030.2001). Each hidden 1366 x 768 case ran 48 warmup and 600 timed frames, with synchronized GPU samples, one 20 ms tick per frame, seed 17, driving aids, live roads, 500 m range, staggered two-frame mirrors without a refresh cap, 60 Hz player scripts, 100 cars and 100 walkers. Audio and VSync were off. Kowloon drove the automatic 8A service. Grundorf and Porto used their starting cabs. Median planned primary packets were 2,099, 233 and 4,732 respectively. Mesh preparation was Vanilla.

The first column of measurements uses the earlier executable with adapter selection added. The remaining columns use the final executable with the [map controls](rendering.md) off, seven enabled with CPU draw assembly, and all eight enabled. Host columns give median / p95 / p99 in ms. GPU columns give median / p95 in ms. All cases matched the original ticks, visible and culled draws, calls, primary and reflected triangles, mirror counts, lights, particles and overlays on every row.

| Adapter and map | Original host | Off host | CPU host | All host | Off GPU | All GPU |
| --- | --- | --- | --- | --- | --- | --- |
| RTX Kowloon | 0.903 / 1.354 / 1.921 | 0.877 / 1.229 / 1.913 | 0.882 / 1.334 / 2.010 | 0.804 / 1.228 / 1.919 | 0.558 / 0.703 | 0.568 / 0.766 |
| RTX Grundorf | 0.705 / 0.914 / 1.115 | 0.663 / 0.855 / 1.028 | 0.679 / 0.873 / 1.053 | 0.693 / 0.871 / 1.020 | 0.329 / 0.378 | 0.338 / 0.386 |
| RTX Porto | 1.561 / 3.366 / 9.556 | 0.927 / 1.302 / 1.832 | 0.876 / 1.085 / 1.437 | 0.964 / 1.187 / 1.519 | 0.597 / 0.616 | 0.607 / 0.695 |
| Radeon Kowloon | 21.742 / 24.256 / 24.761 | 23.096 / 24.473 / 25.062 | 21.711 / 24.293 / 24.847 | 21.602 / 24.496 / 25.126 | 23.099 / 24.465 | 21.600 / 24.508 |
| Radeon Grundorf | 11.263 / 12.329 / 12.481 | 10.344 / 12.338 / 12.437 | 11.428 / 12.397 / 12.687 | 11.228 / 12.262 / 12.445 | 10.915 / 12.329 | 11.241 / 12.256 |
| Radeon Porto | 24.351 / 25.839 / 26.148 | 24.290 / 25.759 / 26.104 | 24.347 / 25.984 / 26.303 | 23.630 / 25.601 / 26.116 | 24.294 / 25.756 | 23.631 / 25.593 |

Porto's initial RTX run coincided with other workspace activity. Its off repeat was substantially faster. Use the same-executable controls for interpreting the options. CPU assembly gave the lowest RTX Porto median and p95. The Radeon remained GPU-limited and its p95 changed little across the three maps. Grundorf's all-on median increased on both devices relative to off. Single runs in each configuration and short travel limit attribution. The Radeon Porto CPU case used the quality runner with Steam integration disabled. These measurements exclude startup and cannot establish a loading or tile-transition gain.

All six original and all-on three-frame PNG pairs were byte-identical on their respective adapters. Six additional four-frame RTX pairs matched using shadow and mirror removal, 75% scale with FSR 1 and SMAA requested, HDR with bloom and cascades and AO, 1 km mirrors every frame, TAA with Panini, and static occlusion with opaque batching. The scaled pair used meshoptimizer vertex mode and the HDR pair used cache mode. These checks apply at the sampled poses.

Reproduce with the driving command below, selecting `--case '^(kowloon|grundorf|porto)-ui$'` and `--map-optimizations off`, `cpu` or `all`. Set `OPENBUS_VULKAN_INTEGRATED=1` for the Radeon. The local `build/map-review/` directory holds the manifest, scripts, paired CSVs, PNGs, logs and summary. The `final`, `control` and `cpu` files correspond to all, off and CPU. The `after` files cover an intermediate compute implementation.

## Minimum object size fade

Windows 11, Ryzen 9 7900X3D, RTX 3080 Ti, Clang-cl Release and Diligent Vulkan. Compare the preserved hard-cutoff executable with the current fade executable at 1366 x 768 using the UI-on driving suite, 80 warmup and 900 synchronized frames per case. The active cases used a main minimum ratio of .008, a reflected ratio of .01 and a mirror pixel minimum of 2. The Kowloon zero case disabled all three size filters. All paired rows matched ticks, draw population, visibility, culling, primary and reflected triangle counts, calls, mirror updates, lights, particles and overlays.

The initial fade implementation incurred repeated material resolution for partial coverage. In Porto the median host rendering phase rose from .442 to .597 ms. The revised implementation retains resolved material inputs for fading sections while submitting current coverage. In a reverse-order comparison the rendering phase medians were .301/.333 ms in Kowloon, .253/.261 ms in Grundorf, .455/.495 ms in Porto, and .341/.350 ms for Kowloon with size filters disabled (hard/fade). Another simulator and a build process were active during portions of the reverse sweep; synchronized GPU tails and complete host times varied substantially. These capture sets establish matching geometry workloads and expose the CPU preparation cost, but do not support a conclusive discrete-GPU throughput comparison. Keep both sets under `build/quality/object-fade-*` and `object-fade-final-*`.

The same hardware's integrated AMD Radeon Vulkan adapter provided an independent GPU-bound comparison using 600 paired samples per case with the same warmup and scene settings. All workload fields again matched on every row. GPU p95 increased by 1.4–2.4% in the three active cases and 2.8% in the zero-filter case; the full-coverage shader path still incurs the coverage test. Retain `build/quality/object-fade-integrated-*`.

| Scene | Hard host median / p95 / p99 (ms) | Fade host median / p95 / p99 (ms) | Hard GPU median / p95 / p99 (ms) | Fade GPU median / p95 / p99 (ms) |
| --- | ---: | ---: | ---: | ---: |
| Kowloon | 22.104 / 23.229 / 23.920 | 22.475 / 23.613 / 24.248 | 22.098 / 23.232 / 23.902 | 22.481 / 23.605 / 24.264 |
| Grundorf | 11.105 / 12.253 / 12.435 | 11.276 / 12.539 / 12.706 | 11.356 / 12.233 / 12.421 | 11.537 / 12.526 / 12.703 |
| Porto | 23.955 / 24.943 / 25.196 | 24.312 / 25.272 / 25.535 | 23.960 / 24.920 / 25.172 | 24.303 / 25.260 / 25.510 |
| Kowloon zero filters | 22.051 / 23.262 / 23.796 | 22.804 / 23.921 / 24.276 | 22.071 / 23.252 / 23.790 | 22.796 / 23.909 / 24.269 |

Fixed 1280 x 720 Kowloon cab and elevated captures were pixel-identical to the hard cutoff, including a stronger main ratio of .04 and mirror ratio of .03. With every size filter disabled, the elevated Kowloon comparison was pixel-identical. The elevated Porto capture changed nine pixels, six by more than eight colour levels. Synthetic direct and indirect Vulkan tests verify approximately half coverage at the fade midpoint, stable consecutive frames, visibility of the surface behind the rejected pixels, matching motion/depth coverage, and exact restoration to full visibility. Retain the fixed-view images, manifests and comparison JSON alongside the paired driving CSVs.

## What to measure next

1. **Porto primary submission.** A separate 1 km diagnostic view contained about 18,000 packets, 16,845 static packets and 380 depth-state changes. The planner could retain the sorted static order, yet the main thread still rebuilt many [indirect commands](../native/render/diligent/indirect.cpp). Measure argument assembly, descriptor changes, buffer uploads and driver calls separately. Try reusing larger spans across compatible passes. Verify first-instance indices, depth writes, glass order, day/night switches and texture-table rollover against the direct Vulkan path. A separate list of weak mesh owners gave no consistent improvement across four maps.
2. **Kowloon mirror planning.** A wide reflection can cost more than the driver's view. The [planner](../native/render/plan.cpp) now divides the visible work using previous interval costs. In two matched 1 km runs this reduced host p95 from 1.683 to 1.634 ms and from 1.665 to 1.625 ms. The longer run measured 5,370 frames with both mirrors every frame, 120 Hz interpolation, baked roads, dummy audio and CPU affinity 0–11. Trace collection, worker wait and packet ordering separately during a turn. Compare the wide and narrow synthetic views, then verify the exact sequence of stages, distance ties and shadow casters.
3. **Travel and late frames.** Revisit 8A ticks 4,940, 12,508, 22,464 and 23,252 with four simulation steps per frame. Time the region handover, draw validation and texture promotion separately. Separate frames advancing the 50 Hz simulation from interpolated frames. Cross those groups with the number of mirrors updated. Inspect the slowest rows in the local Perfetto Trace Processor for traffic synchronization, vehicle scripts, approaching trains, tile publication, audio preparation and texture uploads. Repeat the same bridge, junction and tile transition warm and cold. Record p99, worst row, consecutive misses and final GPU drain. Compare input-to-present latency as well as throughput before considering another frame in flight.
4. **Navigation and HUD.** In matched 2,130-frame drives with baked roads, route bounds reduced median UI preparation from 55 to 29 µs in Berlin and 28 to 18 µs in Kowloon. Porto stayed at 22 µs. Check tile boundaries, same-map service changes, sharp turns, perspective buildings, mirror clearance and high-DPI labels. Keep the route, scheduled buses and player marker live. Compare captured pixels before accepting any change to the default roads.
5. **Adaptive traffic.** Compare Vanilla and Adaptive with the same seeds, schedules and spawn targets. Measure queue discharge, headway distributions, hard braking, blocked junction time, pedestrian conflicts and bus punctuality alongside CPU cost. Prioritize merging, gap acceptance and yielding near stops. Run each model twice at both supported traffic cadences and compare [trajectory signatures](../tests/quality/traffic.cpp) within each configuration. Keep collision and signal decisions on completed simulation ticks.
6. **Graphics after the CPU target.** Check sustained timings with audio, the driving UI, actual mirror cadence and a moving camera on more than one machine. The Vulkan sampler has a selectable maximum anisotropy of 1 through 16, default 8. Measure texture shimmer and bandwidth across its settings. For temporal upscaling and frame generation, first validate previous transforms for scenery, articulated buses, traffic and wheels, disocclusion, camera cuts and mirror history. Composite the HUD at output resolution. Evaluate DLSS, temporal AMD FidelityFX Super Resolution, XeSS and MetalFX against available devices and backends. Report real rendered frames, generated frames and latency separately. The temporal SDK paths now require longer visual and latency comparisons, including hardware that supports DLSS-G. XeFG and MetalFX require additional presentation providers.

## Reproduce the comparison

Use the [driving suite](../tests/quality/README.md) with a new output directory for each build. Keep each simulator process below five minutes. The following PowerShell example assumes `OPENBUS_DIR` points to the installed content.

```powershell
$exe = 'build/windows-clang-desktop/omsi-native.exe'
python tests/quality/run.py benchmark --suite driving --case 'ui$' --binary $exe --game-dir "$env:OPENBUS_DIR" --renderer hardware --size 1366x768 --warmup 48 --samples 600 --timeout 265 --output build/quality/ui-candidate
python tests/quality/run.py benchmark-compare --binary $exe --baseline build/quality/ui-reference --candidate build/quality/ui-candidate --output build/quality/ui-comparison.json
```

Create `ui-reference` first with the same command and reference executable. Use the [frame timing guide](profiling.md) for trace collection and SQL. Enable `OPENBUS_VULKAN_STATS=1` only for diagnosis. Use untraced Release builds for timing decisions, and keep diagnostic counters, CPU affinity, driver, camera, weather and content versions in the run notes. Recheck on Linux Vulkan and a second GPU before treating these figures as portable.

## Advanced Graphics defaults

Windows Clang Release, Ryzen 9 7900X3D and RTX 3080 Ti on Diligent Vulkan. The offline cab runs used 1280 × 720, a 500 m range, automatic driving, HUD, no audio, uncapped mirrors every frame and four simulation ticks per frame. The routes were Grundorf's default service and HK West Kowloon 8A, tour 1, trip 14 at 13:20 from entry 6 with Replay paint. The comparison used the same executable and explicitly set all eight performance switches. Scenery batching and wall occlusion stayed off because they can change visibility or equal-depth ordering.

After screening individual switches, compare all eight off with just `--persistent-commands --mirror-hierarchy` enabled. Each pass measured 450 synchronized frames after 50 warmups. Pass 1 measured the pair before the reference and pass 2 reversed the order. Values are host and GPU median / p95 milliseconds. Raw CSVs, launch arguments and captures are in local `build/advanced/` (passes d and e, suffix x for reference and pm for the pair).

| Drive | Pass | Reference FPS | Pair FPS | Reference host | Pair host | Reference GPU | Pair GPU |
|---|---:|---:|---:|---|---|---|---|
| Kowloon | 1 | 640.5 | 676.8 | 1.472 / 2.162 | 1.396 / 2.011 | 0.734 / 1.323 | 0.659 / 0.961 |
| Kowloon | 2 | 669.3 | 676.1 | 1.432 / 2.021 | 1.411 / 2.026 | 0.665 / 1.122 | 0.656 / 0.858 |
| Grundorf | 1 | 877.6 | 869.3 | 1.042 / 1.553 | 1.058 / 1.491 | 0.310 / 0.376 | 0.329 / 0.397 |
| Grundorf | 2 | 876.3 | 891.6 | 1.040 / 1.508 | 1.013 / 1.575 | 0.342 / 0.418 | 0.328 / 0.375 |

All paired frames matched tick, primary and mirror triangle counts, planned calls, lights, particles and overlays. The last Kowloon frame had 2,051 calls and 977,835 mirror triangles. Grundorf had 613 calls and 109,509 mirror triangles. Separate frame 40 PNGs were byte-identical on each map. The pair improved Kowloon throughput in both orders. Grundorf varied by about -1% to +2%. The result is hardware and scene dependent. Other switches showed no consistent additional gain across the two maps. Terrain caching writes to disk and extended streaming changes lookahead. Use explicit switches to reproduce these comparisons with the [current defaults](rendering.md#map-performance-controls).

## Texture filtering default

Windows Clang Release, Ryzen 9 7900X3D and RTX 3080 Ti, Diligent Vulkan. The preceding two offline cab drives ran at 1920 x 1080 with persistent draws and mirror hierarchy enabled. Each run used 50 warmup frames and 450 synchronized samples. The order was 8x, 16x, 16x, 8x. Ticks, visible draws, calls, triangles, mirrors, reflected triangles and overlays matched frame by frame. Each cell gives median / p95 in milliseconds.

| Drive | Filter | Host pass 1 | GPU pass 1 | Host pass 2 | GPU pass 2 |
|---|---|---|---|---|---|
| Grundorf | 8x | 1.039 / 1.622 | 0.475 / 0.702 | 1.011 / 1.512 | 0.468 / 0.674 |
| Grundorf | 16x | 1.006 / 1.487 | 0.474 / 0.680 | 1.033 / 1.480 | 0.474 / 0.659 |
| Kowloon | 8x | 1.402 / 1.935 | 1.005 / 1.292 | 1.441 / 2.034 | 0.992 / 1.742 |
| Kowloon | 16x | 1.402 / 2.038 | 1.011 / 1.248 | 1.403 / 2.146 | 1.006 / 1.291 |

The 16x Kowloon GPU medians and host p95 were slightly higher in both orders. The differences are small and the GPU tails vary. Keep 8x by default and offer 16x for sharper angled textures. Local CSVs and launch logs are under `build/advanced/` with prefixes `Gfilter` and `Kfilter`.
