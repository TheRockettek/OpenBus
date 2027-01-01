# Native timetable workbench

Use `omsi-timetable` to plan, edit, check and publish a local service. The command tool, graphical workbench, simulator and scheduled traffic share the native C++ timetable readers. You can use the command tool without a window or graphics driver. A desktop build also has a live editor and space-time diagram. The game installation supplies map, stop, lane and vehicle data and stays read-only.

A project records changes in an external `.omt` manifest and a sibling directory with the suffix `.omt.data`. Saving a service does not edit the map's original `TTData`. To try the result, pass the manifest to `omsi-native --timetable-project`. To return to the installed service, omit that option.

## Build and open the editor

From the simulator root (`game/`), point `OPENBUS_DIR` at the local installation containing `Maps` and `Vehicles`. Provide a normal writable directory outside the installation for the project.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
mkdir -p "$HOME/omsi-plans"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target omsi-timetable omsi-native -j 4
build/omsi-timetable --help
build/omsi-timetable --map Grundorf --import-line 76 \
  --editor --save "$HOME/omsi-plans/training.omt"
```

This opens an editable copy of line 76. The references to the original trips still point to the installed definitions. Select a departure row or a service-day button, review **Checks**, then use **Save**. In the editor `--save` specifies the destination of the Save action. A command-line invocation without `--editor` writes it after successful validation.

For a build intended for command-line planning and simulation, configure with `-DOPENBUS_BUILD_DESKTOP=OFF`. The same project, network assistant, validation and SVG export remain available. The tool accepts `--game-dir DIR` in place of the environment variable. It also accepts an explicit root when `OPENBUS_DIR` is already set.

## Create and drive a service from scratch

These examples use the ordinary linked stations in the installed Grundorf map. Confirm the local IDs before reusing them on another map or release.

```sh
build/omsi-timetable --map Grundorf --stations
build/omsi-timetable --map Grundorf --next 108
build/omsi-timetable --map Grundorf --connect 108 4890
```

On the tested installation the first suggestion is stop 104, a second marker named Bauernhof, 51.4 m along the timetable network. The shortest directed path from 108 to 4890 contains eight stops. Equal display names at the turning loop represent different markers.

The following command file creates a line with one tour and six departures. Three cycles alternate an authored outbound trip with the installed return definition. Each interval is 30 minutes, and each return starts 900 seconds after its outbound. The service remains on the same map and uses the installed stop objects.

```sh
plan="$HOME/omsi-plans"
cat > "$plan/practice.txt" <<'PLAN'
trip Out 76 Krankenhaus 108
connect Out 4890
profile Out Normal 420
copy-profile Out 0 Express
timing Out 1 3 165 165 pass
line Local76 player 1
tour Local76 Practice Busses all
repeat Local76 0 04:07 00:30 3 Out 0 0 76_Kk-BH 0 900
PLAN

build/omsi-timetable --map Grundorf --script "$plan/practice.txt" \
  --show --save "$plan/practice.omt"
build/omsi-timetable --project "$plan/practice.omt" --validate
build/omsi-timetable --project "$plan/practice.omt" --editor --page diagram
build/omsi-native --timetable-project "$plan/practice.omt" --schedule Local76.ttl --list-lines
build/omsi-native --timetable-project "$plan/practice.omt" --schedule Local76.ttl \
  --tour 0 --trip 0 --trip-count 2 --match-trip --collisions --verify-trip --stop-report
```

The first departure uses profile 0. The express profile in slot 1 is available for a later edit. With the normal profile the outbound has eight rows and the return has seven. One common Krankenhaus terminal is served once, giving 14 rows in the two-leg service. The reference check finished all 14, crossed 13 measured signals, triggered no contact, speed or red-light events and returned with no passengers. With map demand enabled the exact boardings depend on the local clock, service duration and map.

To make a variation without changing the selected project, provide a different save path. The following edit moves the whole tour forward 60 seconds and switches the first departure to profile 1. The explicit start of the replacement is the new start.

```sh
build/omsi-timetable --project "$plan/practice.omt" \
  --command 'shift Local76 0 60' \
  --command 'replace Local76 0 0 Out 1 04:08' \
  --save "$plan/express.omt" --show
