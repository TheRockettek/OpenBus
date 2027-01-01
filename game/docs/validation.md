# Validation and reproducibility

These tests answer four separate questions. Can a new build run without any installation? Can it use the supplied data? Can it reproduce a journey after a restart? Does running the native code leave the installation unchanged? A test can pass one question and leave the other three open. Read [coverage](coverage.md) alongside this chapter.

For the installed-content distance and rotation matrix, paired layer-off controls and exact screenshot comparisons, see the [quality testing guide](../tests/quality/README.md). The default display test also verifies independently expected depth and material order at multiple camera angles and distances.

For the fixed-camera report, original frame comparisons and the two reported screenshot defects, see [visual parity](visual-parity.md). The [waiting passenger checks](waiting.md) include a tile-by-tile map inventory and independent 3D measurements for London. For the other scene measurements see [road edges](roads.md), [lighting](lighting.md) and [the saved SD84 cab](vehicle.md#saved-cab-verification).

## Prepare the environment

From the simulator root (`game/`), point `OPENBUS_DIR` at the local data root. Keep all outputs in a separate build directory. Use a separate directory per compiler and configuration. The executable prints errors on standard error and a compact report on standard output.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
test -d "$OPENBUS_DIR/maps" && test -d "$OPENBUS_DIR/Vehicles"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
mkdir -p build/validation
ctest --test-dir build --output-on-failure
```

The ordinary CTest targets use examples and synthetic fixtures. They do not need the original Windows executable, a network connection or a running Steam client. Linux desktop tests use SDL’s offscreen driver, a software Vulkan adapter and an installed font. The audio test supplies a fixture and a dummy output. Python integration tests are registered when the required interpreter is available.

### Test map

| Test or family | Main assertions | Source |
|---|---|---|
| `script`, `expression` | Stack operations, string and numeric behavior, conditionals, macros, constants, events and an arithmetic CLI expression | [Script tests](../tests/script.cpp) |
| `demo-script`, `demo-cli` | The included example runs through both C++ embedding and CLI. The CLI verifies a final count of six | [Counter script](../examples/counter.osc), [C++ host](../examples/console.cpp) |
| `terrain`, `profile` | Grid decoding and the separate historical comparison profile's file handling using temporary fixtures | [Terrain](../tests/terrain_test.py), [profile](../tests/profile_test.py) |
| `host`, `help` | Case folding, unsafe or conflicting paths, controls, time, parser error cases, cameras, terrain layers, body geometry and usage text | [Host](../tests/app/core.cpp) |
| `route-audit` | Synthetic route, wheel surveys, grouped surface events, tile positions, Unicode stop names, protected report paths and incomplete runs | [Route audit](../tests/app/route_audit.py) |
| `vehicle-response` | Default, intermediate and full grip, suspension and passenger loads, missing surfaces and settled weight | [Response checks](../tests/vehicle/response.cpp) |
| `hud-editor` | Responsive layout, history, anchored resizing, exact values, text editing, compatibility with older profiles and draft cancellation | [Overlay checks](../tests/app/hud_editor.cpp) |
| `render-plan` | Cull totals, stable transparent order, mirror recursion avoidance, shadow depth mapping, invalid indices, nonfinite values and resource lifetime | [Planner](../tests/render/contract.cpp) |
| `display` | Diligent Vulkan projection, depth ties, occlusion, overlay origin, texture replacement, mipmap switching, masks, particles, mirrors, caching, timing and resized readback | [GPU test](../tests/render/display.cpp) |
| `normals` | Alternate SDL provider, screen-space depth and near/far clipping. Only configured for the normals example | [Software renderer test](../examples/normals/test.cpp) |
| `assets` | Reader fixtures, material selection, text and image handling, instances, animation and substitute geometry | [Asset tests](../tests/assets/assets.cpp) |
| `world`, `traffic`, `chrono`, `collision` | Tile and spline reconstruction, graph continuity, crossing rules, calendar changes and swept contacts | [World tests](../tests/world/) |
| `vehicle`, `vehicle-compat` | Motion, service controls, manual shift interlocks, articulated links, script selection and compatibility parsing | [Vehicle tests](../tests/vehicle/) |
| `save-slots` | Bounded previews for eight versions, valid and invalid names and linked targets, separation from replay | [Save fixtures](../tests/app/saves.cpp) |
| `benchmark` | Host timing partition, nearest ranks, delayed graphics queries, providers without timers, chart export and interval history | [Frame measurements](../tests/app/benchmark.cpp) |
| `passengers`, `ticketing` | Cabin paths, occupancy, multi-section movement, products, currency, change and transaction states | [Passengers](../tests/passengers/), [ticketing](../tests/ticketing/) |
| `situation` | Original situation and weather records including malformed or inconsistent inputs | [Situation tests](../tests/situation/) |
| `catalog` | Calendar eligibility, service ordinals, directed starts and rejection of unsuitable entries | [Catalog](../tests/navigation/catalog.cpp) |
| `audio` | Decoding and mixing a synthetic sound graph, events, positioning and device handoff | [Audio tests](../tests/audio/) |

Use `ctest --test-dir build -N` for the configured inventory. For a failed case use, for example, `ctest --test-dir build -R '^render-plan$' --output-on-failure -V`. Counts can change as new suites are registered or optional dependencies are disabled.

## Installed-content integration

### Single command for the complete application

```sh
cmake --build build --target omsi-native controls-verify --parallel 4
python3 -u tests/app/installed.py --game-dir "$OPENBUS_DIR" --build build --desktop --berlin
```

[The driver](../tests/app/installed.py) runs binaries from a temporary working directory. It supplies the installation path explicitly, checks the ELF header and direct dependencies, captures stdout and stderr, applies timeouts and discards its own temporary files on completion. `--desktop` includes software Vulkan captures on Linux and [SDL input checks](../tests/app/controls.cpp). `--berlin` opts into the long city test and dated timetable checks. A CPU-only run omits `--desktop` and the `controls-verify` build target. The specific stock tests expect the named Grundorf, MAN and, when requested, Berlin files.

For recurring local development integrate the host checks into an ordinary CTest configuration. This opts the build directory into local content access.

```sh
cmake -S . -B build/installed -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_TEST_GAME_DIR="$OPENBUS_DIR" -DOPENBUS_TEST_BERLIN=ON
cmake --build build/installed --parallel 4
ctest --test-dir build/installed -L installed --output-on-failure
```

An empty `OPENBUS_TEST_GAME_DIR` removes the installed suite at the next configure. The default desktop provider adds graphics tests to this integration. The example normals provider is a diagnostic renderer, so the stock screenshot assertions are omitted for an external provider.

### What a verified service proves

```sh
./omsi-linux --verify-trip --trace build/validation/outbound.csv
./omsi-linux --verify-trip --trip 1 --match-trip --trace build/validation/return.csv
./omsi-linux --verify-trip --trip-count 3 --match-trip --collisions \
  --trace build/validation/through.csv --save build/validation/through.omsi
./omsi-linux --map Berlin-Spandau --match-trip --verify-trip
```

A passing `--verify-trip` must finish the requested service, park with the brake applied, be in neutral below 0.02 m/s, have front and rear door fractions below 0.05, serve all remaining planned stands, balance new boardings plus any estimated initial load with alightings, leave nobody aboard and record no missing-surface ticks, counted impacts or unhandled player-machine callbacks. Without `--collisions` the impact count is not a collision test. The installed Python driver adds assertions on distance, passenger and fare accounting, approach to every stop with the front door open at low speed, CSV continuity, finite numbers and script behavior. `--verify-trip --frames 25` deliberately exercises failure on a truncated drive.

| Recorded service | Served | Distance, approximately | Passengers on and off | Ticket sales |
|---|---:|---:|---:|---:|
| Grundorf 76, first outbound drive | 8 | 1,280 m | 17 | 7 |
| Grundorf 76, return matched to departure | 7 | 1,280 m | 5 | 2 |
| Grundorf 76, first three trips joined | 21 | 3,826 m | 12 | 6 |
| Berlin-Spandau 5, matched passenger trip | 30 | 10,661 m | 130 | 27 |

These observations use the local reference content, default seed and vehicle, the map demand curve, easy sales and the stated start options. Matching a timetable adjusts the initial time of day. The first and third rows therefore cover different demand conditions. The checks allow for changes to motion and stop handling. Exact ticks are useful for comparing two runs of one build. A subsequent native update or an altered path, calendar, traffic target or content file can change them.

For one direct comparison with the older flat demand model, repeat the outbound check with `--no-map-demand`. To separate ticket sales from ridership, omit that flag and set `--ticket-mode 0`. The recorded test with purchases off boarded 17 passengers and sold zero tickets. A run with `--ticket-mode 2 --headless --autodrive --frames 3100` reached a pending transaction. Trip verification rejects that combination with `--verify-trip` because a person needs to finish the sale. The [preference guide](preferences.md) explains these controls.

### Driver cards and scheduled handovers

[Driver card checks](../tests/app/cards.cpp) cover both card versions, UTF-8 fields, leap dates, a known portrait crop, revision checks, archive, restore and path isolation. The desktop harness feeds the browser real SDL events. A 22-tick practice drive claimed by one driver remained in the same logbook after a rename and eight more ticks. Choosing a second driver staged a new F10 service. The installed checks verify that a checkpoint carries the stable ID and omits the portrait, birth date, driver name and private storage path.

The [duty suite](../tests/app/duties.py) selects line 76 at 04:08:10. The rolling case starts at station 220.88 m, travelling 3.256 m/s towards object 129. In this run the one-trip, two-trip and Elsterplatz relief cases verified six, twelve and five calls. A 325 plus 275 tick split matched the full 600 tick journey byte for byte. The tests reject changes to the transfer object, operating day, payload version and duplicate records. The Berlin check selects an active service on the previous day's 24-hour clock and verifies it after replay. Read [the duty guide](duties.md) before comparing these totals with a full run from the first stop.

The noon estimate test at 12:08:10 on line 76 initialized three riders. With collisions enabled the new driver served six calls, boarded 14 and discharged 17, sold six tickets and reached the terminal without an impact. The 500 plus 1,000 tick checkpoint test matched a direct 1,500 tick run. A deliberately altered count failed to load. The [frame report test](../tests/app/reports.py) compares seated passenger IDs, script state lengths, road traffic, geometry and all layer counts between the CPU planner and offscreen renderer in their respective scenarios.

### Timetable holds, climate and logbook integrity

The [driver guide](drivers.md) gives a reproducible split run with a checkpoint and a separate logbook. In the installed integration test, the driver starts at the requested departure, waits at early stops, saves after 8,000 ticks and continues to the final stand. The test checks all eight outbound observations, passenger balances, the complete record and the effect of opening an earlier file. Two additional native processes update the same book concurrently and the final read must contain all three identities and exactly eight additional ticks.

A separate local sweep used `--verify-trip --match-trip --hold-for-time`. For each of default conditions, `--weather Schmuddelwetter.owt` and `--weather Foggy_Snow.owt`, the five cases were the default outbound, `--trip 1`, `--trip-count 2`, `--cars 0` and `--collisions`. All fifteen completed within the [native timing bands](drivers.md#clocks-and-punctuality). The rain and snow cases first exposed distinct failures at an opposing turn and a pedestrian crossing. The repeat used the forward conflict check and the pedestrian sidestep handling.

The D92 [climate sequence](cab.md#d92-heater-and-glass) checks dew point arithmetic, a nonzero wiper sweep, blade parking and heating switches. The optional five-door test uses the installed Van Hool layout. The synthetic display test renders a transparent albedo and replaces its alpha with a mask. Byte values 127 and 128 must fail the cutout. Values 129 and 255 must pass. The SDL checks drive the climate and door panels with keys and a pointer before comparing resumed and uninterrupted journeys.

### Timed controls and journals

The stock suite compares a direct run with a run split at a known tick. Both use the same seed, selection and final tick. It checks the **entire final journal** for equality, including stored future commands, recorded manual changes and the observation string. It also checks that replay does not leak earlier rows into a new CSV trace. Covered cases include the automatic driver, timed inputs, demo, enabled collisions and signs, a through-service layover, and available optional weather, original situation, manual gearbox and multi-section examples.

To reproduce a layover split by hand, use the same executable for all commands. A fixed length keeps this test independent of the exact tick when the controller decides to park.

```sh
./omsi-linux --headless --autodrive --match-trip --trip-count 3 \
  --frames 24000 --save build/validation/terminal.omsi
./omsi-linux --headless --resume build/validation/terminal.omsi \
  --frames 23000 --save build/validation/rejoined.omsi
./omsi-linux --headless --autodrive --match-trip --trip-count 3 \
  --frames 47000 --save build/validation/direct.omsi
cmp build/validation/direct.omsi build/validation/rejoined.omsi
```

In the recorded three-trip run the save at tick 24,000 had 420 seconds left at the first terminal. A continuation to the original final tick, 106,175 with `--collisions` and map demand, produced a byte-identical final journal. The test covers consistency within a version. It does not imply exact reproduction of Windows physics. See [the journal specification](architecture.md#native-journey-format).

Malformed header, shortened input, extra data, conflicting resume options and output-file collisions are tested explicitly. A format reader can accept the syntax of an older journal and still reject a divergent reconstruction. Preserve the original file when investigating an incompatibility.

### Validate optional driving responses

Run the [paired ride cases](../tests/quality/README.md) and inspect the generated `ride.html`. The default and disabled variants must agree exactly on images, wheel surveys and draw counts. Compare enabled and default wheel loads at the same tick. Replaying a busy articulated departure checks the section distribution. A fixed snowy braking sequence checks grip. For junction slopes the D92 crosses the same road seam in all three runs. Compare wheel elevations and inspect the join between the front and rear axles. The installed Berlin test additionally checks the entire fitted 30-stop service with a peak step under 18 cm and peak travel under 35 cm.

The `routes` command in [the quality runner](../tests/quality/README.md) checks five complete Berlin services in Vanilla, with fitted junctions, then with predictive steering added. Open `routes.html` to compare maximum step and travel, see predicted overlaps and open the original audits. The command fails if any service needs review. Use the two clearance scenes in `ride.html` to inspect the front axle at the recorded depot and return ticks. The installed Berlin suite also compares replayed ticks across a junction and through an active steering correction.

To localise a suspect surface, run the [route audit](inspector.md#audit-a-route) and inspect events around the peak tick. Compare the CSV with and without the audit using the same input recording. The observer must leave the trace unchanged. For journey compatibility, resume an older Vanilla checkpoint with the new executable and compare its result against an uninterrupted drive with identical inputs. Also check the reverse direction with new responses disabled.

## Trace and diagnostics reference

A `--trace` CSV contains one row per **new** simulation update. Values are emitted after the vehicle, traffic, fare and passenger updates and just before the tick index increments. The drive input at tick 0 precedes row 0. A trace started after restoring tick 24,000 begins with row 24,000 and the next elapsed time. The writer uses a decimal point and five fractional digits for floating values.

| Columns | Meaning |
|---|---|
| `tick`, `time_s` | Zero-based update index and elapsed simulation time in seconds. The ordinary first row is 0, 0.02000 |
| `x_m`, `y_m`, `z_m` | Main vehicle origin in the host's local world frame. Y is height. Compare traces from the same map and origin |
| `heading_rad` | Signed heading in radians. Positive yaw turns from +Z toward +X |
| `speed_kmh`, `distance_m` | Signed speed and accumulated absolute travel. Reverse gives negative speed while travel increases |
| `rpm`, `gear`, `parking` | Engine revolutions per minute, range D/N/R and parking-brake state |
| `steer`, `throttle`, `brake` | Reported steering and pedal states. Compare with requested controls only after allowing for actuator and script behavior |
| `front`, `rear` | Current door opening fractions. Commands and physical opening times differ |
| `stop_index`, `onboard` | Current stop cursor in the selected or joined schedule and people on board |
| `missing_surface` | A surface lookup needed by the player was unavailable on that update |
| `manual_gear`, `transmission_gear`, `clutch` | Manual selector, observed transmission ratio index and pedal travel. Clutch 1 means fully depressed |
| `service_index`, `layover_s` | Zero-based leg of a through service and remaining scheduled hold at its shared terminal or a timed intermediate call |
| `lane_match`, `route_lane`, `lane_offset_m` | Whether a lane was assigned, whether the service guide contributed, and the measured lateral separation |
| `speed_limit_kmh`, `speeding`, `overspeed_events`, `overspeed_s`, `peak_excess_kmh` | Lane limit, warning latch, events, cumulative seconds above threshold and peak excess speed |
| `signal_object`, `signal_index`, `signal_aspect`, `signal_distance_m` | Next signal owner ID, channel, aspect and distance. An unavailable channel or aspect uses −1 |
| `signals_passed`, `red_entries` | Cumulative measured crossings and non-permissive entries. Read the [threshold definitions](drivers.md#clocks-and-punctuality) |
| `contact`, `impact_speed_mps` | Whether a swept collision was reported and the corresponding speed. Enable `--collisions` to test |
| `sun_altitude_deg`, `local_time_s`, `delay_s` | Solar altitude in degrees, wrapped clock in seconds and current service delay. A just-completed call is best checked with `--stop-report` |
| `automatic`, `completed_calls`, `passed_points` | Current input source, cumulative passenger calls and non-stopping timing points |
| `hard_braking`, `hard_turns`, `moving_open` | Cumulative native comfort and open-door observations |
| `outside_c`, `outside_rh`, `outside_water_g_m3`, `cabin_c`, `cabin_rh`, `cabin_water_g_m3` | Temperatures in Celsius, relative humidities as fractions, water content in grams per cubic metre |
| `screen_precipitation`, `wiper_mode`, `wiper_position` | Rate at the vehicle glass, normalized control position and measured blade movement. A negative rate is normal in dry weather |
| `heater_on`, `fan_setting`, `temp_setting`, `stop_brake_active` | Script switch, fan and temperature dial settings and measured holding brake state |
| `door_1` through `door_5` | Physical openings as fractions, zero for an absent door. Check `door_count` in the final summary |
| `platform_riders`, `cabin_riders` | Counts of generated passenger figures outside and inside the bus. A buyer, a departing rider or a waiting group can make them differ from the occupancy count |

For an invalid path look at the first changed position, the first missing surface or a prolonged stop near a signal. For a failed gear request check the foot brake, parking brake, clutch, engine and motion direction. The full `--verbose` output includes attempted controls, loaded stands, script notes, warnings and named callbacks. The compact summary alone may not distinguish a missing texture from a protected mesh. The terminal uses the following groups.

| Group | Representative fields | Interpretation |
|---|---|---|
| Service | `completed`, `parked`, `expected_stops`, `served`, `route_paths`, `tour_trips` | Planned and observed route progress |
| Quality | `missing_surface_ticks`, `unhandled`, `contact_ticks`, `impacts` | Missing surface updates, distinct unhandled player callback names, updates in contact and counted new impacts |
| Passengers | `boarded`, `alighted`, `onboard`, `capacity`, `fare_pending` | Cumulative exchanges, current load and any unfinished sale |
| Payments | `tickets_sold`, `passes`, `stamped`, `fare_mistakes`, `revenue_minor` | Transaction categories and revenue in the currency's smallest units |
| Content | `tiles`, `objects`, `paths`, `surface_triangles`, `unresolved`, `substitutes` | Currently resident regions, objects and collision/surface data. Some visual counts intentionally differ in headless runs |
| Scripts | `instructions`, `script_notes`, `unhandled` | Work executed, compatibility notes and callbacks without a supported host implementation |
| Ambience | `agents`, `scheduled_buses`, `peak_scheduled_buses`, `parked_cars` | Current and peak traffic. Parking markers and scheduled services are separate populations |
| Rendering | `draw_calls`, `triangles`, `mirrors`, `mirror_triangles`, `missing_textures` | See the [frame counters](rendering.md#what-the-numbers-measure) for pass boundaries |
| Sound | `sound_nodes`, `clips`, `active`, `events`, `audio_frames`, `unavailable_clips` | Availability of a graph and actual audio queue activity. Short fixed runs may advance little wall-clock audio time |

An articulated vehicle adds a field group for each joint after `cabin_riders`. For force axes, units, sensor availability, column names and the two-joint comparison see [articulated joint diagnostics](articulation.md). Rigid vehicle traces keep the original column count.

## Broader content surveys

The integration suite is intentionally small enough for repeated development. Run these surveys to establish the coverage of another local installation. Each complete sweep can take minutes. Store the output next to the build and record the exact configuration. The source-only archive excludes generated reports.

### Original situations and cameras

```sh
python3 tests/app/situations.py --game-dir "$OPENBUS_DIR" --build build \
  --frames 40 --resume --all-views --require-all >build/validation/situations.tsv
```

[The survey](../tests/app/situations.py) enumerates the local `.osn` files, starts each session, saves tick 40 and compares a 40-tick continuation against a direct 80-tick run. Each of the exterior, driver, passenger, map and free cameras is then rendered at 640 × 360 from the saved point. A nontrivial PNG, visible geometry, no missing surface tick and no unhandled player callback are required. The `substitutes` column here counts views with a substitute **player body**. It is independent of the scene's scenery replacement count. A successful capture does not measure fidelity to the original image. Use `--desktop` for exterior only or omit both rendering flags for the CPU path.

### Per-entry and per-vehicle sweep

```sh
cmake --build build --target vehicle-fleet --parallel 4
build/native/vehicle/vehicle-fleet "$OPENBUS_DIR" >build/validation/fleet.tsv
python3 tests/app/scenes.py --game-dir "$OPENBUS_DIR" --build build \
  --maps --render --require-all >build/validation/map-views.tsv
python3 tests/app/scenes.py --game-dir "$OPENBUS_DIR" --build build \
  --fleet build/validation/fleet.tsv --views cab exterior --render \
  --require-all >build/validation/bus-views.tsv
```

[The frame sweep](../tests/app/scenes.py) runs one host process per requested combination, using 25 ticks at a 250 metre radius by default. It selects no player schedule, disables background scheduled buses and trains and skips the audio device and HUD. Ordinary car and walker activity is retained. For a narrower test use `--filter D92`, `--filter Spandau`, `--range 500` or `--frames 100` with the appropriate selection. For large inventories run `--shard 1/3`, `--shard 2/3` and `--shard 3/3` for three disjoint groups. The selection number advances before the filter and all requested views stay together. Use one frozen copy of the executable, data and vehicle list for the entire set. Retain one header when combining the TSV outputs. The fleet input includes only `controlled` and `single-door` rows. `--buses` also attempts independent starts with trailers and AI-only definitions and consequently can have expected failures.

With `--render` the survey compares CPU and Diligent visibility, main draw and triangle totals, mirror totals, interaction counts, vehicle geometry origin and runtime error counters. The offscreen capture is a temporary file. The TSV contains the failed selection and final diagnostic on an error. Inspect `missing_textures`, `unresolved`, `substitutes` and `asset_warnings` even when `status` is `ok`. A successfully substituted scene can differ significantly from the original.

An initial 306-entry scan found one CPU bounds failure at Hauptbahnhof Nord on `Muenchen_DEMO_1,02`. Eight extreme positions in a plain street mesh affected four faces. Both starts on that map passed the same CPU and GL checks after filtering the affected faces at import. On the next frozen build all 306 entries across 14 maps passed, as did both camera views of 288 controlled buses on Grundorf. This total of 882 comparisons used a 250 metre radius, 25 ticks, 640 × 360 output and software OpenGL. None reported an unhandled script callback, a lost surface tick or a texture upload failure. Unresolved scenery remained at 217 starts and 12 of the 576 vehicle views used supplementary or generated geometry. The build had SHA-256 `fd52839b06639e937275d26c734a834afecc89f2e0bdc189e419faf0a11ba3a2`. The sky, contact-shadow and later model changes followed that baseline. To repeat just those two entries, append `--filter Muenchen` to the map command. The vector guard, retained material and index ranges also have a synthetic test. See [assets](assets.md) for the policy and diagnostics.

### Device and controller probes

See [physical controls](controls.md) for the virtual device and real-hardware procedures. The native suite includes `control-profile` and `devices`. The installed SDL harness drives a hidden game window with background joystick events explicitly enabled only for the test process. It verifies an inverse wheel, three reversed pedals, a held first-gear switch on a manual IVECO when available, the parking brake on two bindings, an edited profile and unplugging during a drive. It restores a recording after disconnect. It also checks the live route panel by entering a D92 return route and proving the scheduled destination remains the outbound one. See [console controls](terminal.md).

### Module-level probes

Use the same build root throughout. Some installed checks are excluded from the normal build and need an explicit target. Specific arguments and optional assets are documented alongside each module.

```sh
python3 tests/installed.py --game-dir "$OPENBUS_DIR" --exe build/omsi-core --all-lines
cmake --build build --parallel 4 --target assets-installed situation-installed \
  vehicle-drive vehicle-fleet ticketing-installed passengers-installed \
  world-verify collision-verify navigation-verify scheduled-verify
build/native/assets/assets-installed "$OPENBUS_DIR"
build/native/situation/situation-installed "$OPENBUS_DIR"
build/native/vehicle/vehicle-drive "$OPENBUS_DIR"
build/native/passengers/passengers-installed "$OPENBUS_DIR"
build/native/ticketing/ticketing-installed "$OPENBUS_DIR"
build/native/world/world-verify "$OPENBUS_DIR" Grundorf Berlin-Spandau
build/native/world/collision-verify "$OPENBUS_DIR" Grundorf Berlin-Spandau
build/native/navigation/navigation-verify "$OPENBUS_DIR" --berlin --collisions
build/native/navigation/navigation-verify "$OPENBUS_DIR" --chrono --collisions
build/native/navigation/navigation-verify "$OPENBUS_DIR" --tours
build/native/navigation/scheduled-verify "$OPENBUS_DIR" --sweep
```

The [runtime reference](runtime.md) describes the script checks. [Assets](assets.md) includes model and font audits and the optional synthetic GLB fixture. [Navigation](navigation.md), [scheduled traffic](scheduled-traffic.md) and [contacts](collision.md) explain the geometric tolerances. [Vehicle compatibility](compatibility.md) lists the exact fleet criteria and remaining failures. [Passenger](passengers.md), [ticketing](ticketing.md) and [audio](audio.md) include additional installed probes.

## Read-only installation audit

```sh
python3 tests/source_audit.py record "$OPENBUS_DIR" build/validation/before.json
./omsi-linux --verify-trip --match-trip
python3 tests/source_audit.py compare "$OPENBUS_DIR" build/validation/before.json
```

The record command creates a new file exclusively. Use a fresh path to record a new baseline. The [audit script](../tests/source_audit.py) records relative names, inode numbers, sizes, modes, modification times and metadata-change times of files and subdirectories. It additionally hashes the regular files `Omsi.exe`, `options.cfg` and `logfile.txt` and the `.osn` and `.owt` files. Access times are omitted because reading can change them. The check compares the union of paths so additions and removals are visible.

The observed native baseline includes 245,949 records and 99 selected hashes. The checks so far match this baseline. It was taken after the [early linked-directory writes](early-test-writes.tsv). The comparison is limited to the measured metadata and selected file bytes. It cannot recover earlier data or attribute unrelated changes by a separate running application.

## Sanitizers and clean builds

The following configuration runs the synthetic tests with Clang's address and undefined-behavior instrumentation. Keep it separate from the release build. The local sandbox can prevent process introspection at exit. The example disables leak detection for that reason. A passing result makes no claim about leaks.

```sh
cmake -S . -B build/sanitize -G Ninja -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS_DEBUG='-O1 -gline-tables-only -fsanitize=address,undefined -fno-omit-frame-pointer'
cmake --build build/sanitize --parallel 4
env ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build/sanitize --output-on-failure
```

After a public structure changes, rebuild all targets that include its header. Running a test linked while headers were being edited can combine different class layouts. Reconfigure an isolated build from the same source snapshot if a result seems inconsistent. Treat a reproducible sanitizer finding as a defect and retain its minimal input, source version and stack trace.

## Recovery evidence

The [recovery chapter](recovery.md) includes the separate Windows executable identification, byte comparisons, Ghidra metadata checks, generated layout tests and offline code browser procedure. These checks are useful for validating evidence. The native build has no dependency on the locally generated export. Keep the large project directory and the original executable outside a source-only package.
