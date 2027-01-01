# Scene inspector and frame reports

The inspector shows what the simulation loaded, which items reached a frame and what remains if a category is hidden. You can inspect a paused ride, save a machine-readable report or use the same filters with an alternative renderer. Examples use the Linux launcher. On Windows use the desktop executable for the inspector or either build for a headless route audit.

## Open the inspector

Press **Ctrl + F9**, or open the desktop at the layer table.

```sh
./omsi-linux --sheet inspector
./omsi-linux --time 04:08:10 --schedule none --sheet inspector --camera cab
```

The second example keeps the player's bus free so another scheduled bus can run nearby. The top row shows the current category, simulation tick, civil time, number of hidden layers and highlighted record. An empty category is expected when a subsystem has no active items.

| Action | Keyboard | Pointer or controller |
| --- | --- | --- |
| Switch category | Left or Right, Tab or Shift + Tab | Select a category on the left, or use the horizontal direction pad |
| Select a row | Up or Down | Mouse wheel or vertical direction pad |
| Move nine rows | Page Up or Page Down | Footer arrows |
| Go to an endpoint | Home or End | Keyboard |
| Read more columns below the row | Left and right bracket keys | Detail arrows or shoulder buttons |
| Toggle a layer | Space or Enter on the first category | Click a layer, or press the south button |
| Restore all layers | R | Show all layers, or press the north button |
| Regenerate the current table | F5 | Reselect the category |
| Close | Escape or Ctrl + F9 | Close button or controller east button |

The view holds the simulation at the current tick. Use the lower pane to read complete fields without interpreting a clipped column as a shortened data value. The panel builds a category on demand and keeps the rows until a refresh, filter change or category change. This avoids traversing every loaded road and object on each UI redraw. Closing the panel keeps the visibility selection for the current desktop session. Reopen it and press **R** to undo the changes. **F9** alone controls the small render statistics display and **Shift + F9** controls [the timing chart](profiling.md).

### Check wheel contact

Select **Wheel contact** or start with `--sheet wheels`. The table lists each axle in script order, left then right, beginning at axle 0. Section 0 is the leading body. The row shows the sampled surface, signed spring travel, load in newtons, slip speed, elevation, horizontal position and upward normal. Negative travel usually indicates compression. An incomplete survey clears the rows so the previous road is never mistaken for current support.

## Audit a route

Run a fresh drive without a window and write a UTF-8 report outside the installation.

```sh
./omsi-linux --map Grundorf --match-trip --collisions --verify-trip \
  --route-audit build/grundorf.json
```

`--route-audit FILE.json` selects automatic driving unless you supply a `--drive` recording or `--demo`. Use `--frames N` for a fixed length. Omit it on AUTO to follow the service until parking or a guard stops the drive. Use a different file for each run. The writer protects unrelated files, the game directory and other session outputs. A route audit cannot resume a checkpoint or run inside a benchmark or menu.

Read `end_reason` first. It can be `parked`, `frame_limit`, `stalled`, `no_route` or `frozen`. The report uses the schema `openbus-route-audit/v1`. Check `served` against `expected`, then inspect `visits` for timings, run numbers and passenger exchanges. `guide_issues` lists unlocated stands and failed route segments. The summary also records wheel sample counts by source, maxima, impact and missing-surface counts and all five driving realism settings.

| Event | What to check |
| --- | --- |
| `missing_surface` | A wheel survey could not be completed. Inspect the tile, bridge level and surroundings. |
| `step_m` | A wheel changed height by more than 0.18 m plus 35% of its horizontal travel since the previous tick. |
| `right_minus_left_m` | The two patches of one axle differed in elevation by more than 0.45 m. |
| `travel_m` | Absolute spring travel exceeded 0.5 m. |
| `contact_mps` | Physical impact speed during manual driving. |
| `auto_overlap` | With `--collisions` or `--auto-clearance`, a separate sweep found a static object along the completed AUTO movement. AUTO still bypasses physical collision response. Moving traffic is excluded from this extra check. |

