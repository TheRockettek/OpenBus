# Player and operator manual

[Overview](../README.md) · [Build](build.md) · [Coverage](coverage.md) · [Service and route details](navigation.md) · [Test procedures](validation.md)

This chapter covers the desktop and terminal forms of `omsi-native`. Run `./omsi-linux --help` for a compact option list. See [native saves](#native-saves-and-deterministic-replay), [importing a situation](#import-a-situation), [changing a sign](#timetable-and-destination-panels), [manual transmission](#drive-a-manual-gearbox) and [linked trips](#drive-consecutive-trips) for specific workflows.

## Your first drive

Start in the project directory after building. Use a terminal for the first run so missing content, device or script diagnostics remain visible.

```sh
./omsi-linux --menu
```

Running `./omsi-linux` without arguments also opens this start screen. Resume is enabled only for a matching `laststn.osn` with a usable player bus. Saved situations appear only on maps that have them. Scroll over a long startup error to read the remaining lines. Dates use day, abbreviated month and year. Select a map, then choose the last state, a saved situation or **Choose bus and service**. The latter opens the Linux service chooser. Start a drive there with **Start service**. The host needs a drivable bus even for a fresh map. Use `./omsi-linux --menu-page service` to go directly to the chooser. Use `./omsi-linux --camera cab` to drive the default service immediately. The driving overlay starts enabled. Press **F8** on the native keyboard to toggle it or [edit the overlay](preferences.md#driving-overlay) in Settings.

The default vehicle is the MAN SD202 D92 with fleet number 3899. It starts with the engine running, neutral selected and the parking brake applied. The starting time is noon on 1 June 1992. The initial service is line 76 toward Krankenhaus.

1. Hold **S** for the service brake. Press **1** to select drive. The left panel changes to **D**.
2. Press **Space** once to release the parking brake. Check that the amber **PARK** indication clears and both doors are closed.
3. Release **S**, then hold **W** to accelerate. Steering builds gradually while **A** or **D** is held and recentres on release. The arrow keys provide an alternative.
4. Follow the blue line on the minimap. The first marked platform is a short distance from the Grundorf starting point. Reduce speed before reaching the blue marker. Stop close to it, facing in the direction of the route.
5. Keep the vehicle stationary. Open the front door with **F**. Use **G** for the rear door where the vehicle permits it. Some vehicles require a stop request or the appropriate door interlock. The boarding panel reports people still waiting to board or leave.
6. Wait for the exchange, then close the doors and watch the next stop change. At the end of the line select **2** for neutral and apply the parking brake.

The installed vehicle scripts mediate many actions. Opening a door at speed, selecting reverse while moving or trying to drive with a door interlock active can be refused. The **I** key toggles engine state. With `--cold`, start in neutral, apply the parking brake and allow the engine and pneumatic systems time to settle. Exact prerequisites vary by vehicle. **Home** returns to the current entry point, reapplies the parking brake, selects neutral and restarts the route and passenger accounting. It does not reconstruct a fresh engine or reset the clock. **F10** starts a new journey instead.

For a guided demonstration press **O** or start with `--autodrive`. The driver operates the regular controls, responds to the streamed route, traffic and signals, and attempts to serve each stop. It needs a usable guide and matching entry point. It may wait on an incomplete route or an unsupported vehicle. Press **O** again to take over. **P** freezes driving while you inspect the scene. Use **Esc** and select **Quit** for a normal exit.

## Find content and select a service

To change the route itself, use the [native timetable workbench](timetable.md). Open a saved line with `./omsi-linux --timetable-project "$HOME/omsi-plans/training.omt" --match-trip`. The manifest supplies the map and the default line. Use `--tour`, `--trip` and `--trip-count` to select part of that service. Keep the project and its `.omt.data` directory together for future runs, including resume.

Paths containing spaces or shell metacharacters need quoting. `OPENBUS_DIR` points at the directory containing both `maps` and `Vehicles`. It may be a standalone data tree. The native launcher does not start the Steam client. `--game-dir` has priority over the environment. [Content discovery](build.md#pointing-the-program-at-the-content) explains the default library search.

```sh
./omsi-linux --list-maps
./omsi-linux --list-buses
./omsi-linux --list
./omsi-linux --list-lines
./omsi-linux --list-lines --schedule 76.ttl
./omsi-linux --map Berlin-Spandau --list
./omsi-linux --map Berlin-Spandau --list-lines --schedule '5 & 5N.ttl'
```

Listings are read-only and exit before creating a window. Map inventory requires `global.cfg`. Vehicle inventory scans the immediate directories under `Vehicles` and includes AI variants and trailers. Listing a file establishes its presence. It says nothing about the required meshes, script compatibility, complete steering or plugin support. The service menu requires a driver camera and filters common trailer filenames. It hides vehicles marked AI or KI in the folder, filename, make or model. It can still encounter incomplete add-ons. A failed replacement stays in the chooser with a diagnostic and the previous journey remains available.

All tour, trip, profile and spawn numbers are **zero based** and belong to the selected file or map. A tour groups several consecutive runs. The trip is the position within that tour. The tour's printed name can be a number distinct from its ordinal. The line listing gives the count of available trips and how many have a plausible point to start from. The detailed form adds entry index, offset in metres, stop count and departure/arrival descriptions. A check-start warning warrants reviewing the spawn. See [navigation](navigation.md) for the matching criteria.

### Service chooser

Press **F10** while driving. The alternative path is **Esc → New game → Choose bus and service**. **Up / Down** or **W / S** move between rows. **Left / Right** or **A / D** cycle the current value. **Tab** moves forward. Click a Service row or press **Enter** to open its dropdown. Browse with the wheel, arrow keys or **Page Up / Page Down**. Click an option or press **Enter** to apply it. **Esc**, **F10** or a click outside the list cancels the choice. With the dropdown closed, click **Start service** to load or press **Esc** or **F10** to return to the current ride. The pad D-pad, south and east buttons provide the equivalent navigation.

A gold star beside a vehicle means its folder has a local HOF file that OpenBus can select for this map. Matching families appear first. All vehicles within a family share the same folder and star. Changing maps refreshes the stars and keeps your vehicle and paint selection. A star indicates a filename match, without checking individual route codes.

| Selection | Effect |
|---|---|
| Map | Rebuilds the map, timetable and entry lists. A missing terrain grid or unavailable entry can prevent startup. |
| Vehicle family and vehicle | Chooses a directory and a `.bus` definition. The paint list is rebuilt for the vehicle. Use a front vehicle for an articulated bus. |
| Paint scheme | Uses installed `.cti` names. Standard leaves the base materials unchanged. |
| Line | Lists timetables marked `[userallowed]` that have tours. A previously selected AI-only line opens in free drive. |
| Tour and First trip | Resets dependent values, suggests an entry and sets the simulation clock to the selected departure. |
| Trip count | Includes consecutive entries of the selected tour. The default is one. The host validates each connection on load. |
| Entry point | Allows a custom start. A custom choice can place the driver beyond the available guide. |
| Simulation time | Adjusts the clock by 15 minutes per step, wrapping at midnight. |
| Route driver | Selects manual or automatic operation. Automatic operation requires a timetable. |
| Start service | Constructs and checks a fresh simulation and scene before replacing the old one. |

A map project follows the chosen service only when the map directory still matches the project. Starting a course or service on another map drops that overlay for the new journey. A new chooser journey clears the old replay, trace, save target, custom depot, ticket override and parent bus path. It resolves map defaults again. Save a journey you want to return to before replacing it.

### Conditions and situations in setup

**Page Up** and **Page Down**, the controller shoulders or the four clickable tabs select **Service**, **Conditions**, **Situations** and **Tutorials**. For a direct launch use `--menu-page service`, `--menu-page conditions`, `--menu-page situations` or `--menu-page tutorials`. Each opens the chooser. Changing a setting here leaves the active drive untouched until a new service loads.

The **Conditions** page contains the year, month, day, historical changes, weather preset, temperature, engine state, solid objects, ticket sales, moving traffic and transmission. Changing a year or month clamps an invalid day to the last day of the new month. Changing the day can cross a month boundary. **Apply to service** returns to the service list. The dated timetable is refreshed if its effective date changed. An earlier line may no longer exist on the chosen date. Check the tour and departure before applying.

| Traffic selection | Cars | Scheduled buses | Trains | Walkers |
|---|---:|---:|---:|---:|
| Off | 0 | 0 | 0 | 0 |
| Light | 8 | 4 | 2 | 12 |
| Normal | 16 | 8 | 4 | 24 |
| Busy | 40 | 14 | 8 | 60 |

The **Tutorials** page opens the [native lesson reader](tutorials.md). Choose a course with Up and Down. Left and Right select the lesson language. Enter loads the course at its saved bus. Space closes the reader for practice. Shift + F1 reopens it. F7 stores the current lesson in the journey. The original instructions can refer to Windows controls. Check the Linux hints shown with each picture.

The **Situations** page shows eight entries at once and displays the selected map, date, time, vehicle, weather and service where recoverable. Use Up and Down for one entry or Left and Right to skip eight. The mouse wheel scrolls and clicking a row selects it. Use the square brackets or click the left or right side of the **Vehicle** row to select an individual saved vehicle. The entry labelled **Saved default** uses the player marker in the original file when one exists. If several saved vehicles carry a player marker, F10 preselects the first and offers explicit indices. Changing vehicle refreshes the service, vehicle name and warning underneath the list. **Enter** or **Load situation** imports the selection as a fresh native session. The saved date, clock, bus, weather and timetable take priority over the service preview. The transmission resets to the vehicle default. Review warnings about missing dependencies before continuing.

### Clock, departure and start position

`--time` sets the simulated wall clock. `--departure` changes the scheduled start used to calculate timetable times. Changing one can change the calculated delay without changing the other. `--match-trip` uses an available timetable entry's nearest suitable spawn and scheduled time. Explicit `--spawn` and `--time` win over the corresponding suggestions. The default Berlin-Spandau selection skips the initial depot transfer for tour zero and selects trip 1 in `5 & 5N.ttl`. An explicit schedule selection uses your own zero-based indices.

```sh
# Scheduled start in each direction
./omsi-linux --match-trip --autodrive --camera cab
./omsi-linux --trip 1 --match-trip --autodrive --camera exterior

# Return service at noon with an explicit starting point
./omsi-linux --trip 1 --spawn 3 --time 12:00 --camera cab

# Berlin passenger service at the scheduled departure
./omsi-linux --map Berlin-Spandau --match-trip --autodrive

# Inspect traffic near Rathaus Spandau without a player timetable
./omsi-linux --map Berlin-Spandau --spawn 36 --schedule none --time 12:10 --camera map
```

Some services have a suitable lane but no close authored map entry. `--match-trip` can use a generated pose at the first platform when its lane is unambiguous. The chooser identifies this as **At first stop**. Selecting a numbered entry overrides it. A single selected trip ends at the terminus. Choose another trip through **F10** or plan several in advance. The route driver is intended for repeatable simulation checks. It does not guarantee punctuality, resolve every traffic queue or cover every add-on route. Passengers are generated from local stop conditions and the simulation seed.

### Choose an exact starting point

Use `--list-tiles` for the tile indices, coordinates, widths in metres, presence of terrain data and installed filenames. The two integer inputs for `--place` are the **tile coordinates** printed in the second and third columns. The next two inputs are metres along the local X and Z axes, measured from that tile's southwest corner. Enter values from zero up to but excluding the tile width. Tile widths can change across latitude in a map using real-world coordinates. The last number is the heading in degrees, between −360 and 360. Zero points along +Z and 90 along +X.

```sh
./omsi-linux --list-tiles
./omsi-linux --place 1 2 153.103 158.739 0 --time 08:00 --camera exterior
./omsi-linux --place 1 2 153.103 158.739 0 --time 23:58 --camera exterior
./omsi-linux --map Berlin-Spandau --list-tiles
```

The example selects a position near a forest sound source in Grundorf. The native host samples the terrain to choose a starting elevation, including changes from `--project`. A new start does not test clearance, snap to a traffic lane or select an upper bridge deck. Check the surroundings in the exterior or map view. A custom start selects free drive unless `--schedule` is explicit. The coordinates, elevation and rotation are written to a save. Choose one placement method. For a petrol station or garage, see [service locations](workshop.md#find-a-different-site).

### Take over a scheduled bus

Press **Shift + F5** to see nearby buses. **V** follows a running vehicle. **Tab** opens timetable search, **T** finds the next departure and **Left** or **Right** changes the selected relief stop. **O** toggles automatic driving for the new service. Press **Enter** twice to confirm the switch. A new duty starts with an empty cabin unless you choose **L** or `--estimate-load` to infer occupancy from earlier stops. Save the previous drive first if you want to return later. See [the driver-change guide](duties.md) for the handoff, unsupported starts and the service-day clock.

```sh
./omsi-linux --schedule none --time 04:08:10 --sheet duties
./omsi-linux --time 04:08:10 --list-duties
./omsi-linux --time 04:08:10 --take-duty 1 --relief-stop 3 --verify-trip
```

### Hold early departures

Use `--match-trip --hold-for-time` to give the test driver the correct start clock and make it wait at early passenger stops. A waiting message includes the time to departure. Use **/** to see the [service report](drivers.md), or add `--stop-report` for a tab-separated stop list in the console. Open **Shift + F4** for [native driver cards](drivers.md#native-driver-cards), optional portraits, duty history and the read-only installed driver list. The command line also accepts a separate named driver or an existing original profile for reference.

```sh
./omsi-linux --list-drivers
./omsi-linux --driver 'Sample driver' --logbook build/shift.logbook \
  --match-trip --hold-for-time --verify-trip --stop-report --save build/shift.omsi
./omsi-linux --inspect-driver --logbook build/shift.logbook
./omsi-linux --resume build/shift.omsi --sheet report
```

A logbook stores statistics, while a journey file stores sufficient inputs to reproduce the drive. Select the matching driver card or specify the external logbook again when continuing a duty. No update to an original driver file is made. Read [the field reference and timing rules](drivers.md#clocks-and-punctuality) before interpreting a late or early count.

### Drive consecutive trips

Use `--trip-count N` with a `.ttl` line to continue into the next entries of the same tour. `--trip` specifies the first zero-based entry. The count is inclusive of that entry, starts at one and cannot exceed 256. The required stops, IDs, connecting geometry and times must be compatible. The program diagnoses missing entries, overlapping times or disconnected terminals at startup.

```sh
./omsi-linux --schedule 76.ttl --tour 0 --trip 0 --trip-count 3 --match-trip --camera cab
./omsi-linux --trip-count 2 --match-trip --verify-trip --collisions
```

The bus stays at the terminal for the handover. Consecutive runs share one stop where their terminal IDs agree. Its arrival belongs to the preceding service and its departure belongs to the next. The vehicle, scripts, interior, fare accounting and traffic continue. The HUD shows the current leg, file trip index and planned terminal time. The timetable sheet labels a layover, and the sign can change when the doors open at a shared stand. During an early arrival the automatic driver waits until the scheduled departure. A late arrival still needs the normal passenger exchange. `--departure` shifts the selected timetable as a group.

The default Grundorf outbound and return trips contain eight and seven calls. Joining them counts the shared terminal once for a total of fourteen. Adding the next outbound trip gives twenty-one. The trip survey and service-day behavior are covered in [navigation](navigation.md). Automatic verification requires that the last leg be completed and the bus parked.

### Import a situation

```sh
./omsi-linux --list-situations
./omsi-linux --situation Tutorials/STRG.osn --list-situation-vehicles
./omsi-linux --situation Tutorials/STRG.osn --situation-vehicle 0 --camera cab
./omsi-linux --situation 'Linie 5.osn' --camera cab
./omsi-linux --situation 'Nur für Fortgeschrittene.osn' --sheet timetable
./omsi-linux --situation 'Linie 5.osn' --spawn 36 --time 12:00 --weather Bodennebel.owt
```

`--situation` reads an original `.osn` and any available companion data. It selects the map, so combining it with `--map` is an error. It can restore the player vehicle selection and pose, service, next stop, calendar, weather, number, registration and destination text. A native vehicle starts stationary with newly initialized mechanical and script state. Previously moving AI, individual passengers, damage, arbitrary variables, plugins and in-progress controls are outside the import. For an exact native continuation of a recorded drive use `--resume`.

With the supplied files, `Linie 5.osn` starts on 29 September 1986 at 15:10:39 in a MAN SD84 with a saved line 5 sign to Nervenklinik. That display can exist in free drive without a timetable. `Nur für Fortgeschrittene.osn` chooses the 7 July 1994 service on line 137 from the active historical timetable. Its MAN GN92 may use substitute visual geometry. Different installations can have different saved files. Look at the terminal and [situation import details](situation.md) if the bus, weather or service differs.

- An explicit `--spawn` or `--match-trip` replaces the saved pose. A manual tour or trip selection can remap the schedule and stop position. A missing saved schedule can fall back to free driving.
- If an original bus file is missing, the host reports the fallback to the default D92. Use `--bus` for a different local file. With `--no-standins` a missing referenced bus requires an explicit choice.
- `--situation` normally activates historical map and timetable changes. `--base-timetable` selects the base data instead. On a normal start, use `--chrono --date YYYY-MM-DD` to request these layers. `--date` alone still affects calendar variables, traffic days and texture seasons. Choosing both historical switches is an error.
- Use `./omsi-linux --map Berlin-Spandau --chrono --date 1994-07-07 --list-lines` to see the effective timetable. A later date can change a stop name, roadwork, available line, depot reference, ticket pack or currency. The overlay set remains fixed for a journey. See [Chrono](chrono.md).

### Vehicle, repaint and operating data

```sh
./omsi-linux --bus MAN_SD202/MAN_D91.bus --list-liveries
./omsi-linux --bus MAN_SD202/MAN_D91.bus --livery Lada --number 3820
./omsi-linux --bus VanHool_A120_AG280/VHAG280-1979_Main.bus --camera exterior
./omsi-linux --bus VanHool_A3xx/VHA32598_Main.bus --camera exterior
./omsi-linux --bus MAN_SD202/MAN_D92.bus --cold --camera cab
```

The repaint and articulated examples need the corresponding files in your installation. The AG280 main file links its rear section. Both sections use the driver's shared script state. The joint has separate motion limits, wheel sampling and passenger placement. A bare `--parent` is a path to a front file used to resolve a script-sharing definition. It does not turn an arbitrary trailer into a complete vehicle.

A bus path can be relative to the content root or `Vehicles`. A depot can be relative to the bus folder or the root. A schedule can be relative to the map's `TTData` directory or the root. For a standalone `.ttp` trip file, `--profile N` selects its zero-based timing profile. The default profile is zero. Use a `.ttl` tour for linked services. `--tickets` and `--parent` take content-root-relative paths. The special value `none` disables a depot, schedule or ticket override where indicated by `--help`. Selecting an unrecognized livery is an error. Do not treat a custom fleet number as a guarantee that an add-on has a matching registration texture.

The VHA325 example has two trailing sections. The host resolves the chain in order. Every rendered section uses its own physical transform and local model. An unavailable player body can be replaced with a generated exterior, seat layout, cab, doors and lights. The HUD identifies a **Substitute vehicle body** and the terminal reports `vehicle_substitute=1`. Script compatibility and mesh availability are separate. `--strict-scripts` disables installed-content repairs for diagnosing script errors. See the [fleet comparison](compatibility.md) for the locally tested definitions.

## Controls reference

The desktop uses SDL physical scancodes. On a non-US keyboard, punctuation and letter positions can differ from their printed legends. Press **F1** for the compact on-screen controls. Opening controls or the setup dialog pauses the simulation. Losing window focus releases held horn and switch actions and pauses manual driving. Automatic services continue when the window loses focus or is minimized. Minimized windows suspend scene presentation and audio while simulation ticks continue. Press **P** to resume after refocusing.

| Keyboard | Action |
|---|---|
| W / S or Up / Down | Throttle and service brake |
| A / D or Left / Right | Steer left and right |
| Left Ctrl | Depress clutch input for a script that uses it |
| 1 / 2 / 3, including number pad | Drive, neutral, reverse on an automatic |
| 1 through 6, including number pad | Select a forward ratio on a manual. Hold Left Ctrl first |
| 0, including number pad | Manual gearbox neutral. On a supported automatic, cycle the highest ratio limit then restore full drive |
| Semicolon / apostrophe | Request kneeling or return to normal ride height |
| Minus / equals or keypad minus / plus | Reduce or increase retarder selection |
| Backslash | Toggle the retarder |
| Shift + 1 through Shift + 5 | Operate an individual fitted door from front to back |
| N / R | Neutral or reverse |
| Space | Toggle parking brake |
| I | Start or stop engine |
| F / G / B | Front door, rear door, stop request |
| H | Horn while held |
| Q / E / X / Z | Left indicator, right indicator, cancel, hazard lights |
| L / K | Headlights and high beam |
| J / U / V | Driver light, interior lights, next wiper state |
| Page Up / Page Down | Previous or next stop. Manual changes can skip unserved stops. |
| 7 / 8 / 9 | Driver greeting, thanks or request to repeat where a local voice is available. 4 / 5 / 6 are aliases on automatics |
| T or Insert | Open the ticket terminal. Use Insert while flying the free camera. |
| Comma / period | Select the previous or next fare or coin during a sale |
| Enter or number pad Enter | Print the selected fare or return the selected coin |
| End | Assist with the current sale, including remaining change |
| Home | Return to the selected entry point |
| O | Toggle automatic driving. Scripted drives keep their own control source. |
| P or Pause | Pause or resume |
| Esc | Close help, return from setup or open the pause menu |
| Left Alt, tapped alone | Open the [command grid](actions.md). Type or press Tab for the searchable list |
| Shift + O | [Mouse driving](actions.md#mouse-driving). Left click to engage and right click to release |

| View and interface | Action |
|---|---|
| Tab | Switch between the cab and exterior |
| Backspace / Delete | Pause at the timetable or destination panel |
| Shift + F4 | Pause at the driver browser. Use N to create a card, E to edit and A to archive or restore. |
| Slash | Pause at the driver report |
| Y or keypad decimal | Live climate, wipers and stop brake. Y descends in free view |
| Shift + F1 | Return to a [tutorial](tutorials.md) during practice |
| Shift + F2 | [Preferences](preferences.md). Preview installed profiles and edit the current display, sound or next service |
| Shift + F6 | Preview the calendar and local weather. Enter applies the changes, Esc cancels |
| Shift + I | [Inspect fuel, refuel, wash, test faults and review repair times](workshop.md) |
| Shift + G | Live door, body height, retarder and range controls |
| F1 | Controls and help. Tab selects the paused equipment readings |
| Ctrl F1 or keypad multiply | Configure steering, pedals, shifter, switches and keyboard overrides |
| Grave accent or keypad divide | Open or close the live route computer and printer |
| F2 / F3 / F4 | Driver, exterior, passenger |
| F5 or M | Toggle overhead and exterior |
| Shift + F5 | Find, follow or take over a scheduled bus |
| F6 | Toggle free flight behind the vehicle and return to the previous view. Imported profiles may use F11. See **Camera → Free camera** for the active shortcut. |
| Left / right bracket | Cycle cab or passenger viewpoints, or rotate an exterior camera |
| C | Recentre the current camera |
| F7 | Save a native journey |
| Shift + F7 | Open [named saves](saves.md) and preview the current journey |
| F8 | Show or hide driving information |
| F9 | Performance counters and available mirror previews |
| Ctrl + F9 | Pause at the [scene inspector](inspector.md). Toggle layers, view script values and examine loaded resources |
| Shift + F3 | [Cycle articulated joint gauges](articulation.md). Select the first at startup with `--coupling 1` |
| Shift + F9 | [Frame intervals, paired host and GPU timing, engine state and air pressure](profiling.md) |
| F10 | Choose a new service |
| F11 | Toggle fullscreen |
| F12 | Restore a native journey |
| Shift + F12 | Browse the quick slot and named journeys before loading |
| Right drag | Rotate a camera that supports rotation |
| Left drag outside the cab | Rotate an exterior or free camera. In the map view, drag to pan the ground. C centres the map on the bus |
| Mouse wheel | Change orbit distance or field of view |
| Left click inside | Operate the closest interactive mesh under the pointer |
| Free camera WASD, T / Y, Shift | Fly along the sight line, strafe, rise / descend and boost. Drag to look and use the wheel to zoom. Flight works while paused. Arrow keys still control the bus when running. |

In the cab the pointer uses the rendered camera's ray and animated control meshes. Hover labels reflect authored event names. A press invokes the control event. Release requests its `_off` companion. An authored clickable surface needs a trigger and a readable mesh. The substitute cab supplies its own limited set of native controls. The ray tests nearby interactive triangles only, so a decorative panel can hide a valid target. Reposition the camera if an expected switch is hard to reach.

### Camera mode

Press **Esc** and choose **Camera mode**. Start with a frozen scene and a free camera behind the bus. If you are already flying, keep your current pose. Press **Esc** to return to the pause menu with the previous driving view restored.

| Control | Action |
|---|---|
| WASD, T / Y, Shift | Fly, rise / descend and boost. Adjust travel speed under Body. |
| Right drag, wheel over scene | Aim and change the focal length. |
| Wheel over a setting | Scroll up to increase or down to decrease. The pointer selects the row. |
| Left drag on a label or value | Move right to increase or left to decrease. The original row stays selected until release. Hold Ctrl for fine adjustments or Shift for larger steps with either mouse gesture. |
| F | Set physical focus to the current depth of your bus. Repeat after moving. |
| Tab / Shift + Tab, Up / Down | Change page and select a row. The panel also accepts clicks. |
| Left / Right or minus / plus buttons | Adjust the value. Hold Ctrl for fine keyboard steps or Shift for larger steps. |
| Number keys, minus, period, Enter | Set an exact value. Backspace edits the number and Esc cancels entry. Enter the clock as four digits, for example 1930. |
| Grid, H | Toggle thirds guides or hide the entire panel and guides. Press H to bring them back. |
| F12 or Save PNG | Save the current frame without controls, guides or driving overlays. F12 resumes its quick-load function outside camera mode. |

Choose **Body > PNG size** before using **Save PNG** or **F12**. **Window** keeps the current drawable resolution. **1080p** (1920 by 1080), **1440p** (2560 by 1440) and **4K UHD** (3840 by 2160) render at full resolution independently of the window and display scale. Black preview bars mark the 16:9 frame in other window shapes. The exported image excludes the bars. A 4K shot may briefly pause the preview while the renderer reads back and saves the image.

Use **World > Player driver** to include or hide your driver just for this camera session. The initial choice comes from **Settings > Interface > Show player driver**. Your driver uses the highest available model detail outside the cab. Passenger and AI driver visibility stays independent.

The first capture creates the photos folder. Photos go to `omsi-native/photos` under the OpenBus state directory. The Windows default is `%LOCALAPPDATA%/OpenBus/state/omsi-native/photos`. Linux defaults to `~/.local/state/omsi-native/photos`. An absolute `XDG_STATE_HOME` replaces the state directory on either platform. The log records the full filename.

**Body and lens.** Choose a film gate from 8 mm to 70 mm or enter a custom width and height. The 65 mm ALEXA preset starts at 54.12 by 25.58 mm with a 35 mm lens. Vertical and Horizontal preserve the corresponding sensor dimension. Fill crops and Overscan shows the entire gate. Shift is a percentage of the sensor dimension. Large shifts can move the bus out of frame. The vertical field of view stays below 179 degrees. Collision checks loaded terrain, building bounds and available scenery and parking volumes. Some add-ons have incomplete bounds.

**Exposure and blur.** ISO 800, 0.02 seconds and f/4 give neutral exposure. Doubling ISO or shutter duration adds one stop. Shutter duration controls brightness. Motion uses screen velocities between rendered frames with a depth tolerance. For a portrait, zoom in, press F, lower the f-number and reduce ISO or post EV to compensate. Iris adjusts the shape of out-of-focus highlights. Ranges gives independent near and far ramps in metres. Blur limits use world render pixels.

**Finishing.** Use Bloom, Vignette, Grain, Panini and Color to finish the image. Uncropped Panini can expose black edges. The built-in Vulkan renderer uses floating-point screen effects and suspends temporal reconstruction, frame generation and automatic exposure during camera mode. Camera settings last until you exit.

**World and weather.** Fields marked with an asterisk affect the journey immediately. Time and weather changes persist after exiting. Cloud opacity, size, scattering and height fog are local to the shot. Simulation speed defaults to zero and runs up to twice normal speed using the usual fixed ticks. Manual driving inputs stay released. Apply the parking brake before advancing a stationary bus. Automatic driving can continue. Losing focus freezes the scene. Leaving returns to the pause menu and keeps elapsed journey time.

### Wheel, shifter and keyboard profiles

Run `./omsi-linux --list-inputs` to inspect connected controllers. Open the [calibration panel](controls.md) with **Ctrl F1** or `--input-setup`. Start with the steering wheel centered and pedals released. Use Enter to measure the endpoints. Tab switches to buttons and keyboard assignments. **A** applies changes to the current drive and **S** writes a profile. A new wheel supplies steering only by default. See [wheel calibration, inverted and combined pedals, H-pattern shifting, profile syntax and diagnostics](controls.md) for the full procedure.

### Gamepad

The first available SDL gamepad is opened, with hot-plug handling. Xbox-style positions are used below to describe the physical face buttons. Right trigger supplies throttle and left trigger supplies brake. Left-stick horizontal controls steering. Right stick moves the view. A small dead zone is applied. Keyboard steering and pad steering are combined by taking the larger absolute input.

| Button | While driving | In menus |
|---|---|---|
| South | Parking brake | Apply |
| East | Hold horn | Return |
| West / North | Front / rear door | No selection change |
| Left / right shoulder | Left / right indicator | Change page in setup |
| Left stick press | Hold clutch | No selection change |
| D-pad up / left / down / right | Automatic drive / neutral / reverse / cancel indicators. Manual upshift / neutral / downshift / reverse | Move or change setting |
| Back | Cab or exterior | No selection change |
| Start | Options | Close current menu |

Physical pad layouts and audio output depend on the Linux device configuration. The automated checks exercise SDL event handling with a hidden window. Physical controller feel, latency, steering wheel calibration and force feedback need hardware testing.

### Drive a manual gearbox

Some installed scripts offer a choice of gearbox. `--manual` requests the vehicle's manual mode explicitly. A bus with only an automatic transmission reports an error. A bus exposing only manual controls can select them by default. Availability depends on the vehicle controller. See [vehicle operation](vehicle.md).

```sh
./omsi-linux --bus CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus --manual --camera cab
./omsi-linux --bus CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus --manual   --drive examples/manual.drive --frames 800 --headless --trace build/manual.csv
```

1. Start in neutral and hold the service brake. Hold **Left Ctrl** or the left stick press until the vertical gauge next to the gear is mint. The simulated pedal takes time to travel. A non-neutral selection needs more than 80 percent travel.
2. Press **1**, release the parking brake, raise the engine speed modestly and let the clutch engage. The keyboard release is gradual. Letting the engine speed fall too far can stall a manual engine.
3. Reduce throttle and depress the clutch before the next ratio. Press **2** through **6** as appropriate for the vehicle, then engage under power. The lever and actual ratio can differ during a shift.
4. To stop, brake and disengage the clutch before stalling. Select **N** or **0** for neutral. Use **R** for reverse after coming to a stop with the clutch down. **Space** applies the parking brake.

The provided drive file performs a first-to-second upshift, brakes to a stop, selects reverse and parks. Inspect `manual_gear`, `transmission_gear`, `clutch` and signed `speed_kmh` in the trace. The same operator keys work in the cab and exterior. On a manual, use **7 / 8 / 9** for speech.

### Cab equipment

Open **Y** or **Shift + G** and use Page Up or Page Down to change pages. The two live panels show humidity, air temperature, wiper travel, switches, holding brake and each door's actual opening. Select with the arrows and apply with Enter or click a button. Close with Escape. Read [the cab guide](cab.md) for individual controls, interlocks, the weather calculations and reproducible examples. Use `--sheet equipment` for the paused equipment readout, `--sheet climate` or `--sheet doors` for the live controls.

### Timetable and destination panels

**Backspace** opens the current timetable. **Delete** opens depot signs. **/** opens the driver report. These three sheets freeze the drive. **Tab** cycles through them. Use **Up / Down**, **Page Up / Page Down**, **Home / End** or the wheel to browse. **Esc** cancels. Opening an information sheet at startup is also possible.

```sh
./omsi-linux --sheet timetable --trip-count 2 --match-trip
./omsi-linux --list-destinations
./omsi-linux --line 76 --destination 107 --camera exterior
./omsi-linux --sheet destination --camera cab
```

The timetable shows the active line and destination, selected profile, time to or since departure, and arrival and departure at each stop. A service crossing midnight can show `24:xx` or `25:xx` so the next day remains explicit. Highlighting a stop here is for inspection. Use the ordinary driving keys outside the sheet to change the active stop.

On the destination page, select the desired terminus. Start typing to replace the current line with up to four digits, or use **Left / Right** to adjust it numerically. **Backspace** deletes a digit. **Enter** applies the sign and closes the sheet. The command line also accepts nonnumeric line labels such as `13N`. A depot code is an identifier from `--list-destinations`, distinct from the row number. The destination override changes the display and corresponding vehicle inputs while retaining the timetable and vehicle assignment. Individual scripts can update signs again later. A menu with no codes needs a usable `--hof` file.

### Operate the on-board console and printer

Run `./omsi-linux --terminal --camera cab` or press **keypad divide** or the grave accent key. The live console sends keys to the vehicle script. Its two display areas show the installed on-board computer and ticket device. Press **L**, type **07600**, press **Enter**, then **R**, **02**, **Enter** on the reference D92. The signed destination changes to Bauernhof while the assigned service retains its own target. Use `--list-routes` to check HOF codes. For the reference trip's outbound sign use route 01.

Tab switches between the computer and printer. Press **Escape** to close. The clock, vehicle, automatic driver and traffic continue to run. Read the [console and printer guide](terminal.md) for button positions, keyboard shortcuts, ticket handoff, change, controller access and a sample drive recording.

## Read the dashboard and serve passengers

The [sky and lighting guide](sky.md) describes local time, map coordinates, the light curves and how to check a date with `--inspect-sky`. The same sun altitude reaches the vehicle's `SunAlt` variable and the graphics frame.

The standard overlay shows the line, destination, next platform and approximate distance. With an active timetable the route panel shows how early or late you are relative to the next scheduled arrival. The clock panel includes temperature, map, passenger count and automatic driver status. With mirror avoidance enabled, both panels move inward to keep cab mirrors visible where space permits. They return to the corners when you look away. The speed panel reports absolute speed in km/h, gear or parking state, engine speed and door or camera status.

Use **Aids** in the Left Alt command grid or `--no-route-markers` to hide the map's authored directional route arrows and their labels within the scenery range. This can be enabled independently of the F8 display.

The minimap follows your heading and places your bus below centre to show more road ahead. Warmer, wider roads indicate higher speed tiers. The blue line and stop markers follow the current trip. If you schedule multiple trips, the selection map previews the first one. Both driving views switch to the next trip when it starts.

Under **Settings → Interface**, enable **Perspective minimap** for a pulled-back view towards the horizon. Solid white arrows show which way buses face. Perspective route numbers stay upright. Online drivers appear in teal and turn amber when sounding the horn. Optional **Minimap buildings** adds simplified blocks beneath the highlighted route, including tall facades built into London junctions. In the top-down view, bus numbers rotate with the vehicles and a scale marks 100 m. Choose **Top-down roads → Baked** to cache roads while keeping the route, stops and vehicles live. The game draws roads directly when the cached tile cannot cover the view. **F5** opens a separate 3D view above the bus.

On the selection map and both driving maps, blue areas indicate exposed water and green areas estimate woodland or parks from dense groups of trees. Boundaries are approximate. Open lawns and water painted directly onto terrain textures can be missed.

When available, the speed limit appears at the top left of the minimap. If you hide the map, the instruments show the limit instead. The instruments also show the next matched signal and its distance. Amber speed text indicates a warning. When a kneeling request or retarder is active an additional strip reports the current selection. Compare the selection with measured braking and suspension on **F1**, **Tab**.

The boarding count advances once the platform, orientation, speed and door conditions are satisfied. Wait for both counters to reach zero before leaving. A stop request can operate the automatic rear doors on vehicles whose scripts support it. Use **B** to try that behaviour manually. The displayed passenger count and visible movement inside the cabin have different timing. Riders still have to walk the cabin paths after admission. The automatic driver holds the door open until accepted boarders have crossed the sill and alighting riders finish exiting.

The read-only ticket display shows the request, price, payment and change due. In **General > Ticket selling**, Off skips purchases. Easy requires issuing the ticket and returns change automatically. Advanced also requires returning exact change. AUTO completes both steps. See [ticket controls](ticketing.md).

Hold the left mouse button on a draggable cab control and move the pointer along its authored axis. For example, slide the driver window horizontally. Release to end the gesture. Disable mouse steering first.

## Weather, traffic and performance

Use **Shift + F2** to adjust graphics and audio settings. The **Traffic** tab stages traffic and demand choices for the next service. Read [Preferences and presets](preferences.md) for `--preset`, `--settings`, `--max-fps`, mirror resolution, particle count, traffic and scenery sound groups, ticket level and passenger factors.

In **General**, adjust [tyre grip, suspension and passenger balance](preferences.md#driving-realism) independently for the next journey. All three start at Vanilla. **Ctrl + F9 → Wheel contact** shows the loads at each axle. For a record over a full service, use a [route audit](inspector.md#audit-a-route). In **Interface**, press **E** to edit the overlay and **Space** to preview it at driving size.

For a full editor of the calendar, sky, air, wind and road surface, use **Shift + F6**. Open the panel at startup with `--sheet weather`. Read [Time and weather](conditions.md) for the field ranges, external presets, cloud sampling, command-line precedence and live replay.

Press **Esc** to pause. Choose **Advance one minute** repeatedly or **Next stop time** to move the clock to the displayed time. Both keep the game paused and leave the bus in place. The next time is the next future scheduled arrival, or departure when waiting at a stop. Pass-through waypoints are skipped. The clock and date roll over at midnight.

After the last selected trip, press **Esc** and choose **Continue to next trip**. The next entry on the same tour starts in your current bus at its current location and time. Drive to the starting stand if it differs. If no following trip is available, choose a different duty or press Esc to return. Trips already joined in setup still change automatically.

The pause menu also lets you resume, start a new journey, save, open Settings, enter [Camera mode](#camera-mode) or quit. Move with Up and Down and select with Enter. With a pointer press and release on the same row. Moving off the button before releasing cancels the action. **Shift + F2** opens [Options](preferences.md) directly. **Shift + F6** opens [date and weather](conditions.md). **Left Alt** and then typing `entry` opens the list of matching [entry point commands](actions.md).

```sh
./omsi-linux --list-weather
./omsi-linux --weather Bodennebel.owt --camera cab
./omsi-linux --date 1992-10-15 --time 16:40 --cloud .65
./omsi-linux --inspect-sky --map Grundorf --date 1992-06-01 --time 21:10
./omsi-linux --date 1992-01-10 --temperature -5 --rain .35
./omsi-linux --time 21:00 --rain .82 --camera cab --drive tests/app/lamps.drive
./omsi-linux --cars 10 --walkers 12 --buses 4 --parking .35 --range 350
./omsi-linux --no-traffic --parking 0 --no-shadows --no-mirrors --no-audio
```

| Option | Value, default and effect |
|---|---|
| `--time` | `HH:MM` or `HH:MM:SS`, default `12:00`. Calendar advances at midnight. |
| `--date` | Gregorian `YYYY-MM-DD`, default `1992-06-01`. Used for script variables, schedules and map seasons. |
| `--dewpoint C` | Outside dew point in Celsius, from −100 to +65, capped at the ambient temperature. Presets can supply it. See [humidity](cab.md#temperature-and-humidity). |
| `--season` | `auto` uses map season records or active snowfall. Overrides are `summer`, `spring`, `autumn`, `winter`, `snow`, `dry` and `snowfall`. Texture availability varies per material. |
| `--temperature` | −60 to 65 °C, default 18. Overrides the preset temperature and lets precipitation type follow the freezing point. |
| `--weather` | Installed `.owt` file. Includes visibility, lightness, wind, ground wetness, precipitation and existing snow. Explicit cloud, rain and temperature values take priority. |
| `--cloud`, `--rain` | Each in [0,1], defaults 0.39 and 0. Rain raises effective cloud cover and fog. |
| `--cars`, `--walkers` | Moving traffic targets from 0 to 500, defaults 100 and 24. Fulfilment depends on available paths. |
| `--trains` | Background scheduled rail cap, 0 to 16 formations, default 4. Independent of the bus limit. |
| `--traffic-interval` | Civilian road traffic update interval in 20 ms host ticks. Default 1 (50 Hz), optional 2 (25 Hz). |
| `--traffic-model` | Choose `vanilla` or `adaptive` (default) for civilian [car following](world.md). This is independent of the update interval. |
| `--buses` | Background scheduled bus cap, 0 to 100, default 20. It cannot create a service where no departure is active. |
| `--collisions` | Enable manual-driving contact sweeps against eligible scenery, parked bodies and traffic. Off by default. AUTO bypasses player-body contacts until manual takeover. See [collisions](collision.md). |
| `--parking` | Occupied parking marker fraction from 0 to 1, default 0.65. Independent of moving traffic. |
| `--no-traffic` | Sets the four moving traffic targets to zero. Passenger exchange and parked cars have their own settings. Later explicit traffic counts take precedence. |
| `--seed` | Unsigned 32-bit value, default 1. Used for script variation and local activity. |
| `--range` | Scenery radius, 80 to 1,200 m, default 1,000. Changes streaming, path availability and traffic. |
| `--mirror-range` | Cap reflected visibility at 50–1,500 m. Zero follows the main camera. This leaves map streaming unchanged. |
| `--static-occlusion` | Try skipping static objects behind opaque walls. Disabled by default. |
| `--driving-aids`, `--baked-minimap` | Show the F8 driving display and select the optional cached top-down road map. |
| `--size` | `WIDTHxHEIGHT`, minimum 480×270, maximum 7680×4320, default 1366×768. The drawable can have more pixels on a high-DPI display. |
| `--volume` | Master volume from 0 to 1, default 0.7. Use `--no-audio` to skip the device. |
| `--no-ui`, `--diagnostics`, `--frame-chart` | Hide normal information, show mirror previews or record a live interval history. |
| `--benchmark N`, `--warmup N`, `--benchmark-step N` | Measure N full draws after the warmup. Set steps to zero for a fixed tick. [Measurement procedure](profiling.md) |
| `--benchmark-hz N` | Set a virtual presentation rate of 1–1,000 Hz for a sampled benchmark. Exclusive with `--benchmark-step`. |
| `--benchmark-csv F.csv`, `--benchmark-report F.svg` | Export per-draw times and counts or a standalone chart. Use `--compare-frames A.csv B.csv` alone to check paired runs. |
| `--no-shadows`, `--no-mirrors` | Omit the shadow pass or the additional mirror views. |
| `--no-standins` | Disable generated replacements and optional fallback visuals. Protected or missing models can disappear. Lane-based junction reconstruction is separate. |
| `--fullscreen`, `--vsync`, `--no-vsync` | Desktop window and swap settings. VSync can also be changed live in Graphics preferences. A bounded run uses an uncapped swap interval. |

A scheduled bus displayed at a distance may use a substitute model if its assigned roster is unavailable or articulated. The counters `service_models` and `service_substitutes` describe render submissions. The counter `scheduled_buses` tracks active simulation entries. Parked cars do not drive and cannot receive passengers.

## Native saves and deterministic replay

Use **Shift + F7** then **N** to name a journey. Use **Shift + F12** to inspect and load it. From a terminal, `--save-slot NAME`, `--load-slot NAME` and `--list-saves` use the same files. See the [save browser](saves.md) for exact paths, overwrite confirmation and interrupted replay.

**F7** saves the current journey to the explicitly chosen `--save` file or the dedicated quick slot. On Linux the default slot is `$XDG_STATE_HOME/omsi-native/quick.omsi` or `$HOME/.local/state/omsi-native/quick.omsi`. The directory is created on an explicit quick save. **F12** loads the explicit save target first, otherwise the current resume source, otherwise the quick slot. Loading reconstructs a candidate journey and checks the expected state before replacing the active one. A failed load leaves the previous ride available.

```sh
mkdir -p build/validation
./omsi-linux --autodrive --save build/validation/morning.omsi
./omsi-linux --resume build/validation/morning.omsi --camera passenger
./omsi-linux --headless --resume build/validation/morning.omsi
./omsi-linux --headless --resume build/validation/morning.omsi \
  --frames 500 --save build/validation/continued.omsi
```

The native format is a text record of initial settings, planned commands, manual actions, control changes and an expected result. It contains content-relative references. Restoring simulates the recorded ticks again. Allow extra time for a long service. Keep the same runtime, data and content names. A change in vehicle scripts, map geometry, timetable, floating-point behaviour or driver logic can cause a mismatch. The loader reports divergence instead of silently continuing with a different journey. A successful comparison covers selected observable state and counters. It does not compare every byte of the simulation.

A bounded `--frames` after `--resume` runs that many **additional** ticks. With `--headless --resume` alone the state is checked and reported immediately. In the desktop build leave the frame count out to continue interactively. An explicit `--save` writes again at normal exit. Use another name to keep a checkpoint. The trace contains new ticks only. Output files must be outside the selected game root and have existing parent directories, except for the dedicated quick slot. Do not reuse a replay input as a trace or capture.

Native saves do not include asset bytes, queued speech samples, all camera adjustments or GPU data. The format is specific to this Linux host. See [save format and integrity checks](architecture.md#native-journey-format) for file limits and replay ordering.

### Write a small input program

`--drive FILE` accepts one command per line. Each line starts with a non-negative simulation tick. Use ascending order. Equal ticks preserve file order. Blank lines and text after `#` are ignored. There are 50 ticks per simulated second. A command at tick 100 is executed immediately before the 101st simulation step. Axes persist until changed. A nonempty drive file supplies all four axes, including zero values for unspecified inputs.

```text
# Select drive, release the parking brake and hold the foot brake.
0 drive
0 parking
0 brake 0.70
35 brake 0
48 throttle 0.75
58 left
138 off
205 horn
217 horn-off
285 throttle 0
290 brake 0.87
440 parking
445 neutral
452 front
570 front
590 brake 0
```

This is the sequence built into `--demo`. Run `./omsi-linux --headless --demo --frames 700` for a compact mechanical check. The [lamps fixture](../tests/app/lamps.drive) exercises night lighting and wipers.

| Command family | Accepted names and arguments |
|---|---|
| Gear and engine | `drive`, `neutral`, `reverse`, `parking`, `start`, `stop` |
| Manual gear | `shift N` where −1 is reverse, 0 neutral and 1–6 a forward position. The script tests the clutch travel reached before the current tick. |
| Continuous controls | `throttle N`, `brake N`, `clutch N` in [0,1] and `steer N` in [−1,1] |
| Door and request | `front`, `rear`, `request` |
| Signals | `left`, `right`, `off`, `hazards`, `horn`, `horn-off` |
| Lighting and wipers | `headlights`, `high`, `cab-light`, `lights`, `wiper` |
| Route | `next`, `previous` |
| Direct script event | `trigger NAME` with a single trigger identifier. Supply a separate release if the script expects it. |

`--drive`, `--demo` and `--autodrive` are mutually exclusive. A drive program is an input schedule. The vehicle still decides whether each gear change, door event and trigger is available. Use `--verbose` to inspect refused commands.

## Command-line operation

```sh
mkdir -p build/validation
./omsi-linux --inspect-frame --camera cab --size 800x480
./omsi-linux --headless --frames 600 --trace build/validation/idle.csv
./omsi-linux --verify-trip --trace build/validation/line76.csv
./omsi-linux --map Berlin-Spandau --match-trip --verify-trip
./omsi-linux --hidden --camera cab --frames 150 --capture build/validation/cab.png
```

`--headless` runs without a window or audio. Its normal default is 600 ticks. With automatic driving and no explicit frame count, it runs until the vehicle is parked at the end, the route is unavailable, the driver makes less than a metre of progress in 180 simulated seconds, or the tick budget expires. The movement guard excludes scheduled layovers. The budget is 360,000 ticks per requested trip up to a total of 20,000,000 ticks. `--verify-trip` adds strict completion checks and implies headless automatic driving. A return code of **2** reports a failed trip check. A return code of **1** reports an invalid command, failed load or runtime exception. An ordinary headless run can return **0** for a partial service. Check the counters when the end state matters.

`--inspect-frame` works with the CPU-only build. It checks the final scene, including projection math, visibility, texture declarations and mirror draw lists, and reports resource and pass counts. An ordinary fresh inspection advances one tick. A resumed inspection advances no ticks by default. Adding `--frames` gives an explicit duration. A paused menu or sheet prevents advancement. See [rendering](rendering.md) for the counter definitions.

`--hidden` creates a hidden graphics window. It normally draws the final scene after the requested simulation ticks. Add [`--render-every-frame`](profiling.md#check-the-effect-of-a-turn-on-texture-loading) to draw the intervening frames too. Without an explicit count it normally renders after one tick. `--capture` writes the last rendered frame and likewise makes an otherwise unbounded run short. A hidden menu freezes simulation, so its screenshot can report zero simulated ticks. A visible bounded run renders each iteration. These modes test different parts of the application. See [validation](validation.md) for offscreen software rendering, trace columns and the exact acceptance criteria.

Use `./omsi-linux --help` to check the flags supported by your build. The [build guide](build.md) covers missing libraries, font selection, audio and display diagnostics. For content problems start with `--verbose` and the D92 reference case, then change one of the bus, map, route, time or repaint at a time.
