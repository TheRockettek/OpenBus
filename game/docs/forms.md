# From a Windows form to the Linux code

[Native coverage](coverage.md) · [Source and evidence](recovery.md) · [Local form explorer](../recovered/forms.html) · [Recovered functions](../recovered/index.html)

Start with a visible action. Find its form below and follow the chapter link for the Linux procedure. The file link goes to a native entry point or the closest related subsystem. To inspect the original event wiring, follow the class name. The separate local explorer lets you search a component by name, caption, address, event or handler. Select its binding to open the decompiled function. Use **Show x86** there to compare the instructions at the recorded virtual address.

This is a review of all 44 streamed forms in the reference executable. There are **1,274 child components**, 44 roots and **627 event bindings** to **421 distinct code addresses**. The child counts include nonvisual objects such as timers, file dialogs and menu containers. A single button can have several events. Multiple components can share one handler. Two forms have no streamed events. An event may also be wired at runtime, through an action object or by a parent window. Those relationships require a separate code trace.

### Reading the table

The count column gives child components followed by streamed bindings. The status assesses the named task in the third column. It never assigns a compatibility score to individual controls.

- **Direct** means the named task has a Linux operation a user can perform today. The UI layout and implementation may differ.
- **Partial** means a related native operation covers a defined part of that task. The final column identifies important missing behavior.
- **Reference** means the original task remains a source reference. The native link identifies useful data or an inspection tool that could support an implementation.

All class links require the private recovery output. The [source archive](build.md) includes this guide and the tools for recreating it from the matching input. It omits the recovery database and the installed program. The Linux application has no dependency on either browser.

## Start, menus and global windows

