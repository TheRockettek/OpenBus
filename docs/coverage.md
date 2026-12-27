# Coverage, assumptions and open work

This is a native Linux implementation of the workflows below using locally supplied OMSI 2 data. It runs directly from Linux ELF binaries. Original executable analysis is available separately for comparison. The C++ runtime is under active reconstruction and the full Windows application is larger than this implementation. No percentage of original behavior can be inferred from the number of exported functions, tested vehicles or rendered images.

## Three different questions

1. **Can the program execute natively?** Yes for the features implemented here. The running game, graphics, input, audio, script machine and tests have Linux code paths. The CPU-only target excludes SDL and GPU libraries. The ordinary launcher starts the native executable.
2. **Can it read this installation?** Availability is file-specific. Some maps and add-ons refer to missing files, compiled extensions or protected meshes. A vehicle's dashboard script can work while a particular exterior component is absent. The host reports substitutions and diagnostics.
3. **Does it behave identically to the reference?** Equivalence has been checked only for the individual facts and test scenarios described in the relevant chapters. Physics, environment, service control and presentation include independently implemented behavior. The application is usable for the demonstrated workflows. Expect differences outside them.

## What to try first

| Goal | Suggested invocation after building |
|---|---|
| Drive a reference vehicle | `./omsi-linux --camera cab` |
| Choose a map, vehicle and time | `./omsi-linux --menu` |
| Import a saved situation | `./omsi-linux --menu-page situations` |
| Check vehicle and traffic scripts without a display | `./omsi-linux --verify-trip --match-trip --collisions` |
| Run outbound and back | `./omsi-linux --match-trip --trip-count 2 --autodrive` |
| Inspect a renderer-independent cab frame | `./omsi-linux --inspect-frame --camera cab` |
| Check a dated line | `./omsi-linux --map Berlin-Spandau --chrono --date 1994-07-07 --schedule 137.ttl --tour 5 --trip 11 --match-trip --camera cab` |
| See an unsupported dependency | Add `--verbose`, check `unhandled`, `unresolved`, `substitutes`, `vehicle_substitute` and the warning totals |

These examples assume the files in the supplied installation. Consult [the operator guide](native.md) for discovery, controls, switching and saving. See [validation](validation.md) for exit codes and reproducible tests.

## Implementation matrix

The last column identifies boundaries that remain relevant even after a passing test. Each row links to the implementation details and its own checks.

