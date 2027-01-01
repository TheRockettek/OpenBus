# Refuelling, washing and repairs

[Driving guide](native.md) · [Service geometry](assets.md#garage-and-petrol-station-service-areas) · [Vehicle controller](vehicle.md#fuel-maintenance-and-repair) · [Replay format](architecture.md#native-journey-format)

Use **Shift + I** while driving, choose **Maintenance** from the Esc menu, or launch directly with `--sheet maintenance`. The service panel pauses the simulation. You can open it anywhere to check fuel and inspect a repair quote. Stop before requesting work. Switch to neutral, set the parking brake and leave enough room for the whole bus.

## A first visit to the pump

With the reference Grundorf files, this starts a D92 on the petrol station forecourt with a quarter tank.

```sh
./omsi-linux --workshop 3193 --fuel .25 --sheet maintenance
```

1. Check the upper left corner of the service panel for **On site**. The tank should show 62.5 of 250 litres. If the bus has already started and the clock has advanced, a little fuel may have been used.
2. Choose **Refuel** with the arrow keys and Enter, or click the row. The panel closes and the simulation resumes. A message near the bottom shows pump progress. Keep the bus stationary.
3. Open **Shift + I** again after a few seconds. Choose **Stop refuelling** to disconnect early or close the panel to let the pump carry on. A full tank ends the operation automatically. The D92's pump supplies roughly three litres per second. Filling the remaining 187.5 litres takes around 63 seconds at normal speed. Engine consumption and the vehicle's own scripts affect the result.
4. Once refuelling has finished, open **Shift + I** and select **Wash bus**. The percentage on that row is the current body dirt. A clean vehicle can decline the wash. The wash resumes the drive and can be interrupted from the same row.
5. Select a gear and release the parking brake to leave. Moving or losing contact with the site stops the operation. Refuelling and washing are mutually exclusive.

The two types of site share one eligibility check. A petrol station can give the depot repair time and can wash the bus. The location state reflects the leading vehicle body. A long trailer still inside the site does not make the head eligible once it has left. The exact box test, fallback bounds and substitute forecourt geometry are described in [Garage and petrol station service areas](assets.md#garage-and-petrol-station-service-areas).

### Find a different site

```sh
./omsi-linux --list-workshops
./omsi-linux --map Berlin-Spandau --list-workshops
./omsi-linux --map Berlin-Spandau --workshop 656570 --camera exterior
./omsi-linux --map Berlin-Spandau --workshop 656570 --headless --frames 1
```

The scan follows the selected map, date layers and any [editor sidecar](editor.md). It does not load a player vehicle. Pass `--verbose` for individual tile failures. A missing tile or an unreadable object can make the list incomplete. Work with the IDs printed by the installation being used.

| Column | Meaning |
|---|---|
| `id` | Unsigned map object identifier. Supply this as `--workshop ID`. The host rejects an absent or ambiguous ID |
| `kind` | `fuel` for a petrol station, otherwise `depot` |
| `tile_x`, `tile_z` | Integer tile coordinates in the selected map |
| `x_m`, `z_m` | Service volume centre in metres relative to the tile origin |
| `heading_deg` | Orientation used when placing a bus at that centre. Zero faces +Z. Positive values turn towards +X. A petrol station whose larger dimension lies along local X uses that axis |
| `approximate` | 1 when the bounding volume was estimated. The host also prints a warning when opening that site |
| `spawn` | Index of the nearest authored entry on this tile whose small test box overlaps the volume. A dash indicates no such entry |
| `file` | Path to the scenery definition, relative to the content root |

The host prefers an authored start inside the depot. A garage centre can fall inside a building or on top of another vehicle. The Spandau garage above selected entry 20 in the reference installation. Its actual parking position and heading come from the entry. The coordinates printed by the list describe the **volume**, so they may differ. Grundorf station 3193 had no authored entry. Its centre on tile (1, 1) was approximately (117.009, 247.527) m and the fallback heading was 130.94°. The bounds here are estimated.

Starting at a workshop selects free drive unless you explicitly choose a schedule. Use one start selector per drive. `--spawn` uses the numbered entries from `--list`. `--place` uses tile coordinates. `--match-trip` can place the bus near the first stop of a timetable. See [starting at an arbitrary position](native.md#choose-an-exact-starting-point).

## Service panel

| Input | Result |
|---|---|
| Up / Down or mouse wheel | Select an action. Moving to a different row clears any pending confirmation |
| Left / Right, Page Up / Page Down or Tab | Alternate between Service and Fault tests |
| Enter or keypad Enter | Perform the selected action or advance through the confirmation |
| Left click | Select a tab, choose an action or press the bottom buttons |
| Esc | Cancel a pending confirmation. Press again to close the panel |
| Gamepad D-pad, South and East | Navigate, select and go back |

The left column shows the tank in litres, the capacity and the level as a percentage. The bar turns amber below ten percent. The next line shows the current rate in litres per hour and cumulative consumption reported by the bus. Refuelling can increase the remaining litres without resetting the cumulative figure. The engine state and battery charge follow the installed controls. A vehicle without the required variables shows unavailable fields.

The displayed repair time includes **Callout**. Do not add this line a second time. On the reference map, parking away from a service area adds ten minutes to a nonzero quote. A map may set a different value with `[repair_time_min]`. A zero quote has no callout. Actual repair work is calculated from the installed malfunction program. Different vehicle families can quote different times for the same fault.

### Introduce a controlled fault

Use a separate practice drive or save with **F7** before experimenting. A fault changes the running vehicle. An engine test, for instance, can stop the engine. Cancelling the panel after confirming a test leaves its effect in place.

1. Stop and wait for pumping or washing to finish. Switch off the engine and let it spin down if testing a flat battery.
2. Press **Shift + I**, then Tab. Select a component. Press Enter once to arm that action and again to apply it. Esc cancels an armed action. A supported failure appears as **Active**.
3. Press Tab to return to Service. Check the fault list, battery, callout and total repair time. The panel uses a separate script evaluation to estimate the time. Opening the panel repeatedly leaves the simulation clock unchanged.
4. Select **Repair vehicle**. Press Enter once, check the time again, then confirm with Enter. The panel remains open with the updated clock. Check the engine and brake state before returning to the road.

The quote belongs to the whole request. Repair invokes the vehicle's reset program once. It can clear several conditions or change the battery, engine and lamp state in one action. These are the observed single-fault estimates for the reference D92 on site.

| Test | Input file event name | On-site estimate |
|---|---|---:|
| Engine | `vehicle_fault_engine` | 75 min |
| Transmission | `vehicle_fault_transmission` | 75 min |
| Electrical system | `vehicle_fault_electrical` | 20 min |
| Door | `vehicle_fault_door` | 5 min |
| Lamp | `vehicle_fault_lamp` | 5 min |
| Battery | `vehicle_fault_battery` | 40 min |

The tests are native scenario controls. Availability depends on the installed script variables and reset logic. Some vehicles expose a subset. The same controller also receives scripted wear and [collision](collision.md) effects. See [fault indications and parked tests](vehicle.md#fault-indications-and-parked-tests) for the exact latches and battery conditions.

### Initial state

`--fuel FRACTION` accepts any finite fraction from 0 to 1, including an empty tank. Leaving it out keeps the bus's own starting value. Selecting a fraction on a bus without an initialized tank produces an error. On electric, CNG and hybrid definitions the variable may stand for an equivalent quantity. A value in this field alone cannot establish the real-world battery range or gas pressure.

`--wear N` sets the installed script lifetime index. Index 3 keeps the normal multiplier. Index 1 shortens the lifetime to one hundredth, 2 to one tenth and 4 extends it tenfold. Index 0 supplies a very large multiplier. Some scripts, including the D92, suppress their regular wear calculation in that mode. Explicit tests and collisions can still cause faults. See [Wear setting](vehicle.md#wear-setting) for the numeric table.

Body dirt accumulates with distance in both directions. The recovered coefficients per kilometre are 0.1 under ground snow cover, 0.02 in rain and 0.005 otherwise. Glass dirt can be modified by the vehicle's own wiper and wash controller. The service wash removes one unit of body dirt per second while eligible. Visible effects depend on how the vehicle material reads the dirt variables. **Y** operates the cab washer and wipers separately.

## Reproducible maintenance run

The [example input file](../examples/maintenance.drive) uses a pump request at tick 0, a stop at 350, an engine test at 360 and a repair at 400. The first command below saves while the engine fault is active. The second continues through the repair. The third repeats the whole run without an interruption.

```sh
mkdir -p build
./omsi-linux --headless --workshop 3193 --fuel .25 --wear 2 --time 23:00 \
  --drive examples/maintenance.drive --frames 375 --save build/fault.omsi
./omsi-linux --headless --resume build/fault.omsi --frames 125 \
  --save build/after.omsi
./omsi-linux --headless --workshop 3193 --fuel .25 --wear 2 --time 23:00 \
  --drive examples/maintenance.drive --frames 500 --save build/direct.omsi
cmp build/after.omsi build/direct.omsi
```

On the reference D92 the checkpoint at tick 375 reported roughly 83.49 litres, `engine_fault=1`, `repair_minutes=75` and `callout_minutes=0`. At tick 500 it reported `engine_fault=0` and `repair_minutes=0`. Starting at 23:00 on 1 June 1992 gave **00:15:10 on 2 June**. Ten seconds came from the 500 physics ticks. The remaining 75 minutes came from the repair. The two final saves compared byte for byte.

To test a wash with a drive file, use `N trigger vehicle_wash` after driving far enough to dirty the body and stopping at a service area. Use `N trigger vehicle_wash_stop` to interrupt a wash. Substitute a nonnegative simulation tick for `N`. The pump requests are `vehicle_refuel` and `vehicle_refuel_stop`. The repair request is `vehicle_repair`.

### Diagnostic fields

| Field group | Unit and interpretation |
|---|---|
| `wear_lifespan`, `fuel_available` | Selected wear index and presence of a usable capacity and tank |
| `tank_l`, `fuel_l`, `fuel_fraction` | Capacity in litres, remaining litres and fraction from 0 to 1 |
| `fuel_used_l`, `flow_lph` | Accumulated consumption in litres and instantaneous rate in litres per hour |
| `on_depot`, `refuelling`, `washing` | Service volume overlap, active pump and active exterior wash. Each is 0 or 1 |
| `dirt`, `dirt_wiped`, `dirt_rate` | Body and glass fractions, and body increase per second |
| `repair_minutes`, `callout_minutes` | Current total quote and the part of it due to travel |
| `engine_fault`, `transmission_fault`, `electrical_fault`, `door_fault` | Individual script latches |
| `failed_lamps`, `flat_battery` | Number of failed supported bulbs and flat battery indication |

## Implementation and regression checks

- [Start selection](../native/app/inspect.cpp) resolves the selected service site into an ordinary spawn or a saved pose. The [landscape](../native/app/landscape.cpp) uses the streamed geometry for subsequent service checks. After loading a checkpoint, the same starting pose can be labelled “Saved vehicle position”.
- [The panel](../native/app/maintenance_panel.cpp) owns confirmation and display state. [Input handling](../native/app/input.cpp) dispatches keys, mouse and controller actions. Successful operations use `Session::trigger` so that interactive actions enter the command journal.
- [The host](../native/app/session.cpp) reads the quote before dispatching a repair. It computes a Gregorian target date and a wall clock from the existing time, checks the calendar range and applies the clock change only after a successful reset. It does not run the missed minutes as extra physics ticks. The current service may be late after the clock jump. Reopening a dated map is necessary to pick up a new Chrono layer.
- [The journey reader and writer](../native/app/journey.cpp) preserve starting fuel, wear and the final service state. The repair is a single journal action. Adding a second calendar action would double-count the time. See [observation fields](architecture.md#observation-record-and-divergence).
- [Host unit tests](../tests/app/core.cpp) check argument ranges and mutually exclusive starts. [SDL controls tests](../tests/app/controls.cpp) drive the pump, cancel an armed test, apply the fault, repair overnight and replay. [Installation tests](../tests/app/installed.py) cover depot and forecourt selection, zero fuel, an unknown site, a checkpoint during a fault and offscreen panel rendering. See [validation](validation.md) for build commands.