Each event combines consecutive ticks for one kind, section, wheel and object. `first` and `last` are inclusive. `peak` gives the tick of the largest absolute value, with the signed measurement, stop index, world XYZ and tile coordinates at that tick. Wheel numbers count individual left and right patches from zero. A value of −1 refers to the body. `tile` is null outside the map. At most 4,096 events are stored. Check `omitted_samples` before treating the list as complete.

These thresholds identify places to inspect. A banked road can trigger a warning on a valid route. To see the peak, repeat the same selection, conditions, seed and inputs on the desktop with `--frames N --capture build/peak.png --scene-report build/peak.json`, using the peak tick for N and `--autodrive` for an automatic service. Leave the audit and paused sheet switches off for the replay. The separate [trip verifier](architecture.md) can return exit code 2 for a failed service after the report is written.

## Compare two frames

Use `--capture-initial --capture build/initial.png` to capture the initial state before the first driving tick. Omit `--frames` or use `--frames 1`. This lets an active HUD, a paused editor preview and a hidden HUD use the same starting frame.

Use a directory outside the installed data. The examples use the existing build directory.

```sh
./omsi-linux --list-layers
./omsi-linux --inspect-frame --camera cab --frames 20 \
  --time 04:08:10 --schedule none --scene-report build/full.json
./omsi-linux --inspect-frame --camera cab --frames 20 \
  --time 04:08:10 --schedule none --hide services,drivers,mirrors \
  --scene-report build/filtered.json
```

The CPU path validates the frame and prepares visibility, ordering, shadow and mirror packets without opening a window. An SDL desktop run can produce the same report alongside an image and mixer data.

```sh
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy OPENBUS_VULKAN_SOFTWARE=1 \
  ./omsi-linux --hidden --camera cab --frames 20 --time 04:08:10 \
  --schedule none --scene-report build/rendered.json --capture build/rendered.png
```

For an exact comparison keep the window extent, game content, date, clock, vehicle, camera, seed and simulation steps identical. On a high-density display use the drawable dimensions reported by the host. Do a separate run with [the benchmark options](profiling.md) to measure costs. Formatting a full scene report allocates memory and traverses resources. It is excluded from benchmark mode.

`--scene-report` selects a finite run. A desktop invocation without an explicit frame count uses one tick. With `--headless` it enables frame inspection. A resumed CPU journey starts at the saved tick when no additional frame count is requested. A paused sheet consumes zero driving ticks. For predictable automated tests, set `--frames` explicitly and omit a sheet except when testing UI.

### Reading the layer counts

`Source` is the quantity after frame assembly and before diagnostic suppression. `Kept` is the quantity left for the planner. A layer can be enabled with zero kept items because the current camera, view distance, level of detail or parent layer removed them. Both counts precede frustum culling. A single draw can contain multiple materials and primitives, and a primitive can be submitted in several passes. Count draw calls from the plan, not by counting vehicles or meshes.

| Filter name | Unit and behavior |
| --- | --- |
| `terrain` | Draws for height grids and painted colour and detail |
| `roads` | Draws for ribbons and surface objects, including modeled junctions |
| `water` | Water mesh draws in the loaded tiles |
| `scenery` | Draws for static and animated props, buildings, signals, vegetation and applicable stand-ins |
| `parked` | Parked vehicle draws and their associated footprint records |
| `cars` | Ambient traffic draws, lights and footprint records |
| `pedestrians` | Walkers and people outside the passenger cabin, including their shadows |
| `services` | Nearby scheduled bus draws, including attached lights, footprints and their dependent visible drivers |
| `rail` | Rail models, additional visual pieces and attached lights |
| `player` | Head and trailer draws, dependent driver and passenger draws, mirrors, projected headlight beam and fare pieces. Cab picking is cleared while the model is hidden |
| `drivers` | Visible drivers, independent of the vehicle's own visibility setting |
| `passengers` | In-cabin passenger draws |
| `fare` | Loose ticket desk items in the player's cab |
| `other` | Untagged geometry, available to custom frame producers |
| `mirrors` | Secondary views. Removing them also removes sampled mirror target names |
| `shadows` | 0 or 1 for the directional shadow pass |
| `contacts` | Ground-contact shadow records, separate from the sun depth map |
| `lights` | Local light records after distance budgeting |
| `flares` | Camera-facing lamp sprites |
| `headlights` | 0 or 1 for the player headlight projection |
| `ground-lights` | Draws referencing a baked irradiance region |
| `particles` | Emitted particle records, subject to the particle budget |
| `precipitation` | 0 or 1 for visible precipitation. Wet-surface input retains the current wetness |
| `sky` | 0 or 1 for the sky background including stars and celestial bodies. Daylight and physical solar angle stay active |
| `fog` | 0 or 1 for nonzero distance haze |
| `textures` | Textured primitive references. Hiding it clears surface image and auxiliary material bindings and disables mirror targets. Generated image storage may remain allocated |