| Area | Native behavior available | Limits and assumptions |
|---|---|---|
| [Launcher and build](build.md) | CMake C++20 binaries, direct ELF startup, installation or explicit content tree, CLI and SDL desktop | Requires compatible Linux dependencies and data. There is no bundled original executable or content |
| [Content readers](runtime.md) | Windows-path separators, unambiguous case folding, localized strings, UTF conversion, HOF, TTL/TTP/TTR and terrain data | Missing references, ambiguous names and invalid roots are reported. Add-on dialects vary |
| [Script machine](runtime.md) | Numeric and string stacks, variables, named events, constants, curves, macros, conditionals and simulation callbacks | Host state and supported callbacks are bounded. A zero unhandled count covers only the code paths actually executed |
| [Compatibility policy](compatibility.md) | Strict and installed modes, handling of observed script variations, shared-section programs, narrow fallbacks | Permissive parsing can differ from the original. AI-only controllers may have no meaningful player path. Diagnose with strict mode and script notes |
| [Vehicle](vehicle.md) | Warm/cold starts, controls, brakes, automatic or supported manual gearboxes, terrain contact and articulated bodies | The physical solver models common vehicle behavior. Tuning, failure modes, wheel forces, air systems and script-specific accessories vary |
| [Scene inspector](inspector.md) | Fourteen native tables, 26 rendering filters, scene JSON, CPU and desktop reports | Render filters are separate from simulation rules. They do not replace the independent full-machine profiling toggles of the original debug form. |
| [Joint loads](articulation.md) | Shared-script chains, per-joint yaw and pitch, seven live gauges and trace export | Pin forces are native estimates. The original debug switches for releasing a link and truck mode are absent |
| [Maintenance](workshop.md) | Scripted fuel use and refuelling, wash, repair estimates, callouts, fault tests and wear settings | Some sites have estimated geometry. Available tests and repairs depend on the bus. Time spent on a repair advances the calendar without simulating the gap. |
| [Contacts](collision.md) | Optional solid object, parked body and lane-agent sweeps, articulated contacts, stop and slide response and impact counters | Explicit opt-in. Geometry can be approximate or unavailable. Collision detection is separate from assessing vehicle damage or repair costs |
| [World](world.md) | Loaded regions, road splines, junctions, water geometry, terrain layers, lane traffic, signals and walkers | Incomplete tiles or paths can interrupt travel. A local simulation region limits traffic. Distant simulation, networks and unusual signal logic need individual verification |
| [Map editor](editor.md) | Separate native application, terrain, masks, scenery, labels, undo history and sidecar projects for driving | Native project files preserve the installed maps. See the editor chapter for supported changes and file limits. |
| [Historical changes](chrono.md) | Dated map, scenery, timetable, ticket and money selections from the local map | Chosen on load. Restart with the desired date to rebuild overlays. Calendar and environmental clocks can cross midnight independently |
| [Player services](navigation.md) | Catalog, departure matching, directed guides, stand service, automatic test driver and connected trips | A plausible spawn or lane does not prove the entire route is driveable. Transfers require compatible stop identities and paths. Delays and driver decisions can differ from the original |
| [Timetable editor](timetable.md) | Native workbench and command-line tools for tours, stop sequences, profiles, validation and diagrams | External versioned project. A structurally valid timetable can still need a test drive to check clearance, connections and timing |
| [Scheduled traffic](scheduled-traffic.md) | Calendar-driven active departures, route movement, stops, doors, fleet selection and interaction with local traffic | Background traffic has a separate lightweight model. Visual fleet substitutions or approximate sounds are possible. Its buses do not each run a full player script machine |
| [Rail](rail.md) | Clock-driven formations, track direction, stops, doors, road crossings and native OVH vehicle visuals | Timed motion, local consists and known track dialects. Missing stock can use substitute shapes. No player train cab or full signalling interlocking |
| [Cabin and people](passengers.md) | Door paths, seats, standing places, boarding and alighting, cabin poses and multiple sections | Population, timing and locomotion use the available declarations and native rules. Missing or malformed paths can reduce visible occupancy |
| [Human pose inspector](actors.md) | Thirty joint controls, gait, hand and gaze targets, pose files and a skinning palette for rendering | Readable rest geometry available on 23 of 26 installed definitions. A pose preview does not test passenger pathfinding |
| [Ticketing](ticketing.md) | Ticket products, price, payment, denomination-aware change, automatic or assisted/manual transactions and accounting | Uses the active pack and currency. Passenger choices and acceptance decisions are local approximations. Unsupported ticket-machine controls can require the native overlay |
| [Asset loading](assets.md) | Readable O3D and DirectX text/binary mesh cases supported by the importers, materials, images, fonts, LOD, articulation, model animations, generated replacements | Unsupported, protected or missing data is diagnosed. A visible substitute is original simplified geometry, with different shape and detailing. See the exact mesh dialects in the asset guide |
| [Rendering](rendering.md) | Shared draw planner, camera modes, cab interaction, GPU lighting, shadows, live mirrors, precipitation, emitted particles, HUD, CSV and RGBA capture | Reference renderer uses OpenGL. Diligent is a documented integration target. Materials and effects are approximations. The separate CPU normals example only visualizes opaque geometry |
| [Frame timings](profiling.md) | Live interval chart, CPU and desktop stage timings, optional graphics queries, paired CSV comparison and SVG export | Provider timers are optional. Count agreement leaves visual differences and actual hardware performance to separate checks |
| [Console and printer](terminal.md) | Live script keys, HOF code inspection, separate service and sign state, printer and change controls | Device support depends on actual vehicle scripts, power state and button conventions. Test custom HOF and ticket layouts per vehicle |
| [Audio](audio.md) | SDL3 output, installed WAVs, layered engine and control events, spatial voices, fare and movement cues, trailer and nearby sound | Availability depends on local clips and graph declarations. The dummy-device tests check data flow. They do not evaluate loudspeaker balance or acoustic fidelity |
| [Date and weather](conditions.md) | Live preview and application, cloud textures, presets, local OWT export, wind, fog and road condition | Static presets and manual changes. Opening a different Chrono layer requires a new map selection. |
| [Sky and lighting](sky.md) | Map coordinates, dated daylight shifts, sun and moon positions, installed light curves, sky textures, stars and contact shadows | Native exposure and cloud shading. DST adjusts sky position. Simulation time advances continuously through transition hours |
| [Tutorials](tutorials.md) | Course selection, installed lessons and pictures, Linux action hints, practice mode, per-input feedback and bookmarks | Numeric page navigation. Scripted vehicle changes, automatic grading and original action restrictions remain incomplete |
| [Original situations](situation.md) | Imports the active map, an indexed saved vehicle or marked player, pose, clock, weather and supported timetable and sign fields | Imports initial conditions. It does not continue arbitrary serialized engine, passenger, add-on or plugin state. Missing buses can trigger a reported fallback |
| [Scheduled driver changes](duties.md) | Nearby vehicle tracking, map-wide timetable search and moving or stationary takeover, with day and selected stop retained in replay | A new playable vehicle has fresh script state and a separate ledger. The AI has no passenger manifest. Optionally estimate the initial load from the timetable. |
| [Driver history](drivers.md) | Read-only driver import, native identity and portrait editor, reversible archive, concurrent history, report and timed departures | The original profile is never updated. Native comfort and timing rules are independent measurements. The original performance score and logbook interface have separate semantics |
| [Cab operation](cab.md) | Script control of heating, ventilation, defrost, air conditioning, glass, individual doors, kneeling, secondary braking and automatic ratio limits where present | A controller can accept an action while a mechanical or power interlock prevents its effect. Test individual models |
| [Save browser](saves.md) | Named slots, UTF-8 entry, partial preview, cancellation and interactive validation | Only host journals in the user state directory are listed. Browser loading can still encounter changed content or an absent edit project |
| [Native saves](architecture.md#native-journey-format) | Bounded deterministic command journal, continuation, replay validation, quick slots and CSV | Requires compatible content and simulation behavior. The native journal has its own format. Restore cost grows with elapsed simulated time |
| [Preferences](preferences.md) | Installed settings and OOP import, native profiles, live display and sound adjustment, staged service settings | Selected fields only. Import is opt-in. Read the conversion report for each preset. |
| [Input and desktop](controls.md) | Keyboard overrides, pointer picking, gamepad, calibrated SDL wheels, pedals, shifters, images, service setup, destination controls and pause | The controls expose common actions. Model-specific cockpit controls and physical devices require testing. The interface is independently implemented |
| [Recovery](recovery.md) | Typed local Ghidra project, searchable listings, x86 bytes, RTTI, forms, external references, verification and generation tools | The reference contains generated approximations, unresolved types and warnings. Original Delphi project files and exact variable names cannot be inferred in general |

### Separate reference and runtime

The local program analyzed has SHA-256 `7de4dee3a03384b53ee5b77e60596886a0374e7edaa1f674648b81b2198f8b18`. Ghidra's original MCP database and the independent, typed analysis use different function boundaries. The local export contains 14,474 ordinary function entries, including thunks, plus 686 exception fragments. The instruction comparison verifies the exported machine-code ranges against this build. A matching byte sequence does not make the decompiler's type inference or reconstructed control flow correct.

The build never compiles these listings or depends on their layout. Useful examples of following a recovered behavior into native code are the script operation table in [runtime](runtime.md), calendar-dependent light timing in [rendering](rendering.md) and situation placement in [situation](situation.md). Each can be evaluated without making the whole recovered program a build input.

## Interpreting the installation survey

The following results describe different test populations. They must not be added together as distinct buses or unique services.

| Population | Observation in this installation | Interpretation |
|---|---|---|
| Map folders | 14 listed | A map with a discoverable configuration is eligible for inspection |
| Bus definitions | 376 listed, 23 shared sections | 353 potential standalone definitions, including vehicles intended for AI |
| Installed script policy | 352 of 353 standalone definitions completed setup, 348 moved, 288 passed the full applicable fleet controls | Includes 60 single-door passes and 228 multi-door passes. A complete control check covers the specific scenario in [compatibility](compatibility.md) |
| Saved situations | 38 started, 38 split replays matched, 190 view captures had visible geometry | A short initialization check. Twelve situations used substitute player body geometry in all five views. An absent bus file can also prompt substitution of the selected vehicle |
| Saved service references | 23 resolved for the supplied saved timetable cases | Some situations deliberately have no service. A sign alone cannot establish a running timetable |
| Weather | 10 local presets listed | The CLI exposes name, initial temperature, visibility, cloud, precipitation and snow. Physical rendering depends on imported variables |
| Reference through service | Grundorf tour 0, trips 0–2 served 21 calls, two shared terminals, 12 boardings and 12 alightings with map demand in the recorded run | A repeatable route-specific observation. Dispatch times and passenger totals can change with the selection, data and seed |

The native fleet check categorizes a missing AI script separately from vehicles meant to be attached to a parent. The supplied file `MAN_NG313_main_KI.bus` references a missing AI script. See [outstanding failures](compatibility.md#outstanding-failures) for the exact categories. A graphical model may be incomplete even for a bus with working controls. The highest-value checks for a new vehicle are a warm and cold departure, a stop in both directions, a cabin inspection, a fare exchange, a round-trip save and a control trace through the desired script branches.

## Explicit gaps

- Original Windows DLL extensions, arbitrary third-party binary plugins and the Windows editor/authoring environment are outside the native runtime. No Windows code is loaded by the native application.
- Original activation and protected payloads are left alone. The runtime uses ordinary readable local data. Confirm the model and resource warnings before judging visual coverage.
- Full parity with the original user interface, management screens, original career ratings, original save writing, network features and every add-on's device behavior has not been established. Some of these facilities are absent.
- A matching native replay checks consistency within the native implementation. It is independent of matching a reference play session. Screenshots, behavioral tests, decompilation evidence and asset inventory answer different questions.
- Hardware-specific behavior still calls for real-device testing. The automated desktop tests use offscreen Mesa and a dummy audio backend. They cannot establish that a particular GPU, steering wheel, sound device or graphical session works.

## Preservation of the installation

The ordinary host treats its input tree as read-only. Use a separate output directory for captures, journals, logs, builds and traces. A previous Windows comparison run through linked data folders wrote 60 cache and texture files in the original installation. Forty-seven already existed and thirteen were created. The earlier file bytes were unavailable. The [recorded inventory](early-test-writes.tsv) lists those paths. The later audit begins **after** those writes. It monitors metadata for the tree and hashes the selected executable, configuration, log, situations and weather files.

The historical comparison script and its [separate instructions](linux.md) are optional diagnostic material. They are not involved in a native drive or native build.