```

A complete timetable validation checks times, references and service order. It cannot guarantee a physical join between lanes, enough turning room for a specific bus or the availability of a compatible starting pose. Use `--match-trip` and `--verify-trip` to test those. See [navigation](navigation.md) for starting poses, shared terminals, automatic driving and route clipping.

## Workbench controls

Open an existing project with `--editor --project FILE.omt`. Add `--page tours`, `--page trips`, `--page diagram`, `--page checks`, `--page tracks` or `--page fleet` to select the opening panel. The map name, saved filename, dirty state and timetable date appear above the tabs. The line selector at the upper left changes the active line. In the main panel the mouse wheel scrolls rows. In the sidebar it scrolls the current list.

| Panel | Editing workflow |
| --- | --- |
| Tours | Start with a listed installed line, select Import line or create a line. Add a tour in the sidebar. Its name, vehicle group and active days appear above the departures. Click a day to toggle its bit. Select a departure to change the trip, profile or time. Insert adds a row before it and the minus button removes one. Shift time changes every start on the active tour. Repeat proposes a cycle of one or more trips. |
| Trips | Import a referenced trip to make it editable or create a sequence starting from a station ID. Pick a profile with the arrows, select its label to edit its name and duration, or create a new profile. Clone duplicates overrides. Copy span reuses resolved timing from consecutive matching platforms on another profile. Select a stop row to change the manual times and stopping mode. Next station buttons append a directed neighbour. By ID accepts a known station. Find route adds one or more targets through the link assistant. |
| Diagram | Choose an automatic reference or a particular departure pattern in the sidebar. Zoom with plus and minus. Hold Shift and use the wheel to pan horizontally after zooming. Scroll vertically to see more station rows. Hover a point to show its tour, trip, station and times. Save diagram writes a new SVG at full extent. |
| Checks | Read errors and warnings for the current draft. Errors block publishing. Warnings include different platform IDs on successive trips that can operate separately. Export definitions writes the authored files to a new directory. |
| Tracks | Import a motor track, derive one from a linked trip, or assemble directed lanes. Review the map and aligned stops, then start a track trip. |
| Fleet | Edit weighted vehicle choices and numbered depot rosters. Import an installed group or create one under a new name. |

Buttons that require several related values open an editable command with the current values already filled in. Names containing spaces use double quotes. The caret moves through UTF-8 characters. Press Enter to apply the command. A malformed command leaves the draft and the current field intact. Correct it or press Escape. The Checks panel can report an incomplete draft between valid editing operations.

| Shortcut | Effect |
| --- | --- |
| `1`, `2`, `3`, `4`, `5`, `6` | Tours, Trips, Diagram, Checks, Tracks, Fleet |
| `Ctrl K` or Enter outside a dialog | Open a blank edit command |
| `Ctrl S` | Save the project, asking for its path the first time |
| `Ctrl Z`, `Ctrl Y`, `Ctrl Shift Z` | Undo, redo, redo |
| Up, Down, Page Up, Page Down | Scroll the list under the pointer |
| Left, Right, Home, End | Move inside the edit field |
| Backspace, `Ctrl A`, `Ctrl V` | Delete the preceding UTF-8 character, clear the field, paste a single line |
| F1 | Open the shortcut reference |
| Escape | Close the dialog or request exit |

Undo and redo keep up to 24 in-memory editing steps. Returning to the revision last saved clears the dirty marker. A new edit discards the redo branch. Closing a modified draft asks whether to keep editing or discard unsaved edits. The history stays in this window. Saved project revisions on disk survive the window closing.

The workbench defaults to 1,280 × 800 pixels. Use `--width N --height N` within 936 × 585 through 4,096 × 4,096. The bounded mode is useful for automated checks. It closes at the frame count without an interactive prompt. Capture requires a new PNG file outside the installation.

```sh
SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1 \
  build/omsi-timetable --editor --project "$plan/practice.omt" \
  --page diagram --width 1280 --height 800 --hidden --frames 2 \
  --capture "$plan/diagram-preview.png"
```

## Command language

Use `--script FILE` for UTF-8 text, one command per line. Use `--command '...'` for a single edit. The CLI applies all edit arguments in the order supplied. Reports, validation and writes follow the edits. Each command file applies to a private draft. A syntax or indexing failure discards that file's edits and reports the line number. A project can be incomplete while editing, and a successful write requires validation.

Names are case-insensitive for lookup. Supply line and trip **basenames** without `.ttl` or `.ttp` in workbench commands. In contrast, the simulator's `--schedule` accepts a filename including the extension. Argument numbers are zero-based, including tour, departure, profile and stop-row ordinals. Station IDs are positive object identifiers from the map.

A field is one word or one double-quoted string. In a quoted field, a backslash escapes the next character. Use a leading `#` for a comment or place it between arguments to end the line. Blank lines are ignored. No command executes a shell or evaluates a program. Arguments requesting an existing trip or line resolve only within the selected timetable view.

A command file can have up to 4 MiB of UTF-8 text. Its expansion budget is 262,144 units. Each argument costs one unit. Each generated cycle departure costs one additional unit, and each import or profile copy costs 64 additional units. The parser rejects embedded NUL bytes, fields longer than 1,024 bytes and lines with more than 4,100 arguments.

Times accept a nonnegative seconds value, `HH:MM` or `HH:MM:SS`. Fractional seconds are allowed. `00:07` means seven minutes. `7` means seven seconds. A departure can extend beyond hour 24 up to hour 48. Durations and offsets are elapsed time in the same notation. A signed shift is in seconds. The line and trip files express times in minutes. The writer converts from seconds and uses enough decimal digits to preserve a single-precision minute value.

### Lines, tours and service days

| Command | Meaning |
| --- | --- |
| `import-line SOURCE [ALIAS]` | Import one installed line. If omitted, the alias is its installed basename. Its departures still refer to the named trips. |
| `line NAME [player\|ai [PRIORITY]]` | Create an empty line. The defaults are player and priority 1. A new line needs at least one tour. |
| `set-line NAME NEW player\|ai PRIORITY` | Change the project basename, player flag and priority. |
| `remove-line NAME` | Remove the authored definition. An installed line of that name becomes visible again. |
| `tour LINE NAME GROUP DAYS` | Append a tour. The vehicle group is a label from the map's AI list. |
| `set-tour LINE INDEX NAME GROUP DAYS` | Change an existing tour while retaining its departures. |
| `days LINE TOUR DAYS` | Replace the active-day mask. |
| `clear-tour LINE TOUR` | Remove all departures from this tour. Add new entries before saving. |
| `remove-tour LINE TOUR` | Remove the tour and shift later tour indices down. |

The CLI's `--import-line NAME` is a convenience form of `import-line` without an alias. A player line receives `[userallowed]`. The scheduler currently indexes these lines for public road services. A non-player line alone cannot make arbitrary rolling stock into a working road or rail service. The priority is preserved in the line's `[priority]` record. The native simulator has a separate active vehicle limit.

Use a decimal service mask or a comma-separated list of labels without spaces. Monday through Sunday occupy bits 0 through 6. The public holiday bit is separate. A holiday tests bit 7 **instead of** its weekday bit. A mask with neither term bit runs during school weeks and school holidays. Both term bits also allow either period.

| Label | Value | Meaning |
| --- | ---: | --- |
| `mon` through `sun` | 1, 2, 4, 8, 16, 32, 64 | Individual weekdays |
| `holiday` | 128 | Public holiday |
| `term` | 256 | School in session |
| `break` | 512 | School holiday |
| `weekdays` | 31 | Monday to Friday |
| `weekend` | 96 | Saturday and Sunday |
| `daily` | 127 | All ordinary weekdays |
| `all` | 255 | Every ordinary weekday and public holiday |

For example, `weekdays,term` produces 287. `weekdays,term,break` produces 799. The scheduler and diagram filter call the same [calendar](../native/navigation/service_day.hpp), using `[holiday]` dates and inclusive `[holidays]` ranges from `Holidays.txt`. An explicitly selected player tour can still be inspected on another day.

