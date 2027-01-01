# Vehicle script compatibility on Linux

The native runtime reads scripts from the selected local installation. Its compiler builds C++ instruction arrays and forward execution links. A vehicle never needs the Windows executable, a generated script cache, a native extension DLL or a connection to Ghidra at runtime. This page describes the differences between the two loading policies, the installed fleet test and the boundaries of the evidence. See [runtime.md](runtime.md) for normal VM semantics and [vehicle.md](vehicle.md) for the actual vehicle host.

## Selecting a policy

| Entry point | Default | Explicit strict mode |
| --- | --- | --- |
| `omsi-core run path/to/vehicle.bus` | Installed | Append `--strict-scripts` |
| `omsi-native` with a vehicle definition | Installed | Append `--strict-scripts` |
| `Program::vehicle(file, parent, policy)` | `ScriptPolicy::Installed` | Pass `ScriptPolicy::Strict` as the third argument |
| `vehicle::Bus(config)` | `config.script_policy == ScriptPolicy::Installed` | Set `config.script_policy = ScriptPolicy::Strict` |
| `Program::add_script`, `Program::add_constants`, `Program::expression`, single-file `.osc` and `eval` | Strict | Always strict |
| `vehicle-fleet` diagnostic | Installed | Add `--strict-scripts` after the installation path |

`omsi-core --strict` concerns an unavailable runtime callback. `--strict-scripts` concerns source loading. Either can be useful independently. For quick diagnosis, run `omsi-core run "$GAME/Vehicles/MAN_SD202/MAN_D92.bus" --list`. The tool prints the block names and reports each `Program::notes` entry to standard error. Script syntax errors carry the file and source line. Nested macro failures also include the block and call chain.

Both policies retain file order. A later complete definition of a named macro or trigger replaces the previous one. Installed mode keeps the first declaration of each of the three entry slots `{init}`, `{frame}` and `{frame_ai}`. Strict mode retains its existing last-definition behavior. Identifiers use the VM's key normalization. A quoted apostrophe is part of the string. Outside strings an apostrophe starts a line comment. Both policies report an extra closing `{endif}` as an unlinked node when the reverse scan leaves no matching opener. This matches the way some stock AI blocks link.

## Evidence-based reconstruction

[program.cpp](../native/program.cpp) contains the readers, token parser, block linker and curve evaluator. The relevant functions in the reviewed local executable are listed below. The Ghidra pseudocode identifies control flow and field interactions. Its compiler-generated temporary names and inferred signatures may differ from the developer's original source.

| Recovery reference | Consequence for the native compiler |
| --- | --- |
| [Constant-file loader](../recovered/src/by_address/005d.c) at `005d143c` | `[const]`, `[newcurve]` and `[pnt]` populate named values and point sequences |
| [ParseScript](../recovered/src/mc_exprcalc/helpers.c) at `005d1e68` | Reverse traversal builds an instruction chain. The fixed built-in name table retains the recovered operator order |
| Same function at `005d27db` through `005d28dc` | `{endif}` creates a conditional, `{else}` replaces its alternate branch target and `{if}` connects it into the active chain |
| Same function at `005d28ea` through `005d2aa7` | Entry declarations record the current chain. `{end}` clears the active pointer |
| [TXPC_calcblock_userfunc.run_getnext](../recovered/src/mc_exprcalc/TXPC_calcblock_userfunc.c) at `005d5e8c` | A user-defined curve invokes the shared function evaluator |
| [TFuncClass.Funktion](../recovered/src/mc_hilfsfunktionen/TFuncClass.c) at `007f0908` | Endpoint tests precede a forward search starting at point one |

### Initialization order

The loader concatenates source in listed order. The reverse traversal assigns the `init`, `frame` and `frame_ai` slots whenever their labels occur. The first source occurrence of a particular slot therefore wins. Keeping the earlier slot protects a complete player initializer when a later AI file supplies a minimal initializer. The installed London Evociti illustrates this order. Its AI initializer only sets up the brakes. The first initializer also prepares the transmission, power supply, displays, doors and other systems. The native installed reader records each duplicate slot in `Program::notes` and still validates the later body.

### Shared suffixes

The following is an original small test case. Two control names reach the same instructions from different points.

```text
{trigger:double_and_add}
  2 *
{trigger:add}
  7 +
{end}
```

With 5 on the stack, `double_and_add` produces 17, while `add` produces 12. An empty prefix makes consecutive declarations aliases of the entire body. Splitting the block at every declaration would discard the suffix from the first entry. The native installed reader stores the instruction offset at each label and links the corresponding suffix. Each copied sequence keeps its original source lines. A named suffix cannot contain an unresolved branch. Each declaration group is limited to 256 labels, and the allowance for additional copied instructions is 500,000 per script file.

Strict mode rejects a declaration inside an active block. Installed mode accepts recognized `init`, `frame`, `frame_ai`, `macro` and `trigger` declarations and notes the shared entry. Only a recognized tag opens a block. Free-form explanatory lines outside blocks are skipped in both policies.

### Repeated alternatives

A reverse scan visits the final `{else}` first. The earlier source-order `{else}` then replaces the pending alternative target using the existing continuation. In installed mode, `0 {if} 1 {else} 2 {else} 3 {endif}` therefore reaches 2. The final alternative is unreachable. Strict mode rejects a duplicate alternative. An orphan `{else}` with no pending conditional is an error in both modes.

### Curves with descending or repeated coordinates

