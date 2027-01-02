# Preferences, installed options and native profiles

[Driving guide](native.md) · [Input hardware](controls.md) · [Vehicle wear](vehicle.md#wear-setting) · [Weather](conditions.md) · [Original form](../recovered/forms.html#Tform_options)

**Shift + F2** opens Preferences during a drive. The same panel is available under Esc → Options or at startup with `--sheet settings`. It pauses an active simulation. The startup menu can also open Options before a journey exists, and accepted preferences apply to the next journey. Start by changing the frame cap, mirror resolution or volume. Press Enter to apply the preview or Esc to discard it.

There are three independent settings sources. A normal launch uses the native defaults. With `--preset` the host imports selected controls from an installed configuration. With `--settings` it reads a native profile you chose. Specify only one input source. Individual command-line switches override that source in either argument order.

## Network

**Settings → Network** opens the multiplayer controls. New interactive drives start in **Online Mode** unless you saved **Offline Mode**. Online Mode shares your display name, simulated position, bus and trip information on the [multiplayer map](navigation.md#multiplayer-maps). Choose Offline Mode and Apply to stop sharing and remove remote players. Replayed, scripted and fixed-duration runs stay offline.

Select **Display name** and type to replace `Driver`. Names can contain spaces and up to 48 UTF-8 bytes. **Show online buses in 3D** starts enabled. Turn it off for minimap markers only. Apply saves all three choices. Cancel discards the draft. Use `--sheet settings-network` to open this tab directly.

The server defaults to `https://minimap.openbus.gg`. The `--multiplayer ORIGIN` override selects a server and enables sharing for the launch unless you also pass `--offline`. The address stays out of the saved profile. The flags `--online`, `--offline` and `--player-name ALIAS` override the saved mode and name. Use `--remote-buses` or `--no-remote-buses` to override 3D visibility.

## Driving overlay

Open **Settings > Interface > Edit driving overlay** from the start menu or a paused drive. Press **E** on the Interface tab to open it directly. From the command line, `--hud-editor` opens the editor. The overlay starts enabled. Use **Driving overlay** to set the startup preference or toggle it while driving with **F8** on the native keyboard. `--driving-aids` and `--no-driving-aids` override that preference. `--no-ui` still hides the entire driving interface.

1. Choose **Standard**, **Ultrawide**, **Compact** or **Empty** to replace the draft layout. Ultrawide calculates horizontal padding for a central 16:9 area at the current resolution. Adjust **Padding X** and **Padding Y** to suit your seat. Standard uses 32 physical pixels on each edge.
2. Use **Add element** to choose an instrument, bar or label. The list holds up to 48 elements, ten per page. Scroll, press **Tab** or **Shift + Tab**, or use the page buttons. Hide an element to retain its configuration. **Delete** removes it. **Ctrl + D** duplicates a label or bar. Adding an existing standard panel selects and shows it.
3. Pick one of nine anchors, then adjust X and Y. Positive values move right and down. Dragging in the preview switches to free positioning in pixels from the top left. Use arrow keys for one pixel or Shift and arrows for ten. The preview shows saved positions. **Avoid mirrors** moves elements at drive time when visible mirror glass obstructs them and a clear position is available. It leaves saved coordinates intact.
4. Select an element and adjust **Width** and **Height** separately. For example, try a **320 by 160** minimap for a wider view. New layouts and the Standard preset use 224 by 160. Saved sizes are preserved. To widen an existing square map without resetting other elements, change just its width and height. A wider map shows more of the surrounding streets and keeps markers in proportion. **Scale** enlarges the whole element, including its contents. Dimensions are layout units before interface and element scaling. Both axes are limited to 120 through 720 for the minimap. Other elements allow widths of 60 through 720 and heights of 24 through 720. The preview fits oversized elements to the screen.
5. Drag the blue corner to resize. **Reset size** restores the selected element's dimensions and scale. To set a precise value, click the number between **−** and **+**, type a whole number in the displayed range and press **Enter**. **Esc** cancels the entry. Turn **Snap** on to align a dragged element with padding, edges or centres. Guides appear as you approach a match.
6. For a custom label or bar, click the template field. Type, paste a single line with **Ctrl + V**, or insert a field at the cursor. Use **Left**, **Right**, **Home**, **End**, **Backspace**, **Delete** and **Ctrl + A** to edit. **Enter** finishes typing. For example, `{line}   {stop}   {distance}` combines three live values. Check any warning about an unknown or unfinished field. **Text style** offers a size of 10–32, left, centre or right alignment and six colours. Background opacity is independent.
7. Choose **Full preview** or press **Space** outside a text field. A paused journey uses the current instruments and live values. Before a journey the preview shows positions and sizes. Click or press **Esc** to return. Use `--hud-preview` to open directly in preview.
8. Use **Undo** (**Ctrl + Z**) and **Redo** (**Ctrl + Y** or **Ctrl + Shift + Z**) while editing. The editor keeps 64 changes and treats each drag as one change. Choose **Done**, then **Apply** in Settings to save the layout with your preferences. **Cancel** in Settings discards the draft. Reapply Ultrawide if you change resolution and want a new central inset.

| Fields | Values |
| --- | --- |
| `{request}`, `{stop}`, `{passengers}` | Stop request state, next stop and number on board |
| `{line}`, `{route}`, `{delay}` | Scheduled line, route target and signed timetable delay in minutes and seconds. `+1:30` is 90 seconds late. Missing timetable values show `--` or the bus sign |
| `{destination}`, `{vehicle}`, `{map}` | Current destination sign, bus model and map name |
| `{time}`, `{outside}`, `{inside}` | Simulation clock and outside and cabin temperatures in Celsius |
| `{mph}`, `{kmh}`, `{rpm}`, `{fuel}` | Absolute speed in each unit, engine speed and remaining litres where available |
| `{throttle}`, `{brake}`, `{clutch}` | Pedal percentages |
| `{speed}`, `{gear}`, `{doors}` | Speed with the active unit, gear or selector, and front, rear, both or closed door state |
| `{capacity}`, `{distance}` | Passenger capacity and metres to the current stop, or `--` when there is no target |

Brake, accelerator, clutch, RPM and fuel bars use live simulation values. The RPM bar reaches its maximum at 2,400 rpm. The minimap uses the Interface tab's projection and building options. The editor also offers the original instruments, journey, clock and driver prompt panels. The preview uses representative panel sizes. At their default dimensions, grouped panels can grow to fit additional journey information. A custom dimension fixes that axis. A top-down view that extends beyond the cached road tile uses live road drawing.

## Driving realism

Choose **Settings → General** before starting a new journey. The controls are independent. **Vanilla** keeps the original OpenBus calculation. The three sliders start at 100% and junction fitting is enabled. Predictive steering starts off. Try one change at a time on a familiar route. Applying a new setting during a drive leaves that drive's physics intact. A resumed journey uses its recorded values.

| Control | What changes | Command line |
| --- | --- | --- |
| Tyre grip response | Uneven wheel loads affect usable grip. Wet and snowy roads reduce grip further as speed rises. | `--tyre-response 0…100` |
| Suspension response | The front section's springs take up a road height change progressively during each tick. The final road height is unchanged. | `--suspension-response 0…100` |
| Passenger balance | More of the existing passenger weight follows where riders stand, walk and sit, including in joined sections. | `--passenger-balance 0…100` |
| Junction slopes | **Fitted** adjusts marked [junction surfaces and lanes](world.md#fitted-junction-slopes) to meet the connected roads. The original files stay unchanged. | `--junction-grades` or `--no-junction-grades` |
| AUTO clearance | **Predictive** checks the [front corners of a rigid bus](navigation.md#predictive-auto-clearance) through slow turns. It can steer a little farther from a post if there is room. Manual driving stays unchanged. | `--auto-clearance` or `--no-auto-clearance` |

For example, compare `./omsi-linux --autodrive --camera exterior --passenger-factor 350` with the same command plus `--passenger-balance 0`. Pause with **Ctrl + F9** and select **Wheel contact** to compare loads. A route, passenger exchange and seat data make this effect easier to see. These are [experimental response curves](vehicle.md#optional-driving-responses), without vehicle-specific calibration.

## Make a portable profile

```sh
mkdir -p build
./omsi-linux --list-presets
./omsi-linux --preset current --inspect-settings
./omsi-linux --preset current --range 350 --cars 12 --walkers 15 \
  --buses 5 --trains 2 --mirror-size 256 --volume .4 \
  --inspect-settings --save-settings build/laptop.omsp

./omsi-linux --settings build/laptop.omsp --camera cab
./omsi-linux --settings build/laptop.omsp --no-traffic --camera exterior
```

A preset called `current` means `options.cfg` in the active content directory. The host reads it on request. A listed `.oop` selects a file under `option_presets`. Quote a name that contains spaces. For example, if your list contains the Chicago profile, use `./omsi-linux --preset 'Chicago Recommended.oop' --inspect-settings`. Paths outside that preset directory cannot be supplied through `--preset`.

The first line of an import report gives the number of recognized source **records** and the number skipped. One record can configure several values. Each recognized value shows how the native host interpreted it. A note identifies approximations and caps. The list under **Effective native settings** includes the command-line overrides. Use that last section to check the values that the program will actually use. No graphics device, sound device or vehicle is required for this operation.

To work entirely inside the desktop program, use `./omsi-linux --sheet settings`. Adjust values and press **Apply** to save them, or press **Ctrl + S** to save the preview. The default native file is `$XDG_CONFIG_HOME/omsi-native/preferences.omsp`, normally `~/.config/omsi-native/preferences.omsp`. Interactive launches restore the local profile automatically. Explicit command-line values and settings sources take precedence. Fixed workloads and resumed journeys use their explicit configuration; use `--settings saved` to request the local profile for a fixed workload.

New interactive buses start cold by default. Enable **Start new buses** in General settings (or use `--auto-start-bus`) for service-ready startup with the driver light when supported. Conditions also allows choosing Cold start or Service ready for an individual journey. Perspective minimaps and route arrows start enabled. Use `--no-minimap-3d` for a top-down map or `--no-route-markers` to hide arrows. Enable **Minimap buildings** to see classified buildings. The corresponding command-line options are `--minimap-3d` and `--minimap-buildings`.

General also includes five independently enabled driving assists for the next journey. Only indicator cancellation starts enabled.

| Assist | Behavior | CLI |
|---|---|---|
| Indicator cancellation | Arms at 30% steering in the signalled direction and cancels when steering returns to 8% or crosses centre. Hazards are preserved. | `--auto-indicators` |
| Automatic heating | Targets 17°C through supported heating, fan and air conditioning controls, opening supported passenger windows above 24°C and closing them below 22°C. | `--auto-heating` |
| Automatic headlights | Dipped beams below 2 degrees solar altitude, off at 5 degrees. Full beams require the sun below -6 degrees. Vehicles in the widened 240 m forward cone trigger dipped beams. Full beams return after two continuous seconds clear. | `--auto-lights` |
| Automatic interior lights | Switches supported passenger compartment lights on below 2° solar altitude and off above 5°. | `--auto-interior-lights` |
| Automatic doors | Opens doors at stationary scheduled passenger calls. Holds the service brake and closes doors after exchange and observed crossings finish. | `--auto-doors` |

Enable **Use nearest METAR** for [NOAA weather](conditions.md) on new journeys. This defaults off. AUTO signals steering turns independently of manual indicator cancellation. Scheduled buses anticipate bends and cars anticipate marked turns and bends on their planned lanes.

The assists use installed vehicle controls, so available functions depend on the vehicle. AUTO continues to manage doors as part of automatic driving. Prefix the CLI switches with `--no-` to override an enabled saved preference.

### Compare graphics options

Use [the comparison tool](../tools/settings_preview.py) with the desktop build and an installation containing Grundorf. Run this example from the game source directory in PowerShell, with `OPENBUS_DIR` pointing to the installation.

```powershell
python tools/settings_preview.py build/windows-clang-desktop/omsi-native.exe "$env:OPENBUS_DIR" build/settings-gallery
```

Choose a new output directory each time. Open its `index.html` locally and drag the divider to compare the same frame with different settings. The tool runs offline, reuses identical reference views and skips effects that produce identical images. Keep the screenshots private with your build output.

### Panel controls

Settings groups related controls under headings on each tab. Hover over a setting or select it with the keyboard to see its effect, when it takes effect, and the current and default values. The control shows your draft value.

Click a switch to turn a feature on or off. Click a dropdown to see named choices. Click or drag along a slider to set an amount. For fine adjustments, use the arrow keys.

| Tab | Controls |
|---|---|
| General | Profiles, cold or service-ready starts, ticket sales, wear, collisions and driving assists |
| Controls | Keyboard and controller bindings |
| Interface | Interface scale, driving overlay, navigation map, camera settings and Panini projection |
| Graphics | Frame rate, VSync, world resolution, anti-aliasing, filtering, main view detail, shadows, particles, upscaling and Advanced Graphics |
| Mirrors | Reflected distance, size, detail, update rate and staggering |
| Sound | Volume, ambient sources, script rates and near ranges |
| Traffic | Car following, seamless car spawning, civilian update interval, vehicle and pedestrian counts, parking and boarding |
| Effects | HDR and bloom, cascaded shadows, surface wetness, atmospheric scattering, height fog and snowfall |
| Post FX | SMAA, temporal AA, ambient occlusion, screen-space wetness, diffuse GI and automatic exposure |
| Network | Online mode, display name and online buses |

**Graphics** shows the window resolution and the spatial render size for the current draft. A temporal upscaler can choose a different input size. The message underneath explains common conflicts between scaling and other effects.

Choose **Graphics → Advanced Graphics** to show the [rendering and performance controls](rendering.md#map-performance-controls), mipmaps, supersampling, spatial edge smoothing, minimum object size, particle limit and motion vector diagnostics. Click the heading again to collapse the list. On the highlighted heading, **Enter** toggles the list and **Right / Left** expands or collapses it. Closing the list keeps your draft changes. Apply saves them even when the list is hidden.

| Input | Effect |
|---|---|
| Tab or Page Down | Move to the next page. Page Up moves back |
| Up and Down or mouse wheel | Move between controls or browse an open list |
| Left and Right | Adjust the selected value one step at a time |
| [ and ] | Cycle the current values and installed profiles. The profile strip can also be clicked on the left or right |
| Home | Preview native defaults on all tabs |
| Ctrl + L | Preview the locally saved profile |
| Ctrl + S | Write the preview to the local profile. Esc afterwards cancels the live changes while keeping that file |
| Enter | Open a selected dropdown, confirm a choice or toggle Advanced Graphics. On Interface scale, toggle Auto. On ordinary rows, save and apply the draft |
| Esc | Close an open list without changing the value. Otherwise discard unapplied changes and close Settings |
| Controller | D-pad to select and adjust, shoulder buttons for pages, South to apply and East to cancel |

Use **Apply settings** to save the draft while a dropdown row is selected. Display and sound changes apply now. Simulation changes apply on the next journey. Changing profiles replaces the entire preview. To keep a hand adjustment, apply it after choosing the profile. The **Current drive** entry restores the active display and sound values and any pending next-service choices.

Display and sound settings take effect when you apply. A drive launched with `--no-audio` keeps its audio device closed. Simulation changes are staged. Open F10 to inspect the new service settings and start it. Choices in F10 can change the staged values again, especially a named traffic density level. A fresh drive constructs its own route, traffic pools, vehicle scripts, ticket controller and terrain cache. That separation prevents changing the passenger count midway through an existing sale. Resuming a journey follows its own initial simulation choices.

### Display and sound

| Switch | Accepted values | Native behavior |
|---|---|---|
| `--max-fps N` | 0 or 5–500. Default 0 | Interactive frame cap. Zero permits the display and backend to set the pace. Vsync can impose a lower rate. Hidden captures and fixed-length CLI runs have no added wait |
| `--vsync`, `--no-vsync` | Enabled by default | **Graphics → VSync** synchronizes presentation with the display refresh. Changes apply when accepted and are saved with the graphics preferences. Bounded runs and benchmarks remain uncapped |
| `--mirrors`, `--no-mirrors` | Enabled by default | Live, non-recursive cab cameras where supported. Disabling removes their scheduled secondary views |
| `--speed-units auto\|mph\|km/h` | Auto by default | **Interface → Speed units** selects the units used by native speed displays and speed-limit indicators. Auto counts authored spline and junction speed limits across the map. Values such as 32 and 48 km/h favour mph when they predominate. Speed-limit signs round to the nearest five in either unit. |
| `--player-driver`, `--no-player-driver` | Enabled by default | **Interface > Show player driver** shows your driver at the highest available detail outside the cab. Camera mode has a temporary override under World. |
| `--free-camera-speed N` | 1 to 50 m/s, default 9 | **Interface / Free camera speed** sets normal travel speed. Shift boosts the default to 40 m/s. The speed applies while paused too. |
| `--camera-transition MS` | 0–1000 ms, default 300 | **Interface → Interior camera transition** eases between cab and passenger viewpoints in vehicle-local coordinates. Zero retains instant switching |
| `--min-object-size R` | 0–0.2, default 0 | Main view minimum bound diameter-to-distance ratio, with a gradual fade down to the cutoff |
| `--min-mirror-object-size R` | 0–0.2, default 0 | Independent reflected object ratio and fade |
| `--mirror-min-pixels N` | 0–8, default 2 | Minimum projected diameter and fade in the actual mirror attachment; 0 disables this extra threshold |
| `--max-complexity N` | 0–4 or 5 (all), default 5 | Hide higher-complexity scenery visually while retaining its collision and surface data |
| `--mirror-size N` | 64, 128, 256, 512, 1024. Default 512 | Maximum square mirror target size. Doubling the edge quadruples its pixel count |
| `--mirror-range N` | 0 or 50–1,500 m, default 500 | **Mirrors → Mirror distance** follows the main camera at zero. Positive values cap reflected distance. A shorter view can hide distant vehicles and scenery |
| `--dynamic-mirrors`, `--no-dynamic-mirrors` | Enabled by default | Select a power-of-two resolution from the projected glass size and UV coverage, up to the maximum. A stable smaller request reduces the target after eight frames. Disable for fixed resolution |
| `--mirror-interval N` | 1–4. Default 2 | Render each mirror every N drawn frames |
| `--mirror-fps N` | 0–500. Default 60 | Absolute per-mirror update cap. Zero is unlimited. Both the frame interval and cap must allow an update |
| `--stagger-mirrors`, `--no-stagger-mirrors` | Enabled by default | Alternate eligible updates across frames at any frame rate with a multi-frame interval. First use always renders the target |
| `--anisotropy N` | 1–16, default 8 | Sets maximum anisotropic filtering for mipmapped world textures, capped by the adapter. 1 selects trilinear filtering |
| `--render-scale N` | 50–200%, default 100 | Changes primary world resolution and uses linear scaling when it differs from output. Mirror targets and UI retain their own dimensions |
| `--panini N` | 0-1, default 0 | **Interface → Panini projection** compresses perspective stretching towards the screen edges while retaining the horizontal field of view. Zero selects Vanilla perspective |
| `--panini-squeeze N` | 0-1, default 0.5 | **Interface → Panini vertical squeeze** reduces vertical cropping and curved horizontal lines. 1 preserves the original vertical framing |
| `--supersampling`, `--no-supersampling` | Off by default | Doubles the selected world scale up to 200%, resolving to output pixels for spatial anti-aliasing |
| `--edge-aa`, `--no-edge-aa` | Off by default | Optional spatial edge smoothing blends high-contrast edges along their local tangent before UI. Can be combined with render scale and supersampling |
| `--fsr1`, `--no-fsr1` | Linear by default | **Graphics → Spatial upscaler → AMD FSR 1** runs the official edge-adaptive upscale and sharpening passes when effective world resolution is below native. This replaces the linear and edge-smoothing resolve |
| `--dlss`, `--fsr3`, `--xess` | Off by default | **Graphics / Temporal upscaler** selects one of the optional vendor Vulkan SDKs. Render scale selects the SDK input quality or dimensions. The matching `--no-dlss`, `--no-fsr3`, `--no-xess` flags select Off |
| `--frame-generation`, `--dlss-frame-generation` | Off by default | **Graphics / Frame generation** selects FSR 3 or DLSS. Requires a compatible SDK/device. The matching `--no-` flag disables it. FSR 3 can run with any of the temporal upscalers |
| `--motion-vectors`, `--no-motion-vectors` | Off by default | Display current-to-previous pixel motion (red and green channels), with purple marking invalid history. Suspends temporal upscaling and generation |
| `--ui-scale auto\|N` | Auto or 50–150%, default Auto | Under **Interface → Interface scale**, click Auto or press Enter on the row. Auto uses the shorter side of the window to keep the interface near its 1080p size. It selects 100% through 1080p, 75% at 1440p and 50% at 2160p and above. Drag for a manual size or use Left and Right in 1% steps. Fixed panels stay within the window. Apply saves the choice |
| `--mipmaps`, `--no-mipmaps` | Enabled by default | Generate and sample mipmaps for ordinary textures. Live changes update resident texture and sampler state |
| `--map-theme light\|dark\|oled\|ui` | Light | **Interface → Map theme** colours the driving minimap and the Service map together. Dark uses navy, OLED uses black and OpenBus matches the menu. The Service map draws vector roads at each zoom level. Confirming a route eases the map into position and fades between guides. Drag or scroll to take over immediately. |
| `--baked-minimap`, `--no-baked-minimap` | Live by default | **Interface → Top-down roads → Baked** draws a cached road tile behind live stops, routes and vehicles. Road edges may appear softer. Perspective mode uses its own projection |
| `--static-occlusion`, `--no-static-occlusion` | Vanilla by default | **Graphics → Advanced Graphics → Scenery occlusion → Opaque walls** uses nearby solid walls to skip hidden static objects. Savings depend on the view. Use Vanilla to check for missing geometry |
| `--batch-opaque-scenery`, `--no-batch-opaque-scenery` | Batched opaque by default | **Graphics → Advanced Graphics → Scenery renderer** groups depth-writing road and scenery primitives within their existing render priorities. This reduces indexed draw submissions. Overlapping equal-depth surfaces can differ slightly |
| `--shadows`, `--no-shadows` | Enabled by default | Controls the shadow pass and nearby contact patches. Map view has separate lighting rules |
| `--particle-limit N` | 0–2,048. Default 2,048 | Submission cap for billboard particles such as exhaust. Zero hides these draws. Emission simulation, rain and snowfall have separate controls |
| `--volume FRACTION` | 0–1. Default 0.7 | Master gain. Zero keeps the mixer running. `--no-audio` disables audio initialization |
| `--ai-script-interval N` | 1–5 ticks, default 5 | Vehicle sound-only VM rate; 1 selects Vanilla 50 Hz |
| `--ai-script-near METRES` | 0–65, default 0 | Optional range from listener within which vehicle sounds run at 50 Hz; zero disables the near zone |
| `--scenery-script-interval N` | 1–5 ticks, default 5 | Distant sound-only scenery VM rate; 1 selects Vanilla 50 Hz |
| `--scenery-script-near METRES` | 0–360, default 0 | Optional range from listener within which scenery sound scripts run at 50 Hz; zero disables the near zone |
| `--traffic-audio`, `--no-traffic-audio` | Enabled by default | Moving road vehicles, scheduled buses and trains. Pedestrians and the player bus have separate sources |
| `--scenery-audio`, `--no-scenery-audio` | Enabled by default | Sound emitters on map objects, including editor-only audio markers. Cabin and weather tracks are independent |

The interactive loop accounts for time spent processing inputs, rendering and presenting before deciding how much of the frame period is left. The limit uses a monotonic SDL clock in nanoseconds. The simulator advances in 20 ms ticks. Lowering the frame cap changes the number of fixed updates collected per frame. A sustained stall beyond the catch-up bound can slow simulated time. The [benchmark procedure](validation.md) should use the same camera, frame count and backend settings when comparing builds.

### Optional graphics effects

Automatic exposure starts at 100%. Turn it off when using vendor upscaling or frame generation. Other effects start off. Scenery level of detail defaults to Balanced (`--scenery-lod 2`). A strength of zero disables the effect. Shared passes run only when an enabled effect needs them. The HDR, cascaded shadows and SMAA controls use checkboxes with separate quality settings. Other graphics preferences can still be changed with the effects enabled. Apply these settings during a journey or preview them in a saved profile.

| Effect | CLI switch and range | Additional controls |
|---|---|---|
| HDR tone mapping | `--hdr` / `--no-hdr` | `--exposure EV` (-4 to 4 stops, default 0) |
| Cascaded shadows | `--cascades` / `--no-cascades` | `--cascade-extent M` (8?48 m, default 24) |
| Bloom | `--bloom N` (0?1) | `--bloom-threshold N` (0?4, default 0.8), `--bloom-radius PX` (1?16, default 4) |
| Surface wetness | `--surface-wetness N` (0?1) | Response to rain and the road wetness setting |
| Atmospheric scattering | `--scattering N` (0?1) | Directional sky and aerial scattering |
| Volumetric height fog | `--height-fog N` (0?1) | `--fog-height M` (5?100 m, default 30) |
| Enhanced snowfall | `--snow-effect N` (0?1) | `--snow-size N` (0.5?2, default 1) |
| SMAA | `--smaa` / `--no-smaa` | `--smaa-threshold N` (0.05?0.25, default 0.1), `--smaa-steps N` (4?32, default 16) |
| TAA | `--taa N` (0?0.95) | History sample weight |
| Ambient occlusion | `--ao N` (0?1) | `--ao-radius M` (0.25?5 m, default 1.5) |
| Screen-space wetness | `--screen-wetness N` (0?1) | `--reflection-range M` (4?40 m, default 18) |
| Dynamic screen-space GI | `--gi N` (0?1) | `--gi-radius M` (0.5?8 m, default 3) |
| Automatic exposure | `--auto-exposure N` (0 to 1, default 1) | `--exposure-speed N` (0.25?4 per second, default 1.5) |

See [the renderer details](rendering.md) for effect composition, support and the native resolve's precedence over vendor upscalers and frame generation.

### Diagnostic logging

Interactive desktop runs open a timestamped `openbus-<milliseconds>.log` file in the chosen user state directory (`$XDG_STATE_HOME/omsi-native` or `~/.local/state/omsi-native` on Linux, `%LOCALAPPDATA%/OpenBus/state/omsi-native` on Windows). Use `--log-file build/drive.log --log-level DEBUG` to select your own log location and level, including for headless or finite runs. The sink writes UNIX epoch milliseconds, severity, category and message to stderr and the file. INFO is the default threshold. WARN and ERROR select narrower output, while DEBUG includes diagnostic events. `--verbose` also selects DEBUG unless a log level is explicit. Files are appended only when empty or already OpenBus diagnostic logs.

### Next service

| Switch | Accepted values | What changes |
|---|---|---|
| `--range` | 80–1,200 m, default 1,000 | Tile streaming radius and visibility budget. It affects the set of loaded surfaces as well as rendering |
| `--cars` and `--walkers` | 0–500 each | Targets default to 100 moving cars and 24 walkers. Available path length and collision avoidance constrain actual counts |
| `--buses` | 0–100 | Nearby road services chosen from timetable data, default 20 |
| `--traffic-interval` | 1–2 | 1 = 50 Hz (default), 2 = 25 Hz civilian traffic with interpolated motion |
| `--traffic-model` | `vanilla` or `adaptive` (default) | **Traffic → Car following → Adaptive (IDM)** varies desired gaps, reaction and braking among civilian cars. Applies to the next drive. A restored journey uses its recorded model |
| `--seamless-traffic`, `--no-seamless-traffic` | On by default | **Traffic → Seamless car spawning** prefers distant placement away from the player’s nearby forward cone, safe longitudinal clearance and cruising speed. May reduce achieved car count when there are few eligible lanes |
| `--player-script-hz` | 25, 50 or 60, default 60 | Launch-only authored player frame rate while the native physics clock remains at 50 Hz. The legacy interval switch still selects 50 or 25 Hz |
| `--trains` | 0–16 | Command-line cap on concurrent trains, default 4. Each departure uses 4 to 16 cars |
| `--parking` | 0–1 | Occupancy fraction for usable parking markers |
| `--collisions`, `--no-collisions` | On or off | Solid-object, parked and traffic body tests during manual driving. AUTO bypasses them. Ground and road sampling always run |
| `--ticket-mode` | 0, 1 or 2 | Disable ticket purchases, enable easy sales or require advanced operation. See below |
| `--passenger-factor` | 0–500 percent | Scale requests for boarding. A value of 0 lets an empty bus run the timetable without new riders |
| `--map-demand`, `--no-map-demand` | On by default | Read the selected map's passenger-demand curve at the current time, or use 1 as the map factor |
| `--wear` | 0–4 | Script lifetime index. See [vehicle wear](vehicle.md#wear-setting) for the multipliers |

**Passenger demand** is evaluated before admission and capacity checks. The original control allowed percentages up to 200. The larger native range is useful for stress testing. Actual passenger counts depend on the stand, direction, time, seed, boarding state, remaining route and room. The host prints `passenger_factor`, `map_demand` and the current `demand_multiplier`. The last value is a snapshot. Each stop can have a different multiplier. For example, the Grundorf curve evaluated to 1.2 at 07:00 and approximately 0.68 at noon.

**Ticket selling** defaults to Easy. Off skips sales. In Easy, issue the requested ticket and the desk returns change. Advanced also requires correct change. AUTO serves customers in both modes. See [Ticketing](ticketing.md).

```sh
./omsi-linux --ticket-mode 2 --autodrive --camera cab
./omsi-linux --verify-trip --ticket-mode 0 --passenger-factor 0
./omsi-linux --headless --autodrive --frames 3100 --passenger-factor 150
./omsi-linux --headless --autodrive --frames 3100 --no-map-demand
```

Journeys from version 8 onward record the demand and sales policy alongside the other initial settings. Earlier saves use a flat map factor. Version 9 also records the solver interval. The AI Traffic tab offers Vanilla (50 Hz) and Interpolated (25 Hz), which trades more frequent AI decisions for lower CPU cost. Use the same timetable and map edits for a comparison. Display quality and sound gain have no role in selecting riders. See [native replay](architecture.md#version-9-records-in-order).

## Translation of installed records

The [original load routine](../recovered/index.html#0082f7d0) and [save routine](../recovered/index.html#0082cec0) identify the field names, value order and the presence-only switches. The [original settings form](../recovered/forms.html#Tform_options) supplies additional control names, captions and event wiring. Conversions below describe the Linux policy. A successful import does not imply identical GPU work, traffic population, or original engine limits.

| Original record | Native field | Interpretation |
|---|---|---|
| `[maxFPS]` | `max-fps` | Zero disables the added cap. Positive inputs use at least 5 and at most 500 |
| `[performance_realreflexions]` | `mirrors`, `mirror-interval` | `off` disables, `full` updates every frame and `economy` updates every two frames |
| `[performance_reflTexSize]` | `mirror-size` | Raise 2 to the integer exponent. Limit the resulting square side to 64–1,024 pixels |
| `[shadow_stencil]` | `shadows` | `on` or `off` requests the native shadow implementation |
| `[smokesystems]` | `particle-limit` | A disabled first value gives zero. Otherwise take the second value as the count limit. Other system flags have no equivalent in the profile |
| `[sound_vol_master]` | `volume` | Retain a fraction from zero to one |
| `[sound_ai]`, `[sound_scenery]` | `traffic-audio`, `scenery-audio` | Presence enables the matching group. When a master volume record exists, missing switches in that profile disable the corresponding groups |
| `[performance_minObjSize]` | `min-object-size` | Diameter-to-distance ratio, limited to the native supported range |
| `[performance_minObjSizeRefl]` | `min-mirror-object-size` | Independent reflection ratio |
| `[maxcomplexity]` | `max-complexity` | Maximum authored scenery level |
| `[performance_maxObjDist]` | `range` | Use metres, limited to the native streaming range |
| `[AIMaxCountRandom]` | `cars`, `walkers` | Use the first two counts as targets for moving road traffic and outdoor pedestrians. The remaining original classes have no separate native targets |
| `[AIMaxCountScheduled]` | `buses` | Bound road services to the native limit. A file that requests 1,000 yields 100. Rail has a distinct cap |
| `[AIMaxCountParked]` | `parking` | Convert the percentage to a fraction |
| `[no_collision]` | `collisions` | Presence disables solid contacts. In a profile containing ticket or wear settings, absence of this flag enables them. The original separate terrain, pedestrian and vehicle-to-vehicle suppression flags are skipped |
| `[wear_lifespan]` | `wear` | Vehicle lifetime index. Use the table in [the vehicle guide](vehicle.md#wear-setting) |
| `[ticketselling]` | `ticket-mode` | The original 0, 1 and 2 correspond to off, easy and advanced |
| `[AIPassFactor]` | `passenger-factor` | Integer percentage of normal demand |

One important difference concerns `--no-traffic`. It forces the four moving traffic targets to zero. It leaves passenger demand and parked markers alone. If you add a new explicit count after it, the later switch takes effect for that category.

Only the mapped controls are copied. Original personal records, prior map paths, language, radio addresses, aerial image URLs, weather station codes, input device identifiers and Windows-specific texture or stencil limits have their own semantics. The importer never opens these values. The inspection report names unsupported tags and omits their contents. The supplied installation had 30 option files plus the current settings. Each had 12–16 recognized source records. After conversion the observed streaming range ran from 300 to 1,200 m, frame caps from 30 to 200 and mirror sizes from 128 to 1,024. Treat high traffic and mirror settings as performance experiments on software rendering.

## Native file contract

A native profile is a small text file with a fixed first line. The extension for output is `.omsp`. Scalar settings use lowercase preference names. Values are finite numbers. Booleans are 0 or 1. The reader accepts blank lines and whole comment lines beginning with `#` after the signature. Native values must be in range. Duplicate names, unknown names, trailing fields, invalid powers of two and non-finite values fail. Missing fields take native defaults. The writer emits scalar fields in registry order, then `hud-layout N` and exactly N `hud-item` records. Each record stores the element kind, anchor (0 to 8), X and Y offsets, scale percentage, width, colour index, background percentage, visibility, free positioning, a quoted template and height. A non-default text style adds two integers after height, the text size (10 to 32) and alignment (0 left, 1 centre, 2 right). They must occur together. Omitting the pair gives size 17 and left alignment. Records without a height retain their original label and bar widths and use standard dimensions for grouped panels, including the square minimap. Templates accept up to 256 UTF-8 bytes on one line. A layout count of zero is an intentionally empty overlay. Older profiles without an overlay section load the standard layout. Profiles store zero handling values explicitly. The reader ignores retired trains entries. Keep a separate profile for builds that lack enabled response keys or text styles.

```text
OMSI_NATIVE_SETTINGS 1
max-fps 60
mirrors 1
mirror-size 256
shadows 1
particle-limit 1000
volume 0.4
traffic-audio 1
scenery-audio 1
range 350
cars 12
walkers 15
buses 5
parking 0.35
collisions 0
ticket-mode 1
map-demand 1
passenger-factor 100
wear 3
```

Settings files must be regular files of at most 256 KiB. The native writer checks the output against the content directory, timetable projects and unrelated existing files. The input cannot double as a trace, screenshot or logbook. Rewriting a native preferences file with the same output path is permitted. The writer uses a temporary sibling, synchronizes it and renames it into place. Run the inspection command by itself to export without opening a vehicle. During a normal drive, `--save-settings` is evaluated on a successful journey finish. The Ctrl + S action writes the preview immediately, including pending simulation settings.

## Porting and verification notes

- The [preference registry](../native/app/preferences.cpp) stores member pointers, numeric ranges, labels, adjustment steps and page assignment. The same validation applies to each file field and panel change. [Option parsing](../native/app/options.cpp) distinguishes explicit flags, including disabling flags. [Inspection](../native/app/inspect.cpp) resolves a selected profile before building a vehicle.
- [The panel](../native/app/settings_panel.cpp) keeps current, pending and editable state separate. [The host](../native/app/desktop.cpp) supplies the future values to the service chooser. [The presentation layer](../native/app/presentation.cpp) writes dimensions into each mirror description and limits submitted particles. Backend code should consume those descriptions directly.
- The native renderer must resize its mirror attachments when the dimensions change. When a texture key persists across sizes, caching the texture name alone is insufficient. Test repeated changes between 128 and 512 with more than one camera active and check color and depth target dimensions.
- [Host tests](../tests/app/core.cpp) use synthetic configurations, invalid profiles, explicit precedence and an unrelated file. [Input tests](../tests/app/controls.cpp) cover cancellation, staged traffic settings, live changes, restoring defaults and the fixed simulation frame. [Installed tests](../tests/app/installed.py) cover enumeration, conversion, export, muted groups, a pending advanced sale, zero demand and split replay.
