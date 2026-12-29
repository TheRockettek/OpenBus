# Importing saved situations and weather on Linux

The native importer reads ordinary local `.osn` situation files and `.owt` weather files into typed C++ values. A situation can establish a map, local clock, weather, vehicle, location, destination display and active service. The application starts a new native simulation from these values. AI vehicles, script stacks, engine internals, tickets sold and the saved camera view are not resumed. The reader never changes the installation. It needs no Windows process, graphics device or network connection.

For a snapshot of the native simulation itself, see the native application's `--save` and `--resume` options. For date-dependent service and map changes, see [Chrono](chrono.md).

## Run it

Use a build of `omsi-native` with the local content installed. These examples use a headless build and the conventional Linux Steam library path. Replace the path for a different library.

```sh
cmake -S . -B build/situations -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/situations --target omsi-native --parallel
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
RUN=build/situations/omsi-native

"$RUN" --list-situations
"$RUN" --list-weather
"$RUN" --situation 'Linie 5.osn' --headless --frames 60
"$RUN" --situation 'Nur für Fortgeschrittene.osn' --headless --frames 60
"$RUN" --situation 'maps/Berlin-Spandau/laststn.osn' --headless --frames 60
"$RUN" --situation 'Linie 5.osn' --weather 'Sturm.owt' --headless --frames 60
```

`--game-dir DIR` supplies an explicit installation root. In a desktop build, omit `--headless --frames 60` for an interactive drive. A bare name searches the installation root first, then `Situations` or `Weather` as appropriate. Use the full installation-relative path for a map's own `laststn.osn`. Display names can be translated and can differ from filenames. Use the first column from the list command as the filename. Some community maps and add-ons omit a saved bus, depot or weather companion. Check stderr before diagnosing an empty cab, sign or service.

### Inspect and choose a vehicle

```sh
./omsi-linux --situation Tutorials/STRG.osn --list-situation-vehicles
./omsi-linux --situation Tutorials/STRG.osn --situation-vehicle 0 --camera cab
./omsi-linux --tutorial 2 --list-situation-vehicles
./omsi-linux --language DEU --list-weather
```

The inventory command parses the complete situation even when several records carry player markers. Its tab-separated columns are the zero-based file index, player flag, coupling identifier (−1 for absent), installed path flag, tile X and Z, fleet number and original reference. The installed flag means a path resolved. A vehicle still needs an appropriate driving definition, a compatible parent when coupled and a usable map position. The saved `[myvehicle]` runtime integer is a different identifier. For courses with several marked vehicles, `--tutorial` supplies ordinal 0 as the default. For other ambiguous files, select a block explicitly. See [Driving lessons](tutorials.md).

In C++, `situation::load(content, path, "ENG", {{}, true})` inventories without choosing. Supply `{std::size_t{1}, false}` to load the second block. The reader keeps up to 65,536 `Vehicle` records in `Situation::vehicles` and stores the chosen ordinal in `Situation::selected`. Only the chosen copy in `Situation::vehicle` receives depot, timetable and date resolution. Selection never instantiates the other buses. A second player flag on the same block is malformed even in inventory mode.

### Override behavior

| Input | Effect |
| --- | --- |
| `--language CODE` | Selects local situation and weather descriptions and tutorial text. The default is ENG. |
| `--situation-vehicle N` | Selects the zero-based block before resolving the saved timetable and applying any `--bus` override. |
| `--situation FILE` | Loads the situation map and selects the saved player bus if present. Uses the saved date and enables date-specific timetable and scenery by default. |
| `--date YYYY-MM-DD` | Changes the local date. The importer resolves the saved service again for the new day. The saved pose may now lie on a closed or removed road. |
| `--base-timetable` | Uses the base timetable and unmodified map. A line introduced by a later Chrono layer can be absent. |
| `--time HH:MM[:SS]` | Overrides the saved clock. The route can then start early or late. |
| `--weather FILE` | Replaces the companion weather with a named OWT. Explicit `--rain`, `--temperature` and `--cloud` values still take priority for those controls. |
| `--bus FILE` | Uses another bus. Saved fleet, depot and sign identity are tied to the original vehicle and are skipped for this override. |
| `--number`, `--hof`, `--destination`, `--line` | Explicit vehicle identity, depot or sign values take precedence. An explicit fleet number also suppresses the saved plate and instruments. |
| `--spawn N` | Uses a map spawn and suppresses the saved pose and saved stop cursor. |
| `--schedule none` | Free drive. A saved display can still be seeded when using its original bus and depot. |
| `--schedule FILE`, `--tour N`, `--trip N` | Explicit service selection. Both ordinals are zero-based. An overridden tour or trip does not inherit the saved stop cursor. |
| `--match-trip` | Allows a selected service to choose a matching spawn and clock. Prefer this after replacing a route that no longer fits the saved position. |