### Departures and cycles

| Command | Meaning |
| --- | --- |
| `append LINE TOUR TRIP PROFILE TIME` | Append one departure. |
| `insert LINE TOUR INDEX TRIP PROFILE TIME` | Add one before the indexed departure. The current count is also a valid append position. |
| `replace LINE TOUR INDEX TRIP PROFILE TIME` | Replace a single departure at the same position. |
| `remove-entry LINE TOUR INDEX` | Delete one departure. |
| `shift LINE TOUR SIGNED_SECONDS` | Move every start by the same amount. |
| `repeat LINE TOUR START INTERVAL COUNT TRIP PROFILE OFFSET [TRIP PROFILE OFFSET ...]` | Append the groups in the given order for each cycle. |

A repeated departure uses `start + cycle × interval + offset` with the first cycle numbered zero. The count and interval must be positive. Every offset must be strictly less than the interval. The assistant accepts up to 64 groups per cycle. It does not sort the results. A tour can contain up to 10,000 entries. The validator checks for overlap between adjacent departures, including across cycle boundaries.

An overnight tour can use hours 24 and above. For a transition from a late departure to a much earlier hour, the same half-day reversal rule as the through-service driver adds 86,400 seconds. A small backwards edit remains an error. A departure already expressed at hour 24 or later establishes its explicit service-day offset. The direction of a trip comes from its ordered stations and track.

### Trips, station sequence and profiles

| Command | Meaning |
| --- | --- |
| `import-trip SOURCE [ALIAS]` | Read the active installed trip, optionally under another name. The equivalent CLI option is `--import-trip SOURCE`. |
| `trip NAME LINE DESTINATION FIRST_ID [NEXT_ID ...]` | Start a linked trip using the exact station object IDs supplied. Give an empty destination as `""` to let a consumer use the terminal name. |
| `set-trip NAME NEW LINE DESTINATION` | Rename a project trip and update all project departures that refer to it. Set its passenger-facing line and destination strings. |
| `remove-trip NAME` | Remove the local definition. Departures with this name must resolve in the remaining view. |
| `append-stop TRIP ID` | Append one occurrence of that physical stop. |
| `insert-stop TRIP INDEX ID` | Insert a stop before the selected row. The current count appends. |
| `replace-stop TRIP INDEX ID` | Retain that row's manual times and replace its ID. |
| `remove-stop TRIP INDEX` | Remove a stop and all its per-profile times. |
| `connect TRIP TO_ID [TO_ID ...]` | Extend the trip by the shortest distance through each requested destination in sequence. |
| `profile TRIP NAME DURATION` | Append a profile with a total scheduled duration. |
| `set-profile TRIP INDEX NAME DURATION` | Change the label and total duration. Existing manual times remain in seconds and may need adjustment. |
| `copy-profile TRIP INDEX NAME` | Append an independent copy including all manual times and stopping modes. |
| `copy-span TRIP PROFILE ROW SOURCE_TRIP SOURCE_PROFILE SOURCE_ROW COUNT` | Copy timing across a consecutive run of shared platform IDs, with a local time offset. |
| `remove-profile TRIP LAST_INDEX` | Remove only the final profile, keeping earlier ordinals stable. |
| `auto-profile TRIP NAME SPEED_KMH DWELL` | Append a profile from station distances, an average running speed and intermediate dwell. |
| `timing TRIP PROFILE ROW ARRIVAL\|- DEPARTURE\|- stop\|request\|pass\|3` | Replace the complete row override. A dash removes that manual time. |
| `clear-timing TRIP PROFILE ROW` | Restore interpolated time and ordinary stopping on this row. |

The trip basename is the file reference. The passenger-facing line string can differ from both the trip basename and the line file. Changing a project trip at its original name changes every active line that references it, including installed lines. To experiment with one tour, import the trip under an alias and change only that tour's departure.

```sh
build/omsi-timetable --map Grundorf \
  --command 'import-line 76 Training' \
  --command 'import-trip 76_BH-Kk PracticeOut' \
  --command 'auto-profile PracticeOut Leisure 18 14' \
  --show
```

Use `--show` to identify the new profile index before selecting it for a departure. The automatic timing assistant accepts speeds above 0 and up to 160 km/h and dwell from 0 to 900 s. Each directed segment contributes `3.6 × metres / km_per_hour` seconds. Positive dwell adds a rounded arrival and departure anchor at each intermediate station. Accumulation retains the unrounded running time until the total is rounded up to the next full second. Zero dwell leaves the profile free of manual overrides. These are planning estimates. Local speed limits, gradients and actual passenger flow can all change journey time.

#### Finding a route

`--stations` lists the active station table, `--next ID` lists outgoing positive-length links by increasing distance and destination ID, and `--connect A B` prints the complete station sequence including both ends. A command-file `connect` appends all but the existing origin. It uses Dijkstra's algorithm on directed links in metres. The next unsettled vertex is selected by accumulated distance and then ID. An equal-length candidate leaves an already recorded predecessor unchanged. Self-links are skipped for next-stop suggestions. Missing endpoints and equal endpoints for a search are errors.

Repeated visits are allowed. To form a loop, supply distinct intermediate destinations before the return to the origin. The assistant does not deduce a platform transfer from a shared name. An isolated marker with no directed station link cannot be inserted into an ordinary linked trip without supplying the missing connection. When a station is inserted or removed, all profiles move their later overrides by the same number of rows. They use occurrence indices so that separate visits to the same stand retain independent times.

#### How profile anchors work

A trip's `[profile]` record gives its name and duration. The line's `[addtrip]` stores a zero-based profile index. Each `[profile_man_arr_time]` and `[profile_man_dep_time]` is an offset from the start, with the first field naming a stop row. `[profile_otherstopping]` changes how the row is served.

| Mode | Edit value | Native service behavior |
| ---: | --- | --- |
| 0 | `stop` or `0` | Ordinary passenger call |
| 1 | `request` or `1` | Request metadata retained, serviced as a passenger call |
| 2 | `pass` or `2` | Timed pass point with no exchange or door opening |
| 3 | `3` | Other authored stopping mode retained, serviced as a passenger call |