Native curves keep source order. Strict loading rejects a descending x coordinate. Installed loading records the line and retains it. For a query `x` below the first point, return the first ordinate. At or beyond the last x, return the last ordinate. Otherwise scan from index one for the first `x < points[i].x` and interpolate between points `i−1` and `i`. A point exactly on a repeated coordinate therefore selects the post-step side. An empty curve raises an exception when used.

Consider the point sequence `(0,0), (4,8), (2,10), (6,14)`. Input 3 returns 6 from the first segment. Input 4 skips the first two interior coordinates, then returns 12 from the last segment. Sorting the points would change those results. A binary search would require an ordering that these installed constant files do not promise.

## Targeted compatibility choices

The following rules are native decisions for specific observed input forms. They are recorded so a maintainer can distinguish a repaired script from one accepted without changes. The project has no paired Windows execution trace establishing identical behavior for these cases.

| Installed input | Behavior and diagnostic |
| --- | --- |
| One unfinished conditional in a named macro or trigger | Supply its closing `{endif}` at the block boundary and note the opening line. The electric Urbino door controller and several Hamburg cockpit blocks need this. Missing closers in `frame` or two unresolved nested conditionals still fail |
| Active block at end of file | Finish the block, report an implicit `{end}` and apply the regular linker checks |
| Isolated `$`, `.` or malformed `$=>` | Skip that token and report the source line. The recovered string-operator switch has no matching entry for the malformed comparison. A standalone period has no verified numeric meaning |
| Known string operator touching a parenthesized variable | Separate the operator and parse the variable normally. A malformed tag still fails. This occurs on older matrix display assignments |
| Decimal constant outside finite single precision but representable as a finite double | Saturate to the nearest finite signed 32-bit float limit and record the constant name. This handles sentinel values in the London library. `inf`, `nan` and invalid numbers are rejected |

There is no catch-all substitution for unknown arithmetic, constants, callback definitions or absent macro bodies. In the control host, the ordinary per-call allowance is one million instructions. Vehicle initialization gets eight million for large Hof lookup tables. Fleets that contain the `rhlib_draw_transmap` macro get up to twelve million per frame because a 256 by 256 redraw can issue 65,536 individual pixel reads through nested script helpers. The generic `Machine::run` default, recursion limit and expression test remain unchanged. A budget exhaustion still stops execution and reports the responsible block.

### London running board accessory

Two supplied 10.3 m London 400MMC definitions invoke `RunningBoards_Init` without supplying that body. The matching model files specify a visibility flag plus four fitting and removal hotspots in cab and exterior views. Installed mode can supply an original accessory controller with the following narrow conditions.

* The linked `frame` must actually call the missing macro.
* `enviro_init` must write `visible_runningboards` and `mmc_dashscreenframe` must be present.
* An existing `runningboards_init` always takes precedence. No other missing macro receives a generic implementation. Strict mode disables this adaptation.

The compact state machine is compiled with the ordinary strict script compiler. It is identified as `<native London accessory>` and diagnosed in `Program::notes`. It adds no external script dependency or source-file count. The two views share a fitted flag. While the cockpit enables the accessory, either fit hotspot changes both views to show the removal control. Either removal hotspot restores the fitting control. This is an inference from the model declarations. Unknown destination-specific board art, historical mounting behavior and additional optional accessories remain unverified.

### Interacting printer and paper-feed timers

Sixteen of the 220 profiles with a detected printer initially stalled in the busy state on the first sale. The observed failure was specific to two installed SP controller combinations. The generic printer and an extra animated dispenser share the same ticket position. A display frame assigns the duration of a single frame to the position. The Wayfarer variant also compares an animation clamped to 0.45 against a completion threshold above 1. A pending sale never exposes its ticket. The A90 variant animates a feed up to 0.5 without its own completion branch.

In installed mode, `repair_printer` checks the compiled instructions after resolving all source files. These guards keep the change local.

* The active frame must call `wayfarer_frame` or `almex_frame`, a general `ticketprinter_frame` must exist, the enter handler must store the selected ticket, and the collection handler must write `giventicket`.
* The named display must contain the exact busy test, single-frame overwrite, animation speed and cap for that controller. The Wayfarer must have the unreachable completion path with its particular source selector. The A90 must have the expected visibility branch. A similarly named display or an existing corrected timer fails the match.
* The loader removes only the five instructions overwriting the position. The European Lite's existing active printer then accumulates the elapsed time as authored. On a London Lite the generic frame exists but is inactive. On a 400MMC the active generic frame supplies a clock alone. For these last two shapes the loader adds a bounded one-second completion to the active display. The ordinary compiler compiles that small native section and recomputes forward links. Only the already accepted `ticketprinter_ticket_selection` can become `giventicket`.
* The animation, operator buttons, sound events, visible paper, release controls and ticket collection remain under script control. Each matching profile records a single diagnostic naming either Wayfarer 150 or ALMEX A90, the local source and the matched line. Strict mode skips the adaptation. Loading a corrected local script also skips the adaptation when its data flow changes.

The timing is a compatibility choice calibrated against the working generic script and its physical handover threshold. There is no elapsed-time permit for an arbitrary slow printer. [The installed sale test](../tests/ticketing/installed.cpp) checks a single elapsed clock at 0.48 s, a still-empty handover slot, eventual printing, exact event counts, all customer outcomes and the per-profile diagnostic. [The policy fixture](../tests/vehicle/compatibility.cpp) also checks that matching names without the defective operations receive no substitution.

### Two-reservoir kneeling control