The [host integration](../native/app/import.cpp) applies these decisions before constructing the landscape and bus. The saved clock is local simulation time. It never changes the operating system clock.

## C++ entry points

Link `omsi_situation`, which publicly links `omsi_script`. The public API is [situation.hpp](../native/situation/situation.hpp). The parser and reference checks are in [situation.cpp](../native/situation/situation.cpp).

```cpp
#include "situation/situation.hpp"
#include "service.hpp"

void inspect(const std::filesystem::path& root) {
    const openbus::Content content(root);
    const auto files = openbus::situation::list(content);
    auto s = openbus::situation::load(content,"Nur für Fortgeschrittene.osn","ENG");
    const auto weather = openbus::situation::load_weather(content,"Sturm.owt","ENG");

    // For a date override, update the calendar and validate the saved selection.
    s.date = std::chrono::year{1994}/std::chrono::July/7;
    openbus::situation::resolve_timetable(content,s,s.date);
    if (s.map.empty() || !s.vehicle || !s.vehicle->timetable) return;
    const auto& tt = *s.vehicle->timetable;
    if (tt.file.empty()) return;

    openbus::ScheduleSelection selected;
    selected.service_date = s.date;
    selected.tour = tt.tour_index;
    selected.trip = static_cast<std::size_t>(tt.entry);
    auto service = openbus::Schedule::load(tt.file, selected);
    if (tt.next_stop >= 0 && static_cast<std::size_t>(tt.next_stop) < service.stops.size()) {
        const auto& stop = service.stops[static_cast<std::size_t>(tt.next_stop)];
        // Use stop.object_id to bind a map marker after loading the right tile.
        (void)stop;
    }
}
```

`list(content)` enumerates files immediately under `Situations` and `laststn.osn` immediately under each map directory. It canonicalizes, sorts and deduplicates paths. Explicit `load` also accepts another file within the installation. `load_weather` accepts an ordinary OWT path directly. All three access local files through [Content](../native/content.cpp). Windows path separators and case differences are supported. The canonical path must stay inside the installation. File type checks occur on the resolved path.

`load` resolves service records for the saved date automatically. `resolve_timetable` recalculates only the resolution fields and associated warnings. It leaves `Situation::date` and the raw saved timetable values unchanged, so callers can inspect an alternative day before committing it. A fresh view reads the current timetable. Recreate `Content` when changing the installation on disk to clear its component index.

## OSN structure

The [shared decoder](../native/text.cpp) supports UTF-16LE and UTF-16BE with byte-order marks, UTF-8 and legacy Windows Western European text. It caps the on-disk text file at 16 MiB. The OSN parser accepts LF and CRLF, removes an optional carriage return and rejects embedded NULs. Commands are recognized at column zero. Command spelling is folded for ASCII case. Numeric fields require complete finite decimal values. A leading plus sign is allowed. Missing required fields and malformed numbers throw an exception with the file and line number.

| Record | Fields consumed and result |
| --- | --- |
| `[name]` | One line. `Situation::name`. |
| `[description]` … `[end]` | Multiline text. Bracketed strings inside the block remain text. A missing end marker is an error. |
| `[map]` | One required nonempty reference to a `global.cfg`. The original string is `map_reference` and the resolved directory is `map`. |
| `[time]` | Year, ordinal day, hour, minute, fractional second. Both calendar and seconds since midnight are required. |
| `[centerkachel]` | Map-centre tile X and Z. These can differ from the selected vehicle's tile. |
| `[mapcam]` | Reads six numbers. The first three form the optional `map_camera` position. The remaining three are consumed without applying camera state. |
| `[egopos]` | Consumes five legacy view values. |
| `[TT_active]` | Sets `timetable_active`. The actual saved route still needs a vehicle's `[settimetable]`. |
| `[actuWeather]` | Sets `live_weather` as metadata only. The reader performs no weather downloads. |
| `[vehicle]` | Starts a vehicle. Read the sequence below. |
| `[ismyVehicle]` | Marks a player candidate. Default selection rejects ambiguity. Explicit selection and inventory allow different blocks with this flag. |
| `[coupledwith]` | Stores an optional coupling identifier without switching the selected block or attaching another simulated body. |
| `[vars]`, `[stringvars]` | Consume counted name/value pairs. Only the explicit display fields below survive. |
| `[settimetable]` | Reads line, tour, trip index, stop cursor, stop-state byte and signed start-day number. |
| `[myvehicle]` | Retained as `vehicle_id`. This is a runtime identifier and can exceed the number of saved blocks. It must never be used as a vector offset. |
| `[view]` | Integer view metadata. The native camera remains under host control. |

