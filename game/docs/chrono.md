# Date-dependent maps and timetables

A map can contain several `Chrono` subdirectories. Each describes a change for a particular range of dates. The native implementation uses the same local calendar day for service discovery, station names, station links, map geometry, path rules, ticket packs and money references. This matters on Berlin-Spandau, where a vehicle can start on a service introduced in 1991 at a stop renamed again in 1994. It also matters on Grundorf, where roadworks appear only during a two-week period.

A base map remains usable without any Chrono content. All parsing is read-only. The loader builds a per-session view in memory. It does not merge files on disk, patch the original map or generate a simulator cache.

## Choose a date

The commands below use a Linux build with the desktop backend disabled. Replace the installation root when necessary.

```sh
cmake -S . -B build/calendar -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/calendar --target omsi-native chrono-test situation-test --parallel
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
RUN=build/calendar/omsi-native

"$RUN" --map Berlin-Spandau --chrono --date 1986-09-29 --list-lines
"$RUN" --map Berlin-Spandau --chrono --date 1994-07-07 --list-lines
"$RUN" --map Berlin-Spandau --chrono --date 1994-07-07 --schedule 137.ttl --list-lines
"$RUN" --situation 'Nur für Fortgeschrittene.osn' --headless --frames 60
"$RUN" --map Grundorf --chrono --date 1992-04-01 --headless --frames 60
```

When starting from a map, `--chrono` enables the calendar view. A date supplied without that switch still controls the clock and seasonal presentation. A [saved situation](situation.md) normally enables the calendar automatically. `--base-timetable` selects the base data for a situation and suppresses the geometry overlays as well. Choose one of these modes. Explicit `--date` overrides a saved date.

### Avoid stale services

1. Select the map, calendar mode and date before listing the lines. Names and counts can change even between two days in the same month.
2. Inspect the desired line for the same date. The file basename is the line selection key. A trip's displayed route number can differ from its file name.
3. Use zero-based tour and trip ordinals from that view. Re-list after changing date. Avoid reusing an ordinal from a different version of the file.
4. For a saved situation, use `Timetable::file` only when it is populated. A missing, ambiguous, disabled or unloadable saved service produces a warning. A saved stop cursor must separately satisfy `0 <= next_stop < stops`. Choose `--schedule none` for an intentional free drive or select another verified service.
5. A date change can remove a road or move the starting platform. Use a map entry or `--match-trip` when the saved position and selected route no longer agree.

The native launcher checks an explicitly supplied timetable path against the selected view. The same basename in a later active folder can supersede an older complete path. Requests for an unavailable file report an error instead of silently reusing an inactive line.

## Shared calendar contract

The public types are in [service.hpp](../native/service.hpp) and [world.hpp](../native/world/world.hpp). `omsi_script` supplies the calendar and service readers. `omsi_world` supplies the date-aware tile loader.

```cpp
#include "service.hpp"
#include "world/world.hpp"

void example(const openbus::Content& content) {
    const auto folder = content.require("maps/Berlin-Spandau");
    const auto day = std::chrono::year{1994}/std::chrono::July/7;
    const auto layers = openbus::active_chrono(folder,day);
    auto view = std::make_shared<const openbus::TimetableData>(
        openbus::TimetableData::load(folder,day));

    openbus::ScheduleSelection selection;
    selection.timetable = view;
    selection.tour = 5;
    selection.trip = 11;
    const auto service = openbus::Schedule::load(view->file("137.ttl"),selection);

    // The terrain object must outlive the loader.
    auto terrain = openbus::TerrainMap::load(folder);
    openbus::world::Loader loader(content,folder,terrain,day);
    const auto tile = loader.load(terrain.find(2393,11276));
    (void)layers;
    (void)service;
    (void)tile;
}
```