Eleven supplied IVECO variants operate two brake circuits and assign `bremse_p_tank01` and `bremse_p_tank02`. Their level controller also checks a fourth tank input and `vdv_kneeling_man`. The latter has no button assignment in these compiled scripts. The other 28 IVECO variants use a fourth tank, a separate button travel curve and a sustained drag event. They use their own full pneumatic model directly.

The [equipment adapter](../native/vehicle/equipment.cpp) checks both direction handlers, a stop brake macro writing `door_20h_sw`, both bar-valued reservoir stores, a fourth tank load without a corresponding brake frame store and a VDV input load with no writer in the entire program. A matching installed-mode bus adds a diagnostic to `Bus::program().notes`. Strict mode omits the adapter. No vehicle file changes.

1. On a logical kneel-down press, require live power, the ordinary stationary conditions and a lesser circuit pressure above 550,000 Pa.
2. When the stop brake, its toggle and the separate release switch are all off, use the real `bus_20h-switch` and remember that the adapter operated it. A refusal stops the sequence.
3. Supply the lesser of the two measured pressures to the auxiliary input on this press and assert the missing VDV control. The original script calculates the vehicle restraint, spring targets, valve timing, sound and dashboard state.
4. On release, remove the VDV input first. The installed frame restores its spring targets while the direction latch remains down. Once `kneeling_locked` clears, operate the original up switch and release only a stop brake that this adapter applied. A 50-tick bound prevents a permanently held control on lost power. A power cut, unexpected movement or manual release also requests this cleanup.

This inferred connection is specific to the installed brake scripts. The [independent fixture](../tests/vehicle/vehicle.cpp) tests the disabled strict path, low pressure, lesser-pressure selection, bounded release and a replacement VDV writer. The [installed check](../tests/vehicle/drive.cpp) verifies motion, recovery and preservation of a previously applied driver stop brake.

## File lookup

A vehicle normally reads its listed scripts and constants relative to the canonical vehicle folder. The allowed library is the parent directory of that folder, so a configuration can reuse a sibling model's files. Exact filenames win. A case-insensitive fallback requires a unique match. Each component is canonicalized and checked against the allowed library. The reader rejects absolute names, drive letters, embedded NUL bytes, unsafe traversals, missing files and nonregular endpoints.

Some supplied AI definitions under `<game>/Vehicles/<model>` refer to `..\..\Scripts\AI_Cars`. Installed mode recognizes the normalized `../../Scripts/` prefix only for a script or constant entry whose parent library is named `Vehicles`. A second [Content](../native/content.hpp) resolver confines the remainder to the canonical `Scripts` directory directly under that installation. A symlink escaping that directory is refused. Other installation directories do not gain a general-purpose exception. Strict mode keeps the original vehicle-library restriction.

A separately inspected `[scriptshare]` section requires an explicit parent. The loader follows the head's `[couple_back]` links until the requested canonical file is reached. Every intermediate section needs `[scriptshare]`. Cycles, non-bus links, escapes from the vehicle library and paths exceeding 32 sections fail. Coupler paths never acquire the shared-script exception. The loader reads the head's program using the same policy. For normal driving select the head, which owns the coupled VM. The [vehicle solver](vehicle.md) additionally validates physical joint geometry and axle count.

## Reproducible fleet diagnostic

The optional [fleet probe](../tests/vehicle/fleet.cpp) uses an installed-content build with `omsi_assets` and `BUILD_TESTING=ON`. The probe is excluded from the default build to keep ordinary CI independent of the user's game installation. It writes tab-separated records to standard output and totals plus unresolved callback names to standard error. No proprietary file is copied into the checkout.

```sh
GAME="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build/native -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --target vehicle-fleet vehicle-compat script-test
ctest --test-dir build/native -R '^(script|vehicle-compat)$' --output-on-failure
build/native/native/vehicle/vehicle-fleet "$GAME" > build/native/fleet.tsv
build/native/native/vehicle/vehicle-fleet "$GAME" --strict-scripts > build/native/fleet-strict.tsv
build/native/native/vehicle/vehicle-fleet "$GAME" "Urbino IV E-Solaris/"
```

The optional filter is a case-sensitive substring of the relative path. The probe visits regular, non-symlink `Vehicles/*/*.bus` files, including AI vehicles, trains and linked sections. Additional configuration, livery and currency variants count as separate files. The following counts describe the locally supplied installation. They are a snapshot, independent of the number of distinct real-world vehicle models.

| Outcome in the TSV | Strict | Installed | Meaning |
| --- | ---: | ---: | --- |
| `linked` | 23 | 23 | Shared-script rear sections, excluded from independent driving |
| `program` | 278 | 1 | Script program could not be built |
| `startup` | 0 | 0 | Program built, bus initialization failed |
| `stationary` | 3 | 4 | Completed the scenario without exceeding the movement criterion |
| `partial` | 20 | 60 | Moved, one or more driver checks failed |
| `single-door` | 4 | 60 | Passed all checks with one detected passenger entrance |
| `controlled` | 48 | 228 | Passed all checks including rear opening |
| **Files** | **376** | **376** | All scanned definitions |

Of 353 independent files, installed mode loaded and completed 352 scenarios. **348 moved and 288 passed every applicable control check.** Strict mode completed 75 scenarios, with 72 moving and 52 passing every applicable check. The `controlled=` total in the first line of diagnostic output combines the single-door and multi-door successes. The category count on the following line lists just the multi-door successes. Neither sweep encountered an unresolved host callback or a nonfinite final local on the paths exercised. An unvisited trigger may still need an unsupported host service.