A save without an `[ismyVehicle]` block is valid. It can establish a map and clock without assigning a vehicle. The reader retains the individual blocks in their original order. Only the selected block supplies the player state. It keeps no complete AI snapshot. Unknown commands outside counted data are ignored. A repeated `[time]` or `[map]` is an error.

Year is bounded to 1 through 9999. Ordinal day starts at 1 for 1 January and day 366 is legal only in a leap year. Hours run from 0 through 23, minutes from 0 through 59 and seconds from 0 up to but excluding 60. A fraction immediately before midnight that rounds to 86400 in a float is kept at the largest representable float below 86400. No timezone or daylight-saving adjustment is applied. The signed timetable start day is retained separately. In all 23 available saved timetables its value equalled the number of days after 1999-12-31, including negative dates before that epoch. This observation is not used to override `[time]`.

### Player record and coordinate basis

After `[vehicle]` the reader consumes the following values, one per line.

1. The BUS filename relative to the installation.
2. Local X, Y, Z in metres. Y is vertical. The vehicle's tile provides the horizontal origin.
3. Quaternion X, Y, Z, W. The reader normalizes the four components and rejects near-zero length.
4. Velocity X, Y, Z.
5. Signed tile X and Z.
6. Odometer as a double, followed by the HOF declaration name as text.

`Vehicle::bus_reference` retains the saved text. `bus` is an empty path when the referenced BUS is unavailable. The loader never infers a different bus from a nearby filename. In the app, a missing saved bus produces a diagnostic and can use the configured fallback when substitutes are enabled. Use `--bus FILE` to select an explicit replacement.

The [landscape](../native/app/landscape.cpp) finds the vehicle's tile by signed grid coordinates and adds a transient spawn. It uses the normal tile-origin calculation, including world-coordinate maps. Forward is the quaternion transform of local `(0,0,1)`. Heading is `atan2(forward.x, forward.z)` in radians. The simulator initializes orientation and contact against its surfaces. The stored pitch, bank and velocity remain metadata. The [odometer](vehicle.md#odometer-wheels) supplies an initial instrument reading while the session's distance starts at zero.

### Identity and signs

The vehicle's depot text can differ from its filename. The reader inspects only adjacent `.hof` files, reads the first cell following `[name]` and matches the saved declaration case-insensitively for ASCII. Tab-padded exports are supported. A unique matching declaration wins, even when another file's stem matches the saved name. Only an unnamed file can qualify through its filename stem. Missing or duplicate matches leave `hof_file` empty. The [depot reader](../native/depot.cpp) verifies the matched file before use. A parse failure becomes a warning.

The length before each variable block is Delphi's highest valid index. A value of `-1` has zero pairs, `0` has one pair, and `N` has `N+1` pairs. The parser accepts values through 1,000,000. It reads exactly two lines per pair. A blank line, a string of spaces and a value resembling `[myvehicle]` all remain inside the pair. The reader never feeds a saved list of keys into the script machine.

| Saved variable | Typed result and interpretation |
| --- | --- |
| `number` | Trimmed fleet-number string, retaining zero padding. |
| `ident`, `kennzeichen` | Plate. A nonempty `ident` wins over the fallback `kennzeichen`. |
| `Matrix_Nr` | `matrix_nr`, retaining left and right padding. |
| `Matrix_Terminus` | `matrix_terminus`, retaining all rows, spaces and `@` separators. |
| `Matrix_TerminusL1`, `Matrix_TerminusL2` | `matrix_terminus_l1` and `matrix_terminus_l2` for alternate display scripts. |
| `IBIS_TerminusCode` | `terminus_code` from the numeric block. A finite value from 0 through 999999 within 0.01 of an integer is rounded. Zero remains representable and does not request an active destination. |

Display strings over 1,024 bytes are ignored. Arbitrary file paths, values naming callbacks, vehicle motion variables and other script internals are discarded. The [session](../native/app/session.cpp) can seed the known display fields on free-drive import. A selected timetable takes priority since a save can carry an earlier destination. Vehicle scripts may subsequently refresh the sign. A saved rollblind position or vendor-specific display controller is outside this translation.

### Saved instrument inputs

The [reader](../native/situation/situation.cpp) translates a small set of numeric observations into [typed cab inputs](../native/cab_instruments.hpp). A field can help identify a condition without being written into the running vehicle. An absent control and a switch in its zero position are distinct. The original text writer can encode the integer 1 as `0.99999998430675`. The reader accepts residuals below 0.00001 on the brake, battery relay and route-index sentinel.