`active_chrono` and `TimetableData::load` accept a local map directory. Resolve that directory through `Content` before calling them. Each creates its own map-rooted resolver. `active_chrono` returns `ChronoLayer` entries in application order. `folder` is canonical, `disabled_lines` contains explicit names and `ticket_pack` and `money_system` contain raw relative references. Resolve the latter through the installation root. The [app](../native/app/options.cpp) uses the last nonempty active setting unless an explicit ticket pack was selected.

`TimetableData::load(folder)` with no date reads only the base timetable. `TimetableData::load(folder,day)` applies active changes. A single immutable view can be shared by many schedule loads. `ScheduleSelection::timetable` takes precedence over `service_date`. If a caller supplies only `service_date`, `Schedule::load` derives the map from the canonical `TTData` or `Chrono/<layer>/TTData` path. An explicitly selected Chrono file without a date uses just its own folder and base TTData. A standalone trip outside those conventions uses adjacent data. Use a dated view whenever other active layers can supply a dependency.

A `world::Loader` with no date reads base tiles. A loader with a date indexes the active tile filenames during construction. Call `load(index)` for each visible region using the same loader. Reconstruct the loader and timetable view when switching service date, then invalidate streamed regions and route bindings. These objects are snapshots of the selected day. They do not hot-reload files or switch layers in place at midnight. The terrain cache and loader remain owned by their calling thread.

## Activation and precedence

[service.cpp](../native/service.cpp) examines `Chrono/<directory>/Chrono.cfg` directly beneath the map root. All active directories are sorted by path in ascending order. This is deterministic on Linux and follows the numbered layer names observed locally. The loader skips symlinked layer directories. A resolved descriptor or timetable directory must retain its expected name and parent. The loader checks file types and does not follow symlinked timetable entries or tile patches.

| Descriptor record | Interpretation |
| --- | --- |
| `[startdate]` | First active day, inclusive, represented as a decimal `YYYYMMDD`. |
| `[enddate]` | Last active day, also inclusive. |
| Only one boundary | The other side is unbounded. |
| Neither boundary | The layer is inactive. |
| `[deactivate_lines]` | Count followed by line names without `.ttl`. Removes those earlier definitions before adding the layer's own files. |
| `[ticketpack]` | Relative ticket pack filename, for example a dated Berlin tariff. |
| `[moneysystem]` | Relative currency definition filename. |

The reader rejects impossible calendar dates and reversed ranges. A malformed descriptor does not silently activate a layer. Two local BRT Berlin lists declared more entries than were present. The parser reads at most the declared count, stopping at EOF or another command. Only the names actually present are suppressed.

### Timetables and station names

Base `TTData` is indexed first. Each active layer removes listed lines and then supplies its local `.ttl`, `.ttp` and `.ttr` overrides. Matching is by basename with ASCII case folding. A later layer can reintroduce a previously deactivated line. Removing a line leaves shared trips and tracks available to other lines. References must be single basenames. Absolute paths, directory traversal and ambiguous case variants within a single folder are rejected.

* `lines` contains the effective TTL files sorted by folded filename.
* `folders` contains existing TTData directories in **highest priority first** order, with the base last when present.
* `stop_lists` and `link_lists` contain existing `Busstops.cfg` and `StnLinks.cfg` paths in the same priority order.
* `file(name)` returns the effective canonical file. A missing or inactive name raises a diagnostic.
* `Schedule::timetable` retains the shared view so route construction can use the exact same link files.

The first `[busstop]` for an object ID wins when scanning highest priority first. A later name can override the earlier name while the base still provides the required distances. A `[StnLink]` is keyed by its ordered pair of object IDs. The first record for that directed pair supplies length. Reverse travel requires its own record. The first load needing `[station_typ2]` builds the stop and distance index. Concurrent readers share this read-only result through `std::call_once`. This avoids reparsing the station files for every time profile.

