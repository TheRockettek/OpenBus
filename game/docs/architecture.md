# Architecture and data flow

This chapter follows the native program from a shell command to a moving bus, a rendered frame and a restorable journey. It also describes which parts to reuse when embedding the simulation. For implementation status see [coverage](coverage.md). For the evidence behind the port see [recovery](recovery.md).

## Map of the source tree

The runtime and both editors target C++26 mode where supported, with C++23 as the portable source baseline. The applications share the content readers and can run their command-line workflows without a graphics context.

| Start here | Purpose | Runtime dependencies |
|---|---|---|
| `native/app/main.cpp` | `omsi-native`, the host that selects content and runs a journey | The simulation libraries and, if configured, the desktop libraries |
| `native/main.cpp` | `omsi-core` for file inspection, expressions and standalone scripts | `omsi_script` |
| `native/editor/main.cpp` | `omsi-editor` for [terrain, scenery and validation](editor.md) | Editor core and the optional graphics provider |
| `native/timetable/main.cpp` | `omsi-timetable` for [services, checks and diagrams](timetable.md) | Timetable library and the optional graphics provider |
| `native/passengers/actors/main.cpp` | `omsi-human` for [joint poses and skinning](actors.md) | Actor view and the optional graphics provider |
| `examples/console.cpp` | A small scripting host using the included example | `omsi_script` |

`omsi-linux` is a convenience script in a checkout. It hands its arguments to the built Linux program. The executable can be copied or installed independently. `tools/` and `recovered/` are offline development material. No code in a recovered C listing is compiled, loaded or invoked during a drive.

### CMake ownership

Read each row as the place to change that responsibility. The rightmost column names the important public interfaces. Several subsystems share small value types defined in `native/scene.hpp`.