Multiple `--hide` arguments accumulate. Keys are case-sensitive. Empty tokens and unknown names fail. A hidden bus still drives, stops, makes sound and participates in collision tests. A hidden road still supports the vehicle. Presentation filters can isolate a drawing issue but cannot measure the full CPU time saved by removing a subsystem. They run after scene construction. A dedicated timing test should also examine scene preparation, the planner and actual graphics work.

## JSON contract

The first line is `{"schema":"omsi-native-scene/v1",`. The root has `schema`, `tick`, `hidden` and `tables`. The hidden list is a canonical comma-separated string in inspector order. Every table provides `columns`, `omitted` and `rows`. Column names are unique within a table. Row cells use native JSON numbers, strings, booleans or `null` for a non-finite value. The writer keeps up to 100,000 rows per table and reports any excess in `omitted`. A report over 128 MiB fails. Treat unknown fields as extensions and dispatch on the schema. Table order and mesh numbering are local to a report.

```python
import json
from pathlib import Path

scene = json.loads(Path("build/full.json").read_text(encoding="utf-8"))
assert scene["schema"] == "omsi-native-scene/v1"

def rows(key):
    table = scene["tables"][key]
    assert table["omitted"] == 0
    for row in table["rows"]:
        yield dict(zip(table["columns"], row, strict=True))

for layer in rows("layers"):
    if layer["kept"]:
        print(layer["layer"], layer["source"], layer["kept"])

totals = {r["measure"]: r["value"] for r in rows("summary")}
print("Main triangles", totals["triangles"])
print("Mirror triangles", totals["mirror_triangles"])
```

### Table reference