Both the workbench and host call `Schedule::apply_profile`. For an untimed row, the left anchor is the most recent manually timed departure or the origin at distance and time zero. The right anchor is the next manually timed arrival or the end at total distance and duration. A single supplied time serves as both the arrival and departure. Linear interpolation uses cumulative distance, with the midpoint of the two times for coincident anchors. Adjacent rows therefore account for dwell on their respective sides of a timed stop. Finally the service start is added to each time.

For example, consider four stops at 0, 300, 600 and 900 m over 240 s. With no overrides, the two intermediate stops are due at 80 and 160 s. Setting the first intermediate arrival to 70 s and departure to 100 s leaves the next row halfway between 100 and 240 s, at 170 s. A departure at 09∶30 places that call at 09∶32∶50. Replacing its override with `- - pass` changes only its service mode.

#### Parallel profile timings

`copy-span` takes an edited destination trip, profile index and first row. Those three values are followed by the source trip, source profile, first source row and the number of rows to copy. An unchanged installed trip can be the source. At least two rows must match, and the exact platform IDs must agree at each offset. The operation takes snapshots of both profiles before editing, allowing a trip to reuse its own earlier section on a loop.

The first destination departure sets the reference time. If its override sets only arrival, the reference is that arrival instead. The difference from the corresponding source time offsets the entire span. Resolved arrivals and departures become explicit on the destination, including each source row's stopping mode. They cannot precede the prior departure. Later manual anchors earlier than the copied end move up to that end. The destination duration grows as needed to include the span. A copy is independent of subsequent edits to the source. Inspect surrounding slack in the diagram.

```sh
build/omsi-timetable --project "$plan/practice.omt" \
  --command 'copy-span Out 1 2 Out 0 2 3' --show
```

This example copies three shared rows starting at index 2 from the normal profile to the express profile. The pass mode at occurrence 3 is replaced by the normal service's call. The recovered [parallel timing button](../recovered/src/mc_form_profiles/Tform_profiles.c#L780) selects another profile, offsets its times against a local anchor and prevents later rows preceding the copied block. The native editor additionally requires an exact match of physical stops for every selected row.

#### Checks before writing

* Basenames have no path separators, leading or trailing dots or spaces, wildcard characters or reserved path punctuation. Fields cannot begin with a command bracket or contain control characters. The validator checks uniqueness after case normalization.
* A linked trip requires 2–4,096 stations. Its adjacent ID pairs must have finite, positive directed lengths. An imported legacy track uses its ordered entry references and needs at least one station.
* Each trip needs 1–256 profiles. A profile has a duration above zero and at most 86,400 seconds. Its manual times must lie within that duration. Resolved times cannot move backwards. The tolerance for a minute-to-seconds round trip is 0.02 s. A pass point cannot have a dwell of 0.02 s or more. A repeated profile label raises a warning because profile references are numeric.
* A line has priority 0–4 and 1–4,096 tours. Tour names are unique within a line. Each has a group name, a valid day mask and 1–10,000 departures. Each departure resolves to an existing trip and profile. The beginning of the next trip cannot precede the previous final departure by more than 0.05 s. A different terminal ID is a warning. The operator must run the two trips separately in that case.
* The validator checks unchanged installed lines referencing changed project trips. Removing a profile they still select blocks publication. Unreadable inherited lines produce a warning because their references cannot be checked.
* `--validate` and the desktop Checks panel report the definition, tour, trip or profile and the problem. Error severity blocks save and export. An unfinished draft may be edited further. A command file with invalid syntax cannot be partially applied.

## Motor tracks and physical stop placement

Use a motor track when the required service follows a specific sequence of map lanes. A `.ttr` records ordered lane references. Its `.ttp` stores a `[station]` record for each platform visit, with a track entry index and offsets. A linked trip instead relies on the active map's shared `StnLinks.cfg` graph. Both can coexist in one project, and the same line can alternate between them.

The workbench writes track references and call locations outside the installation. The marker must already exist as a bus-stop object in the active map. To add a call at a marker absent from the map's timetable graph, use its physical tile and ID with a track trip. Creating a new physical stop object or changing the road itself is a separate map edit.

### Inspect the geometry

```sh
build/omsi-timetable --map Grundorf --tracks
build/omsi-timetable --map Grundorf --paths 4 --markers 4
build/omsi-timetable --map Grundorf \
  --command 'track Training' --command 'append-path Training 4 99 0' \
  --next-path Training
build/omsi-timetable --map Grundorf \
  --command 'import-track 76_BH-Kk Practice' --track-stops Practice
```

`--tracks` lists installed track basenames, including rail services that the motor editor cannot import. `--paths` prints motor lanes on a tile. The three numbers in an edit are the zero-based tile index, map object or spline ID and zero-based path slot on that object. The tile index follows the order of the map's `[map]` declarations. Tile grid coordinates are separate values. A line such as `tile=4 object=101 slot=0 ordinal=11 length_m=26.4993` supplies the values `4 101 0`. The ordinal is a flattened index and can change between map revisions.

`--markers` lists the tile-relative X and Z coordinates and heading of the actual platform objects. `--next-path` lists endpoint connections after a track's last lane. `--track-stops` lists aligned stands in travel order. Its `tile` refers to the marker's owning tile. `entry` indexes the current track. `along_m` measures from the start of that directed entry, `side_m` is signed with positive toward the traveler's right, and `distance_m` includes all preceding entries. A marker and its lane can reside on adjacent tiles.

### Create, copy and edit tracks

