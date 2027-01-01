# Find a bus and take over a service

Use this guide to follow a nearby bus, start a service in motion or arrange a change of driver at a later stop. The search uses the native [timetable traffic](scheduled-traffic.md) and runs in the desktop and CPU-only hosts. The default map and bus in the examples are Grundorf and the D92. Run the commands from the source directory after [building](build.md).

## Start with a nearby vehicle

```sh
./omsi-linux --time 04:08:10 --schedule none --sheet duties
```

On the reference installation the bus to Krankenhaus is approaching Nordspitze. The parked player vehicle has no assigned timetable. This leaves line 76 available for the local scheduler. If your usual spawn, traffic settings or content differ, use **Tab** to open the timetable tab.

- **V** follows the selected live bus in an exterior view. Your vehicle stays under your own controls. Park first or use the automatic driver. The camera can orbit and zoom. **F3** returns to the exterior of your own bus. Other ordinary view keys also end tracking.
- **Shift + F5** opens or closes the search. The simulation pauses while you decide. Use **Up**, **Down**, the pointer or the mouse wheel to select a row. **Page Up** and **Page Down** move six rows at a time.
- **Right** selects the next passenger call. Press again to move farther into the remaining trip. **Left** reverses that choice. **Home** or clicking the displayed stop resets the selection to the current position. **End** selects the last passenger call. A pass-through timing point cannot be used for a driver change.
- **B** toggles between your configured vehicle and the visible model of a nearby bus. The button shows the selected number and filename. The visible model can itself be a fallback. Its number, registration and available repaint follow the selection. A scheduled model may lack playable controls or supporting files. Press **B** again to keep your own bus if loading fails.
- **O** switches between manual control and the automatic test driver for the new service. A rolling change requires an automatic transmission. Manual control of an automatic transmission is possible.
- **L** chooses an empty cabin or a [passenger estimate](#estimate-an-initial-passenger-load). The default is empty.
- **Enter** asks for confirmation. Press **Enter** a second time to start. **Escape** cancels a pending confirmation or leaves the search. A new service starts in the cab with fresh controls and an independent journey report. Use **F7** or the [save browser](saves.md) before switching if you want to resume your current service later.

The controller direction pad selects buses and calls. The west button switches tabs, north follows a nearby bus, south accepts and east cancels. The left shoulder switches automatic driving. The right shoulder searches for the next departure. The controller Back button changes the initial load policy.

### Search by timetable

The **Nearby buses** tab uses the actual vehicles in the loaded traffic area. Its speed, delays, position and boarding state belong to the paused simulation. If there are no eligible nearby buses the browser starts on **Timetable**. The timetable view predicts public road services on the selected map for a chosen civil time. A timetable result has no guaranteed live actor, even if it describes the same trip as a nearby bus. **V** and the visible model choice only apply to nearby buses.

Use **Tab** to switch tabs and **[** or **]** to search five minutes earlier or later. **F5** returns the search to the player's current clock. **T** finds the next eligible departure on the same civil date, wrapping to the first if needed. An edited search time changes the new duty only. Cancelling leaves the old clock, position, passengers and already recorded actions untouched.

The first time is the civil clock. **Service day** is the date on which the timetable operates. A service scheduled at `24:01:00` on Sunday 31 May 1992 runs at `00:01:00` on Monday 1 June 1992. Both labels are intentional. The row beneath the driver-change selection shows the scheduled arrival and departure in service-day time. When you join now, the **Next** label names the next timetable entry. Choosing a future stop requests an estimated relief time there, allowing for a current delay.

## Use the command line

```sh
./omsi-linux --time 04:08:10 --list-duties
./omsi-linux --time 04:08:10 --duty-stops 1
./omsi-linux --time 04:08:10 --take-duty 1 --camera cab
./omsi-linux --time 04:08:10 --take-duty 1 --relief-stop 3 --camera exterior
```

The first two commands produce tab-separated output. Use the ID reported by your installation with the same map, date, time, Chrono mode and project arguments. The value is a departure lookup key. It may skip numbers and differs from the internal ID of an actor on the nearby tab. New timetable data can change the lookup key. A saved journey uses a resolved service and location instead.

| Search field | Meaning |
| --- | --- |
| `id` | Positive lookup key for `--duty-stops` or `--take-duty` |
| `file`, `tour`, `trip` | Timetable line file and zero-based positions in that line |
| `line`, `destination` | Display line and direction from the timetable |
| `service_day` | Operating date used to evaluate the tour's day mask |
| `stop`, `next_stop` | Zero-based current or next timetable entry and its name |
| `kmh`, `boarding` | Estimated road speed in km/h and boarding flag at this civil clock |
| `group` | The tour's AI roster group |

| Remaining-stop field | Meaning |
| --- | --- |
| `index` | Absolute zero-based index in this trip, even after the bus has left several stops |
| `object` | Station object ID used to resolve the authored stop |
| `arrival`, `departure` | Service-clock labels, potentially greater than 24 hours |
| `relief` | 1 for a passenger call, 0 for a passing point |
| `stop` | Human-readable station name |

The panel shows call numbers starting at 1 for reading. Use the command's `index` value for `--relief-stop`. At 04:08:10, Nordspitze is call 3 in the panel and index 2 in the listing. Elsterplatz is index 3. Selecting an earlier index, a passing point, a nonexistent row or an inactive duty fails before a service starts.

The selection sets the timetable, tour, trip, profile, departure, starting position, destination and warm start. Omit `--schedule`, `--spawn`, `--place`, `--match-trip`, `--trip`, `--profile`, `--tour`, `--cold`, `--departure` and sign overrides. You can choose the playable vehicle with `--bus` and optionally request consecutive runs with `--trip-count`. The desktop browser starts one trip at a time. See [route selection](navigation.md) for through-service and terminal constraints. A relief selection at a later passenger call starts at rest. This also lets you choose a manual gearbox on a compatible vehicle.

### Check the remaining service

```sh
./omsi-linux --time 04:08:10 --take-duty 1 --verify-trip --stop-report --collisions
./omsi-linux --time 04:08:10 --take-duty 1 --relief-stop 3 --verify-trip --stop-report
./omsi-linux --time 04:08:10 --take-duty 1 --trip-count 2 --verify-trip --stop-report
./omsi-linux --map Berlin-Spandau --date 1992-06-01 --time 00:01 --list-duties
```

The Grundorf test completes six, five and twelve calls respectively. The two-trip service has one shared terminal. The native driver receives credit only for calls made after taking over. Earlier passengers, fares and incidents are unknown. A fresh timetable after a teleport is assessed from its first call. The [normal verification criteria](validation.md) for parking, closed doors, surface, contacts, passengers and script dispatch still apply.

The host prints `duty_service_day`, `duty_stop`, `duty_object`, `duty_station_m`, `duty_speed_mps` and `duty_clock`. They describe the **starting** transfer. Final speed, distance and service statistics appear separately. The sample rolling start enters at about 3.256 m/s or 11.72 km/h, 220.88 m along the directed guide. At Elsterplatz the corresponding start is stationary at 04:10:11. A traffic bus on the same reserved tour must not reappear on top of the player.

### Estimate an initial passenger load

Road traffic has no individual passenger manifest. **L** or `--estimate-load` explicitly requests an estimate from the completed passenger calls in this trip. The routine uses the same station boarding range, alighting demand, seed, capacity, passenger factor and density curve as normal service. It samples the earlier scheduled arrival times. It omits pass-through points and the call currently being approached. It cannot reconstruct the history of a person who never existed in the traffic simulation.

```sh
./omsi-linux --time 12:08:10 --list-duties
./omsi-linux --time 12:08:10 --take-duty 33 --estimate-load --camera passenger
./omsi-linux --time 12:08:10 --take-duty 33 --estimate-load \
  --collisions --verify-trip --stop-report --logbook build/relief.logbook
./omsi-linux --inspect-driver --logbook build/relief.logbook
```

In the tested timetable, duty 33 at noon had three inferred passengers at the start. Six subsequent calls added 14 boardings, 17 alightings and six sales. The driver record credited 14 boardings and six sales. At dawn duty 1 had zero inferred passengers with map demand and four when explicitly using `--no-map-demand`. A zero estimate still differs from leaving the option off. The host reports `estimated_load=1` and `initial_load=0` in that case.

The passenger layout assigns occupied seats in a deterministic sequence and updates script state and carried mass. Without an available cabin the vehicle receives the count only. No historical fares, tickets, stop credits, incidents or passenger movements are issued to the incoming driver. A normal completed run satisfies `initial_load + boarded = alighted` with zero aboard. A teleport resets the route and cabin. The [demand and occupancy reference](passengers.md#estimate-the-starting-load-on-a-duty) describes the selection rules.

## What the transfer reconstructs

A scheduled traffic bus is a road agent with a timetable and a visual model. It has no complete vehicle script machine, engine internals, recorded human inventory, historical ticket desk, individual maintenance record or control-device state. A takeover creates a separate playable vehicle at the resolved lane position, facing its path tangent with the correct service and stop. The clock and active map determine the environment. A warm start prepares the vehicle. A positive speed is passed to the gearbox and wheel initialization routine before ordinary controls or audio events start. A stationary change starts parked. The boarding indicator describes the source service. It does not restore a physical door actuator at an intermediate angle.

The generated ride retains the native driver's selected identity, subject to a previously staged next driver. It clears the previous drive script, checkpoint, capture, trace and final save destinations. A new duty uses a new book entry. The current desktop ride stays alive while the candidate loads its content and builds a first scene. If construction fails, the browser reports the error and leaves the previous journey available. On success the old record is committed, the new history summary refreshes, graphics caches reset and the audio graph starts for the new vehicle.

### Motive power and unsupported starts

Look for `engine_on` and `traction_ready` in the console. The first describes the engine script. The second also recognizes a script-armed electric drive on supported hybrids. A zero diesel speed can coexist with a drivable vehicle. The cab shows **Electric ready** in that case. The mechanical gear number is not a universal test of available torque.

The saved initial speed must be between 0 and 13.4 m/s inclusive. A moving change also needs a working automatic drive and a compatible script start. When the host declines a rolling start, read the reported reason and choose a later passenger call or a different vehicle. A stationary change avoids inventing a launch speed. For an articulated bus the validator samples the actual approach behind the head. All linked sections need enough continuous lane history. The solver checks the reconstructed axle, hitch and road contacts. A short or interrupted guide can make a moving transfer unavailable even with a compatible bus. See [the articulated handoff](articulation.md#rolling-handoff).

### Camera tracking

The camera remembers the local scheduled vehicle ID and looks it up each frame. The exterior orbit follows the bus's horizontal forward vector and aims near the centre of the body. The terrain sample keeps the camera above ground. If the target is no longer published by the scheduler, framing returns to the player. A camera change does not move the streaming centre, alter a route or issue vehicle commands. The ordinary positional audio mixer continues to receive listener coordinates from the camera. Following another bus does not transfer control or move your player vehicle's gauges.

### Checkpoint extension

[Version 8 journals](architecture.md#native-journey-format) may contain a single `@duty` line after `@lesson` and before `@timetable`. Its payload is a quoted string using the classic locale. The example below shows the field order.

```text
@duty "D1 YYYY-MM-DD stop_object reference_tile station_m speed_mps identity"
```

The date is the operating date. The reference tile is a zero-based index used when reconstructing the coordinate system. Station is a nonnegative distance under 200,000 m along the ordered guide. Station and speed use enough digits to recover their exact float values. Identity is a decimal 64-bit consistency check over the map, timetable, trip, ordered stops, civil and service dates, clock, pose and transfer state. The decoder enforces canonical spelling and a 128-byte payload limit. The pose, next index, tour, trip and selection profile remain in their standard records. The scheduler's transient ID is absent. When load estimation is enabled, `@load N` follows `@duty`. The saved integer is compared with the recomputed starting count before replay. A missing transfer, excessive value or differing estimate is rejected. The host reconstructs the road trajectory on load and rechecks the selected service, day mask, object, expected position and heading. A changed timetable, unavailable lane or mismatched project can invalidate the journal.

```sh
./omsi-linux --time 04:08:10 --take-duty 1 --headless --autodrive \
  --frames 325 --save build/part.omsi
./omsi-linux --headless --resume build/part.omsi --frames 275 --save build/resumed.omsi
./omsi-linux --time 04:08:10 --take-duty 1 --headless --autodrive \
  --frames 600 --save build/direct.omsi
cmp build/resumed.omsi build/direct.omsi
```

The final comparison should produce no output. Use fresh filenames in a writable directory. Avoid a separate logbook when comparing independently started runs because recording deliberately allocates a different journey identifier.

## Implementation and original evidence

| Area | Source and responsibility |
| --- | --- |
| Search and projection | [Scheduled traffic](../native/app/scheduled_traffic.cpp) produces live snapshots and map-wide candidates, resolves future stops, validates transfers and reserves the selected departure |
| Application | [Command-line listing](../native/app/inspect.cpp), [selection and layout](../native/app/duty_panel.cpp) and [SDL bindings](../native/app/duty_input.cpp) keep the search independent of the graphics backend |
| Drive and replay | [Session](../native/app/session.cpp) validates the lane before initializing the bus. [Journey](../native/app/journey.cpp) serializes the resolved state. [Route](../native/app/route.cpp) applies the service-day override and seeks to the responsibility boundary |
| Presentation | [Fleet](../native/app/fleet.cpp) supplies the visible number and model. [Camera](../native/app/camera.cpp) handles tracking. [Desktop](../native/app/desktop.cpp) owns the transaction between rides |
| Verification | [Installed host tests](../tests/app/duties.py) cover moving, delayed, stationary, onward and overnight selection plus corrupt transfers. [Input tests](../tests/app/controls.cpp) cover the browser and camera |

The private [form explorer](../recovered/forms.html#Tform_searchBus) shows the original search window. In the analyzed executable `00658ffc` clears the list and enumerates road vehicles twice through a callback. `00659054` checks the selected row, resolves its vehicle ID, changes a global view selection, refreshes AI sound packs and updates the helper position. `006590f0` closes the dialog. These are evidence for finding and observing vehicles. The Linux duty change, future-stop projection and replay extension are independent designs. This browser currently covers scheduled road services. It does not assume that private ambient cars, rail vehicles or every parked decorative body support a playable driver change.