| Saved evidence | Applied result |
| --- | --- |
| The `[vehicle]` distance is in the range 0–10¹² km | Use the initial odometer reading on the same bus with the same number. |
| `Rain_Window_Front_Wetness`, `Rain_Window_Norm_Wetness` and `Rain_Window_Wiped_Wetness` all lie in [0,1] | Initialize each matching rain layer after the artificial startup ticks. The installed wipers and weather act on subsequent ticks. A partial group is discarded. |
| `cp_schluessel_rot` near 0.5 and `lights_stand` above 0.1 and at most 1 | Activate the compatible parking-light switch through its installed trigger. |
| `engine_on` and `engine_n` are zero, `bremse_feststell` and `elec_busbar_main_sw` are 1, `elec_busbar_main` is above 0.4 and at most 1, and the speed magnitude is below 0.1 m/s | A compatible MAN control script can energize the dashboard while leaving the starter idle. The bus remains parked. Press **I** to start the engine. |
| A qualifying parked bus has a positive `engine_tank_content` of at most 10,000 litres within the fitted tank capacity | Seed the normal fuel controller. The installed script computes the gauge angle using its own voltage and calibration. `--fuel` overrides this reading. |
| `IBIS_LinieKurs` and `IBIS_Route` are zero, `IBIS_RouteIndex` is −1 and the positive destination code matches the selected target | Preserve a destination-only IBIS on a compatible panel. The advertised line and timetable remain independent. The next manual sign selection programs a route normally. |

An explicit `--bus` or `--number` suppresses all six inputs. A new spawn, workshop, place, time, date, matched trip or tutorial leaves only the odometer eligible. A weather preset or explicit `--rain` also suppresses saved glass moisture. The parked controls and IBIS require a manual start in the original situation. Cold starts, automatic and demonstration drives, command files, and explicit schedule, tour, trip, depot or destination choices keep their own startup sequence.

