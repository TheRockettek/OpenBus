# Native service selection and automatic driving

The player route, timetable catalog and automatic driver are CPU-side C++23 components. The driver is a test operator for a simulated bus. It follows station-link geometry through the same throttle, brake, steering, gear and button interfaces as an interactive operator. The vehicle still runs its installed scripts, generates wheel forces, negotiates the suspension and samples the current road. This controller has no application to a real vehicle.

## Multiplayer maps

Fresh interactive desktop drives default to **Online Mode** on the [OpenBus minimap](https://minimap.openbus.gg). Open **Settings → Network** to choose **Offline Mode** or edit your public display name. The default name is `Driver`. Apply saves both choices. To start offline from the command line, use `--offline`.

Use `--multiplayer https://your-server.example` to select another server for a launch or `--multiplayer http://127.0.0.1:8080` for local testing. The game posts updates over HTTPS and the browser subscribes over secure WebSockets. Windows uses WinHTTP and Linux needs a build with libcurl.

Anyone with access to the viewer can see your alias, simulated position, heading, bus, line, horn, speed, passenger count and trip progress. The progress counter excludes waypoints and starts again on the next trip. On the driving minimap, click a teal player marker for details. Amber indicates a horn. Nearby players appear in 3D by default. Turn off **Show online buses in 3D** under **Settings → Network** to keep just the markers. A missing bus uses a stable random AI model from the map when stand-ins are enabled and available. Remote buses have no effect on local collisions or traffic. The game exchanges positions up to ten times per second and smooths movement each frame. If updates stop, prediction lasts at most 120 ms.

The web directory shows published maps with at least one eligible passenger route, busiest first. Unlisted maps still support multiplayer. Each card shows how many drivers are online. Select a published map with zero drivers to browse its routes. Choose a route to see any published IBIS codes and select a departure to inspect the scheduled passenger calls. Times after midnight keep the previous service day, so 25:00 means 01:00 the following morning.

To export all installed maps, build OpenBus and run `python tools/export_vectors.py` from `game/` with Python 3.10 or later. This writes a JSON file per map to `build/vectors/`. Use `--binary PATH` for a custom build, `--game-dir DIR` for a specific installation, `--output DIR` for another destination or `--jobs 1` to process maps sequentially. For one map, create the output directory first and run `omsi-native --map Grundorf --export-map build/vectors/Grundorf.json`.

Check the summary before publishing. Partial files have no road geometry or have gaps where tiles, routes or station links were skipped. The batch continues after errors and returns a nonzero exit code for incomplete exports. It leaves older files for removed maps in place. Start the service with `-maps` pointing at the approved export directory. Exports include lines marked `[userallowed]` with at least two mapped passenger stops per variant. Pass-through waypoints do not count. Repeated departures share one route entry. The web map can display all available variants or highlight a selected one with its stops. A grid remains available without published geometry.

If incompatible editions share a folder name and tile layout, set the same `--map-revision NAME` on the export and all matching clients. Only publish geometry and timetable information you have permission to share.

## Running a complete service

A local installation supplies the vehicle, map, depot, fonts, schedule, scripts and tickets. The following commands build the simulation-only executable from the simulator root (`game/`). A desktop build can run the same controls in a window by enabling the desktop target and omitting `--headless`.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build-service -DCMAKE_BUILD_TYPE=Release -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON
cmake --build build-service --target omsi-native navigation-verify -j 3

build-service/omsi-native --headless --autodrive --map Grundorf \
    --schedule 76.ttl --tour 0 --trip 0 --spawn 0 --frames 22500

build-service/omsi-native --headless --autodrive --map Grundorf \
    --schedule 76.ttl --tour 0 --trip 1 --spawn 3 --frames 22500

build-service/native/navigation/navigation-verify "$OPENBUS_DIR"
```

Trip 0 runs from Bauernhof to Krankenhaus. Trip 1 uses the opposite direction, with a different starting entry point. The first two scheduled markers on each service share a stop name. They represent separate places on the turning loop. Keep their object IDs when matching stations. The application indexes tours, trips and spawns from zero.

The fixed step is 20 ms. A 22,500-frame run covers 450 simulated seconds. If the service finishes sooner, the driver holds the bus parked for the remaining ticks. Read `completed` and `served` in the final output. The reported `route_paths` count describes the resolved authored route geometry. The player keeps referenced lane and stop data independently of the visual streaming range.

Use `--list` with the selected map to inspect available vehicle entry points. The `--verbose` output includes coordinates, marker IDs, path counts and the current selection. A `--trace` destination outside the content installation records tick, time, position, heading, speed, distance, engine speed, gear, parking state, control values, doors, stop index, passenger count, missing-surface state, lane match, speed-limit observations, approaching signal and cumulative crossing counts. For controller development, repeat a run with a fixed seed. `--no-traffic` isolates route and vehicle behaviour from the surrounding followers. The timetable clock and simulation clock are separate inputs. The driver observes the physical stop sequence and traffic signals. It waits for the next scheduled departure at a shared through-service terminal. Intermediate stops depart after passenger exchange by default. Pass `--hold-for-time` to keep the doors open at an early call until its timetable departure. Waiting at through-service terminals applies in either mode. The [clock and punctuality rules](drivers.md#clocks-and-punctuality) describe the reference day and reporting policy.

## Components and ownership

| File | Purpose |
| --- | --- |
| [service.hpp](../native/service.hpp) and [service.cpp](../native/service.cpp) | Schedule selection, timetable profile loading and interpolation |
| [catalog.hpp](../native/navigation/catalog.hpp) and [catalog.cpp](../native/navigation/catalog.cpp) | Line, tour and trip enumeration, start-point suggestions and menu text |
| [route.hpp](../native/app/route.hpp) and [route.cpp](../native/app/route.cpp) | Matching schedule stops to loaded markers, directed station links and passenger exchange |
| [autodrive.hpp](../native/navigation/autodrive.hpp) and [autodrive.cpp](../native/navigation/autodrive.cpp) | Vehicle control, driver phase and operator-facing status |
| [session.cpp](../native/app/session.cpp) | Simulation tick order, stream changes, trace and command handling |
| [installed.cpp](../tests/navigation/installed.cpp) | End-to-end two-way drive checks against local data |

`omsi_navigation` links to `omsi_session`. The controller accepts a live `app::Session`. That session owns the bus, landscape, background traffic and active route. The driver owns its phase, timers, projected distance, brake filter, amber stop decision and status. It can be destroyed or replaced without moving the bus. Reset it when changing operators. A session reset or a change of stop index automatically forces reacquisition.

```cpp
#include "navigation/autodrive.hpp"

void exercise(openbus::app::Session& session) {
    openbus::navigation::Driver driver;
    for (int i = 0; i < 22500; ++i) {
        auto controls = driver.update(session, openbus::app::tick);
        session.step(controls);
    }
    session.finish();
}
```

A client should call `update` exactly once before each simulated tick. Reusing the return value across several ticks can delay control decisions. Multiple calls before a single tick can operate buttons more than once. For an interactive renderer, accumulate elapsed time on the CPU and interpolate presentation separately. A paused simulation should advance neither the driver nor the session.

## Timetable data

A map's `TTData` folder contains line files, trip definitions, station records and links. `[newtour]` in a `.ttl` file starts a tour with a name, vehicle group and day mask. An `[addtrip]` record chooses a trip basename, profile index and departure in minutes from the service-day boundary. The same trip definition may appear many times. A `.ttp` file supplies the destination and line label, stop sequence, one or more profiles, manual timing anchors and stopping mode overrides.

`Schedule::load` handles `.ttl` and `.ttp`. For a line, supply the tour and trip ordinals and leave `profile` at zero because the selected departure determines it. For a trip file, select the profile and leave the tour and trip selectors at zero. `start_seconds` overrides the timetable departure when requested. A value after midnight can exceed 86,400 seconds. Preserve that value for ordering and display the intended service day consistently.

The modern `[station_typ2]` format references a bus-stop object ID. `Busstops.cfg` supplies its UTF-8 display name and tile index. `StnLinks.cfg` supplies distances between pairs of consecutive stop IDs. The older `[station]` format carries the stop name, formal ID, cumulative distance and local path offset directly. It uses [per-trip tracks](#legacy-track-files) for its physical route.

The schedule loader interpolates unspecified times by distance between the previous and next manually timed anchors. If two anchors have equal distance it uses their time midpoint. A timetable marker can have distinct arrival and departure times. When comparing a simulation trace to printed times, take account of the selected profile, departure override, day boundary and any explicit timing anchors.

### Legacy track files

The [original station reader](../recovered/src/mc_timetable/TTimeTableMan.c#L817) and [track reader](../recovered/src/mc_timetable/TTimeTableMan.c#L246) distinguish the timing coordinate of a stop from its position along one lane. A `[trip]` with a track basename selects a `.ttr` file in the same layered timetable view. The filename resolver accepts a basename only. The [native reader](../native/service.cpp) retains the following coordinates.

| `[station]` field, one-based | Interpretation | Consumer |
| --- | --- | --- |
| 1 | Unique formal ID of the placed stop | `ScheduledStop::object_id`, exact marker lookup and transfer validation |
| 2 | Zero-based index into the ordered track entries | `LegacyTrack::Station::entry` |
| 3 | Timetable stop name | Driver and script display |
| 4 | Owning map tile of the marker | Catalog matching and optional distant stop loading |
| 5 | Signed lateral offset | Start or end of the clipped station link |
| 6 | Cumulative distance | Profile interpolation and published stop distance |
| 7 | Longitudinal offset within this track entry | First and last lane clip position |
| 8 | Preset alighting value in the source format | Unused by the native passenger model, which reads the physical stop's settings |

Each `[track_entry]` starts with the owner ID, path slot on that owner, map tile, historical ordinal within that tile and declared lane length. The original ordinal can become stale after a map edit. Resolve the tile and look for that owner and slot. Reader tags delimit successive entries so trailing selection lists do not shift ordinals. The track length used for timing includes the approach before the first stop and the run beyond the final stop. The road loader does not infer lane geometry from that sum.

For example, the synthetic test places the first stop 15 m into a lane with a 10 m approach. Its cumulative timetable coordinate is 18 m. A ten-minute profile over 70 m therefore reaches the first stop at `600 × 18 / 70` seconds. Its door station remains 15 m on the named lane. Subtracting the approach from 18 would incorrectly put the stop at 8 m. Physical and timetable coordinates can disagree after lane edits.

`Schedule::tracks` stores one section for an individual legacy trip and none for a modern trip. The section's `first_stop` shifts by the number of preceding stops during a through-run. Adjacent sections retain independent path clips at a shared stop. `Route::prepare` takes the inclusive path slice for each consecutive station pair, keeps the local start and end, and sends it through the same binding, direction, lane-change and surface checks as a regular station link. The path at a shared stand is intentionally present in both guides. A broken entry is never replaced by an unrelated modern link with the same IDs. Out-of-range or reversed entry intervals leave an empty guide. Track input is capped at 100,000 entries per trip and slicing is bounded by the track length plus station count.

The catalog resolves the marker and its motor lane separately. A marker can sit on another tile. A legacy trip without a resolvable first lane remains a timetable selection with no derived pose. Non-public rail trips use their own [rail geometry and service rules](rail.md).

### Browsing a local timetable

`navigation::Catalog(content, map_folder, service_date = {})` accepts a map directory or the path to its global configuration. The `Content` resolver supplies the case-insensitive installation root and path containment. Catalog entries own names, paths, start indices and numbers, with no dependency on the graphics subsystem. The catalog reads the current local files during construction. Reconstruct it after a map edit.

Without a service date, the catalog reads the base timetable. Providing a date loads a shared `TimetableData` index for the active layers. Each selected layer can deactivate or replace earlier lines while retaining other base files. The catalog visits stop lists and station links from the highest-precedence layer to the base map, keeping the first match for each stop ID or ordered pair. A new line can reuse a trip in an earlier layer or in base `TTData`. The profile loader, route builder and [scheduled AI](scheduled-traffic.md) use this same lookup policy. The optional date also reaches the map loader used to match the first two stops.

Use `--chrono --date YYYY-MM-DD` to select this mode explicitly. Situation imports request chronology unless `--base-timetable` is set. A standalone `--date` changes the operating calendar and environment while leaving the normal base line list available. Matching the timetable date to the world date ensures that the chosen platforms and route geometry agree.

`lines` uses case-folded filename order. `find` accepts the basename, the stem, or a path with either slash convention and returns an optional line index. `at(line, tour, trip)` uses bounds-checked array indices and throws `std::out_of_range` for a missing item. The `.ttl` file determines tour and departure order, including turns out of a depot. The optional `[userallowed]` tag distinguishes choices for a passenger-service menu. A tour retains its vehicle group and raw service-day mask.

Each unique pair of trip basename and profile is loaded once. The catalog adds each `[addtrip]` departure to that profile's final stop time. A destination comes from the trip's public destination field and falls back to the final stop name when absent. These can differ on a run with a loop or a depot movement. The display text gives the departure, end time, origin, destination and stop count. Clocks round to whole minutes. A trip starting at 23∶59 and taking four minutes displays an arrival in hour 24. Internally, the catalog preserves seconds past the original service day's midnight.

A missing or malformed trip retains its position in the source line with `available=false` and a warning. A syntax error in the line itself drops that file and records its error. A failed optional start lookup leaves a readable schedule available. The table distinguishes four possible start results.

| Result | Interpretation |
| --- | --- |
| `trip.spawn` has a value and `drivable` is true | A nearby entry passed the heading and projection tests for the first motor lane |
| `trip.platform_start` has a value | No authored entry matched. The first directed platform lane passed the checks below |
| `trip.spawn` has a value, `drivable` is false and `platform_start` is empty | A nearby entry exists but the lane or orientation test failed. Check the approach manually |
| Both optional starts are empty | No suitable nearby map entry or directed platform approach was found |

To match a modern trip start, the index looks up the first stop tile and the first directed lane of the first station link. It lazily decodes only the necessary tiles. A temporary cache retains stops and path geometry while matching. A second cache reuses results for modern trips sharing the same first two platform IDs. Legacy starts always resolve against their own track. Deleted links can retain negative start ordinals and negative tile numbers, even in maps whose active services never use these records. The catalog treats them as unresolved paths without disabling entry lookup on unrelated lines.

1. Place the entry, stand and lane in the same map coordinate system. Reject entries on missing terrain, more than 90 m away horizontally, or more than 8 m away vertically.
2. Rotate the entry's local forward vector by its quaternion. Project the entry onto horizontal lane segments and extend the first segment up to 30 m backwards.
3. Require a lateral error of at most 6 m, forward-direction dot product of at least 0.5, and a projected station no more than 10 m beyond the stand. These are native heuristics for a vehicle that must be able to pull up to the stand.
4. Prefer the smallest value of `distance + 3 × lateral_error + 15 × (1 − alignment)`. Every unmatched candidate receives a penalty of 200 m instead. Ties retain the earliest entry in the file.

A positive match checks only the first approach. The remaining links, width of turns, vehicle choice and traffic can still affect a complete service. On the reference installation Grundorf yielded 2 lines, 3 tours, 130 departures and 112 matched user departures. Berlin-Spandau yielded 23 lines, 137 tours and 4,418 departures. All 4,418 trip definitions and profiles resolved. The five user lines had the following authored entry matches.

| Line | Matched | Total departures |
| --- | ---: | ---: |
| 13N | 6 | 15 |
| 5 & 5N | 640 | 689 |
| 5E | 196 | 314 |
| 92 | 487 | 522 |
| 92E | 72 | 97 |

Use `--list-lines` on the map or restrict it to a specific schedule file. `--match-trip` chooses the directed platform pose if supplied by the catalog, otherwise the suggested authored entry. With neither available it requests an explicit start. It sets the world clock to the selected departure modulo 24 hours, accounting for any `--departure` override. An explicit `--spawn`, saved pose or `--time` takes precedence for its own field. Quoting protects filenames that include spaces or shell operators.

The journey picker also matches the selected departure time when starting or restarting a service. A deliberately chosen simulation time remains available in the picker.

```sh
build-service/omsi-native --map Berlin-Spandau --list-lines --schedule "5 & 5N.ttl"

build-service/omsi-native --headless --autodrive --map Berlin-Spandau \
    --schedule "5 & 5N.ttl" --tour 0 --trip 1 --match-trip --frames 140000

build-service/omsi-native --headless --autodrive --map Berlin-Spandau \
    --schedule "5 & 5N.ttl" --tour 0 --trip 2 --match-trip --frames 140000
```

### Starting on a platform lane

The catalog retains the original `spawn` field and the result of its authored entry test. With no positive authored match, it can also produce `platform_start`, a tile-local `app::SavedPose`. This matters on short duties that start halfway along another line or at a terminal with one entry for several bus stands. The fallback uses the following evidence.

1. Read the first two stop IDs from the selected timetable pattern. Resolve the first marker in the tile listed in `Busstops.cfg` or in its legacy `[station]`. When there is no tile listing, try the tile of the path containing the first station. Require an exact ID match.
2. Select the first station's entry slot from the directed `[StnLink]` or `.ttr` track. The path must have the specified owner and slot, vehicle kind 0 and a single direction. Reverse a direction-1 point list. Reject pedestrian, rail and bidirectional candidates.
3. Scale the declared station offset to the measured path length. If the nominal point is over 8 m from the marker, try a closer projection onto this same path with less than 3 m of vertical separation. `Guide::station` implements this conservative correction for both the catalog and the running route.
4. Require at least 6 m of approach on the path. The lane point at the stop must be within 8 m horizontally, 1.5 m vertically and 2 m measured along the marker's forward vector. Require the lane and marker headings to have a dot product of at least 0.85.
5. Place the bus origin 6 to 10 m before the stop, leaving 5.5 m behind the origin for the rear whenever the lane permits. Estimate heading over the three metres on each side of that point. Reject a change in direction below 0.85 alignment or a height difference above 1.5 m relative to the station point.
6. Store the pose in the path tile's coordinate frame. For the horizontal direction `d`, set `yaw = atan2(d.x, d.z)` and use quaternion `(0, sin(yaw/2), 0, cos(yaw/2))`. The loader does not create a new `global.cfg` entry or change the source map.

A full catalog survey found 112 authored starts in Grundorf. For Berlin base data there were 1,401 authored matches and 236 derived poses among 1,637 user departures. On 1991-06-03 Berlin had 1,493 authored matches and 241 derived poses among 1,734 user departures. These are start eligibility counts. They do not establish completion or obstacle clearance for every route. The installed `--platform` check drives the 26-stop line 137 from U Rathaus Spandau to Bhf Falkensee using a derived pose.

### Short approaches

When a stop lies less than 6 m into its first segment, the automatic fallback needs more road behind the marker. A valid authored entry always wins. With no such entry, the catalog can extend the start by up to four predecessor lanes.

* If the trip explicitly names preceding paths, read them in reverse ordinal order and require each owner, slot and tile to match.
* With no explicit predecessor, search the current path tile and marker tile. Admit only a unique directed vehicle lane ending within 0.65 m horizontally and 0.45 m vertically of the start. Require alignment at least 0.9 and exclude any repeated owner and slot. Stop on ambiguous branches, an entry signal or a missing connection.
* Recompute geometric distance from the earliest accepted point. Apply the normal platform distance, heading, elevation and rear-clearance tests to the extended approach. Keep the station clip and the rest of the timetable unchanged.

This is a local start aid. It never follows an arbitrary branch to reach a distant depot. A trip can still have no viable starting pose. A nearby but unsuitable authored entry remains available to a human for inspection.

### Station-link headers

Each modern service leg uses an ordered pair of object IDs. Reversing the pair changes the path list. A repeated name such as Bauernhof is insufficient to distinguish two platforms or two phases of a loop.

| `[StnLink]` field in order | Meaning |
| --- | --- |
| 1 | Stated distance of this link, in metres |
| 2, 3 | Start and end stop object IDs |
| 4, 5 | Lateral offsets of the two stop markers from their paths |
| 6, 7 | Longitudinal stations inside the start and end paths |
| 8, 9 | Zero-based first and last relevant track-entry indices |

Each following `[StnLink_entry]` begins with the owning spline or object ID, path slot within that owner, tile index and declared relative path distance. Additional chronology and routing fields remain in the file. When several active files contain the same station-link pair, the first match in descending layer precedence wins. Other fields inside a duplicate record do not select a separate historical version.

The read-only Ghidra export for the examined executable identifies these fields in `TTTStnLink` and `TTTTrackEntry`. The loader at `0072a4c0` consumes the stop coordinates, track ranges, IDs, slots and lengths. `TTimeTableMan.LoadLine` at `0072bc3c` selects a trip and profile, and `RefreshProfile` at `00734374` supplies the interpolation evidence. Other builds may move the functions. The CPU trajectory controller and parameter choices are independent implementations.

### Directed guides and rendered lines

`Route::refresh` looks up a `LegPath` in the owning tile by `object_id` and `index`. It translates points to the scene's coordinate frame. Direction 0 preserves the sampled order and 1 reverses it. A two-way path is oriented toward the nearest available preceding point. The code constructs a `Guide` containing the full lane polyline, cumulative horizontal distance at each vertex, speed and signal spans, and the start and end distances of the actual service leg.

The declared path distance can differ from the measured polyline length because an offset lane on a curve follows a different radius. For an entry with declared length `L`, measured horizontal length `M` and cumulative begin distance `b`, the guide maps station `s` to `b + s M / L` and clamps it to the entry's interval. If the file omits a useful length, the measured distance is used directly. Lateral offsets are preserved in `StationLink` for future platform positioning. The driver uses the lane centre and a longitudinal door offset.

Adjacent legs may share a complete path. On the first outbound link of line 76, two entries are roughly 55 and 26.5 m long. The service starts approximately 10.3 m into the first and finishes 6.74 m into the second. The resulting travelled portion is roughly 51.4 m. Rendering both full entries for the first link and then the entire second entry again for the next link would draw a duplicated section and provide the wrong stopping distance. `Route::lines` clips the rendered rail of points to the two service stations while `Route::guides` retains the surrounding geometry for steering preview.

The route rebuilds after a landscape revision. Optional station distances distinguish currently unavailable endpoints from a stop exactly at station zero. Once a missing segment interrupts a sequence, the guide ends at the last loaded portion. The code also refuses to bridge a horizontal gap larger than three metres. The driver can approach the end of a loaded portion while waiting for another tile. This avoids steering in a straight line across substantial missing geometry. `Guide::largest_gap` records measured join separation for diagnostics.

### Lane changes, edited links and close platforms

Several Berlin links enumerate parallel path slots of a single spline. Traversing both slots end to end would require driving back to the start of the same road. The native builder instead processes consecutive parallel slots once, retaining their individual references for verification. It only merges slots belonging to the same spline and tile, with matching direction, path kind and vertex counts. Each neighboring pair must have corresponding endpoints no more than six metres apart. Object junctions stay as sequential path entries.

The spline sampler uses a common longitudinal grid. At fraction `t` of a traversal, the builder interpolates from its first lane to its final lane using `u²(3 − 2u)`. The normalized parameter `u` spans the usable interval and clamps to zero or one outside it. If a platform occupies the same road, the interval begins after its departure station or ends by its arrival station. This construction has zero lateral speed at the interval boundaries. It is a geometric approximation. Timing of changes, steering feel and interactions with surrounding vehicles are properties of the native simulation.

Some edited roads leave station offsets that disagree with the existing path geometry. The reader applies the following limited corrections.

* When the next leg starts beyond its first lane's declared length, use preceding entries only if the previous leg explicitly lists that exact owner, slot and tile after the arrival. Copy the recorded intervening references into the next approach and use the preceding arrival station. The shared path handoff at Heerstr 438–446 on line 92 exercises this case.
* When the incoming leg ends on the same path which opens the next leg, and the next leg locates its stand inside a later lane, compare the total of those earlier lengths plus the next departure offset against the previous arrival distance. Only if these agree within 0.5 m may the builder extend the incoming leg to the next stand. The edited split at U Rathaus Spandau on line 92 exercises this check.
* If the nominal station point lies more than 8 m from the actual marker, search only that declared lane for a closer projection. Accept it within 8 m horizontally and 3 m vertically. One return approach to U Rathaus Spandau on line 5 has an approximately 21 m mismatch. The correction leaves all other lanes and schedule timing intact.

These corrections are applied in memory. They leave the supplied installation and timetable distances unchanged. Counts of `Guide::references` include the reused entries and each original lane-change reference. The number of `Guide::lanes` can therefore be smaller. A missing authored tile leaves its corresponding endpoint absent. For the installed player route, referenced tile geometry is cached independently of scenery streaming.

The route also checks the bus's forward direction against the guide tangent at a platform. An opposite heading disqualifies the platform from initial nearest-stop selection, passenger requests and service. Without this check, a tight loop can count the next opposing platform while the rear doors are still at the previous stand. If a guide has no endpoint yet, manual driving retains the geometric stop-radius behavior.

### Dated junction changes

A replacement junction may reuse its object ID while assigning different meanings to the numbered paths. The base StnLinks references can then point into a pedestrian crossing, an unrelated turn or a missing slot. `Route::bind` attempts a constrained repair for a stand inside a junction. It requires consecutive links on either side of the stand. An individual leg with no usable neighbors stays unresolved.

* The last arrival entry and first departure entry must name the same tile, object and slot. Both offsets at the stand must agree within 0.2 m. At least four references across the two legs must belong to the same junction. A directed vehicle path on each side must provide an entry and an exit outside that owner.
* Scan only directed kind-0 motor paths of this same scenery object. Splines, two-way paths, pedestrians and rail paths are ineligible. Keep the existing chain whenever all its slots resolve and successive horizontal gaps remain at most 3 m.
* For a broken chain, a candidate can contain the station only if the recorded offset along that lane falls within 6 m of the marker horizontally, less than 1.5 m vertically and less than 2 m along the marker's forward axis. The local heading dot product must exceed 0.85.
* A directed join requires horizontal separation up to 0.65 m, vertical separation up to 0.45 m and heading agreement of at least 0.6. Search simple paths from the original entrance to the original exit. Accept exactly one chain with exactly one matching station. The implementation limits the search to 256 candidates, 32 steps and 4,096 visits. A second solution, exceeded bound, missing anchor or incompatible stop leaves the original references untouched.
* Reuse the matching lane at the end of the incoming leg and start of the outgoing leg. Preserve station offsets. Recompute lengths from the newly selected geometry. Normal joins, clipping and installed verification still apply.

One reference case is Berlin object 3215067. The dated junction `Kreuz_Falkenseer_Jugend_1991.sco` previously gave a discontinuity of about 180 m. The two directed chains through stands 3218673 and 3218674 use 12 and 11 paths, including platform slots 117 and 91. Their station offsets remain 50.7 and 19.3 m. The synthetic `updated_junction` test checks recovery and rejects a reversed marker, a pedestrian route and an ambiguous second channel. The [scheduled traffic survey](scheduled-traffic.md#validation) checks the same geometry for timed buses.

## Through-services

A player can continue for several consecutive trips on the same timetable tour without reloading the map, vehicle or cabin. The selector is zero-based. `--trip-count` includes the chosen first trip and accepts values from 1 through 256 in the host. A single trip retains the ordinary schedule loader.

```sh
build-service/omsi-native --map Grundorf --schedule 76.ttl \
    --tour 0 --trip 0 --trip-count 3 --match-trip --verify-trip --collisions

build-service/omsi-native --map Grundorf --schedule 76.ttl \
    --tour 0 --trip 0 --trip-count 2 --departure 23:52 --match-trip --verify-trip

build-service/omsi-native --map Berlin-Spandau --schedule "5 & 5N.ttl" \
    --tour 0 --trip 1 --trip-count 2 --match-trip --verify-trip

build-service/omsi-native --map Berlin-Spandau --date 1991-06-03 --chrono \
    --schedule "130 & N30.ttl" --tour 0 --trip 1 --trip-count 2 --match-trip --verify-trip
```

### Preparing the vehicle

The session calls `Route::join(content, line, selection, count, date)` before creating the bus and assigns the resulting immutable schedule to `vehicle::Config::prepared_schedule`. It returns an empty pointer for a count of one. A through-service needs a `.ttl` file. Each ordinal must exist in the selected tour and resolve to at least two stops. The first successful read supplies a timetable index reused by subsequent loads. Each trip can still name its own pattern, profile, line and destination.

`Route::services` holds a `TourLeg` for each trip. Its inclusive `first` and `last` indices refer to the combined stops array. The previous `last` equals the next `first`. A sequence of 8, 7 and 8 calls therefore becomes 21 visits. Both records at a shared terminal must have the same nonzero object ID. The combined stand keeps the incoming arrival and outgoing departure. Distances increase from the accumulated terminal distance by the new trip's distance from its own first station. Stops elsewhere remain separate even when their names or IDs repeat.

Before accepting the plan the loader decodes path and stop geometry around each handover. It requires a located terminal, two fully resolved station links, ordered start and end distances, horizontal separation no greater than 7 m, vertical separation no greater than 2 m, a direction dot product of at least 0.6 and a longitudinal mismatch no greater than 2 m. A terminal with parallel arrival and departure lanes can pass this test. For example, Nervenklinik has approximately 5.4 m lateral separation on the Berlin 5 return. The bus departs from its real standing position and steers onto the next lane. It never jumps across the gap. A handover between different stands, a missing link or a reverse movement requires a separately defined journey. There is no automatic depot transfer or wrap from the end of a tour to its beginning.

### Clocks and turnarounds

`--departure` shifts the entire sequence by one common offset relative to the first trip. An outgoing departure more than 12 hours earlier than the preceding trip's departure is unwrapped into the next day. Explicit timetable hours of 24 and above already carry their service day. Departures earlier than the incoming arrival by more than 50 ms are rejected. Within the rounding tolerance the combined departure is clamped to the arrival.

The service-day origin is the selected date minus the whole days in the first departure. During a terminal stop the route computes the current instant as `86,400 × days_since_origin + vehicle_time`. Each simulation tick updates `Route::layover` to the positive remainder until departure. A shift to 23∶52 on Grundorf therefore brings the clock through midnight while preserving the original separation between the two departures. The active Chrono geometry and schedule set stay fixed for the loaded session.

At the first door opening at the shared stand, `Route::select_service` changes the active leg. `Bus::set_service` updates the destination and onboard timetable information while keeping the existing stops, current vehicle, scripts, seats and cumulative statistics. The terminal has one passenger exchange. Through passengers may stay aboard. The alighting and boarding flows run during the wait, and a late arrival still needs to finish passenger exchange. The front-door controller holds the bus until the departure clock is reached. The final trip unloads everyone at its last stop.

At startup the nearest stand search considers only the first trip. `Route::seek` moves the timetable cursor for an explicit stop selection and updates the service metadata when that crosses a leg boundary. Initial sign overrides stay in place until a service change. A reset into the first leg restores that leg's service. The [scheduled traffic index](scheduled-traffic.md#service-calendar-and-clock) omits every player-owned ordinal of the selected tour. Other departures remain eligible.

### Passenger calls and waypoints

A timetable row can mark route progress without permitting passenger exchange. The [recovered profile loader](../recovered/src/mc_timetable/TTimeTableMan.c#L1405) reads `[profile_otherstopping]` by zero-based station index and the [trip classifier](../recovered/src/mc_timetable/TTimeTableMan.c#L10336) excludes value 2 when counting passenger calls. The native service reads that value from the chosen profile. A row with `stopping == 2` is a waypoint. Values 0, 1 and 3 currently use ordinary passenger handling. Further differences among those three values remain unverified. A route can contain a mixture of calls and waypoints. The policy follows the per-row profile data even on a trip with no line number or with a depot destination.

* `Route::waypoint(i)` distinguishes an ordered pass point. `Route::waypoint_halt(i)` marks the final waypoint or a waypoint shared by two non-passenger legs. Out-of-range indices return false.
* `Route::served_count` includes every completed timetable row. `Route::passed_count` counts just the waypoints. Subtraction gives the passenger calls completed. The host reports the split separately, which is useful for distinguishing a missing stop from an intentional pass.
* When manually driving with the doors closed, passing a previously observed berth in its travel direction advances the timetable cursor. A stationary call with no passenger exchange receives completion credit. A missed passenger call advances the cursor without crediting service. The route also loads station-owner tiles from the timetable even when all its road paths are in other tiles.
* At a transfer, coalesce the station once and preserve a passenger code if either trip requires a passenger call. A deadhead arriving at a public origin must allow boarding. A public service ending before a deadhead unloads riders there and admits no new ones. The selected departure's stopping code is kept independently on `TourLeg::starts_without_boarding` so that coalescing the row cannot erase this distinction. The last passenger call before a final sequence of waypoints also empties the vehicle.
* For a drive-through row, the bus must be near the correct stand and travelling in the permitted direction. Its front-door reference must be within 9 m horizontally of the measured guide station and no more than 1.1 m short along the vehicle's forward axis. The route advances the timetable cursor without a stop request, door cycle, ticket sale or passenger transfer. The vehicle's timetable adapter suppresses a passenger announcement when entering a non-stopping row.
* The last depot point requires a complete halt. A shared waypoint between two non-passenger trips also waits for the scheduled departure before proceeding. The automatic controller can finish and park at a non-passenger terminus with doors closed.
* A drive-through point can lie just before a bend, queue or traffic light. Speed planning therefore previews the outgoing guide before the current row changes. It checks its curve, lane limits and signal spans, and projects nearby traffic onto it when the station is within 60 m. If the outgoing link is unavailable, the current endpoint remains the safe braking target.

The shared station decision can be read as the following truth table. A halt in the first row also enforces any scheduled layover.

| Arrival row | Departure row | Combined row | Exchange |
| --- | --- | --- | --- |
| Waypoint | Waypoint | Waypoint halt | Doors closed |
| Waypoint | Passenger call | Passenger call | Board for the new service |
| Passenger call | Waypoint | Passenger call | Unload before the non-passenger leg |
| Passenger call | Passenger call | Passenger call | Apply the ordinary transfer policy |

### Platform demand and orientation

The host can place waiting passengers as the bus approaches. `Route::waiting()` is read-only. It returns zero for an unlocated stand, a completed route, a waypoint, a final public call or a shared platform whose onward leg permits no boarding. Otherwise the prediction uses the same service seed, stop ID and boarding range as the transfer code. It is capped by unoccupied capacity, clamping the onboard count to capacity first. A full bus can therefore show zero predicted boarders even where passengers will alight. Once the bus has arrived the method returns the actual remaining boarding queue. Polling it cannot admit a passenger, alter demand or advance the stop.

By default the route scales that seed value using `passengers::demand`. The percentage is `--passenger-factor`, from 0 to 500 with a default of 100. The second multiplier comes from the map's `[trafficdensity_passenger]` records in `global.cfg`. Hours are expressed as decimal hours and become seconds. The reader preserves duplicate or decreasing times in declaration order. The lookup wraps the vehicle clock into one day and interpolates the nonnegative factor. A map without records supplies 1. The resulting boarder count is rounded before applying the seat cap. An early-morning service on Grundorf can have much lower demand than a noon run. The multiplier does not scale capacity or alighting.

The route samples the clock at start and on each tick. It freezes the admitted count for a stand when the doors begin service. The loaded density curve and selected percentage survive a Home restart. `--no-map-demand` supplies a flat multiplier of 1 and is the comparison setting for journals recorded before map demand. The [timetable workbench](timetable.md) can change a service's departure and therefore its sampled demand without any change to the map.

`Route::stand_heading()` returns the travel heading in radians in the scene frame, measured from forward +Z towards +X. At the origin it considers the first outgoing guide's clipped start. At subsequent platforms it considers the incoming guide's clipped end. Sample one metre on either side and take `atan2(Δx, Δz)`. A missing station projection or a nearly vertical tangent falls back to the marker heading converted from degrees, or zero if the stand is unavailable. A renderer can use that heading to orient the waiting group along the stop. The platform position still comes from the actual marker. This method does not identify the precise curb edge, the side on which a vehicle's doors open or a safe walking route from an adjacent street.

### Validating handovers

`navigation-verify "$OPENBUS_DIR" --handovers` checks the installed catalog independently of driving a complete trip. It looks at every adjacent available pair on a user line with at least two rows on each side. It counts pairs sharing a stop ID and separately reports differing stands. For each distinct pair of trip names sharing the same terminal it loads the two profiles, assembles the schedule, decodes the transfer's road paths and checks that exactly one shared row remains. The ordinary loader also rejects a missing stand, overlapping service times, a request past the end of the tour or a different terminal ID.

| Reference map | Same-ID adjacencies | Distinct pairs joined | Different stands |
| --- | ---: | ---: | ---: |
| Grundorf, base | 110 | 2 | 0 |
| Berlin-Spandau, base | 1,530 | 100 | 25 |
| Berlin-Spandau, 1991-06-03 | 1,620 | 103 | 19 |

A pair with different stands can involve a remote depot or an adjacent but opposite-facing bay. The handover scanner reports that difference without manufacturing a connecting road. An explicit request to join the pair fails with both marker IDs. A valid shared ID and passing geometry check establish a connected transfer. They do not guarantee a trip will clear every traffic situation.

## Driver calculations

### Projection and steering

The controller starts from `vehicle::State::position` and heading. In the common X-right, Y-up, Z-forward frame the horizontal forward vector is `(sin h, 0, cos h)` and the right vector is `(cos h, 0, −sin h)`. `Spec::pivot` is a signed longitudinal position. The tracking point is the vehicle origin plus forward times that pivot. This matches the pivot used by the native horizontal integrator.

The nearest projected station is found by orthogonally projecting the pivot onto each candidate segment in the XZ plane. Each candidate is clamped to the segment. For an entry slightly before the first point, the first tangent can extrapolate up to 30 m backward. The first segment participates even when the entire current search interval lies before its first authored point. A Hamburg109 spawn needs that approach on consecutive updates. A new leg or changed landscape searches the full available guide. Subsequent ticks search around the previous station, from 4 m behind to 18 m ahead. This keeps the driver on the current branch of a loop. A lateral miss beyond 12 m causes a controlled hold with an explanatory status.

At speed `v` in m/s the pursuit lookahead is `clamp(3.4 + 0.65v, 4.5, 10.5)` metres. Sample the guide at the projected station plus that lookahead. The controller offsets this target to share swept width through bends. For a circular lane with radius `R`, width `w` of the vehicle and distance `F` from its rear pivot to its front, the rear pivot would ideally follow radius `r = R − F² / (4R + 2w)`. This places the mean of the inner side radius `r − w/2` and outer front-corner radius `sqrt((r + w/2)² + F²)` on the lane centre. The implementation estimates signed curvature at the middle of the preview using 8 m chords and clamps the inward shift to 1.25 m.

On a slow turn a front wheel can swing onto an adjacent ramp or a different level of a tunnel. Below 5 m/s, with more than 0.35 m of predicted inward shift, the driver inspects the active road height every 1.5 m from 2 to 16 m ahead. Samples must still bend in the same direction with at least 0.36 m of inward shift. The outer probe is half a vehicle width plus 1.35 m away from the guide. When its height differs from the guide by more than 0.55 m, inspect the inner side at half a vehicle width plus 0.75 m. Only when the inner height agrees within 0.35 m does the driver request another 0.75 m of inward steering offset. This check uses the live ground query. It adds no geometry. The tunnel exit on the tested return trip of Chicago 124 was the representative case.

With `--collisions`, [parked vehicle bodies](collision.md) within 22 m of the target are projected onto the guide's local normal. A protruding corner can reduce lateral clearance even if the parking marker is well outside the lane. The controller requests 45 cm clearance, blending the shift over 11 m of approach and departure. It also allows room beside a slow, approximately parallel queue when merging. Other vehicles directly ahead still constrain speed. The combined shift ordinarily stays within 1.25 m. A stopped oncoming queue on the outside of a turn needs a separate check. Its near front corner is projected onto the outgoing lane. One front overhang behind that station, the driver predicts its own outer front corner from the tangent, axle offset and body width. If predicted separation falls below 35 cm, a smooth correction permits up to another 85 cm towards the bend over a 16 m neighborhood. This models the swing at the front of a long bus while its rear still follows the turn. The approximation includes current positions of slow actors below 2 m/s. For tightly opposed headings with direction dot product below −0.94 it also considers a moving car up to one second ahead along its planned route, or a scheduled bus up to 2.5 s and 18 m along its heading. For a moving car, the extra outside correction is reserved for bends requiring over 0.9 m of axle offset. A stationary opposing vehicle on the inside of the curve can point up to roughly 40° away from the reverse guide tangent. Its projected width includes the length component along the local road normal.

A car coming from behind can reach a merge before the bus has room to turn. At bus speeds below 6 m/s, the collision-aware controller also keeps lateral room for a car passing more than 2 m/s faster. Its centre must be between 10 m behind and 8 m ahead along its heading and under 3.5 m laterally from the bus. The one-second forecast uses the car's chosen lane sequence. Only near-parallel directions with cosine above 0.975 qualify for this additional side clearance. The ordinary following-distance check continues to govern vehicles directly ahead.

Two tight paths can pass close enough for the bus nose to clip a car's rear even with no strict centreline intersection. In collision mode a second check covers an approaching car turning across a left bend. It requires both speeds above 1 m/s, projected guide error below 1.5 m and nearly opposite lane tangents. The controller samples car poses every half metre for up to 2.5 s, with a cap of 70 samples. It projects the bus's present heading at the measured speed over the same intervals. A predicted overlap of the two oriented bodies with 20 cm allowance imposes a braking target 3 m short of the first conflict. The forecast changes only throttle and brake demand. AUTO bypasses the separate physical [continuous contact query](collision.md). The optional contact verifier deliberately enables physical sweeps when testing these forecasts. These tangent and trajectory approximations cannot guarantee clearance for arbitrary vehicle or road widths.

The controller uses the horizontal vector `d` from the pivot to the offset target.

```text
requested curvature = 2 dot(d, right) / max(2, dot(d, d))
steer = clamp(requested curvature / max(0.001, Spec.max_curvature), -1, 1)
```

Positive steering turns right. The bus model slews the steering wheel and limits actual lateral acceleration according to wheel contact and grip. The controller cannot instantaneously impose a pose or yaw rate.

### Predictive AUTO clearance

Choose **General → AUTO clearance → Predictive** for the next journey or pass `--auto-clearance`. Use `--no-auto-clearance` for Vanilla. The setting prepares the scenery collision index independently of Solid contacts. It leaves manual contacts and the usual AUTO braking, door and service rules alone.

[The corner preview](../native/navigation/clearance.cpp) checks rigid buses in forward turns at 0.5–6 m/s. At 10 Hz it follows the actual steering pivot and rate limit through five short swept segments. The preview covers up to 1.25 seconds or 5 m, whichever is shorter. It extrapolates the change in the uncorrected steering command for at most half a second so the driver can unwind the wheel on the way into a stop.

The forecast adds 15 cm on each side and 5 cm at each end. It leaves the bottom 25 cm out of the steering decision to avoid turning away from low kerbs. If a front corner would meet fixed scenery, the driver tests successively larger offsets away from it up to 36% of the steering range. The first clear path also has to pass a sweep against the current traffic forecast. If none passes, AUTO retains its normal steering. This short view assumes constant speed and road attitude. It excludes articulated buses and cannot guarantee clearance for every protruding mirror, sign or moving object.

To check the result, run the [Berlin service comparisons](../tests/quality/README.md#L143). The [route audit](inspector.md#audit-a-route) independently checks the full body along the movement that actually happened. At the depot and return stops, inspect both the body warnings and the fixed-camera ride comparisons.

### Speed and braking

The initial target speed is 11.5 m/s. The controller samples upcoming bends in 1.25 m steps out to 65 m. At each sample it forms chord vectors from two metres behind to the sample and from the sample to two metres ahead. The magnitude of the direction change divided by mean chord length estimates curvature. A nominal lateral acceleration of 1.45 m/s² gives the local corner limit `sqrt(1.45 / max(0.001, curvature))`. The preview anticipates the vehicle's front overhang and steering response.

The approach envelope for a lower target speed `u` at distance `d` uses `sqrt(u² + 2.5 × max(0, d − 0.7))`. The coefficient corresponds to a nominal 1.25 m/s² deceleration with a small position allowance. The stationary-target envelope also reserves 0.35 seconds of travel for brake response. Close to the target, the controller can apply a lower service-brake hold while creeping below 0.5 m/s, then secure the stationary bus. Actual deceleration depends on the installed pneumatic script, passenger mass, grade, weather and contact forces. The test controller prioritizes reaching the stop and can brake more firmly than its nominal envelope.

A lower posted limit is measured from the front bumper. The controller uses `max(0.5, limit − 0.3)` m/s as the target and subtracts a further 3 m of response distance before computing the approach envelope. A downstream guide past a waypoint receives the same check with the 1.25 m door-to-bumper allowance. This anticipates a limit reduction before the front of a long vehicle enters the controlled lane. The road observer still uses the original speed limit without these driving margins.

A negative speed error generates a bounded proportional service-brake demand, smoothed over successive ticks. A positive error and sufficiently released brakes produce throttle, capped at 83 percent. The automatic transmission logic remains in the selected bus. The driver requests StartEngine if necessary, selects Drive when permitted, and releases the parking brake. Failure to obtain traction or gear engagement leaves the driver holding the bus.

A delayed drive-selector relay can require sustained service brake pressure even while the operator switch already shows Drive. The automatic driver holds its initial 80 percent brake command while `Bus::shift_requires_brake()` reports that interlock. It does not pulse the selector or release the parking brake during this phase. Once the relay confirms engagement the ordinary parking-brake and throttle sequence resumes.

An armed hybrid can launch on its electrical drive with the diesel stationary. The driver accepts either `State::engine_on` or `State::traction_ready`. RPM and sound still describe the actual engine. A vehicle that declares `fdoor_handbrakeRequired` in its installed constants also needs the parking brake at each front-door opening. The operator waits for speed below 0.05 m/s, applies the parking brake and waits for the switch state before requesting the door. This rule applies only when that constant is nonzero. The normal launch sequence releases the brake after the doors close.

```sh
build-service/omsi-native --headless --bus MS_G3Pack/G2-B5LH.bus --hof Grundorf.hof \
    --match-trip --verify-trip --collisions --stop-report
```

On the installed B5LH this check completed eight calls. A [moving takeover](scheduled-traffic.md#taking-over-a-scheduled-duty) at 04∶08∶10 completed the remaining six calls using the same model. Both runs finished without impacts. They rely on the specified vehicle's installed scripts.

### Manual gearboxes

`Driver::update` first computes a common steering, braking and door policy. If `State::manual` is true, `drive_manual` translates that policy into clutch travel, throttle and gear-lever requests. The bus owns the measured pedal state, torque, ratios and transmission interlocks. A requested shift can be refused by the vehicle. The driver continues to hold the clutch and requests the shift again while it is necessary.

```sh
build-service/omsi-native --map Grundorf --schedule 76.ttl --tour 0 --trip 0 \
    --bus Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus \
    --hof Vehicles/MAN_SD202/Grundorf.hof --manual --spawn 0 --verify-trip --collisions
```

This example uses the installed manual IVECO with the Grundorf depot data from SD202. The selected vehicle and its scripts are required locally. The script notes and available controls vary between vehicle packs. The automatic driver is intended for forward travel on services with connected road geometry.

| Stage | Measured condition and command |
| --- | --- |
| Stop or passenger exchange | Release throttle, depress clutch and request neutral once the measured pedal exceeds 0.8. Hold the service brake |
| Pull away | Request first gear from neutral or below 1.5 m/s in a higher ratio. Hold the brake below 0.15 m/s while completing a shift |
| Change ratio | Remove throttle, command full clutch depression and wait for measured travel above 0.85. Request the ratio with `Bus::shift`. Hold the clutch another 0.12 s after acceptance and inhibit another normal shift for 1.4 s |
| Bite point | In first below 1.35 m/s, use `clamp(0.35 + (850 − RPM) × 0.00015, 0.33, 0.45)` as the clutch target with throttle capped at 0.60 |
| Coupling | As the pedal rises, limit throttle to `clamp(0.85 − measured_clutch, 0.18, 0.60)` until clutch travel drops below 0.1 |
| Upshift | When coupled, above 1,850 RPM and with a throttle request above 0.1, select the next gear up to sixth |
| Downshift | Below 960 RPM when coupled, request the next lower forward gear. When braking, depress the clutch below 930 RPM or 2 m/s to avoid stalling |
| Long terminal wait | With more than 15 s remaining, hold the stopped bus in neutral with the parking brake. Respect a scripted idle shutdown. Resume normal engine start requests in the last 15 s before departure |

The manual adapter uses calibrated thresholds for the reference vehicle. Different shift gates, torque curves, unusually steep roads or a slow starter may need separate calibration. Vehicle control remains subject to the normal script and mechanical constraints.

### Stops and traffic

The first scheduled stand uses the start station of the first outgoing leg. Later stands use the end station of their incoming leg. To align a front door approximately 1.25 m behind the front bumper, subtract the front extent measured from the vehicle pivot. The current implementation derives the extent from the vehicle's bounding box and pivot. Vehicle-specific door coordinates could refine this.

For an upcoming assigned signal, the controller evaluates the active phase from the traffic group and slot. It plans to stop before the front bumper reaches the controlled lane. Red and red-yellow phases require a hold. On first seeing amber, the driver compares available stopping room with 0.8 seconds of travel. If it chooses to stop, it remembers the entrance position until the aspect changes or the gate leaves the active approach. This avoids releasing the brake when the remaining distance falls through the original decision threshold. The controller checks local agents projected onto the guide, limits following speed and yields to nearby slow obstacles. A car approaching at a crossing angle also gets a three-second time-to-intersection estimate. The controller previews the car's chosen lane at that time and tests the bounded guide projection and height before reducing available stopping room by its longitudinal extent and a safety gap. An opposing vehicle crossing a left turn receives an additional reserve equal to the sum of both vehicle widths. A faster parallel car ahead of the driver but still overlapping the front corner can also reduce the target speed by 2 m/s while the car finishes passing. A height threshold prevents simple overpass interactions. The background engine also uses the player's oriented footprint when updating its followers.

Certain transit signals have a green followed directly by red. The automatic driver uses `Traffic::direct_red` for those fixed programs only. If less than three seconds remain, it compares approach distance with projected progress until red. The launch estimate allows 0.45 s for brake release and 1 m/s² acceleration. It fades out between 1 and 2 m/s as the measured speed becomes a better predictor. Without a launch term the three-second green on Berlin junction 2160468 would keep a stopped bus waiting indefinitely. Conversely, treating all green phases as open-ended can leave too little distance to stop when Berlin signal 47532/2 changes directly to red. When the absolute rise over the final five metres is greater than 0.25 m, increase the stop margin by twice the excess rise, capped at 0.5 m. A separate short-range braking check guards the final 1.5 m of a stop when the speed still exceeds 2.4 m/s and a 3.5 m/s² stop could exceed the available room. This accounts for the response delay of the service brake at a change of grade. This decision affects the automatic driver only. The displayed program follows the original map timing.

The current tangent of a bend can put an approaching vehicle on the right of the bus even though its trajectory crosses the left turn ahead. The speed and distance estimate for that crossing uses straight-line travel, which can overstate the space available for the bus nose as the steering angle increases. When the approaching heading has a forward projection below −0.6, its position projects to the right and the planned tangent 18 m ahead has a right-axis projection below −0.45, the controller reserves one additional second of travel at the current bus speed. It still needs an actual predicted crossing in the next three seconds. A car already on the left, including the next car in an opposing queue, remains subject to the ordinary width and headway tests.

The driver checks for a second opposing car before starting a left turn. With the bus below 1.5 m/s and the oncoming car above 4 m/s, the test selects a car ahead within 10 m across, with a heading cosine below −0.85. The planned tangent 18 m ahead must point to the left. The driver compares up to 70 m of the car's chosen path, limited to 4.5 seconds at its current speed, against the bus body projected 1.5 m along the steered arc. An overlap with 23 cm padding holds the bus with the message `Waiting to turn across traffic`. Releasing into that gap could leave the two vehicles pinned at the turn.

For an opposing bus on a narrow bend, the leading corner's projection alone can underestimate the required lateral room. The driver also considers half the sum of both widths plus 1.15 m minus their lateral separation. The larger correction is capped at 0.85 m and eased in with distance from the turn. This affects the steering target and retains the vehicle footprint for traffic clearance.

A fixed release may continue across the cycle boundary or through several consecutive green arrow records. `Traffic::direct_red` follows those records for at most one period and returns the time to the first direct red. It returns no prediction when a yellow or special indication intervenes, the signal uses a demand hold or the program has no subsequent red. A four-way stop can instead permit only a 1.2-second movement at 4 km/h. With a positive posted limit below 2 m/s, less than 0.8 m of clearance to the braking target and speed below 2 m/s, the controller can creep on green. During the final 0.35 seconds it checks whether the nose can reach the entry plane, retaining 0.88 m in the margin calculation. It still holds on all red indications.

While a turning car and a bus are still almost opposed, straight-line extrapolation can miss a crossing. The controller asks the traffic engine to sample the car's already selected route, using a nominal four-second horizon with up to eight further metres for opposed traffic and a normal cap of 45 m. At a reported limit above 50 km/h the cap rises to 69 m. A broad bend on an express route can put an approaching car on the right of the current bus tangent even where the two lanes cross during a left turn. In the higher-speed case the search includes these opposite approaches up to 65 m forward, 12 m to the left and 15 m to the right. A stopped signal truncates this forecast. A sample within 0.55 m of the bus guide provides the intersection station. Paths meeting at a shallow angle are excluded. For a crossing from the left, the reserve equals half the combined widths divided by the absolute sine of the crossing angle plus a metre. A hold is requested only when the bus could reach that reserve before the car has cleared. A separate mirror check with collisions enabled covers a fast parallel vehicle passing from behind while the bus pulls out from a bay. The same check applies to a lane change when the guide moves sideways by more than 1.5 m while its direction stays nearly parallel to the current heading. At speed the bus follows the passing vehicle's direction with limited steering and reduces its target by at least 1.5 m/s until that vehicle's rear has cleared the bus nose. This occurs near a non-stopping marker on the early-morning 5N return to the depot.

The route service state machine is separate from steering. It owns stop requests, passenger counts and progression through the timetable.

| Phase | Driver action | Condition for progression |
| --- | --- | --- |
| Approach | Track the current guide and reduce speed for its stop | The active marker is in service range, speed is below 0.15 m/s and the desired stopping point is within 1.1 m ahead or already reached |
| Opening | Hold the service brake and operate the front-door command | The reported front door has travelled more than one quarter of its range |
| Loading | Continue holding the brake while `Route::step` transfers passengers | `Route::served` becomes true |
| Closing | Operate the front-door command, wait for the bus script and route logic | Both door groups close, then the active stop advances or the service completes |
| Parked | Hold position in Neutral with the parking brake applied | The service is complete |

Before selecting Drive on an automatic gearbox, AUTO presses the service brake fully and waits until the bus is stationary. It applies the parking brake if needed and confirms that both brakes are on before requesting Drive. It keeps the pedal fully depressed while the selector engages and the parking brake releases.

The front-door controller respects the stopped-bus switch and the selected model's interlocks. The driver spaces out repeated requests while waiting for motion. Once the front door is more than a quarter open, the driver can request a required rear exit without waiting for another front-door attempt. The route logic opens passenger service only at a marker with an open door. At two closely spaced stands, a bus still within 10 m of the previous marker defers the next request if the new stand is over 10 m away and its radius overlaps the current position. This prevents automatic rear doors reopening for the second platform before the bus has left the first. A transfer opportunity occurs every 0.72 s. Before opening automatically, the driver checks the door station against the authored lane or the nearby physical platform marker. Boarding additionally waits for the visible lead passenger to reach the door and the staged rider to reach the fare point before the optional ticket desk processes admission. A pending manual sale can keep the bus at the stop until the operator completes the transaction. The route updates vehicle mass incrementally and advances the timetable only after closure. At the last stop the route unloads the bus and the driver selects Neutral and the parking brake. The automatic driver does not issue a NextStop command, teleport the vehicle or change the speed directly.

### Road report and driver feedback

`Route::road()` exposes a read-only `app::RoadReport`, an alias of [`world::RoadReport`](../native/world/traffic.hpp). The state is refreshed at each simulation step before the passenger handling branches. It is available in a route session or during unguided driving. Starting the route initializes the report. A timetable handover or a door event keeps the same counters. To retain a value across ticks take a copy.

```cpp
const auto reading = session.route.road();
if (reading.located) {
    const float limit_kmh = 3.6f * reading.speed_limit;
    const bool show_warning = reading.speeding;
    // Send these two values to the speed display.
}
if (reading.signal_aspect >= 0) {
    const auto owner = reading.signal_object;
    const auto slot = reading.signal_index;
    const float metres = reading.signal_distance;
    // Pair owner and slot when identifying a lamp at a junction.
}
```

| Member | Meaning |
| --- | --- |
| `located`, `guided` | A road limit is available. The second flag says a timetable guide supplied the reading |
| `speed_limit`, `offset` | Limit in m/s and unsigned horizontal projection error in metres. Check `located` before displaying either value |
| `signal_object`, `signal_index`, `signal_aspect` | Parent map ID, light slot and current program aspect. A negative slot or aspect means there is no confirmed signal |
| `signal_distance` | Remaining metres to the next known controlled lane entrance, or −1 when unavailable |
| `signals_passed`, `red_entries` | Forward crossings with a known phase and the subset on red or red-yellow |
| `speeding`, `overspeed_events` | A speed warning starts above limit + 0.5 m/s. It resets when the excess falls to 0.2 m/s or below, or lane contact is lost |
| `overspeed_seconds` | Time actually above the upper threshold, excluding time spent only inside the reset band |
| `peak_excess` | Largest observed positive excess in m/s, including brief values below the warning threshold |

The reference point is the horizontal nose at half body length plus the model's centre offset along the bus heading. The observer first projects it onto the active timetable leg, including the first outgoing leg at the initial stop. Direction cosine must be at least 0.6. Horizontal and vertical offsets may be at most 2.8 m and 2 m. Candidate cost is `squared 3D offset + 3 × (1 − alignment)` and must be below 10. The chosen lane supplies its speed rule and the next changed signal within 100 m on this guide. With no usable match the observer falls back to the [local traffic graph](world.md#observing-lane-speed-and-stop-signals).

Signal counts describe crossing the entrance to a controlled path with the nose. They do not locate a painted stop bar. Missing or ambiguous turns, short unloaded guide sections and map rules with no encoded signal can leave gaps. The checks use the sampled simulation tick and the selected lane's program. This is useful driving feedback, with no automatic penalty, brake application or alteration of the physical position. The automatic driver separately plans its controls from the guide and signal state. In the command-line report and CSV trace, `lane_match` and `route_lane` expose `located` and `guided`, `lane_offset_m` and `signal_distance_m` use metres, and `speed_limit_kmh` and `peak_excess_kmh` use km/h. The reported speed is a lane rule. A decorative speed sign, a passenger restriction or a curve-speed recommendation may show a different number.

## Service checks and observed results

The ordinary `catalog` CTest uses a temporary synthetic map. Its fixtures include two time profiles, repeated trip names, missing trip files, a bad line, a mismatched profile, a case-folded path, a midnight crossing, opposing entries on the same road and an elevated entry. It checks that a damaged terrain grid prevents an automatic start match while preserving the timetable. The same test covers service-day masks, overnight windows, merging parallel lanes and rejecting a gap between sequential object paths. A dated overlay removes a base line, creates another sharing the base trip, renames the first station and expires after its end day. Additional tests cover an exact platform marker in a different tile from all adjacent road paths, directed fallback poses, a moved station and an unambiguous replacement crossing. A synthetic three-trip tour checks shared terminal indices, hours above 24, a return to hour zero, departure overrides, missing next trips, schedule overlap, missing physical stops and conflicting stand IDs. The `world` and `traffic` tests cover the underlying lane and signal mechanics. These tests require no installation.

The optional `navigation-verify` executable uses the local installation. Its normal run drives Grundorf in both directions. Adding `--berlin` drives seven additional trips and performs catalog and handoff checks on that larger streamed map. Adding `--collisions` checks for zero contacts on every tick and verifies the resident index contains scenery or parked vehicles at the end of each drive. It also repeats the Grundorf inbound service with the matched clock of 04∶22 to exercise a different traffic queue. The `--chrono` switch adds six trips across the June 1991 timetable change. `--platform` uses a derived lane pose, `--manual` selects the IVECO checks and `--tours` runs multi-trip services. Combining `--manual` and `--tours` also selects a three-trip manual drive. `--night` selects nine two-trip night and depot runs. `--handovers` checks geometry for adjoining trips across whole local catalogs. These checks use local content and are optional.

```sh
cmake --build build-service --target catalog-test world-test traffic-test navigation-verify -j 3
ctest --test-dir build-service -R '^(catalog|world|traffic)$' --output-on-failure
build-service/native/navigation/navigation-verify "$OPENBUS_DIR" --berlin
build-service/native/navigation/navigation-verify "$OPENBUS_DIR" --chrono --platform --collisions
build-service/native/navigation/navigation-verify "$OPENBUS_DIR" --tours --manual --collisions
build-service/native/navigation/navigation-verify "$OPENBUS_DIR" --night --collisions
build-service/native/navigation/navigation-verify "$OPENBUS_DIR" --handovers
```

For each run the verifier checks marker identities, catalog arrival, heading-compatible entry, every resolved path reference, ordered start and end distances, and agreement between both clipped line endpoints and the guide samples within a millimetre. Joins must remain below 0.10 m on Grundorf and 0.50 m on Berlin. Every tick checks bounded controls, road contact and bus displacement under 0.75 m. Every passenger call requires a stationary bus in platform range, an open front door and a distance below 10 m from the marker. A waypoint must advance exactly one row, keep both door groups below one tenth travel and preserve onboard count. Except for an origin or a designated halt, its crossing speed must exceed 0.1 m/s. Road report checks require an available guide reading on over half the ticks, at least one recorded signal crossing and consistent flags, aspect availability and counters. A red entry or a speed warning fails the test at the first affected tick. For red entries the exception identifies the signal owner and slot from the preceding approach reading. The verifier also requires at least one stationary signal wait, balanced final passenger counts, no resets or unhandled script callbacks, plausible driven distance and a final state in Neutral with closed doors and parking brake applied.

### Timing and progress limits

Ground checks still use the same per-tick contact and displacement limits for every service. The ordinary single-trip Berlin budget remains 165,000 frames or 55 simulated minutes. A single Berlin trip timetabled for more than 45 minutes has a ceiling of 180,000 frames or one hour. In both cases failure to advance one metre within three minutes fails immediately. The same progress test applies to Grundorf single trips. Through-services retain their separate whole-tour deadline because a scheduled layover can legitimately last several minutes.

The combined local test matrix covered 68 drives on Grundorf and Berlin, including repeated runs with different options. It included 35 drives with scene and vehicle collision checks enabled. The measured distance was about 659.564 km across 1,776 passenger calls and 162 waypoints. The observer counted 1,618 controlled entrances, zero red entries and zero speed warnings. All 35 contact checks remained clear. These totals combine the ordinary, dated, depot, night, manual, platform and through-run groups described below. They do not represent 68 different routes.

The longer ceiling came from a dated trip on 92 from Falkensee to Stadtgrenze. The 1991-06-01 timetable allows about 49 minutes for its 38 rows. An earlier baseline needed 3,057.04 s including 197.96 s stationary for signals. On a later drive the bus was still moving toward its last stop when it reached the old cutoff and finished in 3,325.16 s with 336.02 s stationary for signals. The corresponding collision-enabled comparison finished in 3,060.22 s. All completed without a red entry or speed warning and served the same 195 boarders under the former flat demand setting. With map demand enabled, the current run served 228 boarders and took 3,095.60 s including 246.52 s stationary for signals. The collision-enabled counterpart took 3,028.52 s including 299.04 s stationary for signals.

For the slower drive, per-tick status sampling counted 267.48 s of passenger exchange, 464.00 s of signal approach or waiting and 276.56 s of following or waiting for traffic. These include time while moving and differ from the stationary red-lamp metric. Five comparable runs held vehicle and map data constant and separately reversed the speed policy, local traffic changes, scheduled walker lookahead or all three. Passenger dwell and the two traffic status totals were identical. The final times differed by at most 0.16 s. The comparison rules out those particular control changes as the source of several minutes of extra dwell on this run. It does not identify one cause for earlier traffic phasing. The extra allowance preserves the previous timing reference while the three-minute check catches sustained obstruction independently of route length.

### Reference measurements

The reference measurements below used the native D92, default seed, map passenger demand at 100%, 16 cars, 24 walkers, automatic ticket handling and the default cap of eight [scheduled buses](scheduled-traffic.md). Grundorf used the default noon simulation clock. Berlin used the selected departure clock. Elapsed time includes two seconds after route completion. Totals describe this local data and simulation configuration. Additional traffic, vehicle updates, game content revisions or weather can change timings.

| Map and line | Tour | Trip | Entry | Stops | References | Merged slots | Signals | Distance m | Simulated s | Boarded |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Grundorf 76 | 0 | 0 | 0 | 8 | 50 | 0 | 7 | 1,280.40 | 414.56 | 17 |
| Grundorf 76 | 0 | 1 | 3 | 7 | 42 | 0 | 6 | 1,280.27 | 329.12 | 18 |
| Berlin 5 & 5N | 0 | 1 | 41 | 30 | 339 | 5 | 22 | 10,661.40 | 2,149.06 | 130 |
| Berlin 5 & 5N | 0 | 2 | 32 | 32 | 344 | 3 | 23 | 10,940.00 | 2,229.02 | 166 |
| Berlin 5E | 7 | 1 | 2 | 12 | 145 | 0 | 11 | 3,785.87 | 904.90 | 80 |
| Berlin 5E | 7 | 5 | 50 | 12 | 156 | 2 | 12 | 3,822.02 | 913.32 | 59 |
| Berlin 92 | 1 | 1 | 6 | 31 | 300 | 3 | 31 | 10,169.00 | 2,101.72 | 149 |
| Berlin 92 | 0 | 1 | 47 | 31 | 317 | 5 | 33 | 10,970.50 | 2,134.56 | 41 |
| Berlin 13N | 0 | 2 | 3 | 18 | 191 | 1 | 18 | 7,199.66 | 1,305.34 | 10 |

The largest measured horizontal lane join in those runs was 0.382809 m. The largest bus-origin to marker offset when service began was 8.4801 m. The nine drives recorded 163 controlled-lane crossings, no red entries and no time above the speed-warning threshold. The same routes plus the matched-clock Grundorf inbound run completed with `--collisions` enabled and zero contact ticks. These metrics check continuity and platform reach. They do not measure the precise distance from each physical door to a curb. The automated test operator has no global planner to recover from a wrong start, broken lane, blocked road, unexpected model interlock or a permanently occupied stop. The driver reports such holds in its status. For a diagnosis, compare the current path owner, marker ID, lateral error, signal phase, door state and gear against the recorded trace and rendered guide.

### Berlin around the June 1991 timetable change

The following loop runs the same two directions per line as `navigation-verify --chrono`. Each invocation uses tour 0 and the corresponding departure clock. The final invocation uses a derived platform position. A shell function is used to keep the date, schedule and trip number visible.

```sh
verify_berlin_service() {
    build-service/omsi-native --map Berlin-Spandau --chrono --date "$1" \
        --schedule "$2.ttl" --tour 0 --trip "$3" --match-trip --verify-trip
}
verify_berlin_service 1991-06-01 92 2
verify_berlin_service 1991-06-01 92 3
verify_berlin_service 1991-06-03 "130 & N30" 1
verify_berlin_service 1991-06-03 "130 & N30" 2
verify_berlin_service 1991-06-03 137 5
verify_berlin_service 1991-06-03 137 2
verify_berlin_service 1991-06-03 137 1
```

| Date | Line | Trip | Time | Direction | Entry | Rows | Calls | Waypoints | References | Signals | Distance m | Simulated s |
| --- | --- | ---: | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1991-06-01 | 92 | 2 | 05∶23 | Stadtgrenze → Falkensee Bhf | 3 | 39 | 35 | 4 | 405 | 32 | 15,161.9 | 2,953.80 |
| 1991-06-01 | 92 | 3 | 06∶26 | Falkensee Bhf → Stadtgrenze | 44 | 38 | 34 | 4 | 422 | 34 | 15,548.7 | 3,178.58 |
| 1991-06-03 | 130 & N30 | 1 | 15∶37 | Nervenklinik → U Ruhleben | 32 | 32 | 32 | 0 | 344 | 23 | 10,940.0 | 2,178.60 |
| 1991-06-03 | 130 & N30 | 2 | 16∶30 | U Ruhleben → Nervenklinik | 41 | 30 | 30 | 0 | 339 | 22 | 10,661.4 | 2,164.28 |
| 1991-06-03 | 137 | 5 | 09∶14 | Bergstr → Bhf Falkensee | 3 | 39 | 37 | 2 | 405 | 32 | 15,161.9 | 2,834.48 |
| 1991-06-03 | 137 | 2 | 06∶21 | Bhf Falkensee → Bergstr | 44 | 38 | 36 | 2 | 422 | 34 | 15,548.7 | 3,095.60 |
| 1991-06-03 | 137 | 1 | 05∶31 | U Rathaus Spandau → Bhf Falkensee | Platform | 26 | 24 | 2 | 269 | 18 | 10,042.1 | 1,814.40 |

These seven ordinary verifier drives recorded 195 controlled-lane crossings, no red entries and no time above the speed-warning threshold. The final row uses a derived platform pose. A separate suite runs each with `--collisions` and checks for zero contacts. The largest measured gap in this group stayed below 0.383 m. The platform start required no new map entry. Another local host run reached all 34 stops from Sandstr to Bhf Falkensee on 137 tour 9 trip 1 over about 13.32 km. That case is an additional manual verification outside the seven-row suite.

### Night lines and depot moves

A playable tour can start with a deadhead to the public origin, continue through a night return or end by running back to the depot. For these checks use `--match-trip` and omit `--spawn`. The catalog uses an authored entry when one is compatible with the first stop and otherwise constructs a platform pose on a resolved lane. Bare line numbers and an empty public destination may occur during non-passenger legs. The first trip's displayed schedule time can exceed hour 24.

```sh
verify_berlin_pair() {
    build-service/omsi-native --map Berlin-Spandau --schedule "$1.ttl" \
        --tour "$2" --trip "$3" --trip-count 2 --match-trip --collisions --verify-trip
}
verify_berlin_pair 13N 0 0
verify_berlin_pair 13N 0 1
verify_berlin_pair "5 & 5N" 0 0
verify_berlin_pair "5 & 5N" 1 22
verify_berlin_pair "5 & 5N" 1 28
verify_berlin_pair 92E 0 1

verify_dated_pair() {
    build-service/omsi-native --map Berlin-Spandau --date 1991-06-03 --chrono \
        --schedule "$1.ttl" --tour "$2" --trip "$3" --trip-count 2 \
        --match-trip --collisions --verify-trip
}
verify_dated_pair "130 & N30" 5 4
verify_dated_pair 137 0 0
verify_dated_pair "130 & N30" 0 0
```

| Timetable | Tour | Trips | Departure | Start | Rows | Passenger calls | Waypoints | Approximate km |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: |
| 13N | 0 | 0–1 | 00∶49 | Depot platform | 29 | 21 | 8 | 10.78 |
| 13N | 0 | 1–2 | 01∶01 | U Altstadt Spandau platform | 39 | 38 | 1 | 14.82 |
| 5 & 5N | 0 | 0–1 | 04∶54 | Depot platform | 44 | 30 | 14 | 16.46 |
| 5 & 5N | 1 | 22–23 | 25∶35 | Entry 32 | 42 | 42 | 0 | 13.57 |
| 5 & 5N | 1 | 28–29 | 28∶25 | Entry 32 | 27 | 21 | 6 | 8.58 |
| 92E | 0 | 1–2 | 07∶01 | Entry 6 | 22 | 15 | 7 | 7.42 |
| 130 & N30, dated | 5 | 4–5 | 25∶05 | Entry 32 | 42 | 42 | 0 | 13.57 |
| 137, dated | 0 | 0–1 | 05∶23 | Depot platform | 32 | 24 | 8 | 12.43 |
| 130 & N30, dated | 0 | 0–1 | 15∶15 | Depot platform | 55 | 32 | 23 | 19.18 |

All trip numbers in the table are inclusive and zero-based. The start time refers to the first listed trip. A departure of 25∶35 corresponds to a wall clock of 01∶35 following the start of the timetable day. The session interprets the selected calendar date as the date on the clock at the starting position. The route reconstructs the earlier service-day origin when it computes an overnight layover.

The 13N depot movement includes eight pass points before the public leg toward Stadtgrenze. The 5 depot departure is also a regression for a [graded approach through a junction](world.md#fitting-a-junction-to-a-sloping-approach). The overnight 5 and 130 examples leave Nervenklinik, reach Rathaus Spandau and return. The later 5 pair and the 92E example continue to a depot after the last passenger platform. Passengers alight at the final public call and the driver completes the remaining points with the doors closed. The dated 137 depot pair continues to Falkensee, while its 130 counterpart continues from Nervenklinik to U Ruhleben.

Run `navigation-verify "$OPENBUS_DIR" --night` to repeat all nine checks on the installation. Adding `--collisions` includes scene and dynamic contact checks. The verifier requires the expected number of rows and waypoints, an open door at every passenger call and a transfer to the next trip of the selected tour. The nine reference runs with collision queries covered about 116.8 km, passed 276 measured signals and reported zero contacts, red entries or speed warnings.

### Through-run and manual checks

The through-run tests inspect the original combined stop array every tick, require consecutive service changes during door opening at rest, verify the next target in the vehicle's timetable and compare onboard count with total boarded minus alighted. They reject any scheduled actor duplicating a player trip. On Grundorf they require at least three minutes of total layover. The 23∶52 run must finish on the next calendar date before 01∶00. The same clipping and no-contact checks apply to every leg. A long scheduled wait is excluded from the host's stationary obstruction timeout.

| Matched service | Trips | Visits | Transfers | Time awaiting departure s | Distance m | Simulated s | Boarded |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Grundorf 76 | 0–1 | 14 | 1 | 564.40 | 2,558.00 | 1,256.26 | 6 |
| Grundorf 76 | 0–2 | 21 | 2 | 1,113.66 | 3,825.54 | 2,125.28 | 12 |
| Grundorf 76 from 23∶52 | 0–1 | 14 | 1 | 526.28 | 2,557.68 | 1,220.54 | 10 |
| Grundorf 76, manual IVECO | 0–2 | 21 | 2 | 1,191.28 | 3,820.93 | 2,131.50 | 12 |
| Berlin 5 & 5N | 1–2 | 61 | 1 | 17.80 | 21,594.70 | 4,387.34 | 296 |
| Berlin 130 & N30 on 1991-06-03 | 1–2 | 61 | 1 | 1,022.22 | 21,612.90 | 5,344.28 | 397 |

These results use tour 0, `--collisions` and the same local settings as the reference drives. Times awaiting departure measure the actual interval from arriving and opening at the shared stand until scheduled departure. They include passenger exchange and vary with the previous trip's running time. Travel and elapsed time are cumulative across the entire tour.

The manual verifier requires zero throttle and a measured clutch position above 0.8 at every gear change. It checks agreement between requested and engaged ratios, engine operation during driving, at least one upshift and downshift, use of third gear or above and a neutral final state. All three short IVECO drives reached fourth gear. Noon outbound used 16 upshifts and 15 downshifts, noon inbound used 14 upshifts and 14 downshifts and the matched inbound used 13 upshifts and 13 downshifts. During the three-trip run the installed warm-idle cutoff stopped the engine while the stationary bus was secured in neutral with its parking brake. The run recorded 28,054 stopped-engine ticks, or 561.08 s. The controller restarted before leaving each terminal. The verifier rejects a stopped engine outside this secured wait and checks that it is running during the last three seconds before departure.

## Additional installed maps

[optional-verify](../tests/navigation/optional.cpp) surveys available multi-stop patterns across twelve additional installations. With `--drive` it also runs complete player services at the selected departure time. This opt-in executable uses only local content. The default build and CTest do not require these packs.

```sh
cmake --build build-service --target optional-verify -j 3
build-service/native/navigation/optional-verify "$OPENBUS_DIR"
build-service/native/navigation/optional-verify "$OPENBUS_DIR" --verbose 'Berlin 300'
build-service/native/navigation/optional-verify "$OPENBUS_DIR" --drive 'London' 'DBC_Map'
build-service/native/navigation/optional-verify "$OPENBUS_DIR" --drive

build-service/omsi-native --headless --verify-trip --match-trip \
  --map 'London' --schedule 12.ttl --tour 0 --trip 1
build-service/omsi-native --headless --verify-trip --match-trip \
  --map 'Berlin 300' --schedule '300 Montag-Freitag.ttl' --tour 2 --trip 1
```

Use the exact directory names listed below. With no named map the verifier skips missing installations and returns 77 when none are available. Explicitly requesting a missing map is an error. A named map outside the driving fixtures can still be surveyed, but requesting a drive for it fails. `--collisions` implies `--drive` and enables additional physical contact validation. `--verbose` lists representative incomplete patterns and the first available diagnostics. A diagnostic identifies the pattern name, availability of a start, existence of all stands, number of invalid links and farthest measured stop offset. An unresolved stand can prevent evaluation of the last metric.

### Static route survey

A pattern is counted once by trip basename among available user-service trips with at least two stops. The survey retains path and stop records across patterns. It uses each pattern's first available profile and resolves the same lane owners and clip distances as the live route. A complete candidate requires a compatible entry or platform pose, every stop marker, ordered start and end stations for every guide, matching reference counts and both ends of each link within 10 m of their platforms. Each map must have at least one complete candidate. This establishes geometric reachability. It does not establish that a vehicle can negotiate every curve, avoid every obstruction or serve a timetable on time.

| Map directory | Patterns | Legacy | Authored starts | Derived starts | Patterns missing stands | Complete | Bound links |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `BRT Berlin` | 202 | 0 | 110 | 66 | 0 | 149 | 2,478 / 2,499 |
| `Berlin 300` | 13 | 13 | 4 | 5 | 0 | 3 | 199 / 209 |
| `DBC_Map` | 69 | 0 | 44 | 18 | 0 | 62 | 683 / 683 |
| `Express 91.06` | 67 | 67 | 1 | 66 | 3 | 64 | 948 / 948 |
| `HK West Kowloon` | 17 | 17 | 5 | 12 | 1 | 14 | 225 / 228 |
| `Hamburg109` | 26 | 26 | 20 | 5 | 0 | 24 | 293 / 293 |
| `Hamburg109_2` | 38 | 0 | 14 | 14 | 0 | 25 | 261 / 261 |
| `London` | 60 | 60 | 13 | 46 | 0 | 50 | 1,281 / 1,289 |
| `Muenchen_DEMO_1,02` | 2 | 2 | 1 | 1 | 0 | 2 | 12 / 12 |
| `Project_Numazu` | 8 | 0 | 5 | 2 | 0 | 7 | 82 / 82 |
| `X10 Berlin` | 202 | 0 | 111 | 74 | 0 | 185 | 2,576 / 2,576 |
| `Yorkshire` | 68 | 0 | 15 | 53 | 0 | 68 | 1,089 / 1,089 |
| **Total** | 772 | 185 | 343 | 362 | 4 | 653 | 10,127 / 10,169 |

### Complete scheduled drives

The following measured runs use the default bus, normal traffic, `--match-trip` starts and the standard doors and ticket service. They use the optional verifier's ordinary driving mode. An explicit `--collisions` run is a separate, stronger experiment. A number in the start column is the zero-based map entry. A platform is the derived directed start. The timetable selector omits the `.ttl` extension. The reported length measures actual vehicle travel.

| Map | Timetable | Tour / trip | Start | Calls | Distance in m | Controlled entrances |
| --- | --- | ---: | --- | ---: | ---: | ---: |
| `BRT Berlin` | `110` | 0 / 0 | platform | 10 | 3,072.9 | 8 |
| `Berlin 300` | `300 Montag-Freitag` | 18 / 9 | platform | 11 | 4,290.4 | 15 |
| `Berlin 300` | `300 Montag-Freitag` | 2 / 1 | 5 | 13 | 4,448.9 | 16 |
| `DBC_Map` | `124` | 0 / 1 | 4 | 18 | 4,144.9 | 29 |
| `DBC_Map` | `124` | 0 / 2 | 6 | 19 | 4,128.3 | 28 |
| `Express 91.06` | `EXPRESS 91.06` | 0 / 2 | platform | 15 | 13,466.7 | 38 |
| `HK West Kowloon` | `2` | 0 / 0 | platform | 20 | 6,538.7 | 38 |
| `HK West Kowloon` | `2` | 0 / 1 | platform | 18 | 6,498.6 | 38 |
| `Hamburg109` | `109` | 0 / 0 | 4 | 21 | 8,238.2 | 37 |
| `Hamburg109` | `109` | 0 / 1 | 0 | 21 | 8,402.4 | 37 |
| `Hamburg109_2` | `688` | 0 / 1 | platform | 15 | 5,082.2 | 29 |
| `London` | `12` | 0 / 0 | platform | 24 | 7,292.0 | 55 |
| `London` | `12` | 0 / 1 | platform | 22 | 8,175.9 | 56 |
| `Muenchen_DEMO_1,02` | `150` | 0 / 0 | 0 | 6 | 1,711.0 | 10 |
| `Muenchen_DEMO_1,02` | `150` | 0 / 1 | platform | 8 | 1,955.8 | 11 |
| `Project_Numazu` | `N41` | 0 / 0 | 4 | 9 | 2,009.9 | 11 |
| `X10 Berlin` | `110` | 0 / 0 | platform | 10 | 3,073.7 | 6 |
| `Yorkshire` | `17` | 0 / 0 | platform | 20 | 7,072.6 | 15 |

These 18 runs completed 280 rows across 99.603 km, boarding and later unloading 1,263 passengers. The road observer recorded 477 controlled entrances, 0 red entries and 0 speed warnings. The installed routes vary substantially in demand. In particular, a low boarding count on an otherwise complete trip can reflect the source marker ranges.

The verifier steps every 20 ms. It requires less than 0.75 m displacement per tick, continuous surface support, no reported impacts and at least one metre of progress every three minutes. A drive has at most 360,000 ticks. Passenger rows advance in order only on a stationary bus with the front door open. Waypoints keep both door groups closed. Completion requires the expected number of rows, a final distance within 65 m of the reference, no onboard imbalance, closed doors, Neutral, the parking brake, no resets and no unhandled script callbacks. The automatic driver's route-guided observations must cover more than half of the run, including at least one controlled entrance and no speed or red warnings.

Map and background service warnings are counted separately. Missing scenery, unresolved timetable paths outside the selected drive and unsupported stock can coexist with an otherwise successful trip. The tests do not assert exact parity of native passenger demand, speed signs, cabin controls, depot signs or audio with an add-on's own bus. The route table describes the installed data used for these measurements. Different map or timetable releases can change tour indices, start suitability and distances.
