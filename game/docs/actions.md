# Action menu, map text and mouse driving

Tap **Left Alt** for the 5 × 3 command grid at the lower right. Use the arrows and Enter, or press and release on the same icon. The small arrow collapses the grid. To search, begin typing or press **Tab**. Right click or either controller shoulder also switches from the grid to the list. Simulation time stops while you choose. Activating a live panel such as the heater resumes the driving clock.

The [grid](../native/app/quick_commands.cpp) follows the recovered `Tform_menu3` control order. **Remove bus** ends the current journey and returns to the main menu. **Clear accident** is unavailable. Repair and refuelling use the workshop. **Time** opens the compact date and clock dialog. **Weather** opens the full conditions panel. **Aids** toggles the map's directional route markers. **F8** independently toggles the driving information display.

On first opening the grid, the [icon reader](../native/app/menu_icons.cpp) can read bitmap data from the installation's `Omsi.exe` as a regular file. It does not load or run Windows code. If the image list is missing or invalid, text labels remain available. No extracted icon file is required in the source package.

## Open the menu

| Starting point | Procedure |
|---|---|
| Driving with a keyboard | Press and release **Left Alt** on its own. Release it before typing. Right Alt stays available for international text entry. |
| Driving with a pointer | After collapsing the grid, click its lower-right arrow to reopen it. Use Left Alt for the initial opening. |
| Pause menu | Tap Left Alt. Dismissing the action menu takes you back to the pause menu. |
| Standard gamepad | Press **Start** to open the pause menu, then the **north face button** for actions. Use the directional pad and the south face button to select. |
| Startup | Use `./omsi-linux --sheet actions`. Use `--sheet labels` to begin in the text list. |

The native menu accepts input while the current drive is paused with **P**. A live interaction may be unavailable until you resume. If you press a shortcut while typing, the menu consumes it. This keeps a search from moving the vehicle or writing a quick save. Close an open climate, terminal, setup, lesson or report panel first. If you bound Left Alt explicitly in an [input profile](controls.md), the custom action has priority while driving.

Try finding your timetable. Open the menu, type `time` and use **Up / Down** to choose **Timetable**. Press **Enter** to see the ordered stops. Press **Esc** to return. For a controller-only path, open the pause menu with Start, press the north face button, choose **Timetable** at the start of the second row.

### Searchable list navigation and filter rules

| Operation | Keyboard | Pointer | Controller |
|---|---|---|---|
| Select category | Left / Right or Shift + Tab / Tab | Click category name | D-pad left / right |
| Select row | Up / Down | Hover or scroll | D-pad up / down |
| Page through a long list | Page Up / Page Down | Prev / Next | Left / right shoulder |
| Jump to an end | Home / End | Scroll or page | Up from first, down from last |
| Run the selection | Enter or keypad Enter | Left click | South face button |
| Remove the last character | Backspace | Clear erases the whole filter | East clears the whole filter |
| Clear the filter | Ctrl + Backspace | Clear | East |
| Back one level | Esc | Right click | East |
| Close in one step | Left Alt | × in the header | Start |

The two numbers in the search box give the selected row and the total matches. Eight rows fit in the list. Up from the first wraps to the last, Down from the last wraps to the first. Paging stops at either end. Each category remembers its row during this drive. A filter spans all categories. Changing category clears the filter.

The search compares a continuous substring against the command name, displayed shortcut and category. There are also aliases for `IBIS`, `printer`, `coupling`, `trailer`, `wash`, `fuel`, `repair`, `reset`, `spawn`, `time`, `wheel`, `joystick` and `keyboard`. ASCII and most Latin-1 capitals match their lowercase forms. Accents matter. For example, `ü` can match `Ü`, while `u` will skip both. The search accepts up to 128 UTF-8 bytes. Backspace removes one complete Unicode code point. Selecting an empty result has no effect. The filter is local to this menu and is never written into a save.

A mint row is ready to use. An amber row has a warning or needs confirmation. When a command reads **Unavailable**, the footer explains why. For example, joint instruments require a trailer, the lesson reader requires an active course and a command-file drive owns its controls. A disabled selection keeps the menu open.

## Action reference

