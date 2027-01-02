# Native map editor

`omsi-editor` opens installed maps and edits road networks, terrain, ground layers, properties and independent scenery. Save a project outside the installation and open it with `omsi-native --project FILE` to drive it.

An `.obmap` captures the available primary tile layouts and reversible edits. Keep the source installation available for global settings, base terrain, asset definitions, textures, timetables and Chrono layers. A legacy `.omproject` stores only the journal. Opening the simulator without `--project` returns to the installed map.

## Build and start

The interactive editor uses the same SDL3 host boundary and graphics provider as the simulator. The command-line editor also builds with `OPENBUS_BUILD_DESKTOP=OFF`. [Build options and packages](../README.md) cover the shared dependencies. From the simulator root (`game/`), a desktop build can be started with the following commands.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --target omsi-editor omsi-native editor-test --parallel
ctest --test-dir build -R '^editor' --output-on-failure
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
mkdir -p "$HOME/OMSI-projects"
cd "$HOME/OMSI-projects"
```

In the examples below `EDITOR` and `HOST` are the two executables. Set them to your build paths or to their installed names.

```sh
EDITOR=/absolute/path/to/build/omsi-editor
HOST=/absolute/path/to/build/omsi-native
"$EDITOR" --help
"$EDITOR" --map Grundorf --new farm.omproject
```

Use **Save** or **Ctrl + S** in the editor. Then open the same file in the simulator or continue editing.

```sh
"$HOST" --project farm.omproject
"$EDITOR" --project farm.omproject
```

Pass `--game-dir DIR` to either command to override installation discovery. In a new session the default map is Grundorf. Opening a journal selects its recorded map. When supplying an explicit `--map` with a project, select the matching installed directory. `--spawn N` selects a zero-based entry point for the view. It leaves the recorded map and the simulator’s entry points unchanged.

`--new FILE` requires a new path outside the game directory, with its parent directory already present. A new desktop project stays in memory until saved. If no path was given, the first desktop save chooses a timestamped file under `$XDG_STATE_HOME/omsi-native` or `$HOME/.local/state/omsi-native` and prints the full path. New desktop saves default to `.obmap`. Choose `.omproject` explicitly for a small installation-relative journal.

To work without a window system, build the same executable in a separate directory.

```sh
cmake -S /absolute/path/to/source -B build-headless \
  -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-headless --target omsi-editor editor-test --parallel
build-headless/omsi-editor --headless --map Grundorf --command spawns
```

## Roads and OBMap projects

Open an existing map with `--map Grundorf`. Save it to convert it, or use the first command below for a batch conversion. Use a fresh output directory for each bake.

```sh
"$EDITOR" --headless --map Grundorf --new town.obmap
"$EDITOR" --project town.obmap
"$HOST" --project town.obmap
"$EDITOR" --headless --project town.obmap --bake TownExport
```

Choose **Roads** above the tool palette. Click the ground to place a spline or junction. Shift-click within 15 m of an existing spline to reshape it. Click **Browse** to search installed profiles or junctions. Use Tab or the wheel to reach the lower fields. Apply creates one undo step.

- **Spline** uses an SLI profile. Heading is clockwise from north. Positive radius turns right, negative turns left and zero goes straight. Start elevation is absolute. Rise is the total height change in metres. Start and end grades are percentages. The height curve passes through both elevations at the specified grades.
- **Handles** shows white endpoints and amber midpoints on the active tile. Drag an endpoint to move it while preserving the tangent at the opposite end. The wheel raises or lowers the moving end by 10 cm per notch. Without a height adjustment it snaps to another spline endpoint within 1 m in three dimensions. Drag the midpoint sideways to change curvature while keeping both ends fixed. The gold centre line and white lane guides preview the arc. Release to commit one undo step. Esc cancels. This changes one spline at a time. Check both ends with **Lanes** after editing a shared endpoint.
- **Generate** creates a flat, unmarked T-junction or crossroads. Click the centre, choose three or four arms, set the rotation and enter an approach length from 3 to 100 m. With a heading of zero, a T has west, east and south arms. The centre is a 16 m square. The approaches are 8 m wide with lane centres 2 m on either side. The elevation is the spline baseline. Keep the entire footprint on one tile. On slopes, turn on **Level ground** to flatten the terrain cells under the asphalt, including shared tile edges. This can move terrain-relative scenery nearby. The checkbox defaults to off. Undo restores terrain and roads together.
- The generator uses `Splines/Marcel/str_0spur_4m.sli` for asphalt and `Splines/Marcel/invis_street.sli` for traffic. It follows the map's driving side and creates each through or turning movement except U-turns. These pieces remain individual splines after baking. Undo removes the complete generation step. The generator does not split existing roads, lay out footpaths or install signals. Use **Lanes** and the normal spline tools to connect the open arms.
- **Junction** takes a fixed surface SCO with motor lanes. The model supplies its paths, turns and signal definitions. Use the scenery browser separately for visual props. Placing a junction does not create signal heads, timetable paths or new turn definitions.
- **Snap** aligns a spline start or junction lane end with a compatible motor lane on the active tile or its eight neighbours. The range is 0 to 50 metres including height. Zero disables snapping. An automatic miss leaves the requested placement unchanged. To require a match, enter the target object ID under **Join ID** and the zero-based target and local lane indices. The join moves the whole piece. Check the remaining ends after moving or reshaping it.
- **Lanes** opens the [lane editor](#lane-editor) for civilian traffic. The ordinary Roads overlay shows spline lanes in teal and object lanes in amber.

For batch authoring, the following commands operate on the active tile. Use forward slashes and quote paths containing spaces. For a specific join append `join ID TARGET_LANE LOCAL_LANE` after the snap distance and any required grades.

```text
roads
road FILE X Z Y HEADING LENGTH RADIUS RISE [SNAP [GRADE_IN GRADE_OUT]]
reshape ID X Z Y HEADING LENGTH RADIUS RISE [SNAP [GRADE_IN GRADE_OUT]]
junction FILE X Z Y HEADING [SNAP]
crossing X Z Y HEADING ARMS APPROACH [level]
optimise [tile|map] [apply]
lanes
lane ID PATH fwd|rev link TARGET PATH fwd|rev
lane ID PATH fwd|rev only TARGET PATH fwd|rev [TARGET PATH fwd|rev ...]
lane ID PATH fwd|rev speed KMH
lane ID PATH fwd|rev priority N
lane ID PATH fwd|rev close|open|auto|reset
reset-lanes
bake DIR
```

### Lane editor

Open **Roads > Lanes** or launch `omsi-editor --project town.obmap --lane-editor`. **Top view** helps distinguish nearby lanes. Each arrow represents a travel direction. Blue indicates automatic rules, amber indicates an edit and red indicates closure to civilian cars.

1. Click the line or arrow of an incoming lane. Its path turns gold. The numbered exits follow the actual traffic graph, including compatible junction arcs and connections to adjacent tiles. Use **Report** to search by object or path and select a row to focus that lane.
2. Click an exit on the map or in the list to toggle it. Solid green means allowed and dashed red means blocked. Shift-click an exit on the map to allow only that movement. Use **Auto exits** to restore automatic turns. The last available exit cannot be toggled off directly. **Close** removes that travel direction from civilian traffic.
3. Adjust the speed limit in 5 km/h steps or cycle priority between automatic, yield, normal and high. Priority affects the civilian conflict solver. Signals still apply. **Reset lane** clears the selected direction's edits. **Reset tile rules** clears the active tile in one undo step.
4. Click empty ground or press Esc to deselect. Use Ctrl-click to edit another tile. Save the project and drive it with `omsi-native --project town.obmap`.

For a missing turn, select the incoming lane and choose **Draw link**. Hover over a blue outbound lane to preview the curve. Click to create the link or press Esc to cancel. Both lanes must be open on the same tile, with endpoints 2 to 60 m apart and enough room for a turn. The editor checks the road surface under the curve before adding it. Build the deck first if the turn would cross bare ground.

Each link adds two editable one-way splines using `Splines/Marcel/invis_street.sli`. They bake as ordinary roads. Coincident endpoints can connect to other compatible lanes automatically. Check the numbered exits after drawing. Undo removes both parts together. Resetting rules leaves the road geometry in place.

After moving roads, check custom turns and reset them if the target has moved away. When a selected exit is missing, traffic cannot substitute a forbidden turn. Closing a lane does not edit timetables, pedestrian paths or scheduled vehicle routes.

For batch work, `lanes` reports object IDs, zero-based path slots and directions. For example, `lane 100 0 fwd only 101 2 rev` restricts forward traffic on path 0 of object 100 to the reverse direction of path 2 on object 101, provided those lanes connect. A speed of 0 restores the authored limit. Priority accepts 0 to 255 or -1 for automatic. The `auto` action restores automatic turns only. Use `reset` to clear all settings for the direction.

Custom lane rules are OpenBus project data. Reset them before baking to OMSI. Existing projects with no rules continue to use automatic routing.

### Review duplicate scenery

**Roads → Optimise map** scans the project without changing it. Each result lists the original ID to keep and the copy to hide. **Hide copies** applies the full scan in one undo step, including rows outside the current search filter. For one tile, use `optimise tile` followed by `optimise tile apply`. Save the project to retain the changes. Undo restores the copies. This pass can reduce redundant scenery draws where duplicates exist. It does not simplify meshes or change road topology.

The scan looks for independent, fixed scenery with the same resolved file, full transform and complexity on the same tile. It skips edited placements, labels, trees, repeated IDs, linked and functional objects, and several categories of animated or scripted model. Unavailable tiles, layouts with warnings and active Chrono overlays are skipped. Review the result on the service dates you use. Scenery hides are project-only and currently prevent baking.

**Bake map** copies the source map directory and emits edited OMSI layouts, new tiles and terrain heights. It checks the resulting layouts and grids before publishing. The output still needs the installed assets. Existing paths and destinations inside the installation are refused. Keep active scenery, paint, layer, link trimming, title, description and geographic origin edits in the project. Bake refuses those changes, linked map entries and modified text outside Windows-1252. The export does not rebuild lightmaps, timetables or Chrono data. Respect content licences when sharing a snapshot or bake.

## Using the viewport

The viewport opens 125 m from the focus point. A turquoise outline marks the editable tile. Up to eight neighbouring tiles show roads, buildings, water and other scenery. Hold **Ctrl** and point at any of the eight neighbouring tiles. The tooltip shows the coordinates and whether a left-click will switch to an existing tile or create a new one. Clicking focuses the chosen point and keeps the current camera angles and zoom. A new tile starts at the elevation of your previous focus and inherits shared edges. Press **Ctrl + Z** to undo creation. The compass points toward increasing Z and clicking it resets the view heading to north. The bottom bar shows tile coordinates or the terrain position below the pointer. The selected object’s identifier and the active tool parameters are shown on the left.

| Control | Result |
| --- | --- |
| W, A, S, D | Pan along the current view axes. Hold Shift for faster motion. |
| Middle drag | Pan in the ground plane. |
| Right drag | Orbit around the point of interest. Pitch is limited to 9 through 89.9 degrees. |
| Wheel | Adjust eye distance between 4 and 290 metres. |
| Ctrl + left-click | Switch to a neighbouring tile or create it in the project. This works with any editing tool selected. |
| Ctrl + arrow keys, or tile arrows | Change to a directly adjacent tile. The focus is projected to its nearest point on the new tile. |
| M | Open the map display name and description editor. |
| N | Create and centre a terrain tile. |
| O | Set the latitude, longitude and vertical offset of the local grid origin. A map with `[worldcoordinates]` already has a fixed grid. |
| Y or **Night** | Switch between the noon and 23:00 lighting previews. |
| Ctrl + F | Search every available tile by path, label or `#ID`. |
| V, Shift + V | Open the map survey with validation or file dependencies. |
| H, Shift + H | Edit the active ground layer or create a new one. |
| G | Toggle the 60-cell terrain grid. Every fifth line is stronger and the tile boundary is highlighted. |
| T | Alternate between a near-vertical north-up view and an oblique view. |
| 1 | Select an object by its visible triangles. Drag to move it. A click without a drag only selects. |
| 2 | Place the chosen model. Repeated clicks create separate objects. |
| 3 and 4 | Raise and lower by the selected vertical step. Dragging creates one continuous stroke. |
| 5 | Level terrain toward an absolute height. Shift-click in a height brush to sample that height. |
| 6 | Smooth elevations toward their surrounding mean. |
| 7 | Paint a map ground texture. Q and E cycle resolved layers. |
| 8 | Erase project paint to reveal the original ground. |
| Shift + wheel | Change the brush radius in one-metre increments. |
| B | Browse scenery. Click a row to preview it. Up and Down or Page Up and Page Down change the selection. Use the wheel or drag either scrollbar to browse. Confirm with the placement button or Enter. |
| Shift-click in Select or Ctrl + D | Reuse the selected model as a placement brush. |
| Q and E | Rotate selected or new scenery by 15 degrees, or 1 degree with Shift. |
| Page Up and Page Down | Raise or lower the placement by 0.25 metres, or 0.05 with Shift. |
| F | Centre the view on the selected object. |
| L | Edit a label. Up and Down change slots. Ctrl + Backspace clears the input. Enter applies the value. |
| Delete | Hide the current placement. The underlying installation stays unchanged. |
| Ctrl + Z, Ctrl + Shift + Z, Ctrl + Y | Undo, redo and redo respectively. |
| Ctrl + S | Save the project. The asterisk in the title indicates unsaved journal changes. |
| / or Enter | Open a command field using the same grammar as batch mode. Longer query results are printed to the terminal. |
| F1 or ? button | Show the shortcut reference. |
| Escape | Dismiss a dialog, cancel a drag, clear a selection, leave a brush or request exit, in that order. Closing a modified desktop workspace offers save, discard and cancel. |