| Key | Interpretation |
| --- | --- |
| `layers` | Name, filter state, before and after counts and a short description. Counts apply to this snapshot |
| `wheels` | Last complete wheel survey in axle order. `support` is `road` for a triangle, `edge` for seam support, `terrain` for the height field or `other` for an unclassified source. Travel and elevation are metres, load is newtons and slip is m/s. |
| `summary` | Name/value/unit triples. Includes tick, dates, view, drawable extent, pass totals, indexed resources, pose cache, service model counts, physical state, passenger counts and script totals |
| `textures` | One row per path and role, with assignment count, storage class and known dimensions. File references are checked for existence. A present file can still fail decoding |
| `geometry` | One row per kept draw before visibility tests. Mesh numbers identify shared resources within this frame. Coordinates are the transformed local origin, not a bounding-box centre. `caster` indicates eligibility before the shadow distance test |
| `objects` | Loaded scenery object IDs, tile and parent, path, kind, world origin, signal and editor-only flag. Includes descriptors that yielded no renderable parts |
| `tiles` | Loaded map indexes, coordinates, filenames and the number of objects, paths, stop records, surface triangles, parked vehicles, substituted and unresolved resources |
| `paths` | Authored object, path index, tile, kind, width, matching traffic agents, signal, samples, polyline length, direction and spline flag. Occupancy counts match the local traffic records by object and path |
| `stops` | Station IDs, names, tile, world position, heading, side, demand parameters and service radius. These are loaded station definitions, independent of the player's current line |
| `vehicles` | Player, linked sections, nearby cars, scheduled buses, rail cars and parked bodies. Speed is m/s. The trailer row uses head speed. Unknown model paths are empty and unavailable dimensions are zero |
| `services` | Local scheduled road and rail actors. The delay field is empty for rail. IDs are live handles. Use [timetable search](duties.md) to select a departure from the command line |
| `people` | Walkers, waiting people and passenger positions. `world` denotes streamed world coordinates. Numeric sections denote local coordinates in the head (0) or a linked vehicle (1 onward). Unassigned seat and link fields are empty |
| `scripts` | Numeric locals and system inputs, ordered by name. String entries supply UTF-16 code-unit counts only. Script variable values are sampled after simulation, without running probes inside the VM |
| `audio` | Mixer presence and the native sound statistics, including loaded, missing, active and dropped sounds, sample storage, mixed frames, traffic, speech and ambient counts. The CPU-only path has a single `absent` row |
| `labels` | [Map text](actions.md#map-text) with object ID, one-based occurrence and total for each value, filename, tile coordinates and world position |
| `issues` | Map warnings, unavailable tiles, unhandled script operations, missing surface ticks, impacts and unavailable sound clips. A count describes its own row. Combining unrelated counts is not a measure of accuracy |

Texture storage is `generated` for an entry in the frame image map, `mirror` for an active reflection target, `file` or `missing` for an absolute file reference and `virtual` for a relative or procedural key. Width and height are reported for generated images and mirrors. Unknown dimensions are zero. A decoder or GPU upload error is reported separately by the active renderer. Image pixels, sound samples, private portrait data and numeric pointer addresses are excluded from the JSON. Content paths are relative to the selected installation where possible. Installed filenames, authored text and diagnostics can still be sensitive. Review reports before sharing.

The path must end in `.json`, be a regular singly linked destination outside the installation and not alias another session output or protected project file. The host creates a private temporary file, flushes it, then renames it into place. An existing nonempty file needs the scene report header. Choose a fresh output path to keep both reports.

## Implementation and checks

[Layer definitions](../native/render/layers.hpp) provide the keys. [The filter](../native/render/layers.cpp) removes items in a new frame and modifies private material overrides. It leaves the shared meshes and images intact. A `LayerScope` assigns provenance to items appended within a range. Nested scopes tag the driver separately from its bus, retaining an enclosing layer when the two must disappear together. Static landscape draws receive provenance at load time. An alternative renderer sees the filtered `Frame` directly. Honor `Environment::sky_enabled` when clearing a view, and use the same policy in all secondary views. The [frame contract](rendering.md) explains pass scheduling and material storage.

[Scene report generation](../native/app/scene_report.cpp) and [the inspector](../native/app/inspector_panel.cpp) share the table builders. [SDL events](../native/app/inspector_input.cpp) change the selection and visibility mask. Reporting on the desktop occurs after the current scene and UI have been assembled. The CPU path prepares the same geometry and validates the plan. Mixer and error rows can differ by configuration. Generated user interface image counts can differ when a panel uses a separate preview.

The [layer test](../tests/render/layers.cpp) verifies nested provenance, texture overrides, contact and mirror removal, repeated filtering and the empty scene. [The integrated report tests](../tests/app/reports.py) exercise an active service at 04:08:10 on Grundorf, compare 13 tables between CPU and offscreen desktop excluding audio and diagnostics, check output protection and verify identical driving journals with and without suppression. [The SDL harness](../tests/app/controls.cpp) visits every category, navigates the extra fields and verifies that restoring visibility returns the draw count to its original value.

In the analyzed executable, the [debug form](../recovered/forms.html#Tform_debugwin) exposes lists for sound at `007bef5c`, textures at `007befdc`, scenery objects at `007bf7ec`, humans at `007bfc64`, vehicles at `007c05e8`, tiles at `007c0908`, stations at `007c0b48` and AI totals at `007c0c30`. The two path-related bindings at `007c0904` and `007c0b44` have one-byte return bodies in this build. Inspect the private recovered functions before assuming that a visible label triggered a populated dialog. The native path inventory uses the Linux traffic graph. The inspector does not implement the original Windows switches for selectively skipping ODE phases, signal calculation or other simulation updates.