The primary strict failures in this run were 103 descending curves, 76 additional entry labels, 41 references outside the vehicle directory, 27 isolated dollar tokens, 23 unmatched alternatives, seven isolated periods and one absent script. These are first reported failures per definition. A single definition can contain several issues.

### Exact scenario

1. Load the vehicle specification and program. Skip a linked rear section. Report `no-frame` or `no-cab` when the full control test has no player frame or driver camera. Try to resolve the local Grundorf depot, otherwise use the D92 depot. Supply Grundorf line 76, the Berlin 1 ticket pack, fonts, script texture dimensions and texture callbacks. Use a flat supporting surface.
2. Perform a warm scripted startup. Send horn press and release, toggle headlights, request the left indicator and cancel it. These commands exercise the handlers without claiming that every lamp or sound is verified.
3. Apply the service brake for 0.2 seconds, select Drive, release the parking brake if set, keep the service brake down for two seconds, then request full throttle for five seconds. Movement means the measured forward speed at the end exceeds 4 km/h and is finite. A complete pass also requires the engine-on flag and an accepted Drive command.
4. Brake for five seconds. Require absolute speed below 0.1 m/s. Apply parking if necessary, select Neutral and allow one second for interlocks. Request the front entrance, wait six seconds and record its opening. Request the rear if present. Sample the rear every 0.2 seconds for five seconds. Record `rear_peak` and the final `rear` separately. Require a front reading and an applicable rear peak above 0.8. Timed passenger exits can open fully and close again within five seconds.
5. Request closure, wait twelve seconds and require both readings below 0.05. Record missing callback names and inspect every numeric local for nonfinite values. A distinct `nonfinite` result identifies a numeric failure.

A passed control scenario does not establish complete graphics, cabin paths, audio, destination lettering, timetable, or collision coverage. The [installed vehicle tests](../tests/vehicle/drive.cpp) also exercise manual selection, reverse, scripted startup, coupled-vehicle turns and individual door layouts. The fleet diagnostic uses the default gearbox preset so every definition receives the same sequence.

### Outstanding failures

The sole program error is `MAN_NL_NG_263_MVG/MAN_NG313_main_KI.bus`, which requests an absent `script/MAN_NG313_main_KI.osc`. The independent player definition in the same directory completed the drive test. The loader reports the missing dependency and never loads the player program in its place.

The four stationary definitions were `MAN_NL_NG/MAN_EN92_main_KI.bus`, `MAN_NL_NG/MAN_GN92_main_KI.bus`, `MAN_SD200/MAN_SD84_KI.bus` and `VW_Golf_2/ai_vw_golf_2_police.bus`. They completed the probe's commands but did not exceed the speed threshold.

The remaining 60 partial movers all failed the accepted Drive check. Fifty-nine also lacked an active `engine_on` flag. The BRT C2 AI profile reported an active engine. These files still contribute to the movement count. Their simplified torque, door or AI-only control paths should be assessed separately from a scripted passenger service.

| Partial group | Files | Observations |
| --- | ---: | --- |
| `DBC_Chicago_Car_*` | 21 | Car, truck and service traffic profiles |
| `HH109_KIPKW*` | 14 | Hamburg road traffic and emergency vehicles |
| `NumazuAI_*` | 10 | Rail vehicles and freight variants |
| `MAN_DL05` and `MAN_DL05_KI` | 8 | Four `_KI` profiles under each folder |
| `MAN_F90` | 2 | Truck definitions |
| `MB_W123_230E` | 2 | Car and taxi definitions |
| `BRT_C2-Solo_KI` | 1 | AI bus controller |
| `VW_Golf_2` | 1 | AI car |
| `MB_O305/O305_E2H_84.bus` | 1 | The player-named file references a simplified `frame` that writes air pressures and calculates torque using `AI_antrieb_acturatio`. The scenario moved even though the normal engine and selector checks failed |

Each row retains the observed engine, selector, parking brake state, end speed, gear, stop, front fraction, rear fraction, peak rear fraction and closure result. The tests avoid injecting an engine state, torque or door position to turn a residual into a control success. The VHA32598 and VHA52501 heads now execute with both joints, and the two London 400MMC configurations execute using the diagnosed accessory controller.

### Ignition and cold launch probe

[vehicle-ignition](../tests/vehicle/ignition.cpp) reuses the `controlled` and `single-door` rows from the fleet test. It creates an independent cold vehicle with the same schedule, depot, number and seed. The installed script initializes its own reservoirs. The probe supplies no artificial wheel torque, dashboard status or air pressure.

```sh
cmake --build build/native --target vehicle-ignition
build/native/native/vehicle/vehicle-ignition "$GAME" < build/native/fleet.tsv > build/native/ignition.tsv
grep 'CW_IVECOBUS_LOWENTRY_FAMILY/' build/native/fleet.tsv |
  build/native/native/vehicle/vehicle-ignition "$GAME" --manual > build/native/manual-ignition.tsv
```