| Target | Responsibility | Start reading at |
|---|---|---|
| `omsi_script` | Text conversion, content lookup, scripts, HOF, timetable and terrain readers | `content.hpp`, `omsi.hpp`, `depot.hpp`, `service.hpp`, `terrain.hpp` |
| `omsi_assets` | CPU-only model, texture, font, animation and instance loading | `assets/assets.hpp` |
| `omsi_world` | Tiles, path networks, road surfaces, traffic, calendar overlays and contacts | `world/` |
| `omsi_vehicle` | Bus configuration, motion, articulation, script callbacks and passenger-service state | `vehicle/vehicle.hpp` |
| `omsi_actors`, `omsi_actor_view` | Pose controls, skin weights, palette generation and a diagnostic stage | `passengers/actors/actor.hpp` and `passengers/actors/inspector.hpp` |
| `omsi_passengers` | Interior paths, seat allocation and passenger poses | `passengers/passenger.hpp` |
| `omsi_ticketing` | Ticket packs, denominations, payment and counter state | `ticketing/` |
| `omsi_driver` | Original ODR imports, native logbook serialization, accumulation, punctuality and motion events | `driver/records.hpp` |
| `omsi_session` driver cards | Local identities, portrait storage and selection. [The card format](drivers.md#card-storage) is independent of the journey and logbook versions. | `app/driver_cards.hpp` |
| `omsi_input_profile` | Device and button names, control profiles and calibration curves | `input/profile.hpp` |
| `omsi_tutorial` | Sparse page index, lesson text and illustration resolution | `tutorial/` |
| `omsi_project` | Terrain, painting and placement sidecars shared with the editor | `editor/` |
| `omsi_editor`, `omsi_editor_view` | Editor operations, undo, survey, geometry preparation and overlays | `editor/workspace.hpp`, `editor/view.hpp` |
| `omsi_timetable`, `omsi_timetable_view` | Map time profiles, route projects, consistency checks, diagrams and controls | `timetable/project.hpp`, `timetable/view.hpp` |
| `omsi_situation` | Reading original saved selections and weather | `situation/` |
| `omsi_render` | Camera, mesh checks, bounds, light parameters, frame and device interfaces, draw plans | `render/frame.hpp` |
| `omsi_session` | Resolve a service, create the world, route and fleet, apply actions and advance the clock | `app/options.hpp`, `app/session.hpp` |
| `omsi_navigation` | Optional closed-loop route driver | `navigation/autodrive.hpp` |
| `omsi_journey` | Choose manual or automatic input, record and restore, own a session | `app/journey.hpp` |
| `omsi_presentation` | Build the scene and user interface, measure and compare rendered frames | `app/presentation.hpp`, `app/interface.hpp`, `app/benchmark.hpp` |
| `omsi_capture` | PNG encoding of the final CPU RGBA8 image | `render/capture.hpp` |
| `omsi_graphics` | Diligent Vulkan device, GPU resources, shaders and UI text | `render/backend.hpp` |
| `omsi_audio` | Sample graphs, 3D listeners, speech and SDL audio | `audio/audio.hpp` |
| `omsi_desktop` | SDL lifetime, keyboard, gamepad, pointer, event loop, live service changes and display | `app/desktop.cpp`, `app/input.hpp` |

`OPENBUS_BUILD_DESKTOP=OFF` removes the bottom four libraries and the SDL entry point. The presentation library still builds. The built-in Diligent Vulkan provider can also be replaced at build time using `OPENBUS_BACKEND_DIR`. This is useful when embedding the simulator, testing camera math or developing a different graphics backend. See [build variants](build.md) and [rendering](rendering.md).

### Ownership graph

`Journey` owns a `Session` and a `navigation::Driver`. The session owns every object needed for the deterministic portion of the current trip. References in that graph have stable addresses. Do not copy a session or retain interior pointers through a change of service.

```text
Ride (desktop)
  Journey
    initial Options and most recent manual axes
    Session
      Options, Content, Selection
      Library ── decoded assets shared by model, map and display code
      Landscape ── terrain, loaded Regions, traffic, collision index
      Bus ── loaded Program, Machine, host state, trailer sections
      Route, ScheduledTraffic, Desk and Cabin
      trace stream, input program, recorded events, counters
    Driver
  Presentation ── cameras, active instances, text and script textures
  Interface, Input, optional Setup
  optional audio Player
window and render Device (outlive individual rides)
```

References from the bus back to the session implement surface probes, optional collision sweeps, bitmap glyph and texture lookup, and event dispatch. The vehicle can run in a test with simple replacements for those callbacks. The desktop installs the audio event sink only after loading. The audio sink is cleared before destroying the ride. The same output event can reach both the ticket desk and audio.

### Thread and lifetime rules

The application thread processes input, advances the simulation, coordinates frame construction, submits graphics and presents. There is no contract for concurrent mutation of a `Session`, a passenger cabin or a script `Machine`. Use separate host instances or synchronize access across trips. Thread-safe content lookup alone does not protect a complete drive.

The desktop can prepare road actors on workers from completed poses while the caller builds scenery. Each worker owns its drawing and lighting lists. After rail, the presenter publishes services and merges civilian entries by spawn ID. Once world geometry is complete a provider can start planning while the host prepares audio and the HUD. A preparation guard joins abandoned work before releasing the borrowed frame. Rendering may retain shared immutable meshes and images. A provider must copy or stage temporary data for any use beyond the frame lifetime.

## Startup in execution order

1. `Options::parse` parses string views, converts temperatures, dates, indices, counts and times, records which flags were explicit and checks mutually exclusive modes. `--help` exits without needing an installation. The player manual lists valid combinations.
2. A resume reads and validates the journal header and initial state via `prepare_resume`. An ordinary start enters `inspect_or_prepare`. Listing commands can return here. A situation resolves its companion data, vehicle, map and overrides before a trip is selected. Matching the departure or closest viable entry point also occurs before world creation. See [situation import](situation.md).
3. The headless path constructs a `Journey` directly. The desktop creates the SDL video subsystem, gamepad support, resizable high-density window and graphics device first. The loading screen uses the same frame interface as driving. Escape during a visible load can cancel it.
4. `Session` constructs `Content` from `--game-dir`, a discovered directory or `OPENBUS_DIR`. `select` resolves the map folder and its `global.cfg`, the bus and optional parent, schedule, depot, ticket pack, money system and fonts. Vehicle configuration receives clock, seed, initial temperature and script policy. The presence of a service date enables the matching [Chrono overlays](chrono.md).
5. `Landscape` establishes tile origins and the active spawn, including an extra entry for an imported pose where required. `Session` checks output paths and parses the optional drive program. The first stream loads the nearby regions before the bus is created. A missing surface at the entry point is fatal.
6. The model provides script texture declarations, available liveries and glyph/texture access. This remains necessary for headless vehicle scripts. For multiple trips the host validates and joins the selected timetable entries, retaining one stop at each compatible shared terminal. A prepared schedule is supplied before the vehicle is created. The simulation creates the bus with terrain and optional collision callbacks, then applies sign and registration overrides and repaint variables. Preloaded matrix strings can subsequently be rewritten by a vehicle script.
7. The host initializes lane traffic, scheduled services, optional ticketing and the bus event sink. It applies weather and chooses a season. It builds the route, restores any imported next-stop index in range and, where available, loads the interior layout and capacity. An unavailable optional layout generates a warning. Explicit manual sales require a working desk.
8. A resumed `Journey` reconstructs its inputs and advances to the saved tick before starting any new trace. A desktop `Ride` creates its presentation, UI and input adapters around that session. Audio is optional. A failed audio device leaves the drive usable.

### Selection rules worth retaining in another host

- Content lookup is relative to a canonical installation root. A map name is tried below `maps` first. A bus is tried relative to the root and then below `Vehicles`. A supplied parent is resolved through the content root.
- Default HOF lookup uses the bus directory and map name. Berlin-Spandau uses `Berlin.hof`. A specific HOF is tried in the bus directory and then at the content root. `none` disables the corresponding optional input.
- The default base schedules are `76.ttl` and `5 & 5N.ttl` for Grundorf and Berlin-Spandau. Dated Berlin selection can use `130 & N30.ttl` when the earlier line is absent. A dated service must be active in the merged timetable. An explicit ticket pack takes precedence over map and calendar defaults.
- Options are used both as a record of initial conditions and as live presentation settings. `Journey::initial` retains the original selection. Resetting the bus or changing the weather during the trip creates journal events. Writing the final temperature over the initial temperature in a serializer would change the entire replay.
- A desktop service change creates and validates a replacement ride, including a trial frame. Only then does it swap owners, reset renderer caches and start the new audio graph. On failure the old ride is retained and an error is shown. This transiently requires memory for both rides.

## Simulation clock and update order

The unit called a *tick* is `app::tick = 0.02f` seconds. One second contains 50 updates. The tick counter starts at zero. A `--frames 600` headless run performs 12 simulated seconds. Rendered images per second, display refresh, submitted audio sample counts and script instruction counts have different units.

The interactive desktop reads a monotonic nanosecond timer and adds at most 0.2 seconds to an accumulator per iteration. It consumes the accumulator in steps of 0.02 seconds. This limits recovery work after a slow frame. Long stalls can therefore make simulated time advance more slowly than wall time. A frozen interface suppresses stepping. Minimizing the window also stops advancement and resets the time reference. The renderer continues to draw pause and setup views when visible.

The `--inspect-frame` mode prepares all the CPU scene data in a headless session, validates the final frame and reports pass counts without a window. A fixed-length desktop run performs one requested update per iteration when the interface is live. A hidden run normally renders only the final image. `--render-every-frame` keeps the intermediate draws, including mirror updates and texture streaming. Restoring a journey for inspection without an explicit frame count leaves its saved tick unchanged. A visible capture with a menu or paused sheet can show the starting state even when a frame count was specified. Batch tests should start in driving mode when motion is the quantity under test.

The [measurement loop](profiling.md) follows a separate rule. `--benchmark N` performs all warmup and recorded draws. One draw advances the requested `--benchmark-step` fixed ticks unless frozen. The CPU variant constructs a frame and invokes the shared planner every time. The graphics variant renders and presents on every iteration even in a hidden window. The measurement itself is excluded from the save format.

### One update, in order

| Step | Source | Effect |
|---|---|---|
| 1 | `Ride::event` and `Input` or the caller | Apply discrete actions, changes to the sign, time, weather, reset and fare controls. Capture manual axes for the next tick. |
| 2 | `Journey::step` | Detect an automatic/manual change, reset the driver on a transition and record changes to manual axes. In automatic mode ask the driver for this tick's controls. |
| 3 | `Session::step` | Consume every scheduled command for the current tick in file order. A drive program supplies its retained axes whenever it is nonempty. A manual shift tests the clutch position reached on the preceding tick. |
| 4 | `vehicle::Bus::step` | Update the vehicle scripts, motion, wheels, surfaces and articulated sections. Vehicle events can synchronously update the desk and queue audio. |
| 5 | `Session::step` | Refresh seasonal selection across midnight. Reject a nonfinite vehicle position, speed, RPM or heading. Count surface and contact events. |
| 6 | `Landscape::stream` or `Landscape::anticipate` | Update the observer. After travel of more than 32 m from the last stream centre, load and retire regions and reconnect the path graph. Between publications update the prediction. |
| 7 | `TrafficWorker::begin` | Advance civilians relative to the new bus pose. Replenish traffic every 150 ticks including tick zero. A worker can run this alongside the next two steps. |
| 8 | `Desk::update`, `Route::prepare_step` and `Route::step_service` | Advance pending transactions, call at stands, handle doors and change passenger counts. The desk can hold a boarding operation open. |
| 9 | `Cabin::update` | Reflect any waiting buyer, boarding and alighting totals in the interior paths and seats. |
| 10 | `TrafficWorker::finish`, `ScheduledTraffic::step` and `Route::observe_road` | Join the civilian update, advance scheduled vehicles against completed occupancy, and evaluate road rules. |
| 11 | `Session::step` | Update the report and peak speed, age status messages, append the optional CSV row and increment the tick counter. |

A CSV row marked `0` contains the **result** of the first update. The first command marked `0` ran **before** that update. A save at tick `N` has completed `N` updates. A discrete input received just before saving can already be represented at exactly `N`.

### Terrain and streaming

Traffic maintains separate lane-approach and spatial body indices. For large populations a persistent worker can prepare lane approaches concurrently with the body grid. The civilian solver commits moves in actor order. The interactive presenter interpolates completed civilian, scheduled bus and player section poses. The attached camera uses the same player pose and the delay follows the selected road traffic interval. Finite captures and fixed-step benchmarks sample the latest completed tick. A benchmark with `--benchmark-hz` uses a virtual presentation clock and the same interpolation path as interactive driving.

Distinct models in each demanded tile are prepared on up to four CPU workers. Placement, collision and traffic publication retain authored order on the session thread. Initial terrain is available before the vehicle starts. Two independent readers can prepare approaching installed tiles, including geometry, parked placements and seasonal image data. Predictions refresh after 8 m of travel and look up to 96 m ahead. The session checks the placement settings before publishing a tile at its normal streaming boundary. An early demand stops further speculative work and finishes the required preparation synchronously. Editor projects use the live reader.

The world stores metres with +X right, +Y up and +Z forward. Terrain sampling in the host is performed in decoded coordinates. The world importer converts the file's axis order once. Do not swap axes again in a GPU vertex shader. See [world geometry](world.md) for spline and tile math.

The stream tests planar distance to a tile rectangle. A new tile enters within the requested range plus 40 m. A loaded region leaves beyond range plus 150 m. This separation avoids repeated reloading at the edge. Nearby candidates are sorted by distance. Missing remote terrain or a failed noncentral load is recorded as unavailable. A failure at the observer's tile propagates. A changed loaded set increments `revision` and prompts a traffic reconnect. The static render pass has another coarse distance check against the camera.

Road geometry can extend beyond the tile which owns it. `Landscape::sample` considers road surfaces from all loaded regions, with the current observer's elevation plus 0.1 m as a height reference. It chooses the closest candidate road. It uses that result if ground is absent, the road lies within 1.75 m of the reference, or the road is nearer than the ground. Otherwise it uses terrain. Bridges, stacked roads, missing approach geometry and teleports across large height differences deserve explicit tests.

Ordinary simulation-only runs omit static render batches. They retain road sampling, the lane graph, vehicle script textures and needed collision shapes. When contacts are enabled a parking marker can still instantiate geometry to derive the dimensions of a parked body. An impact is counted on a new contact ID with impact speed above 0.3 m/s. `contact_ticks` can grow on a sustained gentle touch without another impact. See [collisions](collision.md).

### Reset, time and weather

`Session::reset` records the selected entry point, streams its location and checks it before teleporting. It applies the parking brake and neutral, synchronizes scheduled buses, clears the current transaction and recreates route and cabin occupancy. Existing session counters such as the number of resets remain visible. The reset operation is separate from loading a new service.

`Session::weather` clamps cloud and rain to 0–1 and air temperature to −60–65 °C. An explicit snow type wins. In the absence of an explicit rain type, a temperature of zero or below selects snow particles. The road can be snowy or wet from the imported climate even when precipitation has stopped. The script receives road state and precipitation type. With automatic season selection, snowy road or current snowfall wins over lying snow and the calendar. Day-of-year lookup uses the current year, including leap years. The active service overlay is selected at startup. Create a new session to change the overlay set.

### Headless termination and exit codes

- An ordinary run stops at the requested tick count. With no count it advances 600 ticks for a fresh start or zero extra ticks for a simple resume.
- Automatic headless driving with no explicit count can finish when the route completes, neutral is selected, the parking brake is on, speed is below 0.02 m/s in magnitude and both door fractions are below 0.05. There is a budget of 360,000 ticks per selected trip, capped at 20,000,000 ticks for a fresh automatic invocation, a stop for routes with fewer than two stands and a guard against travelling at most one metre for over 9,000 ticks. A scheduled layover resets this movement guard while the bus waits. Specify `--frames` when testing a fixed elapsed time.
- `--verify-trip` additionally requires an actual route, all stands served, nobody on board, equal boardings and alightings, zero missing-surface ticks, zero impacts and no unhandled player script callbacks. It returns 2 when a completed run fails those checks. Exceptions during startup or execution report a diagnostic and return 1. A normal exit returns 0. A regular automatic run can exit 0 after the movement guard. Inspect `parked` and `completed` or use the verifier.

## Native journey format

Implementation and limits are in `native/app/journey.cpp`, with the live event methods in `native/app/session.cpp`. This is an application-level replay format. It reconstructs a running session by repeating the recorded decisions against the same content and compatible runtime. Its purpose is resuming work and reproducing a trip for debugging. Automatic driving now waits for visual doorway crossings, which can change the reconstructed tick timing of journeys saved before this behavior change. Replay still checks the saved observations and rejects a divergent reconstruction. An original `.osn` has a separate [import path](situation.md).

The [save browser](saves.md) uses the same format as an explicit `--save` file. Its preview reads a fixed set of initial records and the trailing observation. Only the full parser and replay can confirm a match.

### What is preserved

The file holds the initial state and service selection, scheduled drive commands, changes to live input, the number of ticks to reconstruct, the final control mode and a string of observations to check. The trace, camera, view zoom, paused UI, wall clock, audio queue, GPU resources, decoded mesh bytes and script files are left out. A content directory may move provided its relative paths and behavior remain compatible.

A load takes time proportional to the ticks already driven plus content loading. There is no random access to serialized object memory. The file alone cannot recover a removed vehicle, a modified timetable, a different script build or changed physics. Engine and data changes that affect simulation can invalidate old saves even if the header is understood. Keep a copy of a valued journal before testing a changed runtime. The deterministic checks cover the observations listed here. They cannot prove identity of every unobserved local variable, audible sample or pixel.

### Wire conventions

The writer emits line-oriented text. Fields are separated by ASCII spaces. Dates use `YYYY-MM-DD`, booleans use `0` or `1`, floating point values use a decimal point and enough digits for a round trip, and quoted fields use C++ `std::quoted` with a double quote delimiter and backslash escape. A quoted empty field is `""`. Paths are relative to the game root with forward slashes. A missing optional schedule, HOF or ticket pack uses `"none"`. The absence of a parent uses an empty string. Timestamps in the selection and weather are seconds or native scalar units. Vehicle heading, pitch and roll use radians.

The reader accepts a trailing CR on a record. It rejects a missing record, an embedded NUL, extra tokens where a record has fixed arity, and trailing data after the observation line. A record must be shorter than 65,536 bytes. The writer limits individual quoted text values to fewer than 8,192 bytes and excludes line breaks. The file limit is 128 MiB. Each event list is limited to 1,000,000 entries and the reconstructed tick count to 20,000,000. Meeting a tick limit does not guarantee the event count or byte length will also fit.

### Version 9 records in order

Read one row per line unless the row explicitly repeats. Later versions extend this layout as described below. The optional pose line shifts later line numbers, so use the flags and counts to advance a cursor.

Version 10 uses the same records with one additional integer `player_script_interval` after `traffic_interval` in the population and simulation flags record. It is emitted for the experimental 25 Hz player scripting mode. Version 9 and earlier restore player scripting at 50 Hz.

Version 11 replaces that interval field with `player_script_hz` and is emitted for the new 60 Hz default. Old journals preserve their original 50 or 25 Hz cadence independently of the new launch defaults.

Version 12 appends the Boolean `adaptive_traffic` after `player_script_hz` for journeys using Adaptive car following. Earlier formats replay Vanilla. Version 13 adds `seamless_traffic` after `adaptive_traffic` when seamless spawning is enabled. Earlier formats use the original spawning policy. Version 14 appends four Boolean fields after `seamless_traffic`: `auto_indicators`, `auto_heating`, `auto_interior_lights`, and `auto_doors`. Version 15 retains that layout and enables automatic headlights by its header. Older versions leave headlights manual. Versions before 14 disable the four earlier assists.

| Record | Fields in file order | Notes |
|---|---|---|
| Magic | `OMSI_NATIVE_JOURNEY 9` | Literal header |
| Extent | `ticks automatic_at_save` | Number of updates already completed and final driver mode |
| Calendar | `date season` | Initial calendar date and texture selection |
| Identity | `"map" "bus" "parent" "number"` | Installed paths and vehicle number |
| Service | `"schedule" "depot" "tickets" "repaint"` | Resolved files and chosen livery name |
| Selection | `spawn tour trip profile departure` | Zero-based indices. A departure of −1 retains the timetable time |
| Conditions | `time temperature cloud rain range parking` | Seconds, °C, two fractions, metres and a fraction |
| Activity | `seed cars walkers buses cold automatic_at_start manual_sales trains traffic_interval` | Initial simulation choices. The rail target is 0–16. The traffic interval is 1–2 |
| Driving responses (version 16 onward) | `auto_lights tyre_response suspension_response passenger_balance junction_grades auto_clearance` | A Boolean, three integer percentages from 0 to 100 and two Booleans. Version 16 retains the full version 14 activity row and writes this extra row only when a response is enabled. Version 17 always includes this row and uses seeded departure lengths. Earlier versions than 16 use zero for every response. |
| Extensions | `strict_scripts collisions has_pose next_stop "plate"` | A next stop of −1 means unspecified |
| Optional pose | `tile_x tile_z x y z qx qy qz qw` | Only when `has_pose` is 1. Overrides spawn, using the imported tile and a nearly unit quaternion |
| Climate | `visibility lightness wind_x wind_z wetness snow snowy_road precipitation` | Expanded initial weather values |
| Dated service and signs | `chrono standins code "line" "matrix_number" "matrix" "first" "second"` | A code of −1 means unspecified. A true Chrono flag reopens the timetable at the initial date |
| Gearbox and tour | `manual [trip_count]` | Explicit manual gearbox request. A single trip omits the second field. A multi-trip value is 2–256 |
| Weather and history | `dewpoint hold_for_time "drive_id" "profile"` | Celsius or −999 for unspecified. Hold is a boolean. The two strings are empty for an unrecorded drive. An identified drive uses 32 lowercase hexadecimal digits and a profile key |
| Scheduled count | `n` | Number of drive-program commands |
| Scheduled items | `tick name "argument"` repeated `n` times | Can include future commands |
| Live count | `m` | Number of recorded live changes |
| Live items | `tick name "argument"` repeated `m` times | Tick cannot exceed the saved extent |
| Optional wear | `@wear index` | Lifespan setting 0 to 4, omitted for 3 |
| Optional tank | `@fuel fraction` | The explicitly supplied initial fuel level, including zero |
| Optional passenger settings | `@demand mode percent use_map` | Ticket mode 0–2, integer passenger percentage 0–500 and whether to sample the map curve. Defaults to `1 100 1` for new drives |
| Optional sky | `@sky pressure cloud_base moisture coverage "cloud_type"` | Initial pressure in hPa, altitude in metres, two raw surface values and a catalogue name |
| Optional lesson | `@lesson course page language visible` | An installed tutorial number, numeric page ID, three-letter code and a boolean. Restored from a fixed course directory |
| Optional driver change | `@duty "D1 service_day stop_id reference station speed identity"` | [Scheduled transfer](duties.md#checkpoint-extension) within a resolved timetable trip. Uses the standard pose and stop fields. |
| Optional starting load | `@load passengers` | Requires a scheduled driver change. Recompute the starting count and check before seating passengers. Omitted when load estimation is off |
| Optional timetable | `@timetable revision` | 16 lowercase hexadecimal characters. Supply the matching `--timetable-project FILE` separately. The schedule field then holds a basename or `none` |
| Initial instruments | `@instruments km front normal wiped parking_lights battery_only litres target_only` | [Saved dashboard and glass inputs](situation.md#saved-instrument-inputs) in version 8. The current writer always includes this record. A missing record selects the historical zero odometer and ordinary startup. |
| Optional project | `@project bytes` then exactly `bytes` bytes | Canonical serialized map edits, including their final newline. Load the matching `--project FILE` independently |
| Observations | One generated line described below | Compared exactly after replay |

Version 9 records the civilian traffic update interval. Earlier journals use interval 1 (50 Hz). The reader accepts older saves with no tagged records. When combined, they occur in the order shown. Version 6 supports the sky, lesson and project extension records. Version 7 adds wear, initial fuel and the timetable revision tag. Version 8 enables authored passenger demand by default, has a three-field passenger settings record and can carry a resolved duty change. The loader checks the lesson against the installed inventory. Its page ID and visible state are taken from the **current** panel, while the course's initial vehicle selection is already represented by the identity, pose and service records. The optional project is a comparison payload. The loader serializes a separately chosen project, checks its map and byte count first and then compares the entire saved byte string. Equivalent edits in a different history can produce different canonical bytes. The comparison includes redo history. A missing, unrelated or changed project fails before replay. No path to an external edit file is opened from checkpoint data. These additions keep the observation line last and allow the current reader to accept earlier version 6 files. Older binaries without support for the tagged records cannot read an extended save.

The instrument record stores the initial conditions needed for replay. A `km` of −1 requests a new deterministic reading from the [vehicle's base year and annual mileage](vehicle.md#odometer-wheels). An explicit value must lie within 0–10¹² km. The three glass channels are either all −1 or three values within [0,1]. The light and battery fields are Boolean. Litres must be −1 or a positive quantity no greater than 10,000. Restoring a quantity requires a parked battery start and no explicit fuel override. A target of −1 allows normal route programming. A positive target of up to 999999 requests a destination-only IBIS when the selected terminus agrees. Cold and automatic starts reject the battery-only flag. Thus `@instruments 152207.886 1 1 1 1 1 111 231` records the original Line 5 dashboard even if the driver has since started the engine, changed the sign or operated the wipers.

Version 1 omits the extensions through the sign record. Version 2 has the extensions, optional pose and climate. Version 3 adds the dated selection, sign record, contact, seed, destination and extra section observations. Version 4 records the manual gearbox request, optional trip count, current transmission and any through-service handover. Version 5 adds the scheduled train limit and the active train count. Versions below 5 open with trains disabled. Version 6 adds a dew point, a timetable hold, optional [logbook identity](drivers.md) and further climate and driving observations. Versions below 6 default to no explicit dew point, no hold and no persistent driver identity. Only an explicit `--logbook FILE` enables a logbook write. The checkpoint has no field for its output path. Legacy defaults permit substitutes and disable strict scripts, collisions and dated overlays. Version 7 adds fuel, wear and final checks for maintenance and weather. Opening a version 6 or older file uses normal wear and the original scripted starting fuel. Versions through 7 default to constant passenger demand, preserving the earlier arrival model. The version 7 reader can also accept the two-field passenger settings record used during development. A new save of a legacy drive carries its demand policy forward as an explicit tag. This compatibility is conditional on the replay still producing the saved state.

### Commands and event timing

Lists must be in nondecreasing tick order. Within a tick, preserve input order. The scheduled list represents the `--drive` or `--demo` program, including future holds and releases. See the [input language](native.md#write-a-small-input-program) for its actions. During restoration, live events for the current tick run first, including events exactly at the final tick. Unless already at that tick, the driver or recorded controls then advance the simulation. The scheduled list runs at the start of `Session::step`.

| Live event | Argument | Action |
|---|---|---|
| `axes` | Four space-separated numbers in a single quoted value | Replace throttle, brake, steering and clutch together. Steering is −1 to +1, the others 0 to 1 |
| `automatic` | `0` or `1` | Switch drivers and reset the route controller |
| `sign` | Integer code, a space and the line string | Look up a destination and change the vehicle signs |
| `fare-auto` | `0` or `1` | Legacy sale command. Driver state controls sales at the next tick. |
| `drag` | `dx dy control` | Relative pointer displacement for an authored drag trigger |
| `fare-issue`, `fare-coin` | Nonnegative item index | Issue the selected product or return one denomination |
| `fare-complete` | Empty | Attempt to finish the current exchange |
| `reset` | Nonnegative entry-point index | Reposition through the same session reset path |
| `time` | Seconds | Change the clock and synchronize traffic |
| `advance-clock` | Positive seconds up to 86400 | Advance the clock without driving and keep the timetable day across midnight |
| `next-trip` | Empty | Continue the completed tour on its next entry in the same vehicle and reset the automatic driver |
| `weather` | Cloud, rain and temperature, space-separated | Apply live weather through the normal setter |
| `calendar` | ISO date and seconds since midnight | Set the civil date and clock, resynchronize traffic and refresh seasonal materials |
| `atmosphere` | Full weather tuple | Restore the panel's values without rereading a preset |
| `trigger` | `vehicle_refuel`, `vehicle_refuel_stop`, `vehicle_repair` or a supported `vehicle_fault_*` | The same command path handles scripts and live input. A successful repair advances the clock once, using the estimate taken before the reset |
| `shift` | Integer −1 to 6 | Request reverse, neutral or a forward manual gear through the ordinary interlocks |
| Drive actions | Same parameter as a drive program | Execute a gear request, control action or named trigger |

An axis event describes a change. The latest complete tuple holds during replay until the next change. A new live caller supplies its own axes after restoration, so release or press the appropriate controls when taking over. A scripted drive retains its future events and cannot be changed into an automatic run. Automatic driving after a manual resume can be requested explicitly. The change is recorded after validation of the old state.

### Timetable project identity

The active timetable is a view over the installed line and trip files. An optional project changes the view by filename. The map folder and Chrono mode must agree with the manifest. When opening a journal with an external timetable, pass its manifest path again. The host checks the recorded revision against the recomputed one. That revision covers normalized map and date metadata, the relative timetable filenames and the file bytes. It excludes the parent directory and modification times. A copy with the same files can be used from a new location. The revision detects accidental changes. It does not authenticate the author or make an untrusted project safe.

The manifest reader only accepts ordinary .ttl and .ttp files in the associated revision directory. Service selection resolves the stored basename against that checked view. There is no journal-controlled directory traversal. An unrelated active project, a project missing at replay time or a changed revision raises a diagnostic. Installed records outside the edit project can still change and cause a later observation mismatch.

### Observation record and divergence

`Journey::summary` emits the following values in order.

1. Tick, position X/Y/Z, heading, pitch, roll, signed speed, travelled distance, RPM, steering, throttle, brake, time of day and calendar date.
2. Gear as an integer, engine state, parking brake, front/rear door fractions and next-stop index.
3. Stands served, on board, boarded, alighted, missing-surface ticks, resets and the player machine's instruction count.
4. Sold, stamped, pass count, mistakes, revenue, active scheduled vehicles and maximum active scheduled vehicles.
5. From version 3, contact ticks, impacts, peak speed, player random seed, quoted line and quoted destination.
6. For a vehicle with **more than one** trailing section, versions 3 and later append eight values per trailing section in attachment order. These are position X/Y/Z, heading, pitch, roll, joint yaw and joint pitch.
7. Version 4 adds the active manual flag, selected lever, actual transmission ratio index and clutch travel. A through service appends the active leg index and remaining layover seconds.
8. Version 5 appends the current number of scheduled trains. It checks the formation count and leaves railcar poses outside the observation list.
9. Version 6 appends a space, vertical bar and space followed by cabin temperature, relative and absolute cabin humidity, outside relative humidity, glass precipitation rate, heater state, fan and temperature settings, defrost and air conditioning states, wiper mode and position, washer state, stop-brake switch and engagement. Then come the automatic and moving ticks, passenger calls, waypoints, early, late, boarding, alighting, sales, revenue, impacts, measured signals, non-permissive entries, speed events, speed seconds, hard braking, hard turning, open-door motion and remaining departure hold in seconds. Five physical door positions follow in front-to-back order, with zeros for absent doors.
10. Version 7 appends another space, vertical bar and space. It records the presence of fuel data, capacity, current litres, litres consumed, pump state, service-site overlap, engine, transmission, electrical and door fault flags, failed lamp count, battery support, battery charge fraction, flat-battery flag, repair minutes, active wash, body dirt, glass dirt and body dirt increase per second. The last fields form the atmosphere tuple. In order these are cloud fraction, precipitation intensity, temperature, dew point or −999, entered visibility, lightness, wind X and Z, road wetness, ground and road snow flags, precipitation type, pressure, cloud height, surface moisture and coverage, then the quoted cloud name. The same representation is used in an `atmosphere` event. Text mode event quoting adds a second level of escapes around the name.

Restore compares the generated string and the final automatic flag to the stored values. A mismatch aborts the load. Check the map including active overlays, installed vehicle and script files, timetable, money and ticket pack, runtime build and floating point environment before treating divergence as an input error. Reproduce with a small drive program and compare CSV traces around the first different row. An unchanged final speed is an insufficient test.

### Path and write behavior

The content resolver normalizes separators and checks the canonical root, supports exact names then unambiguous case folding for common Western European names, and rejects DOS drive syntax or traversal outside the tree. A cached directory index is per content instance. Reload after installing new content. The session verifies that capture, trace, logbook and save paths are distinct, outside the game directory, and have existing parent directories. Symlinks and existing nonregular or multiply linked output files are refused. A trace, logbook or capture must also be distinct from the input drive file and resume journal. A save can update the same journey from which it was resumed.

The default quick location is `$XDG_STATE_HOME/omsi-native/quick.omsi` when the environment variable contains an absolute path. Otherwise an absolute `$HOME` yields `$HOME/.local/state/omsi-native/quick.omsi`. Only a quick **save** creates the fallback directory. An explicit `--save` takes priority for F7 and F12. Without it, F12 prefers the `--resume` path before the quick location.

A nonempty existing journey destination must start with a supported header. The writer creates a temporary sibling using `mkstemp`, handles partial writes, flushes the file with `fsync`, closes it, verifies the target again and renames the sibling into place. A caught error removes the temporary file. An interrupted process can leave a temporary sibling. The directory itself is not synchronized. These are safeguards for ordinary local use. Use a private, trusted output directory. Capture and CSV outputs may replace existing regular files and have separate write paths.

## Embedding and extending the runtime

### Running a journey from C++

Link `omsi_journey` from another target in this CMake project. Use the normal argument parser and selection preparation to preserve defaults, calendar setup, import and inspection behavior. Do not pass temporary mutable buffers as content roots. The options store their own values.

```cpp
#include "app/journey.hpp"
#include <array>
#include <iostream>

int main() {
    using namespace openbus::app;
    std::array<std::string_view, 4> args{"--headless", "--demo", "--frames", "600"};
    auto options = Options::parse(args);
    if (inspect_or_prepare(options)) return 0;
    Journey journey(std::move(options));
    for (int i = 0; i < 600; ++i) journey.step(false);
    std::cout << journey.sim.state().distance << " m\n";
    journey.finish();
}
```

For a resumed run call `prepare_resume` in place of `inspect_or_prepare`. With an independently controlled vehicle use a fresh unscripted selection, `journey.sim.gear` and `journey.sim.action` for discrete requests and `journey.step(false, controls)` for each update. `journey.step(true)` runs the automatic driver. Calling `Bus::step` directly bypasses the world, passenger, sales and journey update order. For a standalone driver or input recorder, run at fixed simulation steps and keep display interpolation separate.

### Checklist for a simulation change

1. Identify the owner. A vehicle-specific action goes through `Bus`, a map query belongs in the landscape or world library, and an input binding belongs in the desktop adapter.
2. For new mutable gameplay state, define an initial value and decide whether it is derived from existing commands. Record a live event for changes caused by input. Reproduce it at the same point in the update order.
3. Include new initial choices in the save format and preserve older parsing when possible. Extend the observation line when the field affects compatibility. Add a test of both an uninterrupted run and an equivalent split run.
4. Keep simulation decisions independent of the visibility of a camera, the number of display frames and the availability of an audio device. Test with the desktop disabled as well as in a visible or offscreen renderer.
5. Exercise the default selection, an imported starting pose, one service in each direction, a vehicle with trailing sections and malformed input. See [validation](validation.md) for commands.
6. If an interpretation came from the executable, record the function or data address, the evidence and any adjustment introduced by this implementation. Keep machine-generated reference material outside the runtime.