[Route construction](../native/app/route.cpp) reads the same prioritized list and chooses the same first directed pair. It consumes path entries and offsets for that leg from one record. It can therefore join an overlay leg to adjacent inherited legs. [The navigation catalogue](../native/navigation/catalog.cpp) uses the prioritized station and path lists for platform and spawn matching. The [scheduled traffic subsystem](scheduled-traffic.md) additionally applies tour-day and holiday logic. Manual selection of a named historical service is distinct from automatic scheduling by weekday.

## Geometry and traffic rules

[chrono.cpp](../native/world/chrono.cpp) associates each active `.map` patch with the matching base tile basename. Only matching tiles allocate selection tables. The existing [map grammar](../native/world/parse.cpp) parses both base and patches, with additional changes enabled only while reading a patch. Changes are applied before resolving the scenery or spline definition, generating contact surfaces, finding stops, binding lights or building the road graph. `Tile::chrono_files` exposes the applied patches in order.

| Patch commands | Effect |
| --- | --- |
| `[selobject]` or `[selspline]` | Selects by object ID or spline ID in this tile. The two namespaces are separate. A stale ID emits a warning and clears the owner, so later changes cannot leak onto a previous selection. |
| `[delete]` | Marks the selected ID for removal. A deleted parent hides its attached children. A deleted spline hides its own attachments. |
| `[typ]` | Changes a selected object to another SCO or a selected spline to another SLI. Transform, identity, rules and existing labels remain unless explicitly changed. |
| `[relabel]` | Reads a count and replaces the object's full label list. Blank entries are preserved. A maximum of 4,096 labels is enforced. |
| `[rule]` and `[kill_rule]` | Add, replace or remove a rule by local path index, rule name and traffic group. Group-specific rules remain separate. |
| `[spline]`, `[spline_h]` | Append ordinary spline records, including a height-constrained segment when present. |
| `[object]`, `[attachObj]`, `[splineAttachement]`, `[splineAttachement_repeater]` | Add regular placements using the same local coordinate and attachment rules as the base map. The spelling of `Attachement` follows the file format. |
| `[varparent]` | Supplies the variable parent for an added or selected object. |
| `[spline_terrain_align]` | Sets the object's terrain-alignment flag when the owner is an object. Sets the spline alignment mode to 1 when the owner is a spline. |
| `[spline_terrain_align_2]` | Supplies an explicit spline alignment mode. |

Attachments store spline array slots, while selection and path references use IDs. A slot must continue to identify its original segment after other segments disappear. The loader waits until all changes have been read, compacts segments and their path-rule lists together, and remaps surviving attachment slots. It preserves the normal order of parent and child declarations. A later patch can select an object added earlier in the same tile.

The resulting route and collision geometry is generated by the ordinary world pipeline. A deleted road contributes no path or road surface. Explicit density, speed and priority changes reach the [traffic implementation](../native/world/traffic.cpp). Private road users honor group-zero settings. A declared zero-density branch is skipped by ordinary ambient traffic. The loader retains paths for the player and fixed scheduled services. It does not generate a detour for a route with no valid links.

### Boundaries

The current implementation reads the observed layer commands above. It does not regenerate the simulator's terrain cache. Local `.map.chronoterrrelevant` files are markers. The terrain heightfield remains the base grid, with contacts from the current roads and junctions. A patch can therefore leave a visible ground-height difference around a remodeled junction. A patch cannot introduce a new global tile that the base terrain map never lists.

The timetable resolver uses one effective record per directed station pair. It does not independently evaluate every legacy per-entry Chrono requirement, prohibited-layer list or editor-only scenario toggle. Duplicate alternatives within a single file use first occurrence. The loader does not implement date changes to every vendor-specific AI list, plugin or save extension. Availability of an object's model still depends on [the native asset importer](assets.md). A placed object with an unreadable mesh can use a separate original substitute where one is available.

## Checks and local measurements

```sh
ctest --test-dir build/calendar -R '^(chrono|situation)$' --output-on-failure
build/calendar/native/world/chrono-test "$OPENBUS_DIR"
```