| Category | Commands | Effect on the drive |
|---|---|---|
| Journey | Choose a service, Find a bus, Driver cards | [F10](native.md) selects a new service. [Find a bus](duties.md) can watch a nearby bus or replace the active journey. [Driver cards](drivers.md) select the identity for the next journey. |
| Journey | Save journey, Load journey | The [save browser](saves.md) shows a preview and requests confirmation before replacing a slot or restoring the selected drive. |
| Journey | Pause driving, Main menu | Pause toggles the simulation clock. Main menu exposes volume, entry point, time, weather and quit. |
| Service | Timetable, Destination sign, Onboard terminal | See planned times or change the [line, sign and console](terminal.md). The terminal is live. |
| Service | Automatic ticket sales, Driving report, Automatic driver, Return to lesson | Toggle [ticket operation](ticketing.md), inspect the [report](drivers.md), switch the route driver or resume [practice](tutorials.md). |
| Vehicle | Doors and body, Heating and wipers, Maintenance | Use the live [cab controls](cab.md) or the paused [workshop](workshop.md). The two live panels support vehicle-specific equipment. |
| Vehicle | Equipment guide, Articulated joints, Mouse driving | Check hardware support, cycle [joint instruments](articulation.md) or switch the pointing device to driving controls. |
| Camera | Driver seat, Passenger seat, Outside view, Overhead map, Free camera | Select a view. Selecting Outside view also releases the camera from a followed bus. Selecting the map again recenters it. Free camera toggles between independent flight and the previous view, preserving its angle and zoom. |
| Camera | Previous viewpoint, Next viewpoint, Reset direction | Cycle viewpoints in a camera mode or reset its direction. |
| World | Date and weather, Map text list, Entry points | Edit [conditions](conditions.md), examine labeled placements or reset to a map start. |
| World | Shadows, Live mirrors, Driving information | Change the current rendering options. A separate [layer mask](inspector.md) may still suppress a feature. |
| Tools | Preferences, Input devices, Driving controls, Full screen | Edit the [current profile](preferences.md), [configure devices](controls.md), read the controls or change window mode. |
| Tools | Frame statistics, Frame chart, Scene inspector | Inspect live render counts, [timings](profiling.md) or [paused scene tables](inspector.md). |

## Entry points

Open **World → Entry points**. The initial selection is the active starting location. Type part of a name or use the list controls. The tile coordinates disambiguate similar names. Press Enter once to review the warning. Press it again to apply the reset. Moving to another row, changing the search or going back cancels the pending confirmation.

A successful reset uses the chosen spawn position and heading. The bus returns to neutral with its parking brake applied. The service, passenger and driving reports start over, and the camera returns to the outside view. This is a recorded journey action. A previous relief point no longer shortens the list of expected stops. **Save first** if you intend to return to your current route progress. If the location has no usable terrain, the simulator reloads the previous area and reports the issue.

The grid's **Position** button opens the locations list. The same list is available by searching for `entry`. The pause menu's **New game** button starts a separate selection flow.

## Map text

Use **World → Map text list** or launch the list directly.

```sh
./omsi-linux --sheet labels
./omsi-linux --map Berlin-Spandau --date 1991-06-03 --sheet labels
```

The list comes from the object instances on loaded map tiles, including active calendar overrides. Object text slots can hold numbers, texture names, route information, stop names or text placed on a sign. For this reason, the first entries on Grundorf can include tree parameters. A text slot may exist even when its mesh is missing, hidden or outside the camera view. Use the [editor survey](editor.md) to search beyond the current loaded area.

Each distinct nonempty value takes one row. Matching is exact when building the index. Two strings that differ in case or spaces occupy distinct rows. The search box uses the looser case rules described above. The loader visits tile indices in ascending order, then object order, then slot order. If both sides of one physical sign have the same value they contribute one location. The same value on other placements adds more locations, retaining visit order.

The row gives the tile coordinates and the number of matching placements. Use **Left / Right** or the two arrows above the list to change the occurrence. The footer gives the definition filename and object ID. Enter puts the free camera near the selected placement and pauses the drive. This changes the viewpoint without teleporting the vehicle. It uses the placement origin, so the visible face may be above, beside or behind the initial sight line. Turn with a right drag. Fly while paused or use **P** to resume simulation time. Select **Free camera** again to return to your previous view. If securing the bus matters, apply the parking brake before leaving the cab.