| Command | Operation |
| --- | --- |
| `track NAME` | Create an empty motor track. At least one resolved path is required before publication. |
| `import-track SOURCE [ALIAS]` | Read an installed track, retaining its lane metadata. Use an alias for an experimental revision. |
| `derive-track LINKED_TRIP NAME` | Read the ordered path references between stations on the selected project trip and create a track. |
| `route-track NAME TILE MARKER TILE MARKER [TILE MARKER ...]` | Find directed lanes between two or more physical marker pairs in order. |
| `route-trip TRIP TRACK LINE DESTINATION TILE MARKER TILE MARKER [TILE MARKER ...]` | Create a track and a trip serving exactly those specified marker visits. |
| `set-track NAME NEW` | Rename a track and update the track names of project trips using it. |
| `remove-track NAME` | Remove the external definition. An installed file of that name becomes active again. |
| `append-path TRACK TILE OBJECT SLOT` | Add the active motor lane at the end. |
| `insert-path TRACK INDEX TILE OBJECT SLOT` | Insert before an entry. The current count appends. |
| `replace-path TRACK INDEX TILE OBJECT SLOT` | Replace one entry with a motor lane from the map. |
| `remove-path TRACK INDEX` | Delete one entry. Realign any affected stations afterward. |
| `track-trip NAME LINE DESTINATION TRACK` | Create an empty trip attached to a project motor track. |
| `assign-track TRIP TRACK` | Locate each existing stop ID on that track in order. Retain each row's profile overrides. |
| `collect-stops TRIP` | Fill an empty track trip with all aligned stand occurrences. Review the choices before saving. |
| `track-stop TRIP TILE MARKER [ENTRY]` | Append one call at the given physical marker. Optionally select the exact entry on a loop. |
| `insert-track-stop TRIP INDEX TILE MARKER [ENTRY]` | Insert a physical call and move later profile overrides one row forward. |
| `replace-track-stop TRIP INDEX TILE MARKER [ENTRY]` | Relocate an existing row while keeping its profile data. |
| `remove-track-stop TRIP INDEX` | Delete a call and its overrides. |

The graphical Tracks panel presents the same operations. Choose Import or Derive, then select **Paths** or **Markers**. The map is drawn north up. The amber square is the start. White circles indicate marker positions and the teal line follows the sampled motor lanes. Hovering a table row highlights its segment. Clicking a path opens its replacement command. Clicking a marker opens a stop command for a trip on that track. Select **+ Track trip**, then **Collect stops** in Trips to populate an empty sequence. Use **Realign** after changing lane order or lengths. The available next lanes appear beneath the track. More branches can be inspected with `--next-path`. A disconnected draft still exposes its rows for correction.

### Route between markers

The physical path assistant uses the current road geometry. It can plan a motor track even when the selected stops have no shared `StnLinks.cfg` definition. The linked trip assistant remains the preferred starting point when a map already specifies the intended service and lane changes.

```sh
build/omsi-timetable --map Grundorf \
  --command 'route-track Round 4 108 2 4890 4 108' \
  --track-stops Round --show
build/omsi-timetable --map Berlin-Spandau \
  --command 'route-trip Study Access 5 "Krematorium Ruhleben" 213 3219288 213 3219275 207 2749460' \
  --command 'profile Study Day 220' --command 'line Road' \
  --command 'tour Road Base "Hof Spandau" all' --command 'append Road 0 Study 0 05:11' \
  --save "$plan/ruh.omt"
build/omsi-native --timetable-project "$plan/ruh.omt" --schedule Road.ttl \
  --match-trip --collisions --verify-trip
```

The Grundorf search visits two terminals then returns to the first physical stand. The reference geometry yielded 80 motor lanes and 14 marker occurrences, with a repeated initial stand at a greater cumulative distance. The Berlin command gives the new trip and track separate names, passenger line 5 and a destination followed by three pairs of tile and marker IDs. Its test drove the three calls with 32 boardings, two controlled entrances and no red entries or contact ticks. Several other markers near the terminus appeared in the projected candidates. Only the three specified IDs became calls.

The **Find route** button on Tracks starts a geometry-only search. The **Route from markers** button in an empty Trips panel starts a trip with specified calls. Use `route-track` followed by `track-trip` and `collect-stops` to include every aligned stand. A projected stand can be on an adjacent road or the start of a terminal loop beyond an intended endpoint. Review all projected calls before use.

The solver searches a graph of directed motor lanes, separate from the directed station graph. Each state records the lane, direction, next requested marker and whether the vehicle is at the lane entrance or at the previous marker's exact projection. Separate states let a route come back through the same lane after completing a loop. Markers must be consumed in order. A repeated marker requires an actual intervening path.

The search uses the ordinary car connection tolerances. Lane endpoints must be within 0.65 m in three dimensions, the vertical difference at most 0.45 m and the tangent cosine at least 0.60. An index of one-metre cells filters candidate lane entrances. Crossing a lane adds its remaining length, the connection gap and a turn cost of four times one minus the direction cosine. Consuming a marker adds travel along the lane and the projection cost described below. A minimum-cost queue explores these states with deterministic lane and marker ordering until the final marker is served. The search limit is 250,000 distinct states. For an oversized route, plan smaller consecutive sections.

This geometric search does not simulate traffic while planning. It cannot infer a permitted discretionary lane change, a temporary road closure defined only by a sign or a timetable author's preference between plausible branches. Supply an intermediate marker to specify the desired side of a junction. A disconnected route reports the first required marker it could not reach. The search never inserts an arbitrary straight connection.

### Projection and validation

The editor uses `world::Loader`, the shared [tile origins](../native/world/origins.hpp) and the same active Chrono date as the simulator. Terrain and paths load on demand. The reusable network cache keeps motor lanes and stop markers, excluding mesh data. A path on an unavailable terrain tile, a repeated tile declaration, a walking path or an unresolved slot fails validation.