### Browse scenery by folder or usage

Press **B** to open the scenery library. Choose a folder to see its SCO files and all models in its subfolders. The number next to a folder counts matching models below it. **Up** moves to its parent and **Root** returns to Sceneryobjects. Type to filter paths or filenames, including Unicode names. Clear the search with the small **x** or Ctrl + Backspace. The wheel scrolls the list beneath the pointer without changing the selected preview. Drag a scrollbar or click its track to jump through long lists.

| Filter | What appears |
| --- | --- |
| Library | Installed scenery in the selected folder tree. Tile badges show how many copies are already on the active tile. |
| Used on map | Models placed anywhere in the current project. Map badges count placements across the map. |
| Used on tile | Models on the active tile, with placement counts. |

Narrow windows use **Map** and **Tile** for the usage filters. Changing filters keeps the folder and search. The first map request scans the current project in the background. Progress and skipped tiles appear at the bottom. Editing the project invalidates the counts. The scan uses the editor's base layout with project changes, including placed and hidden models. It counts resolved SCO placements, including repeated objects, and excludes spline definitions and unavailable files.

On selection the editor verifies the model's role and that usable geometry is available. For a sign, try a spare text slot only when the source model declares a corresponding text texture. The editor preserves label slots even when the mesh has no matching display.

### Inspect a model before placing it

```sh
build/omsi-editor --map Grundorf --browse "Trees_MC/Tree_Small_08.sco"
build/omsi-editor --map Grundorf --browse "Buildings_MC"
```

The [preview stage](../native/editor/preview.cpp) isolates the highlighted model over a neutral floor. Use a right drag to orbit, Left and Right to turn in 15-degree steps and Shift + wheel to zoom. The two rotation buttons turn by 30 degrees. **Night** or **Day** changes the preview lighting. These controls leave the map camera and placement yaw intact. With `--no-ui` the preview fills the drawable area.

The displayed dimensions are width, height and depth in metres, measured after applying the source transforms. The triangle count excludes the stage. The camera projects the eight corners of this bounding box against the remaining screen area beside the browser. It keeps a near and far plane proportional to model size. The floor is a scale-dependent aid, with the visible model’s minimum Y on the floor. Actual placement uses the source origin, which can differ from this visual base.

**Installed model** uses the visible parts of the supplied mesh. **Partial source model** means at least one requested part failed. **Native substitute** uses original procedural geometry where a supported category has no visible parts. **Use as prop** places a visual copy of a road or path-bearing SCO. It has no driving surface, collision, lane connections or traffic logic. You can move, rotate, hide and undo the copy. This does not edit any existing road or create a spline. **View only** covers protected helpers, stops, parking or service markers, signal heads and models without usable geometry. Choosing a model checks its eligibility again. The browser releases geometry from the previous preview when the selection changes. The placement brush then shows a tinted copy in the map before a click.

### Night lighting

```sh
build/omsi-editor --map Grundorf --spawn 3 --command 'preview night'
```