### Export and trace an occurrence

The [scene inspector](inspector.md) has a **Map text** tab. To process the same data without opening a window, create a scene report.

```sh
./omsi-linux --headless --frames 20 --scene-report build/map-text.json
```

The `labels` table has one row per occurrence. The text and object ID are followed by a one-based occurrence, the local definition filename, total matches, map tile coordinates and three scene coordinates in metres. The scene origin is relative to the initial map reference tile. Terrain tile coordinates stay stable when a new service loads from another start. Use the `objects` table to recover the definition path and parent. ID reuse across tiles is possible. Match the tile coordinates as well when necessary.

```python
import json
from pathlib import Path

report = json.loads(Path("build/map-text.json").read_text(encoding="utf-8"))
table = report["tables"]["labels"]
rows = [dict(zip(table["columns"], row)) for row in table["rows"]]
print(len({row["text"] for row in rows}), "distinct strings")
print(len(rows), "placements with text", table["omitted"], "omitted rows")
for row in rows:
    if "bauernhof" in row["text"].casefold():
        print(row["text"], row["object"], row["tile_x"], row["tile_z"],
              row["occurrence"], "of", row["matches"], row["file"])
```

The same scene can have more label occurrences than objects because each placement can carry several different values. Reports contain authored labels and coordinates. Treat them as local diagnostics when deciding whether to share them.

## Mouse driving

Start with a parked bus, clear of other traffic. Select **Vehicle → Mouse driving** or press **Shift + O**. This mode is disabled by default. A named `mouse-drive` binding is also available in the [input profile](controls.md). **O** alone has a different purpose. It switches the automatic route driver.

```sh
./omsi-linux --camera cab --mouse-drive
```

1. Select the desired gear with the ordinary controls. Keep the parking brake applied until ready.
2. The cursor changes to a four-direction pointer. Place it at the window center and click the left button. The pointer target now controls the bus. You can release the button.
3. Move down to hold the service brake. When ready, release the parking brake. Move toward the center to release the pedal.
4. Move up for acceleration. Move left or right to steer. Return to the center to request straight steering and no pedal pressure.
5. Use the keyboard service brake if needed. Brake demand from the keyboard or configured pedals overrides mouse acceleration. Hold the clutch with the usual control on a manual vehicle.
6. Right click to return to cab interaction. Stopping mouse control releases the pointer's requests. It does **not** apply the brakes. Stop and secure the bus first if you intend to leave it.

The window center is the neutral point. The changed system cursor indicates mouse driving without drawing an on-screen indicator. While engaged, an ordinary left click updates the driving target. It cannot also press a nearby switch or rotate the exterior camera. Use right click before interacting with those controls.

Leaving the window with the pointer, opening a modal panel or pausing suspends the current request. A suspended mode requires a fresh click to engage again. Losing window focus, entering the free camera, switching to the route driver or right clicking disables mouse driving. During a manual ticket transaction, ticket controls take priority. A physical keyboard or pedal can still brake in mouse mode. With the mouse engaged, its steering and throttle replace the ordinary steering and accelerator axes. The other axes take effect again while the mouse waits for engagement.

The command-line option requires manual desktop driving. The parser rejects a combination with headless operation, a command file, the demo, automatic driving or an initial free camera. The system cursor is separate from rendered captures. A noninteractive run injects no pointer events. A journal records the combined driving inputs used by the vehicle. It has no need to restore a window size, mouse position or engagement state.

### Response function

The native [mouse controller](../native/input/mouse.hpp) receives coordinates in logical window units. A high pixel density changes the number of rendered pixels and leaves these ratios unchanged. With width `w`, height `h` and a position measured from the upper left, the targets are

```text
x          = clamp(2 * pointer_x / w - 1, -1, 1)
y          = clamp(2 * pointer_y / h - 1, -1, 1)
brake      = max(y, 0)
throttle   = max(-y, 0)
steering   = x / max(speed_m_per_s / 10, 1)
```

The native bus accepts a normalized steering fraction. Its own steering geometry supplies the maximum curvature. A positive value turns right. A pointer on the right edge gives a fraction of 1 at 5 m/s and 0.4 at 25 m/s. Reverse uses the low-speed limit because the speed is signed. Wheel travel, drivetrain response, interlocks and grip can all limit what the vehicle does with these requests.