| Form | Children / bindings | Workflow | Status | Code | Scope |
|---|---:|---|---|---|---|
| [TForm_main](../recovered/forms.html#TForm_main) | 347 / 211 | [Run a journey](architecture.md) | Partial | [desktop.cpp](../native/app/desktop.cpp) | The native event loop owns loading, simulation, sound and rendering. Map editing has a separate executable. The original mixed game, editor, embedded browser and debug controls span many subsystems. |
| [Tform_splashscreen](../recovered/forms.html#Tform_splashscreen) | 6 / 3 | [Load a service](native.md) | Direct | [desktop.cpp](../native/app/desktop.cpp) | The desktop shows loading phases. Headless tools print diagnostics and do not construct a window. |
| [Tform_start](../recovered/forms.html#Tform_start) | 24 / 14 | [Choose a start or an installed situation](situation.md) | Direct | [start_screen.cpp](../native/app/start_screen.cpp) | The start screen selects a map, driver and saved state. Choosing a fresh service opens the Linux vehicle chooser. F10 opens that chooser directly. |
| [Tform_menu](../recovered/forms.html#Tform_menu) | 36 / 29 | [Operate the simulation](actions.md) | Partial | [command_input.cpp](../native/app/command_input.cpp) | The action menu covers changing service, placement, schedules, maintenance, input and weather. Original management of several player vehicles remains incomplete. |
| [Tform_menu2](../recovered/forms.html#Tform_menu2) | 5 / 29 | [Start, save, configure and quit](native.md) | Direct | [interface.cpp](../native/app/interface.cpp) | Esc opens the pause menu with camera, clock and trip controls. A pointer selection commits on release over the original button. |
| [Tform_menu3](../recovered/forms.html#Tform_menu3) | 7 / 4 | [Expand and operate the toolbar](actions.md) | Direct | [quick_commands.cpp](../native/app/quick_commands.cpp) | Left Alt opens the 5 × 3 grid. The arrow collapses it. Type or press Tab for the searchable list. Remove bus and clear accident remain disabled. |
| [Tform_submenu](../recovered/forms.html#Tform_submenu) | 2 / 3 | [Select a secondary action](actions.md) | Direct | [command_menu.cpp](../native/app/command_menu.cpp) | Categories lead to nested choices for placement, text, maintenance and device selection. Return by keyboard, pointer or gamepad. |
| [Tform_messagedlg](../recovered/forms.html#Tform_messagedlg) | 3 / 3 | [Read an error or a confirmation](native.md) | Direct | [desktop.cpp](../native/app/desktop.cpp) | Loading errors are surfaced, interactive changes can be cancelled and CLI failures have an exit code. Detail and severity depend on the caller. |
| [Tform_textlist](../recovered/forms.html#Tform_textlist) | 1 / 1 | [Find unique object text](actions.md) | Direct | [command_menu.cpp](../native/app/command_menu.cpp) | Open World → Map text list. Nonempty values retain first-seen order. Search the loaded tiles, cycle matching objects or examine the scene report. |

## Vehicle, driver and settings

| Form | Children / bindings | Workflow | Status | Code | Scope |
|---|---:|---|---|---|---|
| [Tform_selectVeh](../recovered/forms.html#Tform_selectVeh) | 21 / 14 | [Select vehicle and paint](native.md) | Direct | [setup.cpp](../native/app/setup.cpp) | Choose a family, bus and installed livery. Number, depot and vehicle overrides are also available from the command line. |
| [Tform_searchBus](../recovered/forms.html#Tform_searchBus) | 3 / 3 | [Find, follow or take over a bus](duties.md) | Direct | [duty_panel.cpp](../native/app/duty_panel.cpp) | Follow a nearby scheduled bus, find an active departure and change driver now or at a future passenger stop. Ambient cars, parked props and trains are outside the player search. |
| [Tform_setpos](../recovered/forms.html#Tform_setpos) | 4 / 4 | [Set the starting position](native.md#choose-an-exact-starting-point) | Direct | [inspect.cpp](../native/app/inspect.cpp) | Use authored entries, a trip match, a service site or tile coordinates. In-drive entry changes use the streamed map and reset the player. |
| [Tform_setline](../recovered/forms.html#Tform_setline) | 6 / 3 | [Set line and terminus](native.md#timetable-and-destination-panels) | Direct | [service_sheet.cpp](../native/app/service_sheet.cpp) | Delete opens a route sign panel. A sign override and the timetable are separate. Some displays are script-owned. |
| [Tform_driver](../recovered/forms.html#Tform_driver) | 11 / 8 | [Select, inspect and archive a driver](drivers.md) | Direct | [driver_panel.cpp](../native/app/driver_panel.cpp) | Choose a guest, installed driver or native card. Native cards retain their history when archived. Original records are read-only. |
| [Tform_driver_new](../recovered/forms.html#Tform_driver_new) | 10 / 4 | [Create and edit a driver](drivers.md) | Direct | [driver_cards.cpp](../native/app/driver_cards.cpp) | Set name, marker and portrait. Existing cards also allow birthday edits. Copy an installed identity to a new local card with independent statistics. |
| [Tform_options](../recovered/forms.html#Tform_options) | 255 / 99 | [Configure driving, graphics and sound](preferences.md) | Partial | [preferences.cpp](../native/app/preferences.cpp) | Shift + F2, CLI import, profile export, F10 and dedicated panels cover common controls. The conversion report identifies skipped Windows settings and approximations. |
| [Tform_options_addKeyEvent](../recovered/forms.html#Tform_options_addKeyEvent) | 3 / 0 | [Bind a control](controls.md) | Direct | [device_setup.cpp](../native/app/device_setup.cpp) | Use native action identifiers, physical scancodes and SDL button mappings. The original list resource declares zero streamed handlers. |
| [Tform_save](../recovered/forms.html#Tform_save) | 6 / 2 | [Save, inspect and restore journeys](saves.md) | Direct | [save_panel.cpp](../native/app/save_panel.cpp) | Use Shift + F7 and Shift + F12 for named files. Native deterministic journals have their own reader and writer. The original situation format is an import path only. |

## Date, weather and training

| Form | Children / bindings | Workflow | Status | Code | Scope |
|---|---:|---|---|---|---|
| [Tform_daytime](../recovered/forms.html#Tform_daytime) | 35 / 12 | [Edit calendar and clock](conditions.md) | Direct | [daytime.cpp](../native/app/daytime.cpp) | The compact calendar opens from Time in the Left Alt grid or the start screen. Shift + F6 opens the combined weather panel. Use a new service to change historical map layers. |
| [Tform_weather](../recovered/forms.html#Tform_weather) | 52 / 21 | [Choose a preset or adjust weather](conditions.md) | Direct | [atmosphere.cpp](../native/app/atmosphere.cpp) | Local presets and manual air, cloud, visibility, precipitation, snow and surface controls. No network weather service runs. |
| [Tform_weather_save](../recovered/forms.html#Tform_weather_save) | 6 / 2 | [Export an external OWT](conditions.md#store-and-recall-a-local-preset) | Direct | [atmosphere.cpp](../native/app/atmosphere.cpp) | Save a normalized local preset in the weather panel or choose a path with the CLI. Existing installed presets remain untouched. |
| [Tform_tutmenu](../recovered/forms.html#Tform_tutmenu) | 8 / 5 | [Pick a driving lesson](tutorials.md) | Direct | [setup.cpp](../native/app/setup.cpp) | Select an installed course, language and page through F10. The menu has its own native controls. |
| [Tform_tut](../recovered/forms.html#Tform_tut) | 7 / 5 | [Read and practise](tutorials.md) | Partial | [lesson_panel.cpp](../native/app/lesson_panel.cpp) | Text, pictures, action hints, selected feedback and bookmarks. Original embedded browser scripts and every original condition for advancement are outside the reader. |

## Timetables and routes

| Form | Children / bindings | Workflow | Status | Code | Scope |
|---|---:|---|---|---|---|
| [Tform_settt](../recovered/forms.html#Tform_settt) | 27 / 6 | [Select a duty](navigation.md) | Direct | [setup.cpp](../native/app/setup.cpp) | Select a line, tour, trip and start time. The native catalog checks available profiles and matches a suitable start where possible. |
| [Tform_timetable](../recovered/forms.html#Tform_timetable) | 5 / 5 | [Read the selected timetable](native.md#timetable-and-destination-panels) | Partial | [service_sheet.cpp](../native/app/service_sheet.cpp) | Backspace opens the stop list and scheduled times. The original rich text save dialog and its file representation are separate. |
| [Tform_timetable_running](../recovered/forms.html#Tform_timetable_running) | 9 / 5 | [Monitor the next call](drivers.md) | Direct | [interface.cpp](../native/app/interface.cpp) | The dashboard, service sheet, report and optional departure hold share the active itinerary. |
| [Tform_tt](../recovered/forms.html#Tform_tt) | 66 / 42 | [Edit lines, tours and service days](timetable.md) | Direct | [commands.cpp](../native/timetable/commands.cpp) | The native workbench and commands edit a project outside the installation. Preview its duties in the host and validate exported schedules. |
| [Tform_tt_bildfahrplan](../recovered/forms.html#Tform_tt_bildfahrplan) | 5 / 5 | [Inspect a space–time diagram](timetable.md) | Direct | [diagram.cpp](../native/timetable/diagram.cpp) | The workbench plots the selected service and exports a diagram. Axis, collision and selection semantics are documented separately. |
| [Tform_newtrack](../recovered/forms.html#Tform_newtrack) | 4 / 3 | [Create a physical track](timetable.md) | Direct | [tracks.cpp](../native/timetable/tracks.cpp) | Import or author a track, check segment continuity, project stops and test the exported service on the active map. |
| [Tform_profiles](../recovered/forms.html#Tform_profiles) | 21 / 10 | [Create and copy time profiles](timetable.md) | Direct | [commands.cpp](../native/timetable/commands.cpp) | Choose durations, copy a profile, assign manual arrival and departure anchors or generate a profile from speed and dwell assumptions. |
| [Tform_tripAddStop](../recovered/forms.html#Tform_tripAddStop) | 2 / 2 | [Edit trip stops](timetable.md) | Direct | [commands.cpp](../native/timetable/commands.cpp) | Append, insert, remove or replace a station in an editable trip. Check paths and the interpolated times again after editing. |
| [Tform_tripassistant](../recovered/forms.html#Tform_tripassistant) | 3 / 1 | [Build a directed trip](timetable.md) | Direct | [project.cpp](../native/timetable/project.cpp) | Use the map network to extend a trip through available stations. Check physical reachability in the simulator after planning. |

## Map production and diagnostics

| Form | Children / bindings | Workflow | Status | Code | Scope |
|---|---:|---|---|---|---|
| [Tform_aiList](../recovered/forms.html#Tform_aiList) | 9 / 2 | [Edit vehicle groups](timetable.md) | Direct | [ai.cpp](../native/timetable/ai.cpp) | Edit road, rail or depot rosters in a timetable project. The installed lists stay read-only and unspecified groups retain their base selection. |
| [TForm_MapProp](../recovered/forms.html#TForm_MapProp) | 6 / 2 | [Edit map details](editor.md#map-properties-and-new-terrain) | Direct | [forms.cpp](../native/editor/forms.cpp) | M opens the display name and multiline description. Save, undo and load the changes through an external project while keeping the installed map identity. |
| [TForm_EditGroundLayer](../recovered/forms.html#TForm_EditGroundLayer) | 15 / 2 | [Define a ground layer](editor.md#ground-layer-definitions) | Direct | [properties.cpp](../native/editor/properties.cpp) | H edits a layer and Shift + H adds one. Choose main and detail images, repeats and coverage resolution. Existing masks retain their slots. |
| [TForm_objlabels](../recovered/forms.html#TForm_objlabels) | 5 / 3 | [Edit scenery text](editor.md) | Direct | [panels.cpp](../native/editor/panels.cpp) | Change supported labels in a native map project. Actual lettering depends on the object's textures, fonts and scripts. |
| [Tform_dowithwholemap](../recovered/forms.html#Tform_dowithwholemap) | 16 / 3 | [Open the map survey](editor.md#map-survey) | Direct | [survey.cpp](../native/editor/survey.cpp) | Check IDs and track continuity, search labels and files, list dependencies and rebuild lamp fields in memory. Navigate to results, stitch terrain seams and clear verified dangling spline links in undoable project edits. |
| [Tform_convWorld](../recovered/forms.html#Tform_convWorld) | 16 / 3 | [Set a geographic reference](editor.md#geographic-conversion) | Partial | [projection.cpp](../native/editor/projection.cpp) | Project a local map from a latitude, longitude and elevation offset, reverse locations, inspect tile coverage and sample target terrain. The external project preserves source IDs and leaves the installed map in place. No converted directory is written. |
| [Tform_convWorld_log](../recovered/forms.html#Tform_convWorld_log) | 1 / 0 | [Read the conversion log](editor.md#conversion-log-and-scope) | Direct | [coordinates.cpp](../native/editor/coordinates.cpp) | The Coverage view and console show source indices, projected extents, missing tiles, heights and counts. Filter the report or jump to a source tile. The profile command reports missing target samples. |
| [Tform_debugwin](../recovered/forms.html#Tform_debugwin) | 67 / 10 | [Inspect scene and simulation resources](inspector.md) | Direct | [scene_report.cpp](../native/app/scene_report.cpp) | Fourteen tables and 26 presentation filters cover the resource and actor lists. Simulation stepping, path allocation and physics remain coherent. Individual Windows-only debug gates are outside this inspector. |
| [Tform_gelenkbus](../recovered/forms.html#Tform_gelenkbus) | 17 / 2 | [Inspect articulated joints](articulation.md) | Partial | [articulation.cpp](../native/vehicle/articulation.cpp) | Use Shift + F3 to cycle joints. All seven gauge channels have native readings. Force estimates use the native solver. Release Link and LKW-Mode remain reference controls. |
| [Tform_human_ctrl](../recovered/forms.html#Tform_human_ctrl) | 110 / 31 | [Inspect actor poses](actors.md) | Direct | [inspector.cpp](../native/passengers/actors/inspector.cpp) | The native pose tool has 30 angles, synchronization controls, activity blending, targets, save and load, and a skinning inspector. Availability depends on the geometry for each installed person. |
| [Tform_benchmark](../recovered/forms.html#Tform_benchmark) | 9 / 8 | [Inspect frame timings](profiling.md) | Direct | [benchmark.cpp](../native/app/benchmark.cpp) | Shift + F9 displays 120 intervals. Record stage timing, graphics queries and counters to CSV. The native stage list and filters differ from the Delphi call categories. |
| [Tform_bench2result](../recovered/forms.html#Tform_bench2result) | 3 / 3 | [Save a timing chart](profiling.md) | Direct | [benchmark.cpp](../native/app/benchmark.cpp) | Export a self-contained SVG with a frame timeline, stage table and percentiles. A captured game view remains a separate PNG. |

## Trace a specific action

### Start a new journey

1. Open [Tform_menu2](../recovered/forms.html#Tform_menu2). Select `form_menu2.Panel1`. The `OnClick` binding site is `008f02ca`. Its published target is [00675614](../recovered/index.html#00675614). A binding site stores a property name and a method identifier inside a form resource. The target points to instructions in a code section. They have different address ranges.
2. Follow the target into the local C-like source. Use **Show x86** and follow individual calls before assuming which fields are changed. The original executable was compiled from Delphi. Arguments passed in EAX, EDX and ECX, managed strings and virtual calls can be misidentified by the decompiler.
3. On Linux follow [the F10 input](../native/app/input.cpp), then `Ride::open_setup`, `Ride::event` and the replacement path in [desktop.cpp](../native/app/desktop.cpp). The [chooser](../native/app/setup.cpp) constructs a requested selection. Building the new session separately leaves the current drive available if loading fails.
4. Verify entry selection, lesson selection and failed replacements with [controls tests](../tests/app/controls.cpp), [host tests](../tests/app/core.cpp) and [installed checks](../tests/app/installed.py). A successful input event alone says nothing about correct timetable selection or vehicle initialization. Check the selected map, service and first observed frame.

### Change a setting

Use [Tform_options](../recovered/forms.html#Tform_options) to locate the relevant control and its parent page. Follow the apply and cancellation paths as well as the control's own events. A checkbox can have no directly bound event because its state is read when the user accepts the dialog. Track any integer encoding or units through the consumer before introducing the equivalent value on Linux. Compare [wear settings](vehicle.md#wear-setting), [input profiles](controls.md) and [date and weather records](conditions.md).

### Diagnose an apparently unimplemented feature

Look for other routes to the same behavior. For example, a repair need not appear as a dedicated form. The model exposes a malfunction reset, the service status comes from map geometry and a menu command can invoke both. On Linux see [the workshop procedure](workshop.md), [site coordinates](assets.md#garage-and-petrol-station-service-areas), [the maintenance controller](../native/vehicle/maintenance.cpp) and [the host dispatch](../native/app/session.cpp). Check state transitions, changed clock, error cases and a continued save. A form inventory cannot substitute for these functional probes.

## Reproduce the review

```sh
python3 tools/verify_recovery.py "$OPENBUS_DIR/Omsi.exe" recovered
python3 tools/form_audit.py "$OPENBUS_DIR/Omsi.exe" recovered
python3 tools/form_audit.py "$OPENBUS_DIR/Omsi.exe" recovered --check
python3 tests/browser_test.py recovered
```

The [audit](../tools/form_audit.py) compares the input SHA-256, resource names, object paths, parent paths, child counts, binding sites, handler methods, indexed code addresses and documentation rows. It reads short display labels only for the separate local explorer. It skips artwork and other binary properties. The [viewer template](../tools/form_view.html) searches this local inventory and links to source. The selected component also shows a schematic of children whose bounds are present in that parent. Coordinates are the raw design-time values. Docking, inherited sizes, scrolling, runtime visibility, translations and page switching all affect the actual screen. Select a tab container to inspect its own children. Unpositioned components remain in the list.

Run the audit after changing any row in this guide. Its check mode detects a stale explorer and fails if a class is missing or duplicated. It cannot decide whether a native task behaves like the corresponding installed program. Keep the status and remaining differences current as the implementation changes.