The preview uses 1 June 1992, with fixed weather. It samples the model’s night schedule, switched variables, material images and eligible flare attachments. At night the editor calculates the [ground light field](assets.md#ground-lightmap-reconstruction) from the active project in memory. A change to a lamp becomes visible on release of the drag and is reversed by Undo. Ground surfaces sample the central tile’s field out to the eight neighbouring margins. The preview uses up to 20 of the nearest local point lights from the displayed tiles. The survey compares stored images separately. In the simulator an unmodified tile normally uses the stored raster. A modified lamp on the tile or a streamed neighbour invalidates it for the current project.

## Map properties and new terrain

Select the map name in the header or press **M**. Each description line has its own field. **Add line** inserts a blank line below the selected field. **Remove** removes a description line. Up, Down, Tab, Shift + Tab and the wheel navigate long descriptions. Click a field to edit it, use Ctrl + Backspace to clear it and Ctrl + V to paste a single line. **Apply** or Enter commits the display name and all changed lines as one undoable step. Escape discards the draft. Invalid entries leave the dialog open for correction.

The title appears in the editor header, the drive setup map row and the host's start report. Use `omsi-native --project FILE --list` to see the title and complete description with the original entry points. The map folder, internal name and service, timetable, depot and vehicle lookups retain their original identity. There is no filesystem rename. The description can contain empty lines and literal square brackets.

**New tile** or **N** offers an unoccupied coordinate near the current tile and the physical height at the focus point. Change X, Z and the initial height as needed. The operation appends an in-memory terrain grid without changing any previous tile or entry index. The editor moves to its centre. A fresh tile supports elevation brushes, texture painting, independent scenery, object labels and vehicle contact. Its road, signal, water, lightmap and path lists start empty. Use `--place` to start directly there. This operation extends an installed map and requires a loaded source map.

Here is a reproducible example for the tested Grundorf layout. Check `tiles` and `layers` first on other editions. The example uses a vacant coordinate and two existing ground layers. The new layer therefore receives index 2.

```sh
"$EDITOR" --headless --map Grundorf --new field.omproject --batch - <<'END'
newtile 2 1 8
title "Brookfield · Süd"
description "An added piece of ground." "An original project."
layer add "Texture/str_asphdrk.bmp" "Texture/noise_low.bmp" 18 4 256
paint 2 150 150 36
add "Sceneryobjects/Trees_MC/Tree_Small_08.sco" 165 161
sample 150 150
layers
END

"$EDITOR" --project field.omproject --command "tile 2 1"
"$HOST" --project field.omproject --list
"$HOST" --project field.omproject --list-tiles
"$HOST" --project field.omproject --place 2 1 150 150 0 --schedule none --no-traffic
```

The grid receives the initial height in the interior. [Edge initialization](../native/editor/additions.cpp) imports each available shared vertex from the neighbour as it stood when the tile was added, including earlier brush changes. West, east, south and north have priority in that order for conflicting corner samples. Diagonal-only neighbours follow in southwest, northwest, southeast, northeast order. Unshared edges stay at the requested height. If the chosen elevation differs sharply from a neighbour, smooth the first few rows before driving across the edge. Subsequent seam edits change all owners as usual. Undoing the tile creation while focused there returns to the first available tile.

`MapTile::generated` is true on the new records. The labels `project_tile_TX_TZ.map` shown by `--list-tiles` are identifiers. The [loader](../native/world/loader.cpp) never tries to open a correspondingly named map, terrain, water, lightmap or road file. `MapTile::available()` includes these tiles. Code that specifically needs an installed terrain path can continue to test `terrain.empty()`. `TerrainMap::append_grid` rejects occupied coordinates and nonfinite samples. The width is 300 m on a conventional map. On a projected map it uses the same row-width formula as the authored tiles. The projection meridian of the installed content remains unchanged.

## Ground layer definitions

Choose **Paint** and use Q or E to cycle layers. **Edit layer** or **H** changes the selected slot. **Add layer** or **Shift + H** appends one. The first slot supplies the map-wide base when there was no layer before. Each later slot needs a coverage mask or paint to appear. **Browse** opens the texture library with live filtering, an image preview and the installation-relative path. Escape returns to the draft. Applying a layer activates the paint brush with that slot selected.

| Field | Interpretation |
| --- | --- |
| Main image | A regular, readable installation-relative BMP, DDS, TGA, PNG, JPG or JPEG. PNG and JPEG require the corresponding libraries in the build. |
| Detail image | Optional second texture. Leave empty to use only the main image. |
| Main repeats | Integer from 0 to 255. A value of 18 maps 18 texture periods across the tile in each axis. A value of 0 samples a constant coordinate. |
| Detail repeats | Independent integer from 0 to 255, with the same convention. |
| Mask pixels | Side length of the new painted coverage mask. Choose 64, 128, 256, 512 or 1024. This setting leaves the image dimensions and any installed DDS mask unchanged. |

The browser searches `Texture/` and its subfolders. You can enter other installation-relative paths directly, for example a texture in a spline or scenery folder. Use forward slashes and quote spaces. Absolute paths, parent traversal, unsupported extensions and references outside the content root are rejected. The editor asks the [native image decoder](../native/assets/library.cpp) to read both images before accepting a change. A journal stores only the canonical relative paths.

```sh
"$EDITOR" --project field.omproject --headless \
  --command 'textures "sand"' --command layers
"$EDITOR" --project field.omproject --headless \
  --command 'layer set 2 "Texture/Sand.bmp" "" 36 1 128' --save
```

Changing a layer changes every use of its slot. The original installed alpha map and all brush coverage survive the change. To limit a new texture to one area, add a fresh slot and paint there. The editor validates each paint reference against the texture at that point in history. It then uses the active slot definition to render the result. Undoing a replacement restores the earlier texture, detail, repeats and output mask size. The layer list is shared across tiles. An occupied slot retains its number so later installed masks keep their associations.

### Recovered data and native choices

[Map properties](../recovered/forms.html#TForm_MapProp) has a single-line edit and a memo with [accept and cancel handlers](../recovered/src/unit_edit_mapprop/TForm_MapProp.c#L3). The [map metadata reader](../recovered/src/mc_mapclass/TMap.c#L4472) and [writer](../recovered/src/mc_mapclass/TMap.c#L6597) distinguish `[friendlyname]` and `[description]`. The native dialog uses those two fields. The sidecar and the in-memory tile construction are Linux implementation choices.

[Ground layer controls](../recovered/forms.html#TForm_EditGroundLayer) include [two image chooser events](../recovered/src/mc_Form_EditGroundLayer/TForm_EditGroundLayer.c#L3). The [source reader](../recovered/src/mc_mapclass/TMap.c#L4885) and [writer](../recovered/src/mc_mapclass/TMap.c#L6708) establish the five `[groundtex]` values in order. These are the primary image, detail image, resolution byte, main repeats and detail repeats. The [texture matrix calculation](../recovered/src/mc_mapclass/TMap.c#L3589) uses the independent repeat counts. Inspection of local DDS header dimensions associates resolution bytes 7, 8 and 9 in Berlin-Spandau with 128, 256 and 512 pixels. The native loader exposes `world::GroundLayer::resolution_log2`. The editor presents `2^resolution_log2` as a pixel count for exponents 6 through 10. It uses 512 pixels for painting layers with other declarations, including the usual unmasked base with value 0.

## Batch editing

Use `--headless` to execute a deterministic sequence without SDL. Combine `--command TEXT` and `--batch FILE` freely. The options execute in the order supplied. `--batch -` reads standard input. Each nonempty line holds one command. Leading whitespace and full-line comments beginning with `#` are ignored. Use double quotes for spaces in names. Inside a quoted argument use `\"` and `\\` for a literal quote and backslash. Asset paths are relative to the installation and use forward slashes. The editor accepts UTF-8 labels and reports the failing line if a batch command is invalid.

A headless `--new FILE` saves automatically after successful commands. When opening an existing project, headless changes are a preview unless `--save` is supplied. A failed batch exits before the save step. To trial a change from scratch omit both `--new` and `--save`. Interactive command options also run before the window opens. Use `--save` to commit them immediately.

Inspect your version of a map before using an object ID or a layer number.

```sh
"$EDITOR" --headless --map Grundorf \
  --command spawns --command layers --command 'objects Tree_Small_08'
```

The following example targets the Grundorf installation used for testing. Its first entry is on tile 1,2. Layer 0 references grass and 1 references cobbles. The new tree and small painted area are independent of the service paths. Choose an unused project filename for each new run.

```sh
"$EDITOR" --headless --map Grundorf --new bank.omproject --batch - <<'END'
tile 1 2
sample 215 150
raise 215 150 12 0.75
sample 215 150
paint 1 215 150 6 0.75
add "Sceneryobjects/Trees_MC/Tree_Small_08.sco" 218 152
select 118
move 191 141 0 27
history
END
"$EDITOR" --headless --project bank.omproject --command undo --command status
"$EDITOR" --headless --project bank.omproject --command 'sample 215 150'
"$HOST" --project bank.omproject --headless --inspect-frame --frames 2
```

The first sample reads 9 m and the second reads 9.75 m. The undo in the second command is deliberately left unsaved. To keep it, run that command with `--save`. The redo branch persists in the file.

### Command reference

The horizontal coordinate pair is always X then Z, in metres relative to the selected tile. Lift is a vertical offset in metres. Positive yaw rotates clockwise from +Z toward +X. All user-facing indices are decimal. An argument in brackets is optional.

| Command | Meaning |
| --- | --- |
| `status` | Map, tile, focus, undo and redo counts, active vertex and placement keys, paint stroke count, dirty state, new tile count and layer count. |
| `history` | Numbered edit groups. An asterisk marks applied groups and a dash marks the redo branch. |
| `preview day`, `preview night` | Choose desktop lighting without changing the journal. |
| `origin` | Show the local geographic reference or indicate an existing world grid. |
| `origin LAT LON [HEIGHT]`, `origin clear` | Set a reference in degrees north, degrees east and metres, or clear it. |
| `geo [X Z [Y]]` | Convert the focus or an explicit source position. Without Y, sample terrain elevation. |
| `locate LAT LON [ELEVATION]` | Convert back and focus when the source terrain exists. |
| `coverage [tile/map]` | Report projected bounds and height ranges. The default is the full map. |
| `profile WORLD_X WORLD_Z` | Sample a projected tile at 61 × 61 terrain vertices. |
| `properties` | Display name and all description lines in command form. |
| `title "Name"` | Set the map display name. |
| `description ["Line one" "Line two" ...]` | Replace all description lines. With no arguments, clear the description. |
| `newtile TX TZ HEIGHT` | Append a virtual terrain tile and focus on its centre. |
| `tiles`, `spawns` | Tile coordinates, names, widths, terrain availability and generated status, or the entry-point list. |
| `tile TX TZ` | Choose the first available tile at that map grid coordinate and centre the view on it. Negative coordinates are supported. |
| `spawn INDEX` | Choose the tile and focus of an entry point. |
| `focus X Z` | Set the desktop point of interest. |
| `sample X Z` | Print interpolated physical elevation and upward normal. |
| `vertex COL ROW HEIGHT` | Set a vertex in the inclusive integer range 0 through 60. Updates seam neighbours where present. |
| `raise X Z RADIUS METRES` | Positive values raise and negative values lower. |
| `level X Z RADIUS HEIGHT` | Blend the brush footprint toward the specified absolute elevation. |
| `smooth X Z RADIUS STRENGTH` | Blend toward neighbouring elevations with a strength above zero and at most one. |
| `textures ["filter"]` | List up to 250 matching installation-relative Texture paths. |
| `layers` | Show zero-based layer indices, main and detail paths, repeats, resolution exponent and mask side length. |
| `layer add "MAIN" "DETAIL" REPEATS DETAIL_REPEATS [PIXELS]` | Append a texture pair. The default output mask width is 512 pixels. Use `""` to omit detail. |
| `layer set INDEX "MAIN" "DETAIL" REPEATS DETAIL_REPEATS [PIXELS]` | Replace a texture pair. Omitting the size preserves that slot’s paint mask dimension. |
| `paint INDEX X Z RADIUS [OPACITY]` | Paint one of the installed or project-defined ground layers with opacity above zero through one. Default opacity is one. |
| `erase X Z RADIUS [OPACITY]` | Attenuate all painted layers in the region. Full opacity in the core restores the source surface. |
| `assets ["filter"]` | List up to 250 matching scenery paths. The desktop browser searches a larger catalogue. |
| `objects ["filter"]` | Current visible placement list with IDs, repetition numbers, positions and source filenames. Also prints project conflict warnings. |
| `find "text"`, `find "#ID"` | Search the full map by case-insensitive path or label, or use an exact decimal ID. |
| `validate [tile/map]` | Check tile loads, terrain edges, duplicate IDs and unresolved placement links. |
| `seams [tile/map]` | Preview [terrain seam corrections](#terrain-seam-corrections) over one millimetre. |
| `stitch [tile/map]` | Apply the proposed terrain corrections to the journal in one undoable step. |
| `links [tile/map]` | Locate [dangling spline references](#spline-predecessors-and-successors) over every base and Chrono declaration. |
| `trim-links [tile/map]` | Clear only verified dangling spline references in one reversible step. |
| `tracks [tile/map]` | Check [timetable path continuity](#timetable-path-continuity) and locate the source of each gap. |
| `dependencies [tile/map] ["filter"]` | List references to layouts, terrain, models, meshes, layers and images. |
| `lightmaps [tile/map]` | Reconstruct static lighting in memory, compare available source rasters and report differences. |
| `palette "PATH.sco"` | Select a model for the desktop placement tool. |
| `add "PATH.sco" X Z [LIFT [YAW]]` | Insert a terrain-relative reference and select it. Defaults to zero lift and zero yaw. |
| `select ID [REPETITION]` | Find an independent placement on the active tile. Default repetition is zero. A previously hidden project placement can be selected by its original key. |
| `move X Z [LIFT [YAW]]` | Change the selected location. Omitted lift and yaw retain their previous values. |
| `turn DEGREES`, `lift METRES` | Add to the current yaw or height offset. |
| `label SLOT "text"` | Override a zero-based label. Empty text clears that slot. |
| `hide`, `show` | Suppress or restore the selected object. |
| `undo`, `redo` | Step through history and clear the current selection. The next new edit after an undo replaces the pending redo branch. |
| `help` | Print the grammar. |

## Map survey

Open **Survey** or press **V**. **Seams** previews edge repairs, **Tracks** checks timetable paths and **Links** checks spline predecessors and successors. **Check** scans the map, **Files** inventories resources, **Lighting** compares terrain lightmaps, **Search** opens a placement query and **Coverage** opens a geographic report. For a local grid, enter an origin first. To start on a particular result use a quoted desktop command.

```sh
build/omsi-editor --map Grundorf --report 'find "#118"'
build/omsi-editor --map Grundorf --report 'lightmaps map'
build/omsi-editor --map Berlin-Spandau --report 'validate map'
```

Use the filter field, arrows and Page Up or Down. Enter inspects the selected row. A result with an object ID and position centres the map and attempts to select that occurrence. An attached or helper object can still be located when direct edits are unavailable. A spline goes to its start, a terrain seam to the largest height mismatch and a general tile record to its centre. A scenery dependency opens the model browser. File paths, labels and diagnostic strings are displayed as data and never interpreted as editor commands.

The interactive list retains up to 8,192 records or 2 MiB plus the totals. The full transcript also goes to standard output. Large surveys run synchronously. For automated checks use the CLI. A failed tile is reported and other tiles continue. A failed command such as an invalid search or malformed argument stops the batch. Inspect the counters even when the process exits successfully. The following commands default to the current tile except `find`, which searches the entire map. Write either `tile` or `map` for the optional scope.

```sh
build/omsi-editor --headless --map Grundorf --batch - <<'EOF'
validate map
find "#118"
find "Tree_Small_08"
dependencies map "Tree_Small_08"
lightmaps map
EOF
```

[The survey implementation](../native/editor/survey.cpp) calls the same loader and project replay as the viewport. Its counts are for the resulting placements, including helper markers and repeated attachments. The loader can omit references to absent definitions. These omissions appear among the diagnostics. Hidden project objects are absent from the inventory. Generated tiles are included without expecting a layout or terrain file on disk.

| Check | Interpretation |
| --- | --- |
| `validate` | Compare neighbouring 61-sample edges. A mismatch over 0.02 m reports the edge, the worst vertex and the absolute distance. The threshold is an editor choice. A whole-map pass checks each pair once. |
| ID checks | Register nonzero spline IDs and the first occurrence of each placement series. Report repeated IDs and placement parents or variable parents absent from the inspected set. A tile-only check can report a parent that exists elsewhere. |
| `find` | Match case-insensitive substrings in the resolved scenery or spline path and placement labels. A leading `#` requests a decimal ID, with no substring matching. Repetition indices are printed separately. |
| `dependencies` | Group installation-relative paths by role and state. A mesh or model texture counts once per referencing model placement, including references from its other LODs. Other rows count references such as layer slots or road materials. An optional filter restricts printed paths. The totals still describe the complete inventory. |
| Availability | `available` means resolved. Meshes also pass the ordinary mesh reader. `missing` is an unresolved authored name, `unreadable` a present mesh rejected by the reader. These can include protected meshes that are deliberately skipped. Image paths are resolved without decoding every image. |
| `lightmaps` | Gather the active project’s map emitters in each tile and neighbouring tiles, rebuild the RGB field and compare the central 85 × 85 pixels to a stored 256 × 256 bitmap. Report changed byte counts and summed absolute difference per tile. Missing and different-sized images are counted separately from comparable source images. |

The inventory includes terrain, map layouts, lightmaps, water, layer images, masks, scenery, resolved collision files, splines, road materials, eligible scenery meshes and model texture bindings. It does not recurse through arbitrary scripts, AI lists, vehicle selections or every possible runtime text texture. The inspector discards model geometry between unique definitions. A survey exceeding 500,000 distinct resources, four million ID entries or one million collected lamps stops or reports the affected tile. Individual bakes also obey the [asset reader’s limits](assets.md#ground-lightmap-reconstruction).

### Terrain seam corrections

Choose **Seams** to preview the entire map. Each result reports a tile, the neighbouring donor for the greatest height difference on that edge, the grid vertex, gap in metres and number of affected samples. Press Enter to inspect it. The **Stitch map** button applies the full report in one step. Filtering the report only changes the visible rows. Use Ctrl + Z to undo. The button is absent when no samples require a change. To restrict the scope, use `seams tile` and `stitch tile` on the active tile. This changes only that tile's owned east and north edges. The map-wide action also visits the tiles to its south and west.

```sh
build/omsi-editor --headless --map Berlin-Spandau --batch - <<'EOF'
seams map
stitch map
validate map
undo
seams map
EOF
```

[The original whole-map routine](../recovered/src/mc_form_dowithwholemap/Tform_dowithwholemap.c#L425) tests a strict height gap. Ghidra's memory reader gives the 80-bit extended value 0.001 at `0081d0ac`. This one-millimetre threshold is tighter than the 2 cm threshold used in the quick validation summary. For each tile, copy column 0 from the tile to its east to column 60 for rows 0 through 59. Then copy row 0 from the tile to its north to row 60 for columns 0 through 59. The northeast corner takes the northeast neighbour's vertex (0, 0). The code uses grid indices even when adjacent world tile widths differ.

[The native implementation](../native/editor/seams.cpp) also handles an incomplete corner. When the northeast owner of a shared vertex is absent, all copies agree on the first available tile in southeast, northwest, southwest order. The `fallback` count distinguishes this extension. Missing grids remain missing. The first declaration of a coordinate owns edits. The editor leaves duplicate declarations alone and reports them. All copies use one immutable view of the starting terrain. The journal preserves each copied height and its unmodified donor as ordinary guarded vertex records. Editing a donor in the installation later makes a stale journal fail its source check. The operation keeps history unchanged if there is no work. Existing journal limits apply to the entire edit including donor records.

The supplied Berlin map yielded 1,365 corrections on 92 tiles, including six fallback samples. The largest gap was 7.17825 m. The step used 2,710 distinct journal vertices including guards and left zero edge mismatches. Placement and spline counts stayed the same. No changes were needed on Grundorf. These checks used an in-memory project. Add `--new PATH.omproject` or `--project PATH.omproject --save` to keep the edit and omit `undo`.

### Spline predecessors and successors

Choose **Links** to review unresolved references. Use Enter to inspect a spline start. **Clear links** records one undoable edit for the complete report scope. Filtering only changes the rows on screen. A CLI session can focus on a single tile or use `links map` for the complete survey.

```sh
build/omsi-editor --headless --map Berlin-Spandau --batch - <<'EOF'
tile 2387 11287
links tile
trim-links tile
links map
status
EOF
```

The [original validation loop](../recovered/src/mc_form_dowithwholemap/Tform_dowithwholemap.c#L1053) calls the map's file-spline ID lookup. Its parent and child are `TFileSpline.prevIDCode` and `nextIDCode` at offsets `0x2c` and `0x28`. The [field table](../recovered/metadata/fields.tsv) and [file parser](../native/world/parse.cpp) distinguish these values from object attachments, repetition ordinals and variable parents. Clearing an invalid predecessor or successor sets just that field to zero. It leaves the spline geometry, path slots, placement IDs and timetable untouched.

[The audit](../native/editor/spline_audit.cpp) reads base layouts across the complete map, even for a tile-only edit. It also collects every spline added by a Chrono layout, including inactive layers. References to an existing ID are retained. An ambiguous owning ID, a potentially valid calendar reference or an owner redefined by a calendar layer is protected. Only the primary declaration of an available tile can be edited. A tile missing both its terrain and layout contributes to `unavailable`. A layout that exists without a grid can still contribute known IDs. Missing or unreadable layouts with declared terrain stop the edit. The scan accepts up to one million base splines, a million calendar IDs and 100,000 calendar layouts.

The local Berlin-Spandau base has a dangling next ID 3216928 on spline 3219751. The command above reported one edit and no remaining invalid splines. London had seven dangling links over 53,066 splines. Grundorf had none. Attachment 627931 on Berlin-Spandau is a separate placement issue outside this operation.

### Timetable path continuity

Select **Tracks** in the report or use `tracks map`. The [recovered track check](../recovered/src/mc_timetable/TTimeTableMan.c#L16383) distinguishes absent paths from failed connections and considers previous, next and grouped paths. The [native survey](../native/editor/tracks.cpp) checks every reachable entry, including ones after an earlier error. It reads base TTData, ordinary `.ttr` track files and the first station link for each ordered pair of stop IDs in `StnLinks.cfg`. Calendar-specific schedules and external timetable projects are outside this map-editor view.

The lookup key is the tile ordinal, object ID and zero-based path slot. Only referenced tiles are loaded. Their endpoints and horizontal tangents are retained in a common metre frame. `tracks tile` also inspects neighbours immediately before and after references on the selected tile, so a crossing at the edge can be checked. Rail paths participate alongside roads. For a missing slot the report can jump to the centre of a known tile. Disconnected rows jump to the beginning of the path and give the previous object ID and closest horizontal endpoint gap. An invalid tile index has no location.

A connection requires matching path kinds, horizontal separation at most 3 m and height difference at most 1.5 m. Opposing outward endpoint directions must permit a turn below 120°. Both ends are considered, so this test reports physical continuity independently of driving direction. A transition between slots of the same spline is allowed when their direction, path kind and sample count match and corresponding ends are within 6 m. These are geometric approximations based on [the native timetable editor](../native/timetable/tracks.cpp) and [route binder](../native/app/route.cpp). Driving may still resolve an obsolete slot through a bounded repair within a junction. The survey preserves the originally stored sequence. It does not modify the timetable, infer legal routes or force the host to use a repaired path.

Empty and malformed sources are counted separately. A survey accepts at most 100,000 chains, a million entries overall and 100,000 entries per chain. In the local base data all 188 Grundorf entries resolved across three tracks and 14 links. Berlin-Spandau resolved 4,722 entries across 18 tracks and 322 effective links. Twenty-one physically disconnected pairs were flagged, several on object 3215067. The counts describe the supplied timetable versions.

### Measured source-map results

The unmodified local installation yielded the following results. Other releases and installed add-ons may differ.

| Quantity | Grundorf | Berlin-Spandau |
| --- | ---: | ---: |
| Available tiles | 19 | 329 |
| Terrain records without a grid | 0 | 40 |
| Loaded placements | 1,196 | 40,757 |
| Splines | 60 | 2,486 |
| Duplicate IDs or unresolved parent links | 0 | 0 |
| Edges differing by more than 2 cm | 0 | 28 |
| Resolved emitter count | 116 | 4,127 |
| Comparable lightmaps | 19 | 279 |
| Equal RGB components / compared | 411,825 / 411,825 | 5,991,415 / 6,047,325 |
| Mean absolute byte difference on active components | 0 | 0.363 |

The Berlin run also reported a missing spline for attachment 627931 on tile 2394,11275. The report preserves this finding. It does not remove links or merge terrain automatically. These diagnostics cover a subset of [the original whole-map form](../recovered/src/mc_form_dowithwholemap/Tform_dowithwholemap.c#L653). The original ID list at [`0081b36c`](../recovered/src/mc_form_dowithwholemap/Tform_dowithwholemap.c#L285) uses a bit array. The native survey uses a sparse table keyed by the full unsigned ID, which also accommodates project-generated IDs near `0xff000001`.

## Geographic conversion

An ordinary 300 m grid can be assigned a geographic reference in the project. Press **O** or choose **Origin** from the survey. Latitude is positive north, longitude positive east, elevation positive upwards. These inputs describe the southwest corner of source tile 0,0 at horizontal offsets 0,0. The third field adds a vertical offset to absolute terrain elevations in this projection. A map that already declares `[worldcoordinates]` reads its native row-dependent widths automatically. The editor rejects an additional origin in that case.

This example uses an illustrative geographic location for the fictional Grundorf grid. It is a demonstration of the conversion.

```sh
build/omsi-editor --headless --map Grundorf --batch - <<'EOF'
origin 52.525 13.405 12
geo 0 0
locate 52.525 13.405
coverage map
profile 2440 11276
EOF
```

The example prints a world tile width of 372.061340 m at the origin row. The local origin falls on world tile 2440,11276 at about 113.768 m east and 233.115 m north from its southwest corner. The supplied local terrain covers all 3,721 target vertices on that tile, across four source tiles. The projected terrain minimum was 12.000 m, the maximum 24.668 m and the arithmetic mean 14.155 m. With no `--new` or `--save`, this command leaves no project file.

To retain the reference, add `--new FILE.omproject` for a new journal or use `--project FILE.omproject --save` for an existing one. The edit is undoable. `origin clear` removes the active reference. On a sufficiently wide desktop the footer shows geographic coordinates when a terrain point is under the pointer. `geo` uses the active focus by default. `locate` reports the reverse conversion and only moves the focus when the source tile exists. If you omit elevation on a known tile the terrain supplies it. Outside the map the result says `available=0` and an omitted geographic elevation defaults to zero.

### Projection and sampling details

[The conversion form](../recovered/src/mc_form_convWorld/Tform_convWorld.c#L18) calls a [validation routine](../recovered/src/by_address/0081.c#L2050) and [conversion routine](../recovered/src/by_address/0081.c#L4529). The original fields are described in [the recovered form metadata](../recovered/metadata/fields.tsv#L5375). The engine’s [forward geographic helper](../recovered/src/by_address/007f.c#L1339) computes signed tile coordinates at zoom 16. Ghidra memory inspection confirms the constants 90, π, 360 and 2π at `007f281c` through `007f2830`. [GridLatitude and TileWidth](../recovered/src/mc_hilfsfunktionen/helpers.c#L430) determine the inverse and metric scale.

For latitude `φ` and longitude `λ` in radians, let `N = 65536`. The grid is centred on the equator and Greenwich meridian with positive Z northward.

```text
gx = N λ / (2π)
gz = N asinh(tan φ) / (2π)
λ  = 2π gx / N
φ  = atan(sinh(2π gz / N))
W(row) = 40075016.69 / (N cosh(2π row / N))
```

[The native implementation](../native/editor/projection.cpp) uses double precision for the translation and the same stored single-precision widths as `TerrainMap`. [The recovered conversion pair](../recovered/src/by_address/0081.c#L2303) uses the width of the origin row for all positions during conversion from an ordinary map. Let `gx₀,gz₀` be the fractional coordinates of the project reference and `W₀ = W(floor(gz₀))`. A source tile `tx,tz` with metric offsets `x,z` maps to

```text
gx = gx₀ + (300 tx + x) / W₀
gz = gz₀ + (300 tz + z) / W₀
elevation = source_height + vertical_offset
```

The inverse subtracts the reference, multiplies by `W₀` and divides the result into 300 m source tiles. In a map already stored on the world grid, the location instead uses `gx = tx + x/W(tz)` and `gz = tz + z/W(tz)`. This distinction preserves the original conversion’s fixed reference scale and the installed map’s actual per-row scale. A projected local offset is only meaningful together with its projection.

The signed grid is limited to ±180° longitude and approximately ±85.05112878° latitude. The converter reports an out-of-range location when crossing these limits. Source and target offsets and elevations are bounded by 10 million metres in magnitude. Exact boundaries use the east or north owner with an offset of zero. Values within `10⁻¹⁰` tiles of a boundary snap to that boundary to keep round trips stable. This is a deliberate edge convention. [The old truncation helper](../recovered/src/by_address/007f.c#L124) subtracts one for every negative value, even a negative integer, yielding an equivalent point on the preceding tile’s far edge.

### Conversion log and scope

`coverage` prints one record per declared source tile, including virtual tiles. Each available row has source index, inclusive target tile range, geographic bounds, elevation range and a generated flag. The summary gives unique target counts and missing or failed sources. The native survey panel displays a filtered, navigable version of that log. The console retains full precision fields and detailed diagnostic lines. For an on-disk report, redirect standard output to a file in your own workspace.

`profile` samples a world tile at 61 × 61 regularly spaced positions. Each sample is inverse-projected and looked up in the active project’s triangular terrain grid. A point exactly on an east or north boundary can use the adjoining tile’s shared edge when its usual owner has no terrain. There is no extrapolation through a missing tile. The output reports contributing source tiles, valid samples, gaps and minimum, maximum and mean elevation.

Conversion is a reversible editor view and a terrain sampling API. It leaves installed files, source coordinates, placements, indices, labels, parent links, timetables and Chrono records unchanged. A simulation that opens the same project keeps its metric scene and original station references. The Windows tool also attempted to copy and rewrite a converted map directory. That destructive workflow and its Chrono risks are outside this editor. The coverage report gives an explicit way to check source support and gaps without producing a second map.

## How edits reach the simulator

[project.hpp](../native/editor/project.hpp) is the simulator-facing header. Link `omsi_project` to read an external project. Its only public target dependency is `omsi_world`. It has no SDL, graphics API, session or installation-write dependency.

```cpp
#include "editor/project.hpp"

const openbus::Content content(game_root);
const auto project = openbus::editor::Project::load(content, journal_path);
const auto& folder = project.map_folder();
auto map = openbus::TerrainMap::load(folder);
project.apply(map, folder);
openbus::world::Loader loader(content, folder, map);

auto tile = loader.load(tile_index);
project.apply(tile, map);
auto masks = project.paint(tile, map);
```

Use `apply(map, folder)` on the unedited terrain once, before the first tile is loaded. The selected canonical folder must match the journal. For each fresh tile, call `apply(tile, map)` after the world loader has resolved the installed references. A renderer can then call `paint` exactly once and keep the resulting images until the tile is evicted. A simulation without frame production may skip the paint step. Retain the ordinary [world loader lifetime and thread rules](world.md#lifetime-and-concurrency).

[Landscape](../native/app/landscape.cpp) follows that order. The terrain cache receives the edited grids before height-relative placements are resolved. The map display text and appended grids are applied at this stage. On each fresh tile, `apply(tile, map)` merges the active layer definitions with that tile’s original mask references before applying scenery edits. This is required even on a tile with no scenery edits. The tile changes are visible to the usual scene builder, collision index, particles and lights, including the display-free simulation path. The loader resolves road and junction edits from the project layouts before applying Chrono layers. Timetables retain their source definitions. A separately defined road surface still takes precedence for vehicle contact. Raising ground around a road can create clipping. Verify the result from the driver’s viewpoint.

A project does not depend on the current camera location or a particular in-memory tile index. It uses signed map coordinates, resolved through `TerrainMap::find`. When a map repeats a tile coordinate the first declaration wins, as in the simulator. A scenery key also includes a numeric map object ID and a repetition number. If a [Chrono](chrono.md) date changes the target of an edit, the loader checks its identity before applying it.

`Project::serialize()` emits canonical UTF-8 for the complete journal, including its cursor and pending redo steps. [Journey checkpoints](../native/app/journey.cpp) compare that representation during replay. Resume a saved edited journey with the same project explicitly selected.

```sh
"$HOST" --project bank.omproject --headless --no-traffic --frames 7 --save edited.omj
"$HOST" --project bank.omproject --headless --resume edited.omj --frames 3
```

The second command reaches ten ticks. A missing or different journal is rejected. Checkpoints do not cause the simulator to open a project path stored inside them. Preserve the exact journal used for a journey when planning further edits. Matching includes undo history, so two visually identical projects with different histories can differ.

### Grid and brush coordinates

[TerrainGrid](../native/terrain.cpp) reads a little-endian count followed by 61 × 61 finite single-precision elevations. The [recovered file loader](../recovered/src/mc_terrain_2/TFileTerrain.c#L77), [coordinate routine](../recovered/src/mc_terrain_2/TFileTerrain.c#L261) and [terrain refresh](../recovered/src/mc_terrain_2/TD3DTerrain.c#L217) support the source layout and triangulation. See the [ground and water reference](world.md#ground-water-and-lighting) for the source-file conventions. The project format and tools are new native code.

For a tile width `W`, local vertex `(i,j)` lies at `(i W / 60, j W / 60)` metres. Rows increase with Z. A conventional 300 m tile therefore has 5 m vertex spacing. A projected world-coordinate map uses the supplied row width. The sample method interpolates triangles 00–11–10 and 00–01–11. The renderer lowers the terrain draw by 23 mm to reduce coplanar road artefacts. [Editor picking](../native/editor/view.cpp) uses the same horizontal vertices and triangle indices with the original physical elevations, so the depth bias never enters an edit.

[Height brushes](../native/editor/brush.cpp) calculate the distance `d` from each vertex to a stroke sample in local metres. For `d < radius` define `t = 1 − d / radius`. The contribution is `t²(3 − 2t)`. Each vertex receives the maximum contribution over the pointer stroke. Raising and lowering add a signed, weighted change. Level interpolates toward a specified absolute height. Smooth interpolates toward the mean of the available 3 × 3 neighbours, including the current vertex. All smooth inputs come from the same pre-stroke grid. The final strength multiplies the falloff. A zero radius or a footprint containing no vertex selects the nearest grid point. This keeps individual vertices editable on a coarse grid.

For seamless borders the implementation uses the integer pair `(60 TX + i, 60 TZ + j)` in 64-bit arithmetic. A point has up to two owners at a side and four at a corner. Mathematical floor division handles negative tile coordinates. The active tile supplies a preferred old value when owners disagree. All stored copies receive the same result, each with its own original elevation as a replay precondition. Undo restores the original copies individually. Strokes outside the loaded map end at the last available grid. On projected rows the footprint uses the width of the tile on which the stroke began.

### Texture painting and backend contract

[Paint strokes](../native/editor/paint.cpp) refer to the zero-based `[groundtex]` layer and the installation-relative main image path selected at that point in the journal. A project can therefore paint the base texture over a higher installed layer. Erasing removes coverage contributed by the project, exposing the original stack including any authored masks. There is no need to read back, patch or resave a game texture. The overlay changes appearance only. It does not change speed limits, traction, spline profiles or vehicle contact geometry.

Each active painted tile receives a temporary square raster with side length `R` equal to the largest active painted mask size on that tile, with a minimum of 512. Grundorf’s installed coverage uses 512 pixels per side. Local ground UVs are `u = X / W` and `v = 1 − Z / W`. The upper-left texel centre is `(0.5 / R, 0.5 / R)`. A local height-grid row index and an image row index therefore run in opposite directions. At a tile boundary the stroke is projected into all affected neighbouring maps using the same normalized footprint. Missing neighbouring tiles are skipped.

A circle has full strength inside half its radius. Outside the core it uses `t²(3 − 2t)` with `t = clamp(2 × (1 − d / radius), 0, 1)`. Overlapping stamps within one stroke use the maximum coverage. For a brush with resulting opacity `a`, all existing painted weights are multiplied by `1 − a`. A paint stroke then adds `a` to the selected layer’s weight. Erase ends after the multiply. The unallocated fraction belongs to the original ground.

One temporary mask per used layer is enough, including when the user alternates repeatedly between different textures. The rasterizer walks the layers back to front in reverse submission order. With `r` initially one at every pixel, it emits straight alpha `w / r` for the layer weight `w`, or zero if no coverage remains, then subtracts `w` from `r`. For a lower-resolution output, each mask texel covers a square of `(R / size)²` samples. The output alpha is the sum of `w` divided by the sum of `r` over that square, or zero if none of the area is still visible. The free-area subtraction still occurs per fine sample. Values are quantized to the nearest byte. Fully empty masks are omitted. This represents source-over painting without baking any source texture into a saved or generated image.

A custom renderer should observe these conventions.

1. Use `Project::paint` before building the terrain draw. It appends layers to `world::Tile::layers` in submission order. The appended records retain the active base texture, detail texture and repetition factors.
2. Keep every returned `shared_ptr<const Image>` alive with its region. Add these pairs to `render::Frame::images` for each frame in which that region is drawn. The keys have form `:terrainpaint/TILE_INDEX/LAYER_INDEX` and are generated identities. Do not pass them to an installation path resolver. Replace the shared image when its pixels change.
3. Sample `MaterialBinding::coverage_mask` in whole-tile UVs, separately from the repeating base and detail textures. Use the alpha byte and clamp to the edge in both axes at every mip level. The [Diligent provider](../native/render/diligent/device.cpp) uses a separate clamped view for `coverage`. Repeat addressing would show paint from the opposite edge. Preserve a stable draw order for equally distant transparent layers.
4. Release the generated images when the region is unloaded. An RGBA8 mask uses 16 KiB at 64 × 64, 1 MiB at 512 × 512 and 4 MiB at 1024 × 1024 before GPU mipmaps. The editable project stores only the brush path and layer reference.

### Placement rules

[Scenery replay](../native/editor/project.cpp) accepts installed `Sceneryobjects/.../*.sco` references only. Canonical references stay inside that directory. The editor checks the visible model or a supported [native substitute](assets.md) when selecting an object. Existing roads, path-bearing models, stop and traffic helpers, signal heads, depot and petrol triggers, parking markers and linked attachments remain protected. New visual props use a separate record. The independent placement retains the loader’s original collision flags and model box. Trees retain deterministic per-placement variation.

A newly added object uses terrain elevation at its local X and Z plus its lift. Its yaw starts at zero. A moved existing object preserves the original lift above the edited source ground and adds the user's vertical offset at the new location. An absolute-height original preserves its world Y before the offset. Existing pitch, bank and orientation are kept, with the yaw adjustment premultiplied around the vertical axis. In the “Select” panel the displayed lift and yaw are these offsets. A placement remains on its owning tile. To move across a boundary, hide the old placement, choose the destination tile and add a reference there.

Each original target is checked against its tile, ID, repetition, resolved source filename and original X and Z within 2 mm. An ambiguous key, a new link, a missing target, an ID collision or a changed anchor produces a `Project skipped` tile warning. This preserves unrelated installed objects even when an add-on update changes the map. Use `objects` in the editor or the host's verbose diagnostics to inspect conflicts. If the intended installed target changed, undo the affected step and select the current object. New objects use IDs beginning at 4,278,190,081 (`0xff000001`) and avoid existing tile object and spline IDs.

Only changed label slots go into the project. [Display textures](../native/app/displays.cpp) resolve installed model text using its own font declarations. The name or purpose of a slot varies across models. A text field that acts as a functional control on a helper is outside the independent-scenery workflow.

## Project format and safety

[format.cpp](../native/editor/format.cpp) reads a versioned line-oriented UTF-8 journal. Canonical output uses a decimal point and enough significant digits for an exact single-precision round trip. Text is double-quoted with backslash escaping. The reader accepts CRLF. A final newline and a matching footer are required. An `OPENBUS-MAP 1` header identifies OBMap. The map line is followed by `layout TX TZ BYTES` records. Each body holds exactly that many UTF-8 bytes plus a newline delimiter. The journal follows these blocks. Preserve original line endings inside the counted bytes. The small legacy format below omits layouts.

```text
OMSI-NATIVE-MAP 1
map "Grundorf" 0
finish 0 0
```

The map line stores a single folder name and the number of applied steps. Ordered groups follow. A group begins with `begin "title"` and ends with `end`. Its records use the following grammar. Angle-bracketed items below are descriptions.

```text
lane TILE_INDEX ID PATH REVERSE SPEED PRIORITY CLOSED COUNT [EXIT_TILE_INDEX EXIT_ID EXIT_PATH EXIT_REVERSE ...]
segment TX TZ ID "SLI" X Y Z HEADING LENGTH RADIUS RISE GRADE_IN GRADE_OUT PREVIOUS NEXT
reshape TX TZ ID "SLI" X Y Z HEADING LENGTH RADIUS RISE GRADE_IN GRADE_OUT PREVIOUS NEXT
junction TX TZ ID "SCO" X LIFT_OR_Y Z HEADING 0 0 0 0 0 0 0
title "DISPLAY_NAME"
description LINE_COUNT "LINE_1" ... "LINE_N"
origin LATITUDE LONGITUDE VERTICAL_OFFSET
clear-origin
tile TX TZ HEIGHT
layer INDEX "MAIN" "DETAIL" REPEATS DETAIL_REPEATS PIXELS
replace INDEX "PREVIOUS_MAIN" "MAIN" "DETAIL" REPEATS DETAIL_REPEATS PIXELS
vertex TX TZ COLUMN ROW ORIGINAL HEIGHT
detach TX TZ SPLINE_ID previous|next EXPECTED_TARGET
paint TX TZ LAYER RADIUS OPACITY "TEXTURE" COUNT X0 Z0 ... Xn Zn
add TX TZ ID REP SOURCE_X SOURCE_Z X Z LIFT YAW HIDDEN "MODEL" COUNT <slot and text pairs>
prop TX TZ ID REP SOURCE_X SOURCE_Z X Z LIFT YAW HIDDEN "MODEL" COUNT <slot and text pairs>
set TX TZ ID REP SOURCE_X SOURCE_Z X Z LIFT YAW HIDDEN "MODEL" COUNT <slot and text pairs>
finish GROUP_COUNT RECORD_COUNT
```

A `prop` uses the fields of `add` and requires an eligible road or path model. An older build cannot open projects containing this record. A changed model that now requires a different placement type fails validation.

The metadata, coordinate reference, tile and layer records are optional extensions of version 1. The origin uses 17 significant digits for a double-precision round trip. Each step can specify one origin or one `clear-origin`. A world-grid map rejects either. The conversion only affects coordinate queries and display. Existing projects without these edits retain the original grammar. A group can contain at most one change of each metadata field, one new tile and one layer change. A tile declaration stores the requested interior height. The other samples are derived during replay. A new layer must be appended at the next index. A layer replacement guards its previous main path. The size is the exact mask side in pixels. The corresponding in-memory `resolution_log2` is computed from that size. Every referenced tile and layer must exist at that point in the journal. Checks include the redo branch.

A `detach` record stores the spline owner, the exact field and its prior missing ID. Loading or saving a journal containing one validates the reference again across the complete installation, including redo history. A missing or altered owner, a newly valid link, a duplicate correction or a forged target is rejected. The corrected field is applied to fresh tile metadata after ordinary and calendar placement expansion. A dangling target could not have contributed extra spline repeats in the original expansion.

A vertex stores its original on-disk sample or initial generated value and its absolute target value. A paint record contains its ordered stroke points. Layer −1 with empty texture text means erasure. An `add` record describes a project-owned object, including any later update of the same object. Its repetition and source X and Z are zero. A `set` record changes an installed object. Both records hold complete placement overrides, with 0 or 1 for the hidden flag and only the labels explicitly changed by the user. The last applied record for a vertex or placement wins. Paint records compose in chronological order. The footer counts every group and record including the redo branch.

The following bounds are enforced in the native project reader or editor.

| Item | Limit |
| --- | --- |
| File and history | 512 MiB for OBMap or 8 MiB for a legacy journal, 4,096 groups, 131,072 edit records. A group must contain an edit. |
| Editor batch input | 8 MiB, 16,384 bytes per command. |
| Display text | A nonblank name up to 256 UTF-8 bytes, up to 128 description lines of at most 2,048 bytes each and 8,192 bytes across all lines. |
| Map extensions | 128 new tiles and 256 total ground layers. Image paths are at most 1,024 bytes each. |
| Terrain and scenery keys | 512 distinct tile coordinates referenced by vertex, paint or scenery edits, 20,000 scenery keys and 2,048 distinct model references. |
| Target values | Elevations within ±10,000 m, lift within ±1,000 m, serialized yaw within ±360 degrees. New commands wrap yaw. |
| Labels | Slots 0 through 63, 512 UTF-8 bytes per changed slot. Control characters are rejected. |
| Brush stroke | 1 through 512 points. Radius up to 80 m and never wider than a tile. Paint radius is at least 1 m. |
| Paint budget | 65,536 recorded points, eight distinct new layers per tile, 64 tile/layer pairs across the project and 16,777,216 output texels (64 MiB RGBA8). Limits account for history and the largest declared sizes. |
| Raster work | Bounding-square estimate of 64 × 1,048,576 sample visits per tile and 256 × 1,048,576 overall, counted across history. |

The [workspace](../native/editor/workspace.cpp) builds and validates a new snapshot before publishing an edit. An invalid command cannot leave half of a brush applied. A batch may have progressed through earlier in-memory commands, but command execution must finish successfully before any automatic save. Undo and redo operate on whole groups. No background process writes the journal.

Saving requires a regular, singly linked external file or a new path in an existing directory. The editor rejects symlinks to the installation, final-component symlinks and multiply linked destinations. It acquires a nonblocking advisory lock on the containing directory for cooperating editor processes. Replacement requires the exact bytes originally opened by the workspace. A concurrent save or unrelated replacement therefore causes a conflict. Reopen the current project before editing further. A new save path must be unused.

Before writing, the editor validates the journal again against on-disk source heights. The shared [user-file writer](../native/app/user_files.cpp) writes a temporary file in the destination directory, flushes its contents and renames it over the validated destination. The editor also requests a directory sync. A directory sync failure can occur after a successful rename and is reported separately. The lock coordinates participating writers. The workspace is intended for user-controlled directories with ordinary local Linux filesystem semantics.

## Verification

The [synthetic tests](../tests/editor/workspace.cpp) create a private miniature map and original triangle fixture. They exercise height editing in negative coordinates, four-way seam ownership, smooth sampling, undo/redo after reopen, mixed 64, 128, 256, 512 and 1024 pixel masks, overlay orientation and compositing, ordinary texture decoding, previous-path guards, replacement of existing layers, virtual tile edge inheritance and replay, retained map identity and multilingual descriptions, duplicate selectors, retained sign text, changed coordinate guards, rollback, stale saves, hard links, symlinks and malformed records. They also render a CPU-side frame description, project and pick a known object, edit map data and layers, enter and cancel texture selections, create and undo a new tile, use the label modal, drag a brush, search for a model, place it and test the close confirmation. A graphics context is unnecessary for these checks.

The optional [installation test](../tests/editor/installed.py) checks the Grundorf example, saves and resumes an edited journey, rejects missing or different journals and verifies that the source map's size and modification-time inventory remains unchanged. It also creates the new tile in the Brookfield example, checks the host metadata and tile listing, starts on the virtual ground and resumes a checkpoint there. The optional desktop pass also checks a PNG capture through the actual graphics provider and compares a paint-only scene to its unedited version. It uses a temporary directory outside the installation.

```sh
python3 tests/editor/installed.py --game-dir "$OPENBUS_DIR" --build build --desktop
```

To capture a view independently, pass `--capture FILE.png`, optionally `--size WIDTHxHEIGHT`, `--hidden`, `--frames N` or `--no-ui` to the desktop editor. Capture and hidden mode default to one frame. A fixed-frame window exits after that many presentations. Use `--save` explicitly if the session should persist initial command edits.

```sh
SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1 \
  "$EDITOR" --project bank.omproject --command "select 118" \
  --size 1152x675 --hidden --frames 2 --capture bank.png
```

In local software-rendered tests the bank example produced a visible raised patch, moved tree and new tree, with zero unresolved image bindings in the preview. A separate single-layer brush at the Grundorf entry submitted one extra draw, 7,200 additional triangles (60 × 60 × 2), one additional texture and unchanged object counts. Exact scene totals depend on the installed edition, view, terrain masks and streamed range.

## Scope and limits

The editor requires an installed source map. It cannot add entry points, remove installed tiles, renumber installed layers, design arbitrary junction models, relink transit stops, rebuild Chrono histories or edit arbitrary script state. The viewport offers fixed daytime and night settings. Use the host with the project to verify traffic, collision, seasonal materials and date-dependent placements. Unreadable and protected models remain subject to the [ordinary asset eligibility rules](assets.md).