1. Flatten each sampled road segment onto the XZ plane for chainage. Reverse direction 1. For a two-way path, choose the end nearest the prior lane or infer the initial direction from the next entry. Preserve height for deck comparisons.
2. Require positive distance. An imported path's recorded length can differ from the sampled length by at most the larger of 2 m and 20 percent. Imported tracks retain their original distance scale. Newly selected paths use the measured length. The two differ on offset lanes of a curved spline.
3. A consecutive pair needs endpoints within 3 m horizontally and 1.5 m vertically and a travel direction cosine above −0.5. A group of adjacent parallel slots on one spline is handled as a lane change. They need the same number of path samples, both endpoint separations at most 6 m and direction cosine above 0.92. The driver validates the actual join separately.
4. Candidate markers are sought on each traversed tile and its eight neighboring grid positions. A projection needs at most 8 m lateral offset, 2 m longitudinal residual and 1.5 m height separation. The marker heading must have cosine at least 0.70 with the travel tangent. This filters opposite platforms and nearby upper decks. A real stop with incorrect or deliberately reversed heading can also be excluded.
5. Candidate cost is squared three-dimensional distance plus `8 × (1 − heading cosine)`. For each marker, projections within 12 m of track progression compete for the best cost. Later visits to the same stand remain distinct. Explicit occurrence selection can use a chosen path entry. Reopened project stops must match their projected lateral, cumulative and within-entry offsets to within 0.25 m. A stale occurrence is reported before publication.

Deriving a track consumes the active station links in precedence order, from the first through the last assigned path of every adjacent station pair. An identical boundary path shared by two consecutive links is emitted once. A missing link, inverted ordinal range or absent path prevents conversion. There is no insertion of a straight segment across a gap.

Tracks allow 1–100,000 entries. The compact graphical preview is limited to 12,000 lanes and decimates long point sequences for display only. Imported `[track_entry]` records retain the historical ordinal and allowed-lane array. Those arrays are preserved as metadata. Ordinary driving resolves the object and slot. A changed track cannot silently retarget a legacy installed trip that still names the old file. Give the modified track a distinct name or import and realign the affected trips. The editor's motor-track checks do not apply to unchanged inherited train definitions.

An authored track may extend beyond the first and final calls. When a track trip with at least two stops receives `profile` or `auto-profile`, the editor anchors the first call at zero and the last at the specified or calculated duration. Automatic timing uses the distance between projected stands. Changing the stop sequence afterward keeps the profile overrides attached to their original rows. Inspect the new endpoints and adjust overrides or create another profile before publication.

### Reproduce a physical through-service

The following draft creates the outbound track from a linked installation trip. It then removes that temporary copy of the linked trip. The return uses an installed motor-track file under a new name. Both services use `[station]` records projected from physical marker positions. The vehicle group is local to the project.

```sh
cat > "$plan/tracks.txt" <<'PLAN'
import-trip 76_BH-Kk Linked
derive-track Linked Outbound
remove-trip Linked
track-trip FromFarm 76 Krankenhaus Outbound
collect-stops FromFarm
profile FromFarm Day 420
import-track 76_Kk-BH Inbound
track-trip ToFarm 76 Bauernhof Inbound
collect-stops ToFarm
profile ToFarm Day 420
line Loop player
tour Loop Practice Depot all
append Loop 0 FromFarm 0 12:10
append Loop 0 ToFarm 0 12:25
group Depot depot Grundorf
depot-bus Depot Vehicles/MAN_SD202/MAN_D92.bus 7001
group NormalCars weighted
member NormalCars Vehicles/Citr_BX/BX.ovh 8
member NormalCars Vehicles/VW_T3/VW_T3_Van.ovh 2
import-group Regionalbahn
PLAN

build/omsi-timetable --script "$plan/tracks.txt" \
  --track-stops Outbound --save "$plan/tracks.omt"
build/omsi-timetable --project "$plan/tracks.omt" --editor --page tracks
build/omsi-native --timetable-project "$plan/tracks.omt" \
  --schedule Loop.ttl --match-trip --trip-count 2 --collisions --verify-trip --stop-report
```

On the reference installation the outbound contained 44 paths and eight aligned stands. The return contained 37 paths and seven stands. A single shared terminal gave 14 visits over the two trips. The drive boarded and later unloaded 35 passengers, passed 13 controlled entrances and recorded no contact ticks, red entries or speeding. Distinct approach geometry and the departure clock account for differences from linked service times.

## AI lists and vehicle selection

An authored group replaces the active group of that name. Other groups continue to use the simulator's existing roster selection. A project containing only a group change is valid and still exposes the original line catalog. This allows trying different stock without rewriting any service.

```sh
build/omsi-timetable --map Grundorf --groups
build/omsi-timetable --map Grundorf --import-group NormalCars --show
build/omsi-timetable --map Berlin-Spandau --import-group 'Hof Spandau' --show
build/omsi-timetable --project "$plan/tracks.omt" --editor --page fleet
```

The Fleet panel lists weighted groups and depots. When there are no local groups the panel offers installed choices for import. **+ Group** opens a new group command. **Group settings** renames the group or changes its HOF label. **+ Vehicle** adds a row. Selecting a member edits its model and weight, or the fleet number, plate, repaint and service dates. The minus button removes that row.

| Command | Operation |
| --- | --- |
| `group NAME weighted\|depot [HOF]` | Create a weighted model pool or a roster of numbered depot vehicles. |
| `import-group SOURCE [ALIAS]` | Import the active supported group, including any matching dated update. |
| `set-group NAME NEW HOF` | Rename a project group and update project tours referencing that group. Use `""` for a blank HOF label. |
| `remove-group NAME` | Remove the project override, exposing the original group again. |
| `clear-group NAME` | Remove the members but keep the name and kind. Repopulate before publication. |
| `member GROUP FILE WEIGHT` | Append a weighted model. |
| `replace-member GROUP INDEX FILE WEIGHT` | Replace one weighted row. |
| `depot-bus GROUP FILE NUMBER [PLATE [PAINT [FIRST [LAST]]]]` | Add a numbered depot vehicle. Quote strings containing spaces. |
| `replace-bus GROUP INDEX FILE NUMBER [PLATE [PAINT [FIRST [LAST]]]]` | Replace one depot row. Omitted optional fields become blank. |
| `remove-member GROUP INDEX` | Delete one row and shift later indices down. |

Weights are integers from 1 to 10,000. An 8 and 2 split gives four times the relative selection weight to the first model. Paths use `Vehicles/...` for `.bus` and `.ovh` or `Trains/...` for `.zug`. Depots require `.bus`. The car aliases `NormalCars`, `Normal Cars` and `PKW` refer to one weighted civilian pool. Specify at most one alias per project. Use forward slashes in commands. The writer uses Windows separators in the AI file.