Without a game root, [chrono-test](../tests/world/chrono.cpp) uses generated files and a temporary terrain grid. It checks both date boundaries, a layer with only an end, out-of-order directory creation, type and label replacement, a deleted parent and spline, attachment remapping, group-specific rule removal, changes targeting earlier additions, unknown selectors and an invalid type. The [situation test](../tests/situation/situation.cpp) independently verifies deactivation and reintroduction, mixed-layer distances, missing dependencies, inheritance and rejected stale selections.

With an installation path, the probe also loads the supplied maps. Each timetable check opens every distinct trip and time-profile pair referenced by the active lines. All pairs in the following table resolved locally. The geometry checks load all 329 terrain-backed Berlin tiles on each of four test days. Together they exercised all 253 Berlin patch files plus the single Grundorf patch. The counts describe this installation and can change after map edits.

| Map and date | Active lines | Trip entries | Distinct trip/profile pairs | Patches applied | Modified tiles | Placed objects | Splines | Stops |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Berlin-Spandau 1986-09-29 | 23 | 4,418 | 128 | — | — | — | — | — |
| Berlin-Spandau 1989-04-15 | 23 | 4,422 | 125 | 14 | 14 | 40,820 | 2,486 | 263 |
| Berlin-Spandau 1990-01-01 | 24 | 4,578 | 129 | 99 | 81 | 40,754 | 2,489 | 263 |
| Berlin-Spandau 1991-06-02 | 25 | 4,691 | 138 | 208 | 108 | 40,687 | 2,489 | 268 |
| Berlin-Spandau 1994-07-07 | 27 | 4,747 | 144 | 244 | 108 | 40,758 | 2,489 | 270 |
| Grundorf 1992-04-01 | 2 | 130 | 3 | 1 | 1 | 291 on the affected tile | — | — |

Grundorf `tile_1_1.map` contains 157 placed objects on 31 March and 291 on 1 April 1992. The work site is active through 14 April. The check confirms barrier ID 8832, removal of ID 8968, zero ambient traffic density on spline 18 path 0 and the 30 km/h rule on path 2.

Berlin stop 381305 is called Stadtgrenze in the earlier checks, Bergstr in June 1991 and Hahneberg in July 1994. The 1994 line 137 profile still inherits its 19.7 m approach from the base links. The name at the physical marker and the name in the service agree. The Berlin survey reported one existing base-map warning for attachment 627931. Its local repeater names spline slot `-1`. The loader leaves this unmatched occurrence out.

### Recovery references

| Location | Evidence used |
| --- | --- |
| [TChrono.CheckScenario](../recovered/src/mc_chrono/TChrono.c#L35), `005a6bec` | Both endpoints are inclusive. A layer with neither boundary is inactive. |
| [TMapKachel.loadMapFile](../recovered/src/mc_mapclass/TMapKachel.c#L538), `007922a0` | Local selectors, overlay commands, rule context and object versus spline alignment. |
| [Object alignment writer](../recovered/src/mc_mapclass/TMapKachel.c#L4766), inside `00798394` | The original `[spline_terrain_align]` spelling is also emitted for objects. |
| [LoadStnLinkList](../recovered/src/mc_timetable/TTimeTableMan.c#L1657), `0072a4c0` | Layer-indexed link lists and ordered track entries. |
| [LoadBusstopList](../recovered/src/mc_timetable/TTimeTableMan.c#L2590), `0072b2f0` | Stop IDs and Chrono rename records. |
| [LoadLine](../recovered/src/mc_timetable/TTimeTableMan.c#L3101), `0072bc3c` and [RefreshProfile](../recovered/src/mc_timetable/TTimeTableMan.c#L9386), `00734374` | Tour selection, trip references, profile timing and distance-based interpolation. |

The sorting and conflict decisions described here are explicit native implementation choices. Successful file and geometry checks do not establish exact historical parity with every Windows scenario.