The first second blends from the current vehicle readings. For each 20 ms tick, subtract 20 from a counter initially set to 1000 ms. If the result is positive, update each of the three requests independently.

```text
weight = exp(-0.6931 * tick_ms / remaining_ms)
output = target + (previous_output - target) * weight
```

On tick 50 and thereafter the command is the target. Changing direction during the first second continues the existing countdown. Re-engaging after suspension starts a new one. The manual brake override is applied after the blend and cuts the outgoing throttle immediately. This is an additional native input priority.

## Recovery evidence and design choices

The following addresses refer to the private [recovered executable](recovery.md). Address navigation and VCL bindings are available from the [form explorer](../recovered/forms.html) after recovery. On this build, the direct event list for a window can be much shorter than its effective command list.

| Address | Observation and native interpretation |
|---|---|
| `0068652c` | The toolbar form builds image controls and assigns mouse callbacks at runtime. This explains why the streamed form has only a few child controls. |
| `00686168`, `006863b0`, `00687898` | Button state refresh and assignment use vehicle and control availability. Linux derives status and disabled reasons from the current session when it draws the rows. |
| `00686b68`, `00686d9c` | Three numeric show states are handled. The arrow chooses expanded or collapsed. Left Alt opens the grid. Its lower-right arrow collapses it. The list remains available from the grid. |
| `00686d60` | The timer checks form activation, returns focus to the main form and disables itself. The native host uses SDL focus events in a single window. |
| `00686ee8` | The dynamic mouse-up switch opens vehicle selection and search, removes an active bus, requests placement or computer control, manages the timetable and sign, and offers incident, workshop, route helper, time, weather and input operations. |
| `00683fdc`, `00683fc8` | A secondary form initializes a selectable list and handles image activation. The Linux menu reuses one selection model and hands completed choices to the existing native panels. |
| `00806f0c` | The text window walks three nested collections, skips empty strings and suppresses repeated values. The native list keeps Unicode text, indexes matching objects and avoids a linear scan for each duplicate. |
| `00706354` | The key dispatcher handles `open_menue`, `open_mainmenue` and `toggel_mouse_ctrl` as different operations. The original spellings matter when searching the recovery. |
| `006f359c` | The translation routine separates cab clicks from driving input. The pointer branch normalizes the axes, scales steering, blends during the initial countdown and uses right click to turn off the mode. The extended-precision coefficient at `006f5db0` is approximately −0.6931. |

The physical bindings and menu layout are native choices. A click before applying the pointer, explicit manual braking priority and suspension on panel transitions address accidental inputs during desktop use. The native guide, workshop and settings do not reproduce all the Windows provider choices. TrackIR and vendor-specific input libraries have no automatic connection here.

### Code map and verification

- [Command model and layout](../native/app/command_menu.cpp) builds menu rows and the unique text index. It has no SDL calls. The selected row indexes the filtered list, which in turn points at the original command, text record or map start.
- [Desktop dispatch](../native/app/command_input.cpp) handles the Left Alt tap, text input lifecycle, density-aware pointer hits, controller buttons and execution. Text focus ends before the receiving panel begins. Camera and service shortcuts reuse the existing driving input path.
- [Continuous input](../native/app/input.cpp) combines keyboard, pedal and mouse input at simulation tick rate. [Overlay composition](../native/app/interface.cpp) draws status and the pointing guide.
- [Core tests](../tests/app/core.cpp) cover normalization, the initial blend, keyboard braking priority, speed scaling, invalid coordinates and CLI conflicts. [Desktop tests](../tests/app/controls.cpp) exercise all categories, text filtering, Unicode erasure, a missing joint, mouse activation, controller activation, the map text camera, focus loss and confirmed placement. [Report checks](../tests/app/reports.py) compare text counts and occurrence order across CPU and offscreen rendering.

From a configured build with the desktop dependencies and a readable local installation, run

```sh
cmake --build build --target host-test controls-verify --parallel 4
./build/host-test
work=$(mktemp -d)
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
  ./build/controls-verify "$OPENBUS_DIR" "$work/test.omsi"
```

The last command creates disposable profiles, journals and fixtures. Supply an absolute content directory in `OPENBUS_DIR`. Keep the temporary directory outside the installation.