Each depot row contains the model, number, registration, paint and first and last service dates. Use `YYYYMMDD` and `-` for a missing bound. Bounds are inclusive. Multiple rows can give the same number different paint during different periods. Date validation checks actual calendar days and chronological order. The HOF label is preserved. Selecting a group does not change the player's bus or its onboard computer.

```sh
build/omsi-timetable --map Berlin-Spandau \
  --command 'group "Hof Spandau" depot' \
  --command 'depot-bus "Hof Spandau" Vehicles/MAN_SD202/MAN_D92.bus 7712 B-7 "" 19920101 -' \
  --save "$plan/fleet.omt"
build/omsi-native --timetable-project "$plan/fleet.omt" --inspect-frame \
  --spawn 36 --schedule none --date 1992-06-01 --time 12:10:00 \
  --buses 8 --cars 0 --walkers 0
```

The reference Berlin frame had four scheduled vehicles and four service models with zero substitutes. At Grundorf spawn 6, `05:01:48`, the projected project above also loaded one scheduled train with four cars from the imported Regionalbahn pool. See [rail](rail.md) for the separate rules covering unavailable coach meshes.

The writer emits `[aigroup_2]` for weighted pools and `[aigroup_depot]` plus one or more `[aigroup_depot_typgroup_2]` blocks for rosters. Each model block ends with `[end]`. A list is limited to 4,096 groups and 65,536 total members. Each group requires 1–4,096 members. Absolute paths, traversal components and unsupported extensions fail validation. Missing stock raises a warning when other members resolve. A group without an available model cannot be saved. The installed-group browser understands the named modern blocks. It skips unsupported older formats and malformed member rows in the source. Review the imported rows before saving an override.

The active project carries its own immutable `TimetableData::ai`. [Civilian traffic](../native/app/presentation.cpp) selects weighted passenger-car models and keeps its usual size and mesh checks. [Scheduled buses](../native/app/fleet.cpp) match depot names, number availability and paint. They still require a usable rigid model. [Scheduled trains](../native/app/rail.cpp) replace matching weighted groups after installed and Chrono groups load. Additional stock types can be preserved in the editor even where no native traffic class consumes them. A valid file reference cannot guarantee a complete model, a matching repaint or support for an articulated scheduled bus. The usual visual fallback policy applies if a model cannot be used.

## Space-time diagrams

```sh
build/omsi-timetable --project "$plan/practice.omt" \
  --diagram Local76 "$plan/local.svg" --reference Out --service-day 1992-06-01
```

Time advances to the right. Each row is a station occurrence in one reference trip. A horizontal span shows scheduled dwell. Sloping lines join consecutive calls. An open symbol indicates a pass point. A dashed span indicates omitted intermediate calls. A tour retains its color between departures. The SVG includes accessible labels and call titles. A diagram file must be new. Choose a fresh filename for a second export.

Without `--reference` the longest active station sequence supplies the rows. A tie retains the first encountered pattern. An explicit reference must occur on the selected line and survive any service-day filter. `--service-day` filters tours by weekday, public holiday and school period. It does not select a different Chrono network.

The renderer walks each pattern twice, once in each direction along the reference. It first matches exact object IDs in traversal order. When no exact ID exists, a nonempty name that appears only once on the reference can associate the opposite platform. A repeated name alone is ambiguous. The direction with more matched calls wins, with the forward direction winning a tie. A run with fewer than two matches is omitted. The totals distinguish missing call matches from omitted runs. A name-based chart match never authorizes a physical transfer or a through-run.

Row positions follow cumulative station distance with a minimum display spacing for nearby markers, so a very short section is exaggerated. Times above 24 hours remain on the same horizontal axis. Raw profile schedules and alignment decisions are cached per trip and profile. The chart has independent limits of 250,000 distinct pattern rows and 250,000 plotted calls. Restricting the service day or working with a subset of tours reduces density.

## Active layers and saved projects

The timetable lookup order is the selected project, active Chrono changes newest first and finally the base map. An edited file shadows the active installed definition of the same basename. An unchanged reference still resolves from the active installation. A saved manifest records its map and optional Chrono date. Passing conflicting values to the host is an error. A base project and a dated project require separate manifests.

```sh
build/omsi-timetable --map Berlin-Spandau --chrono 1991-06-03 \
  --import-line '130 & N30' --show --save "$plan/june.omt"
build/omsi-native --timetable-project "$plan/june.omt" \
  --schedule '130 & N30.ttl' --list-lines
```

Here `--chrono` on the workbench takes a date. When starting directly from installed data in the simulator, the corresponding options are `--chrono --date 1991-06-03`. The manifest lets the simulator infer both values. A warning about a change of terminal concerns the affected pair's through-run eligibility. It does not invalidate the other trips on that line.

### Layout and revision identity

The following schematic shows a project containing two authored definitions. The revision placeholder represents exactly 16 lower-case hexadecimal digits.

```text
practice.omt
practice.omt.data/
  <revision>/
    TTData/
      Local76.ttl
      Out.ttp
```

```text
OMSI_NATIVE_TIMETABLE 1
map "Grundorf"
chrono base
revision <revision>
```

A track project adds `.ttr` definitions. A group override adds exactly one `ailists.cfg` to this revision directory. No installed AI list is written. The canonical header is UTF-8 with LF line endings through the end of the `chrono` row. A dated header uses eight digits, for example `19910603`. To identify a revision, start FNV-1a at 14695981039346656037. Append the canonical header as one field, then each UTF-8 filename and its exact bytes as two more fields in bytewise filename order. Prefix each field with its unsigned length in eight little-endian bytes. For each byte, XOR it into the state, then multiply by 1099511628211 modulo 2⁶⁴. Render the final state as 16 hexadecimal digits, left padded with zeroes. The revision line itself is excluded.

The fingerprint lets a replay detect changed project contents and survives moving a manifest and its complete sibling directory together. It excludes installation paths, parent directory names and local timestamps. It does not authenticate a project or describe the contents of the inherited map. The same underlying installation, map version and vehicle data remain necessary.