1. Command StartEngine and verify the starter interlock denies Drive. Sample the engine flag and the [tutorial shaft speed thresholds](../recovered/src/jh_tutorial/TTutorialMan.c#L4099) every 0.1 seconds. Wait for the key to return and at least three seconds after `engine_on`.
2. Apply the service brake and the manual clutch where fitted for 0.3 seconds. Select Drive or first, release the parking brake, wait another two seconds, release both pedals and apply full throttle.
3. Record the speed after five seconds. If speed is at most 4 km/h, continue in half-second increments for up to 15 additional seconds, ending on the first sample above 4 km/h. The resulting second speed is a threshold check. It is unsuitable for comparing top speeds.
4. Brake for six seconds with the clutch down where fitted, select Neutral, engage parking and settle for one second. Command shutdown. Within 20 seconds, require the engine flag off, speed below 50 rpm and the stop switch released. Wait a further second and repeat the start. Gear or startup failures remain visible in the TSV.

The 15 columns are vehicle path, starter edge delay in seconds, first engine-on time in seconds, first crossing above 450 rpm in seconds, settled rpm, energized circuit flag, reservoir 1 and 2 readings in bar, accepted Drive flag, first speed and extended speed in km/h, completed shutdown time in seconds, restart engine-on time and restart crossing above 450 rpm in seconds, then unhandled callback count. Times start at each corresponding command. A missing threshold reports −1. `--manual` counts incompatible selectors separately and omits them from the TSV. A launch or restart failure in an accepted profile makes the command fail.

| Observation | Standard selection | IVECO manual preset |
| --- | ---: | ---: |
| Input definitions | 288 | 39 |
| Rejected due to variant restriction | 0 | 15 |
| Cold start, power and both reservoirs observed | 288 | 24 |
| Above 4 km/h at five seconds | 253 | 17 |
| Above 4 km/h within 20 seconds | 288 | 24 |
| Confirmed stop followed by successful restart | 288 | 24 |
| Vehicles with unhandled VM callbacks | 0 | 0 |

The 35 slower standard launches include 11 IVECO, 14 G3Pack, five Omnidecker, two Veiling and three Urbino electric definitions. Default starter edges ranged from 0.60 to 12.04 seconds. First engine-on flags ranged from 0.7 to 12.8 seconds. The installed script signals and [native key timing](vehicle.md#cold-starts-and-shutdown) determine these observations.

| Configuration | Starter edge s | Engine on s | Above 450 rpm s | First speed km/h | Stopped s | Restart s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| MAN D92 | 0.60 | 1.4 | 1.8 | 21.72 | 1.8 | 1.1 |
| MAN GN92 | 0.60 | 1.4 | 1.9 | 17.97 | 1.8 | 1.1 |
| Chicago 60LF | 3.50 | 4.6 | 4.6 | 20.17 | 2.4 | 4.6 |
| London C400 | 3.98 | 4.0 | 4.2 | 17.59 | 2.8 | 2.8 |
| London NRM ELFA2 | 0.60 | 0.7 | 1.0 | 4.28 | 13.1 | 0.7 |
| G2-B5LH-LWB | 0.60 | 0.7 | 1.0 | 17.95 | 1.8 | 0.7 |
| Urbino 18 Electric A | 0.60 | 1.5 | 2.5 | 0.20 | 1.8 | 1.1 |
| E400MMC ADL 10.3 m Voith | 12.04 | 12.8 | 13.3 | 25.93 | 1.9 | 1.3 |

The IVECO variant selector in `klappern_frame` gates the manual request on the dashboard and body configuration. Before the selector check, 15 unsupported variants would display first gear while their automatic script remained neutral. The native constructor now previews the authored selector in an isolated VM and rejects these presets with a diagnostic. Default automatic operation remains available. The supplied Urbino script models traction with a conventional shaft, stepped ratio, fuel counter and key semantics. Its reported RPM and reservoir results demonstrate compatibility with that script. They do not establish a traction-battery, charger or regeneration model.

### Rolling service probe

Build `vehicle-rolling` against the same native vehicle and script libraries as the simulator. Supply a local installation root containing Grundorf, the D92, its depot and Berlin_1 ticket pack. The speed sweep, brake-to-rest and deterministic replay checks run headlessly. Where present, the ISAM and ELFA2 examples add shutdown, restart and electric pull-away checks. The optional fleet branch accepts the tab-separated `vehicle-fleet` report on standard input and selects only rows marked `controlled` or `single-door`.

```sh
cmake --build build/native --target vehicle-rolling
build/native/native/vehicle/vehicle-rolling "$GAME"
build/native/native/vehicle/vehicle-rolling "$GAME" --fleet 9 < build/native/fleet.tsv > build/native/rolling.tsv
```

The first field of each successful fleet row is `rolling`. The remaining fields are definition, controller gear, engine rpm, speed after the first 20 ms with the pedals released, speed after another second at half throttle, unresolved callback count and combustion flag. Speeds are m/s. A `parked` row indicates rejection before the bus moved. The summary on stderr separates deliberate rejections and assertions after acceptance. Rejection preserves the original parked state.

The 15 D92 handoffs from 0.001 to 13.4 m/s selected all three forward gears. The maximum speed change on the first coasting tick was 0.0102 m/s, rounded up. Each bus subsequently stopped under the service brake. All 267 controlled rigid and 21 controlled articulated definitions passed at each of 0.5, 9 and 13.4 m/s on the flat probe surface with zero unresolved callbacks. The 21 articulated runs include [an 80 m straight approach](articulation.md#rolling-handoff). The linked count on stderr is a subset of the total. These probes test controller engagement and drive continuity. In-service suitability still depends on the actual stop, lane and surface. See [vehicle handoff](vehicle.md#rolling-service-handoff) for preconditions and the hybrid traction flags.

### Cab equipment probe

```sh
cmake --build build/native --target vehicle-equipment
build/native/native/vehicle/vehicle-equipment "$GAME" < build/native/fleet.tsv > build/native/equipment.tsv
```

The [probe](../tests/vehicle/equipment.cpp) selects the same 288 controlled and single-door vehicles as the service tests. It builds each bus with the standard Grundorf depot fallback, first scheduled trip and Berlin 1 pack. The output columns give the vehicle path, retarder positions, retarder sequence success, numbered ranges, range sequence success, kneeling detected, down accepted, up accepted, measured drop and recovery in metres and the count of unresolved callback names.

| Feature | Detected | Passing | Test |
| --- | ---: | ---: | --- |
| Retarder controls | 249 | 249 | Step through all positions and back, toggle on then off. Commands spaced by 160 ms. 207 binary, three three-position and 39 six-position |
| Automatic range selectors | 87 | 87 | Select every numbered range with pedal applied, restore unrestricted Drive and select Neutral. 74 two-range and 13 three-range |
| Kneeling suspension | 223 | 223 | Measure lowering and recovery of more than 5 mm at the same front wheel |
| Unresolved callback names | 0 | — | None reported during the scenario |

The brake stays fully applied. Before kneeling, the host allows at least ten seconds after startup for level control and air pressure. It opens the front entrance on controllers writing `cp_kneel_sw` from `cp_kneel_down` or `cp_kneel_down_sw` from `cp_kneel_down_toggle` and allows two seconds to settle. The probe measures both front wheels after four seconds of lowering. It requests up, closes an opened entrance and allows another four seconds. The larger measured drop determines which side is compared for recovery. On door-gated vehicles the movement can include automatic entrance lowering. The probe measures the complete boarding procedure and does not isolate the manual switch's incremental contribution. A separate [driving test](vehicle.md#direct-retarder-and-stepped-levers) checks the D92 under retarder torque. Stationary lever travel alone does not establish braking performance for the other 248 definitions.

### Individual door probe

```sh
cmake --build build/native --target vehicle-doors
build/native/native/vehicle/vehicle-doors "$GAME" < build/native/fleet.tsv > build/native/doors.tsv
```

The [door probe](../tests/vehicle/doors.cpp) visits the 288 controllable or single-door head vehicles from the installed-policy run. It loads the same standard Grundorf service, depot fallback, fonts and ticket pack. The [layout reader](passengers.md#doorway-selection) locates groups of passenger entrance and exit paths. The count is independent of spare door channels declared by a shared script. For example, the three-door MAN NG313 uses a four-position panel.

| Doorways per bus | Bus definitions | Individually verified doorways |
| ---: | ---: | ---: |
| 1 | 60 | 60 |
| 2 | 192 | 384 |
| 3 | 27 | 81 |
| 4 | 8 | 32 |
| 5 | 1 | 5 |
| Total | 288 | 562 |

The parked bus runs for 0.5 s with the service brake applied. The probe rejects indices zero and one past the count and checks that both read zero. For each valid number it calls `vehicle_door_N`, samples 25 times at 0.2 s intervals, presses again and waits 12 s. A successful test requires command acceptance on both presses, a peak opening above 0.8, no other doorway reaching 0.05 during that window and closure below 0.05. The second press can acknowledge a door already on its own timer. The waiting period accommodates scripts with electronic memory and long pneumatic travel. In an earlier 3.2 s trial an IVECO front door had reached only 0.519. The same door reached 1.0 within the full five-second window.

All 562 checks passed. The only five-door layout was `Vehicles/VanHool_A3xx/VHA32598_Main.bus`. Each row contains path, doorway count, one comma-delimited observation per doorway, and the unresolved callback count. Observations contain status, first acceptance, second acceptance, peak, highest other door fraction and final opening. This exercise does not establish operation during a loss of pressure, a passenger obstruction or a change to a non-default controller mode. [Control details](vehicle.md#individual-doors) and [installed passenger routing checks](passengers.md#doorway-selection) cover the relationship between physical openings and movement.

### Climate and windshield probe

```sh
cmake --build build/native --target vehicle-climate
build/native/native/vehicle/vehicle-climate "$GAME" < build/native/fleet.tsv > build/native/climate.tsv
```

The [climate probe](../tests/vehicle/climate.cpp) selects the same 288 bus definitions. It runs each with the service brake applied, 12 °C outside air, an 8 °C dew point, rain intensity 0.8 and a wet road. Controls are the logical [heating and windshield commands](vehicle.md#heating-ventilation-and-windshield-controls). The results separate detected switch responses from downstream hardware effects.

| Control | Detected | Passing | Measured response |
| --- | ---: | ---: | --- |
| Heater | 224 | 224 | Latched state changes on first press and returns on second |
| Fan | 285 | 285 | Selected fraction moves in the requested direction |
| Temperature | 283 | 283 | Control setting moves after a fan request and a 0.6 s adjustment window |
| Defroster | 159 | 159 | Button or dial switches on and off |
| Air conditioning | 130 | 130 | The recognized cooling switch changes both ways |
| Stop-brake switch | 141 | 141 | Selected state toggles twice |
| Applied stop-brake indication | 141 | 137 | An independent brake local indicates actuation 0.2 s after pressing |
| Wiper modes | 288 | 288 | Every selector produced the exact sequence 1, 2, 3, 2, 1, 0 |
| Blade motion | 288 | 288 | Peak minus minimum blade travel exceeds 0.1 during two seconds in regular mode |
| Wash button | 288 | 288 | Held after 0.1 s and released within the following 1.2 s |

The four `Dennis_Enviro400` profiles change `door_20h_sw` but show none of the supported applied-brake flags at the sample time. The four `HH109_Stadtbus` AI profiles in the two `_AI` folders update the desired front ventilator switches but their AI program does not execute the full heater frame. The selected level and actual `frontvent_mode` consequently differ. Similar distinctions apply when a vehicle's key state, fan interlock or thermal controller delays actuation. The switch probe cannot establish heat output or cooling performance across the entire fleet. The separate D92 and EN92 drive tests also inspect air flow, the heater panel, stop-brake actuation, washer timing and blade parking.

The TSV contains the path followed by heater, fan, temperature, defrost, cooling, stop switch, mode sequence, washer and motion results. Status values are 1 for success, 0 for unavailable and −1 for a failed check. The remaining fields are the actual mode string, peak blade position during the washer observation, active stop-brake indicator and unresolved callback count. No unhandled callback names were recorded. Both probes report totals and load errors on standard error. They reject empty input sets or processing errors. Use the per-control statuses to inspect partial coverage when testing a different installation.

### Maintenance probe

The [maintenance diagnostic](../tests/vehicle/maintenance.cpp) applies to the 228 controlled multi-door and 60 single-door definitions in the installed fleet result. Read the [service controller guide](vehicle.md#fuel-maintenance-and-repair) for units, time adjustment, location tests, wear settings, trigger names and restrictions.

```sh
cmake --build build/native --target vehicle-maintenance
build/native/native/vehicle/vehicle-maintenance "$GAME" < build/native/fleet.tsv > build/native/maintenance.tsv
```

Each row uses the regular player script with default seed 1 and vehicle number 3899. The diagnostic initializes a stationary bus, confirms it cannot start its pump outside an eligible area, sets half a tank, waits 0.5 simulated seconds, enters a test depot and runs the installed `veh_tank` pump for another 0.5 seconds. It then stops the pump, removes depot access and tests the engine repair quote and reset. The site flag uses a controlled callback. This probe isolates the script and fuel logic from the accuracy of any particular map's scenery placements.

| Measurement | Positive profiles out of 288 |
| --- | ---: |
| Tank preset accepted and half-full fraction observed | 288 |
| Measurable cumulative fuel use during the first half second | 288 |
| Successful pump start, net increase above 0.01 litre and manual stop | 288 |
| Nonempty reset path writing repair variables | 282 |
| Engine fault cleared by the installed reset path | 282 |
| Positive engine fault estimate before callout | 189 |
| Starting battery charge variable present | 201 |

The 189 positive quotes each measured 75 minutes for the engine plus the default 10 minute off-site travel time. Of the other definitions, 93 reset the engine fault with no positive time estimate. Six have no usable reset stores, comprising the BRT C2, four Hamburg AI definitions and the London Citybus NRM. An empty reset trigger alone cannot repair a vehicle.

The half-second change in tank contents matched the independently reported change in cumulative fuel use within `0.0000066` litre for all 288 profiles. The measured net increase during refuelling ranged from 0.59967 to 1.49994 litres, after simultaneous consumption. Pump limits were 175, 180, 190, 210, 250, 265, 275, 300, 310, 350, 450 or 460 in the scripts' nominal litre units. Of those, 177 used a 250-unit tank. These results describe the supplied model scripts. An electric model that reuses a legacy fuel variable does not thereby simulate a measurable liquid fuel supply.

The final series exercises optional parked incident commands. The first five use the warm, stationary vehicle. The battery test uses a separate cold vehicle with automatic startup disabled. Each accepted request must set its reported condition, and the following installed repair action must clear that condition. A controller without the relevant runtime input, reachable repair store or required estimate is ineligible. The probe measures the latch and reset. The D92 [installed drive test](../tests/vehicle/drive.cpp) also checks cutout, restart, battery replacement and manual pumping under live script frames.

| Trigger suffix following `vehicle_fault_` | Accepted | Cleared |
| --- | ---: | ---: |
| `engine` | 282 | 282 |
| `transmission` | 282 | 282 |
| `electrical` | 282 | 282 |
| `door` | 55 | 55 |
| `lamp` | 184 | 184 |
| `battery` | 194 | 194 |

The first 14 output columns are the vehicle path, usable capacity, initial tank contents, tank decrement, cumulative use increment, final idle flow in litres per hour, net refilled amount, pump success bit, reset capability bit, off-site engine repair minutes, engine reset success bit, battery variable presence bit, unhandled VM callback count and the six incident results in table order. In the incident field `+` means both set and cleared, `-` means unavailable or blocked and `!` indicates an accepted test that failed to set or clear its reported state. The final three columns report wash success, presence of the `veh_wash` glass trigger and remaining glass coverage after 0.2 seconds. All 288 stationary profiles started with 0.10 body and 0.06 glass coverage. Each accepted the wash at a test depot, declared `veh_wash` and cleared both layers. The test writes no vehicle, map, sound or situation files.

For the separate sound controller census, see [traffic and pedestrian measurements](audio.md#traffic-and-pedestrian-measurements) and [scenery sound and clock events](audio.md#scenery-sound-and-clock-events).

### Console and printer probe

Use the installed-policy `fleet.tsv` from the drive check. [The console test](../tests/vehicle/terminals.cpp) selects `controlled` and `single-door` classifications and accepts only bus files directly inside vehicle folders. It uses each bus's local Grundorf HOF when available and the D92 depot otherwise. It matches the clock to line 76's first departure and supplies the Berlin 1 pack, installed fonts, a service-ready start and a flat surface. It does not instantiate a fare desk. A success requires the real controller to exchange an identifiable ticket through the script-visible handover slot.

```sh
cmake --build build/native --target vehicle-terminals
build/native/native/vehicle/vehicle-terminals "$GAME" < build/native/fleet.tsv > build/native/terminals.tsv
cut -f2- build/native/terminals.tsv | sort | uniq -c
```

The tab-separated columns are vehicle path, detected printer group, successful fares, printer result, IBIS result and unresolved callback count. A nonzero process exit indicates empty input or an execution error. Inspect the status columns independently for unsupported controls and declines. The following results describe this installation only.

| Printer interface | Profiles | Passed all five fare cycles |
| --- | ---: | ---: |
| Button printer, including ALMEX, VIX, Wayfarer and SP variants | 147 | 147 |
| Ticketer, including the two YCV controllers | 58 | 58 |
| London Wayfarer with `wf150_processticketinput` | 6 | 6 |
| Hamburg ATRON | 3 | 3 |
| Hamburg EFAD | 3 | 3 |
| AFR4 | 3 | 3 |
| No recognized printer interface | 68 | Outside the printer test |

The test submits fares 0 through 4 in order. For each fare it presses the corresponding logical button, waits 40 ms and verifies the selected index. It presses Print, verifies the busy state after 40 ms, allows 100 additional ticks for completion, checks the exact `giventicket`, then presses Take and verifies an empty slot after 40 ms. Across the 220 detected printers this produced **1,100 complete cycles**. A failure label identifies the first missing button, wrong selection, rejected submission, idle printer, deadline, wrong ticket or incomplete collection. A vehicle without a recognized interface can still carry passengers using the [desk's direct handover](ticketing.md#issuing-the-ticket).

| IBIS observation | Profiles | Interpretation |
| --- | ---: | --- |
| `ok` | 197 | Full line/course `07600` and route `02` selected line 76 and signed Bauernhof while the assigned trip still targeted Krankenhaus |
| `route-only` | 6 | The London Gen 3 iBus rejects the five-digit line input. After restoring the scheduled line, selecting route `02` alone succeeded |
| `unlisted` | 4 | Three C400 variants and the NRM use depot files lacking code 7602. The probe kept the local depot |
| `rejected` | 3 | The Dennis 70XX uses the route and sign keys for stop movement. Its route entry branch requires another profile |
| `none` | 78 | No conventional IBIS line-and-confirm pair. This includes other working service panels |

The two classifications overlap. A bus can have both, one or neither interface. All 288 completed without an unresolved callback. A successful sequence establishes a particular input and output path. It cannot establish complete model-specific device functionality, button art, operator authentication behavior or support for every depot and fare pack.

### Passenger and announcement probe

Build the desktop audio library and use the installed-policy TSV from the driving check as input. The second probe selects the `controlled` and `single-door` rows. It can also consume a filtered file. The output records the relative path, request accepted, stop lamp state, distinct forward stops, accepted interior PA events, HOF replacements and whether the cumulative count stayed aligned after every stand. The last field is false for a silent vehicle. Each row is tab-separated.

```sh
cmake -S . -B build/native-audio -DOPENBUS_BUILD_DESKTOP=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/native-audio --target audio-drive audio-test
ctest --test-dir build/native-audio -R '^audio$' --output-on-failure
build/native-audio/native/audio/audio-drive "$GAME" --fleet < build/native/fleet.tsv > build/native/pa.tsv
```

The [probe](../tests/audio/drive.cpp) loads each bus with its own Grundorf HOF when available and otherwise the D92 Grundorf depot. It selects the first trip on line 76, matches the service clock to the initial departure and supplies the Berlin 1 fare pack. After warm start it presses the passenger button and allows 200 ms for the script. It then advances each stand, testing the mixer before the next vehicle frame and after each of five 20 ms ticks. The request path uses the first installed passenger button and reads the resulting script latch. A successful request can have a visual indication alone. The PA step counts accepted bindings and verifies finite bounded offline audio. This rapid sequence tests dispatch and timing only. It does not play each entire phrase to completion.

| Observed result on the supplied installation | Definitions |
| --- | ---: |
| Passenger button accepted and stop request state active | 288 of 288 |
| Six distinct forward stops using direct script files only | 90 |
| Six distinct forward stops using four direct files and two exact HOF replacements | 3 |
| Six distinct forward stops using six exact HOF replacements | 145 |
| No accepted stop recording | 50 |
| Partial or duplicated stop sequence | 0 |
| Failed to load or run the audio scenario | 0 |

The last five rows partition the same 288 definitions. Combined, 238 vehicles accepted one interior announcement per distinct forward stop. The 50 silent results include early SD models, older Van Hool panels and variants without a usable dynamic PA script or matching graph. The [announcement rules](audio.md#stop-announcements) preserve that distinction. Installed files, graph bindings and map-specific HOF IDs determine actual coverage. The remaining 88 definitions from the first table were outside this player-service scenario.

[The policy fixture](../tests/vehicle/compatibility.cpp) creates original scripts and an isolated temporary installation inside the build directory. It checks alias suffixes, alternative selection, repaired and rejected closures, finite limits, curve shadowing, operator boundaries, directory and symlink escapes, and the alias count limit. [The VM suite](../tests/script.cpp) separately checks expression semantics and rejection of invalid strict inputs.