For `Linie 5.osn`, vehicle 3342 has 152207.886 km on the clock, 111 litres of fuel and three saturated rain layers. The engine is stopped, the battery powers the illuminated panel, the driver’s IBIS reads route 00 and destination 231, and the outside matrix advertises line 5 to Nervenklinik. The [cab verification procedure](vehicle.md#saved-cab-verification) checks this combination and the effect of overrides. Other vehicle families retain their normal startup when the script lacks the corresponding controls.

In the local 38-file survey, 12 player records qualified for a battery-only start. The first native tick showed `engine_on=0` and `ignition_power=1` in ten of them. These were `Baustelle Falkenseer Ch..osn`, `Linie 5.osn`, `Mauerfall.osn`, the X10 situations 05, 07, 10, 11, 14 and 17, and `maps/Berlin-Spandau/laststn.osn`. X10-04 and X10-16 use DL05 and DL07 scripts without the required combination of battery switch and warning lamps. They retained their normal engine-on start. The importer checks script capabilities, so installed modifications and later `laststn.osn` saves can change this list.

### Timetable resolution

The parser retains the line and tour text even if the map has changed. It locates an active `.ttl` basename in [the calendar view](chrono.md), matches a unique `[newtour]` name and counts tours in file order. The raw entry number is a zero-based `[addtrip]` index within that tour. A full `Schedule::load` checks the trip, time profile, stop names and required station links. Only a loadable trip with at least one stop receives a nonempty `Timetable::file`, `tour_index` and `stops`.

If the line is inactive, the name is ambiguous, the tour or trip disappeared, or dependent timetable data is absent, the resolution fields remain empty and a warning describes the failure. Do not replace a missing tour with index zero. Do not use an invalid stop cursor. A stop cursor outside `[0, stops)` produces a warning while the valid service remains available. The native host can then locate an initial stop from the current pose. `stop_state` and `start_day` remain metadata. For a different date, revalidate the saved line and tour or explicitly choose a service from `--list-lines` for that date.

## Weather structure and presentation

A situation named `Route.osn` uses `Route.osn.owt` beside it. OWT presets are normally in `Weather`. For either an OSN or OWT, an optional language such as `ENG` selects a file named `<stem>_ENG.dsc` from the same directory. A language code must contain exactly three ASCII letters. Only name and description are taken from that translation. The selected file's actual settings remain authoritative.

| OWT command | Data retained |
| --- | --- |
| `[fog]` | Visibility in metres and lightness. Nonpositive visibility is interpreted as 100,000 m. |
| `[wind]` | Bearing in degrees followed by speed. |
| `[temp]` | Air temperature and dewpoint in degrees Celsius. |
| `[press]` | Pressure, normally around 1,013 hPa. |
| `[clouds]` | Cloud preset name and height. |
| `[precip]` | Kind byte, intensity byte and optional three-component precipitation vector. Older clear-weather presets can omit the vector entirely. |
| `[groundwet]` | Ground moisture, coverage and wetness, retained as three raw floats. |
| `[snow]`, `[snowOnRoad]` | Separate snow and road-snow flags. |

The application translates the available weather into a continuous presentation model. The table documents current choices, including approximations.

* Dry is kind 0, rain is 1 and snow is 2. The normalized precipitation factor is `rate / 255` for rain or snow, otherwise zero. A dry record may still store a nonzero rate.
* For positive precipitation rate, effective visibility is the smaller of the declared visibility and `100000 / rate` for rain or `20000 / rate` for snow. The host bounds it to 5 through 100,000 metres.
* Empty clouds or `-1` give 0. Cumulus 1, 2 and 3 give 0.28, 0.52 and 0.78. An Overcast prefix gives 1. Other cloud names use 0.5. These are native approximations to the named cloud sets.
* The host maps lightness to the interval 0 through 2 and divides raw wetness by 255 before clamping it to 0 through 1. Raw ground values can exceed 1. This normalization is a presentation choice.
* With clockwise wind bearing `a` from north converted to radians, the horizontal wind vector is `(-sin(a), -cos(a)) * speed`. The host bounds speed to 0 through 80. The raw vector and pressure are available independently of what the renderer uses.

A missing or malformed companion is a warning on the situation. A direct request for a missing or malformed preset raises an exception. An unrecognized OWT with no known records is rejected. No live-weather service, historical weather server, precipitation simulation checkpoint or cloud resource is fetched.

## Reproduction and evidence

```sh
cmake --build build/situations --target situation-test situation-installed --parallel
ctest --test-dir build/situations -R '^situation$' --output-on-failure
build/situations/native/situation/situation-installed "$OPENBUS_DIR"
```

The [synthetic test](../tests/situation/situation.cpp) creates a temporary map, Unicode OSN, translated descriptions, weather profiles, vehicle and schedule. It checks leap dates, fractional times, padding, trailer isolation, counted arrays, a renamed depot, active-day service changes, index errors, stale map relocation, invalid paths, missing optional data and truncated input. It does not require game content.

The [optional installation probe](../tests/situation/installed.cpp) expects the corresponding stock situations. In this installation it read 38 situations, including 14 map saves. Of 31 selected vehicles, 30 resolved to a local bus and depot. All 23 saved timetables resolved. Thirty-seven saves had usable weather companions. All ten standalone weather presets parsed. The three warnings were a missing vehicle and weather companion on Express 91.06 and a stale map reference on London. Only a `maps/<owner>/laststn.osn` can relocate to its containing map, and only if that map has a valid local `global.cfg`. An unrelated missing map reference stays unresolved.

Two useful regression points are the SD84 in `Linie 5.osn` with fleet number 3342, saved date 1986-09-29, `Spandau 86.hof` and terminus 231, and the GN92 in `Nur für Fortgeschrittene.osn` with the 137 service, zero-based tour 5, trip 11, 31 stops and `Spandau 94.hof`. The latter's vehicle tile differs from its map-camera centre. A separate local check compared the quaternion heading with nearby drivable paths. For all 18 selected vehicles within five metres of a path, the absolute dot product exceeded 0.93. This verifies alignment with the road axis and does not distinguish opposite directions of travel.

| Local recovery evidence | Use |
| --- | --- |
| [SaveSituation and LoadSituation](../recovered/src/mc_situation/helpers.c#L228), addresses `006427b8` and `0064307c` | Situation commands, selected vehicle marker, variables and saved service fields. |
| [Vehicle writer](../recovered/src/by_address/0064.c#L598), `00641c38` | Vehicle record order, quaternion components, tile coordinates, arrays and HOF reference. |
| [Ordinal handling](../recovered/src/by_address/007f.c#L3121), `007f4860` and `007f4b68` | Calendar conversion and month lengths. |
| [Weather load](../recovered/src/mc_weather/TWeather.c#L269) and [save](../recovered/src/mc_weather/TWeather.c#L625), `00753658` and `00753f5c` | Weather command sequence and properties. |
| [Line loading](../recovered/src/mc_timetable/TTimeTableMan.c#L3101), `0072bc3c` | Tour and trip ordinals and departure times. |

These are review references for independently implemented native readers. The application does not compile or execute recovered C pseudocode.