A revision has at most 4,096 definitions, 4 MiB per file and 32 MiB combined. The reader checks regular files, forbids symlinked revision components and rejects duplicate case-folded names and unsupported file types. An existing project can be replaced only after its current revision verifies and the map and Chrono date agree. Identical contents reuse the prior version. New revisions are staged alongside the destination, files are flushed, and a rename publishes the completed directory before the manifest changes. Active sessions keep their original revision paths. Earlier revision directories remain available. Keep them with the project while using old replays.

### Export

```sh
build/omsi-timetable --project "$plan/practice.omt" \
  --export "$plan/practice-export"
```

The target folder must be new and its parent must already exist outside the installation. Export writes only project definitions. It does not collect the original map, inherited trips, vehicles, scripts or graphics. A standalone export is intended for inspection and interchange with native tooling. To drive the authored service, use the manifest. The writer emits supported timetable tags in UTF-8 and re-creates their meaning. Original comments, unused text, formatting, legacy code pages and unsupported extensions are outside the round trip.

## Integration and evidence

The public model is in [project.hpp](../native/timetable/project.hpp). `timetable::descriptor` reads the small manifest for map and date selection. `timetable::load` verifies the complete project, checks its relationships against the active map and returns a shared immutable `TimetableData`. An empty project path uses the ordinary active timetable. The service catalog, schedule, through-run driver and scheduled traffic use the same active definitions. `TimetableData::project_id` carries the revision into the host's replay checks.

The editable `Project` contains ordered lines, tours, departures, trips, profiles and overrides. [commands.cpp](../native/timetable/commands.cpp) applies transactions to a private draft. [project.cpp](../native/timetable/project.cpp) resolves the network, materializes schedules and validates references. [files.cpp](../native/timetable/files.cpp) handles publication and revision verification. [diagram.cpp](../native/timetable/diagram.cpp) returns data-only rows and calls as well as SVG. The desktop [workbench](../native/timetable/view.hpp) publishes render commands and accepts edits separately from the window adapter. A renderer port can reuse the same model and diagram geometry.

The recovered timetable manager documents [trip loading](../recovered/src/mc_timetable/TTimeTableMan.c#L527), [line loading](../recovered/src/mc_timetable/TTimeTableMan.c#L3101), [trip saving](../recovered/src/mc_timetable/TTimeTableMan.c#L4911), [line saving](../recovered/src/mc_timetable/TTimeTableMan.c#L6488), [profile refresh](../recovered/src/mc_timetable/TTimeTableMan.c#L9386) and [station insertion](../recovered/src/mc_timetable/TTimeTableMan.c#L14522). The [trip assistant](../recovered/src/mc_form_tripassistant/Tform_tripassistant.c#L178) uses available links and [adds stops](../recovered/src/mc_form_tripassistant/Tform_tripassistant.c#L93). The manager also covers [loading](../recovered/src/mc_timetable/TTimeTableMan.c#L65), [writing](../recovered/src/mc_timetable/TTimeTableMan.c#L4631), [creating tracks](../recovered/src/mc_timetable/TTimeTableMan.c#L12981) and [adding entries](../recovered/src/mc_timetable/TTimeTableMan.c#L14144). The form handlers for [new tracks](../recovered/src/mc_form_newtrack/Tform_newtrack.c), [adding stops](../recovered/src/mc_form_tripAddStop/Tform_tripAddStop.c) and [profiles](../recovered/src/mc_form_profiles/Tform_profiles.c) supply workflow clues. [Weighted groups](../recovered/src/by_address/0078.c#L471) and [depot type groups](../recovered/src/by_address/0078.c#L969) have separate readers. The recovered [AI list buttons](../recovered/src/mc_form_AIList/Tform_aiList.c) close a modal window. Input fields and the group-editing workflow here derive from the actual roster records and the native consumers. Command files, revision publication, shortest-distance routing, safety limits and chart matching are independent Linux implementations.

## Reproducing the checks

```sh
cmake --build build --target timetable-test omsi-timetable omsi-native -j 4
ctest --test-dir build -R timetable --output-on-failure
python3 tests/timetable/installed.py --game-dir "$OPENBUS_DIR" --build build \
  --berlin --desktop
```

The ordinary fixture uses a generated map, directed links, a legacy track, a holiday calendar and generated services. It exercises profile interpolation, copy and insertion, invalid overlaps, inherited references, service-day masks, overnight timing, diagram matching, UTF-8 text, project consistency and output protection. The fixture also loads two synthetic road segments, rejects a reversed lane, skips a marker on an upper deck, projects ordered stops, preserves allowed-lane data and drives the editor with simulated pointer input. AI-list tests cover Chrono changes, partial and unavailable stock, path restrictions, unchanged groups, date checks and undo. No installed content is required for that test.

The optional [installed check](../tests/timetable/installed.py) runs in a temporary directory. It checks the Grundorf assistant, saves a new linked service, parses an exported SVG, reopens the project, rejects a broken edit and verifies both legs by driving all 14 rows. On the reference installation the run boarded and unloaded six passengers at the early clock, with 13 controlled entrances and no red entries, speed warnings or contacts. A second tour drives two projected motor tracks, checks vehicle groups, rejects a disconnected path and verifies an active rail service. `--berlin` imports and reopens both the base 5 & 5N and dated 130 & N30 and checks the project bus roster in a live scene. Two geometry-only searches exercise the 80-lane Grundorf loop and the short Berlin service. The full installed suite covers 45 player visits including the three in Berlin, or 42 with Grundorf alone. `--desktop` captures each of the six panels at 936 × 585 and checks for distinct nonempty PNGs. Omit the desktop option when the window backend was disabled.

The editor requires supported record types. In particular, it rejects unrecognized trip directives, including train reversal directives. A project can still reference an unchanged installed definition through the simulator's own reader. Timing validation cannot predict every interlocking, fleet substitution, broken lane or traffic delay. Always check the intended start, HOF and directions on the map being edited.
