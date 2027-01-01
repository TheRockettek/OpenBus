# Native scheduled bus traffic

Scheduled buses are local, timetable-driven actors on the same roads as the player. The scheduler reads the map, day, timetable and platform paths. It publishes a pose and operating state for each visible service. The player remains a separately simulated vehicle. Each scheduled bus uses a longitudinal controller and a directed guide, without loading a second copy of the player's script environment.

## Quick checks

These examples assume a normal local installation and a build made with CMake from the simulator root (`game/`).

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build-service -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-service --target omsi-native scheduled-verify duty-verify catalog-test traffic-test -j 3

build-service/omsi-native --map Berlin-Spandau --spawn 36 --schedule none \
    --date 1992-06-01 --time 12:10:00 --buses 8 --verbose

build-service/omsi-native --headless --map Berlin-Spandau --spawn 36 \
    --schedule none --date 1992-06-01 --time 12:10:00 --buses 8 \
    --frames 9000 --verbose

build-service/native/navigation/scheduled-verify "$OPENBUS_DIR" --sweep --chrono
```

Entry 36 on this installation is near U Rathaus Spandau. The headless command observes three simulated minutes. The first command needs desktop support. For simulation only, add `-DOPENBUS_BUILD_DESKTOP=OFF` to the configure command. Set `--schedule none` to observe network service without claiming a player departure. Set `--buses 0` to remove only scheduled buses. [Scheduled rail traffic](rail.md) has a separate `--trains` cap. Use `--no-traffic` to suppress buses, trains, cars and walkers together. A target of eight is a cap. A quiet timetable, a distant observer, occupied lanes or an empty service day can produce fewer actors.

## Ownership and integration

| Component | Responsibility |
| --- | --- |
| [Session](../native/app/session.cpp) | Opens the player session, supplies world time, runs the traffic update and resets local services on a time or location change |
| [Catalog](../native/navigation/catalog.cpp) | Indexes line, tour, profile and departure metadata with independent diagnostics for missing trips |
| [Service-day helpers](../native/navigation/service_day.hpp) | Evaluate weekday and school conditions and align a departure across midnight |
| [ScheduledTraffic](../native/app/scheduled_traffic.cpp) | Owns active trips, geometric tracks, profile timing, vehicle movement, door state and public snapshots |
| [Route](../native/app/route.cpp) | Resolves directed station links and builds the same clipped guides used by the player driver |
| [Traffic](../native/world/traffic.cpp) | Owns signals and ordinary car and pedestrian followers, and receives the scheduled bus footprints |
| [Fleet](../native/app/fleet.cpp) | Chooses a local vehicle and paint, assigns sign strings, drives AI door and wheel variables |
| [Presentation](../native/app/presentation.cpp) | Resolves lights, displays, mesh placement and culling for visible service vehicles |

A session owns one `app::ScheduledTraffic`. The object is movable and has private implementation storage. It must stay in the same scene coordinate frame as its landscape. The ordinary initialization sequence registers the player footprint, populates local cars and walkers, and calls the scheduler.

```cpp
openbus::app::ScheduledTraffic scheduled;
scheduled.start(content, selection, options, landscape, bus, options.buses);

// After each player and ordinary traffic simulation step
scheduled.step(openbus::app::tick, landscape, bus);
for (const auto& actor : scheduled.buses()) {
    draw_vehicle(actor.id, actor.transform, actor.line, actor.destination,
                 actor.speed, actor.doors, actor.braking);
}
```

In an application using `app::Session` this work already occurs in the session. Submit the existing `session.scheduled.buses()` list there. A zero-duration step clears local movements and reconstructs the visible service set at the current clock. Use this after a deliberate clock jump or entry reset. A positive duration must be finite and no larger than one second. Normal operation uses 20 ms. `start(..., 0)` clears the external traffic footprints and leaves the scheduler disabled.

### Snapshot fields

| Field | Units and interpretation |
| --- | --- |
| `id` | Stable within a loaded catalog for the departure entry, with the high bit set. Suitable for a temporary renderer cache |
| `transform` | Column-major matrix in world space. Origin at road height near the body centre. Positive Z is forward and positive Y is up |
| `line`, `destination` | Public line and destination strings from the selected trip, preserved separately from the timetable filename |
| `service`, `trip_name` | Line file stem and trip pattern basename |
| `group` | Tour fleet group for vehicle selection |
| `tour`, `trip` | Zero-based positions in the source timetable |
| `stop`, `next_stop` | Current platform during boarding or target timetable row, including intermediate waypoints |
| `speed` | Forward metres per second |
| `delay` | Estimated seconds late. On approach the estimate compares actual time with linear progress through the current leg. During service it measures departure overrun |
| `doors` | Normalized door travel from zero closed to one open |
| `stopped`, `boarding`, `braking` | Low-speed state, active platform service and braking state |

Copy snapshots before giving them to another thread. A scheduler update can replace the vectors returned by `buses()` and `warnings()`. The scene coordinates already include tile placement. An engine adapter applies the bus transform once, then applies the per-component visual transforms. Visual substitution, shadows, lights, script textures and sign wrapping belong to presentation. The scheduler exposes only vehicle state and labels.

## Project timetable and roster

`--timetable-project FILE.omt` selects the same validated overlay in the [timetable workbench](timetable.md), player service, route guidance and scheduled traffic. Local line, trip and track definitions take precedence over active installed files. Unchanged definitions still come from the selected map and Chrono layers. A scheduled bus can use a project motor track with projected stop calls even when no matching station links exist in the base timetable. Its source trip and clipping are still checked.

The project's weighted and depot groups replace only matching group names. Depot entries supply fleet numbers, paint and inclusive availability dates. An unavailable model does not disable unrelated groups. Existing size, coupling, visual and substitute checks still apply. For commands and verification examples see [vehicle selection](timetable.md#ai-lists-and-vehicle-selection).

## Service calendar and clock

When `Options::selection.service_date` is set, the scheduler builds a [dated catalog](navigation.md) and uses its `TimetableData` for all line, profile and station-link lookups. The tile and stand indices also use the active layers. A service can depend on a trip in an older layer. A base line that has been deactivated on the selected date contributes no actors. Set `--chrono --date YYYY-MM-DD` for this mode. The active layer set is fixed when the session opens. Service-day and holiday checks still advance across midnight. Reopen the session to cross a historical map revision.

A repeated trip file can use different profiles at different times. The read-only index retains source order. The scheduler iterates user-enabled line files and includes attached depot movements if their routes are addressable. A departure must resolve to at least two stations with nonzero first and last marker IDs. For a player using a `.ttl` source the scheduler excludes the same canonical line file, tour and trip ordinal. On a [through-run](navigation.md#through-services), that exclusion covers every ordinal from the selected trip through `trip + trip_count − 1` inclusive. It is applied when the departure index is built, so a future return leg cannot appear as an independent bus during the player's layover. Other tours that use the same pattern remain eligible. A directly selected `.ttp` excludes matching pattern names. This avoids spawning the same departure as a second vehicle.

The base maps use integer validity masks on `[newtour]`. The native calendar interprets them as follows.

| Bits | Meaning |
| --- | --- |
| 0–6 | Monday through Sunday |
| 7 | Public holiday, used instead of the weekday bit on that date |
| 8 | Normal school period |
| 9 | School holiday period |

The term check is skipped when both high bits are absent. For example, 799 enables Monday through Friday in both school periods, 800 enables Saturday in both, and 960 covers Sunday or a public holiday in both. The weekday-only 287 omits the school-break bit. These interpretations agree with the named tours of the supplied maps. For a custom timetable, validate masks against known school and holiday days.

`Holidays.txt` supplies individual `[holiday]` dates and inclusive `[holidays]` ranges in YYYYMMDD order. Dates are validated with `std::chrono::year_month_day`. Absent files leave ordinary weekdays in force. An invalid record produces a warning. The recovered records `THoliday`, `THolidays` and `TTTTour.validOn` describe the corresponding date and validity fields in [the local type inventory](../recovered/metadata/records.tsv).

Timetable departure `d` and final arrival `a` are seconds relative to service-day midnight. The simulation clock `c` adds 86,400 seconds for each calendar date elapsed since initialization. A service can start before midnight and arrive after it. A timetable can also encode a departure in hour 24 or later. The occurrence calculation uses

```text
service_day = floor((c - d + lead) / 86400)
elapsed = c - (d + service_day * 86400)
```

A candidate must have opened its lead window and remain inside its trip duration plus a short tail. The calendar mask is evaluated on the calculated service day. For a departure at 23∶59 and a world clock of 00∶00∶30, the service day is the preceding date and elapsed time is 90 s. The default lead is 12 s and the tail is 15 s. A service that is already physically driving can finish late.

[TourClock](../native/tour_clock.hpp) also handles tours whose departure labels return to zero after midnight. Each tour starts with zero offset. A backstep greater than twelve hours adds one 86,400 s day, while an explicit 24∶xx or later label resets the inferred offset. Ordinary small backsteps remain visible for overlap checks. Both `Schedule::load` and `navigation::Catalog` read the sequence in order, so a separately selected after-midnight trip still uses the preceding operating day's validity mask.

## Taking over a scheduled duty

The [native duty API](../native/app/scheduled_traffic.hpp) offers two ways to locate a road bus. They share the same day, route, stop and placement checks.

- `find_duties(content, options, warnings)` searches active timetable occurrences over the selected map. It has no stream radius, player exclusion or actor cap. The bus location comes from the profile clock and the directed track. This mode works even with local traffic disabled. The positive departure IDs follow catalog order, counting inactive eligible entries as well. They can change when a line is installed, removed or edited. Use the ID returned for the chosen date and map.
- `session.scheduled.duties(session.landscape, *session.bus)` returns the actual nearby vehicles. Position, progress, target row, instantaneous speed, door preview and delay come from each live controller. The high-bit actor ID can identify the displayed vehicle in the current session. The new session reopens the corresponding logical schedule independently of that ID.

A service needs a user-enabled line, an available road trip, a valid operating day, at least two formal endpoints, a usable remaining guide, the current marker and terrain beneath its centre. The search collapses overlapping lead and tail windows of adjacent departures on one tour. When the outgoing departure time arrives it takes precedence. A malformed holiday file prevents duty selection because the operating day cannot be confirmed. Ordinary background scenery may still warn and use weekday defaults.

The following commands use the supplied Grundorf data. Inspect the list first on other content revisions.

```sh
build-service/omsi-native --headless --time 04:08:10 --list-duties
build-service/omsi-native --headless --time 04:08:10 --duty-stops 1
build-service/omsi-native --headless --time 04:08:10 --take-duty 1 \
    --verify-trip --collisions --stop-report
build-service/omsi-native --headless --time 04:08:10 --take-duty 1 \
    --relief-stop 3 --bus CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus \
    --hof Vehicles/MAN_SD202/Grundorf.hof --manual --verify-trip --collisions --stop-report
```

At this clock the outbound 76 has Nordspitze as its next target, row 2 of eight using zero-based numbering. Its initial speed is about 11.72 km/h. Direct takeover preserves that position and speed. The relief case starts stationary at Elsterplatz, row 3. It completed five remaining calls in the installed test. Grundorf has no eligible vehicle exactly at noon on that reference day. `next_duty_time` returns the first eligible departure strictly after the requested clock on the same civil date, wrapping to the first on that date if necessary. The reference search returns 12∶07 from noon and 04∶07 after the last run. At exactly the first scheduled departure the actor remains stationary on row zero. The next physical step can release it. On Grundorf, departure 33 at 12∶07∶00 therefore allows an operator to serve all eight calls. It checks the operating-day calendar and the trajectory before returning a time. A date with no eligible service yields an empty optional.

### Resolving a duty

`take_duty(content, options, row, future_stop)` first builds a private candidate. It replaces the schedule, tour, departure ordinal, next stop, time, date and saved pose, clears stale spawn and sign choices, and requests warm initialization. The profile comes from the selected `.ttl` entry. Supplying that profile a second time as a direct trip override would conflict with the normal service loader. The options are committed only after the handover has passed its checks. The live search result is a value snapshot. A time change or a moving actor warrants refreshing the selected row before accepting it.

The optional relief row is within the current departure. A previous stop, an out-of-range row or a pass-only timing point is rejected. For a future call the resolver projects the front-door stop position on the real guide. It estimates lateness from elapsed time and distance between the preceding departure and the target arrival. It carries a positive delay forward to the chosen arrival without moving the clock backwards. A bus already standing at the selected stop keeps its current clock. Relief is a new initial condition. Intervening passenger exchanges, ticket sales, signal delays and vehicle wear are not simulated. A Chrono relief crossing midnight must still resolve on the destination date.

An optional `--trip-count` includes the current departure. Each onward pattern needs complete road and stop data and the [ordinary through-service checks](navigation.md#through-services) must accept the terminal IDs, directions, timing and paths. A request that would run past the tour or join disconnected trips fails. The selected tour is reserved for the same operating day when the background scheduler starts. It cannot separately spawn a bus for the current departure or a return while the player has that duty. Other tours and separate operating days remain eligible. Ordinary direct trip starts retain their existing narrower exclusion.

### Pose, speed and continuity

Civil date and operating date travel separately. A vehicle driving at 00∶01 can still belong to the previous evening's duty. The operating date anchors the vehicle timetable delay and the through-service departure clock. The resolver stores a tile-relative centre and yaw from the same smoothed route transform used for the AI vehicle. The terrain reference tile is saved too, so revalidation can construct the original coordinate frame before the new landscape recentres around the bus.

A moving handoff initializes a supported automatic vehicle through `vehicle::Bus::rolling_start` before commands or event sinks are attached. An unsupported moving start fails explicitly. A stationary relief uses the ordinary warm procedure, including manual gearboxes. The player vehicle has a fresh script environment, cabin, equipment, tickets and wear state. It starts empty by default. A scheduled actor only supplies a visual vehicle and movement data. Its displayed open-door fraction is informative. Door travel and boarding on the player vehicle follow the installed controller and the actual transfer stop.

To support articulated vehicles, `validate_duty` supplies the vehicle configuration with up to 161 poses from the continuous approach, oldest first, ending at the validated head position. Samples are 0.5 m apart along the path and extend back at most 80 m. A missing route prefix, a lane join over 0.65 m or a discontinuity in successive body poses truncates this history. The generator does not project a fictitious road backwards beyond the start. The vehicle module decides whether enough history exists for the particular consist.

### Estimating riders at takeover

`--estimate-load` requests an initial passenger count from the completed calls of the current departure. Only rows strictly before the target contribute. Each passenger row must resolve to its physical stand. Timing points are skipped. Repeated platform visits stay in order. The selection records the marker ID, labelled boarding bounds, alighting weight, arrival seconds relative to the operating day and a final-call flag. A missing passenger stand rejects the estimate. The active platform is processed later by the ordinary door and admission controller.

The [shared demand model](../native/passengers/demand.hpp) uses the same departure and admission counts, vehicle capacity, seed, passenger factor and density used at live stops. The estimate uses scheduled arrival times because prior actual arrivals are unavailable. It does not simulate past fares or award credit for already completed calls. The initial occupancy is restored to the vehicle and cabin, then later departures balance against that initial count plus new boardings. A replay compares the recomputed count with the saved value. These are synthetic riders consistent with the service, without histories from a simulated previous operator.

For example, `--time 04:08:10 --take-duty 1 --estimate-load --no-map-demand --verify-trip --collisions` restored four initial riders on the local D92 and completed the remaining six calls. The explicit `--no-map-demand` here disables the early-morning demand multiplier so the count is easy to inspect.

### Replay and verification

[DutyState](../native/app/duty.hpp) serializes one canonical line containing the format tag `D1`, operating date, marker ID, projection reference tile, distance along the track, speed and a 64-bit FNV-1a content identifier. The surrounding native journey stores the resolved line, tour, trip, civil clock, stop and pose. The identifier covers logical map and timetable names, overlay revision, tour group and validity, profile timings and marker sequence, selected row, date, clock, speed and pose. Its purpose is accidental mismatch detection. The reader enforces a 128-byte bound, exact round trip, date validity, finite station in the range [0, 200000) m and speed in [0, 13.4] m/s. Replay also reopens the active timetable, checks the calendar and remaining guide, and verifies position and heading against that guide. The transient scheduler ID is absent from the saved state.

```sh
ctest --test-dir build-service -R '^catalog$' --output-on-failure
build-service/native/navigation/duty-verify "$OPENBUS_DIR" --search --berlin
build-service/native/navigation/duty-verify "$OPENBUS_DIR" --berlin
build-service/native/navigation/duty-verify "$OPENBUS_DIR" --articulated
```

The synthetic catalog test covers a profile selected by a line, explicit hours after 24, a Friday to Saturday label reset, holiday exclusions, clock wrap, malformed snapshots, moved poses, a changed profile, an invalid continuation and manual relief. The installed verifier checks both list and live actor transfers. Its Grundorf runs drive the remaining six passenger calls in one trip and twelve over two trips. The additional Berlin mode checks daytime and previous-day starts in two Chrono eras. The `--articulated` option requires the installed GN92, AG280 and VHA32598. It checks each trailer footprint against other road users every tick, initially moving at 04∶08∶10. The test repeats each model with the ordinary empty handover and with `--estimate-load --no-map-demand`. The earlier boarding history changes the passenger count and door timings. At Elsterplatz the same vehicle can now meet a different queue at the left turn. The checks require service completion, balanced passenger totals and zero contacts on every drive. The measured candidate counts are map-wide and independent of the separate local sweep below.

| Berlin civil date | 00∶01 | 12∶10 |
| --- | ---: | ---: |
| 1986-06-02 | 6 | 19 |
| 1992-06-01 | 8 | 20 |

One installed drive used `--map Berlin-Spandau --chrono --date 1992-06-01 --time 00:01 --take-duty 536 --hold-for-time --verify-trip --collisions`. The vehicle continued line 130 from Gueterbahn Ruhleben to U Ruhleben on the 31 May operating day. It served six calls, travelled 1,938.395 m and recorded zero contacts.

## Guide construction and local caching

The first activation of a pattern loads the associated `.ttp` and profile. `Route::prepare` resolves the station pairs and ordered lane references. The scheduler loads the referenced tiles and the marker tiles listed in `Busstops.cfg`. It copies only path and stop records from a visible region or a temporary world decode. No vehicle or scenery meshes are retained in the timetable cache. `Route::bind` then applies lane direction, parallel slot merging, split-spline corrections and marker reconciliation exactly as described in [the player guide documentation](navigation.md).

Each unique pattern basename maps to one geometric track. A separate cache keyed by basename and profile supplies its arrival and departure arrays. Several tours or profiles may therefore share the expensive geometry while keeping different clocks. The caches live for the life of the loaded scheduler. A new `start` call discards them. A broken trip contributes a warning and is skipped on subsequent scans. Large maps with many distinct active patterns incur a first-use decode cost.

The continuous track clips each link to its stop interval and retains up to a bus length of lead-in at the first platform. The bus centre stops 4.3 m before the measured front-door station where the lead-in permits. Each subsequent leg begins where the preceding leg ended. A curbside arrival and a through-lane departure sometimes use adjacent paths. The native join projects a modest longitudinal difference onto the outgoing tangent, then fades the remaining lateral displacement with a cubic smoothstep over at least 15 m or seven times the gap, capped by available leg length. It rejects a residual gap above 7 m, a height change above 2 m, a direction dot product below 0.5 or an empty leg. These tests prevent a straight jump across a missing junction or opposing carriageways.

Road speed and signal spans are remapped to the measured track length. A one-metre speed table combines lane limits, a ceiling of 13.4 m/s and curvature estimates over three-metre chords. The corner limit uses a nominal lateral acceleration of 1.35 m/s². A backwards pass propagates braking allowances at 1.65 m/s² before a curve.

### Legacy trip sections

A map can provide the complete driving route in a `.ttr` track and use `[station]` records in a `.ttp` file. It can omit `Busstops.cfg` entirely. The scheduler indexes eligible departures on those maps and uses the same [legacy station and path reader](navigation.md#legacy-track-files) as the player route. During activation it includes each station's own tile and all referenced path tiles. A marker on a neighbouring tile is valid even when its owner has no road paths. The geometric cache keys include the trip basename so that two trips using the same platforms can follow different lanes between them.

A service still requires at least two usable stations. A missing lane record, unresolvable clip or disconnected segment prevents that pattern from producing a scheduled actor. A malformed trip does not enable an artificial straight connection between arbitrary markers. The [optional service verifier](navigation.md#additional-installed-maps) exercises complete player trips on several of these maps. It reports remaining background-service warnings separately.

## Delay outside the active area

The road scheduler separates a visible actor from its timing record. An active actor owns the current transform, speed, controls and door state. After an actor leaves the streamed terrain, passes the 1.25-radius retirement distance, finishes a trip or conflicts with a newly placed player vehicle, the scheduler removes its visible body and retains a small `Deferred` record. The record refers to the immutable departure and pattern caches, keeping the operating date, departure clock, next row and a projected arrival and departure. The key is the first indexed departure of the tour, so a late bus and the next trip on that same vehicle cannot reappear independently.

The dormant calculation uses [CallWindow](../native/navigation/recovery.hpp). All timestamps use a continuous simulation clock in seconds. Advancing from Sunday evening into Monday morning preserves the Sunday operating day. The retirement estimate uses the last simulated clock at which the actor's station and dwell were measured.

1. While travelling, calculate the fraction of the leg that remains along the guide. Multiply it by the profile running time from the preceding departure to this arrival, then add it to the measured clock. While parked, recover the actual arrival by subtracting time already spent waiting from that clock.
2. At a passenger platform, depart at the later of the timetable and actual arrival plus six seconds. An intermediate timing point passes immediately. Running time to the next call is the difference between its profile arrival and the current profile departure. This preserves a delay along the road while allowing the next scheduled dwell to absorb some or all of it.
3. At the terminal, consider only the immediately following ordinal on the same tour with the same end and start marker. Reject backwards clocks, missing geometry, unresolved calls, a horizontal gap over 7 m, a height change over 2 m or a direction cosine below 0.6. When the old departure is clear before the next 12-second opening window, ordinary timetable acquisition handles the later trip.
4. A shared passenger platform uses the previous arrival as the earliest possible beginning of the new call. A preceding deadhead requires the previous departure to have finished. In either case, the new bus may never leave before the previous one finished. It must respect the new departure clock and its minimum dwell.
5. On returning to the active area, interpolate the remaining profile time back onto the current leg. Use the existing path limit and braking-distance guard for a newly moving bus. At a platform, recover waiting time and animate the doors from the elapsed and remaining seconds. Normal distance, tile and footprint checks must pass before any visible body is published.

The cache has at most one record per indexed tour. Each step advances the row or departure ordinal and never wraps to a previous trip. A record is dropped 24 hours after the current departure origin so it cannot block the next day's occurrence. An explicit clock change, a zero-time reset or a fresh scheduler clears the history. Journey replay recreates the same records through the ordinary deterministic steps. The standalone duty search always uses the selected clock. Choose the live duty list for actual delayed arrivals.

The installed duty verifier parks a player bus across an active route, then removes the streamed tiles and restores them from another observation point. A short absence returned a 93.918 s delay as 93.726 s on the same trip and row. With the obstruction held for longer, 633.918 s became 159.743 s on the return trip after 380 s outside the active area. The tests check that no body remains while outside the terrain, the active duty carries the resumed delay, and an explicit reset places it back on the timetable with zero delay. No actor position is written by the test.

## Motion and interactions

The public `navigation::Calendar` in [service_day.hpp](../native/navigation/service_day.hpp) is usable independently of the scheduler. `load(path)` replaces its data after successfully parsing a complete holiday file. An empty path clears the set. Invalid calendar dates throw a file-and-line error and leave an existing calendar intact. For a `std::chrono::sys_days` argument, `holiday(day)` checks individual statutory dates and `vacation(day)` checks inclusive school break ranges. A day can satisfy both. `valid(mask, day)` combines the result with the weekday and tour flags. This lets presentation evaluate the same map calendar while scheduled traffic is turned off.

Once per simulated second the scheduler looks for nearby eligible departures. It reconstructs their approximate progress from profile times, checks loaded terrain, rejects a new placement within 25 m of the player, and rejects overlapping footprints. It fills remaining capacity nearest-first. An existing bus can continue to 1.25 times the search radius before retirement. This hysteresis avoids replacing it at every slight change in player position. An active tour cannot simultaneously acquire a second departure. The scheduler keeps a minimum search radius of 80 m.

A `[profile_otherstopping]` value of 2 gives a non-stopping time point. Its road geometry and ordered timetable index remain in the published track. An intermediate point uses the midpoint of the timetable arrival and departure. A backwards pass records the next actual halt for each index. The speed controller brakes toward that halt while still reporting the intervening timing point and advancing its index as the bus crosses it. A depot departure can therefore pass several platforms in succession with the doors closed. First and final non-passenger points keep a short stationary staging window with `boarding=false`. The standard stopping policy applies to the other values. Player-side handling of a shared depot and passenger terminal is described in [navigation](navigation.md#passenger-calls-and-waypoints).

For intermediate passenger stops with less than six seconds of planned dwell, the native service window places three seconds on either side of the supplied time midpoint. The first stop allows predeparture boarding, and the final stop receives a twelve-second window. Consecutive times are ordered to preserve at least one second of positive travel. When the vehicle actually arrives, it stays at least six seconds. Doors open and close over 1.1 s each and remain closed while moving. A delayed service can depart as soon as its mandatory dwell ends. An early service waits for the timetable. Delay is reported independently of door state.

At each tick the speed controller considers the local track limit, remaining distance and time to the stand, and speed reductions for traffic. Acceleration is limited to 1.25 m/s². Ordinary deceleration is limited to 2.25 m/s². A final travel clamp avoids crossing the stop line or a blocked footprint. The signal preview examines the next 85 m of controlled spans. Red states require a hold, yellow states permit continuing if the remaining room is too short for the normal decision, and missing signal bindings leave the road open.

A car turning alongside can have its centre in front of the scheduled bus centre while its leading bumper is still behind the bus bumper. If the car is nearly stopped, the alignment exceeds 0.9, the bus leads and only the narrow lateral safety margin is involved, the bus can try to clear the turn. The candidate pose must still pass the same oriented body checks each tick. This resolves a mutual wait where a bus would otherwise stop level with a car trying to turn behind it.

The nominal footprint is 11.5 by 2.5 m. The heading follows a chord sampled four metres ahead and behind. The body centre takes a lateral adjustment toward that chord's midpoint, limited to 0.8 m. This shares cornering error between the centre and both overhangs. A pure tangent through the middle of a long bus can otherwise place the front corner in an opposing queue on a tight bend. The native scheduler uses this geometry both for display and obstacle checks.

Before a left turn, the scheduler checks an oncoming motor vehicle within 45 m whose heading dot product is below −0.85. It identifies a left turn by the right-axis projection of the planned direction 14 m ahead. If that projection is below −0.28, the scheduler examines possible bus poses at metre increments out to 22 m. For the other car it requests up to 3.5 seconds of planned lane poses at the current speed, with a minimum horizon of 12 m and a maximum of 45 m. Lane preview ends at red entries. When a possible overlap within 15 cm first appears ahead, the bus budgets a metre to stop before that point. This checks the actual paired bends and turn paths, which can differ substantially from the actors' instantaneous tangents. A bus already inside the conflicting corridor attempts to clear it. Every step still requires a collision-free candidate pose.

Oncoming cars already turning left can also sweep across a through bus's path. The controller checks the car's active turn code 2, speed above 0.25 m/s and distance ahead under 30 m. The final preview heading must project at least 0.45 onto the right axis of the bus. For such a crossing, allow two metres before a predicted overlap using the same pose checks. This keeps an opposing car from becoming pinned against a bus nose at a turn. One reference case is the Berlin `5E` service at junction 2143173 near the beginning of tour 7 trip 5.

Ordinary traffic and the automatic player driver receive the published footprints through `world::Traffic::buses()`. A scheduled vehicle slows for road users ahead and tests each proposed pose against the player, cars, walkers and other service buses with oriented rectangles. A blocked candidate holds its previous pose. If a player has already been moved onto an actor, for example by an entry reset, the scheduler can retire that actor. This service mechanism supplies movement and conflict avoidance. It does not simulate rigid-body damage or the full passenger and fare logic of another player vehicle.

### Walkers crossing a turning bus

The current tangent of a bus can point almost directly toward a pedestrian who is about to cross its outgoing lane. At a relative direction cosine below −0.5 the scheduler checks an approaching walker within 22 m forward and 10 m laterally with speed at least 0.25 m/s. It asks the traffic engine for up to eleven poses at half-metre intervals. The bus track preview steps forward by half a metre over at most 14 m, stopping at an earlier obstruction. At each step compare the two oriented footprints with a 20 cm margin. A future intersection reduces travel room to one metre before the conflict. The final body test remains active. This helps avoid trapping a pedestrian with the front overhang when a scheduled bus approaches a busy stop.

## Validation

The regular `catalog` and `traffic` tests cover calendar masks, a midnight transition, finite and invalid service windows, parallel lane changes, crossing precedence, rectangular overlap, vertical separation, and a car stopping behind an externally published bus. The optional [scheduled verifier](../tests/navigation/scheduled.cpp) exercises both maps through `app::Session`.

On every simulated tick the installed verifier compares visual actors to traffic footprints, checks unique IDs, finite positions, normalized orientation, speed, door limits, stationary service and collision-free placement. It verifies that consecutive horizontal movement is below 0.30 m per tick. It checks that clearing the clock, selecting a player trip and disabling the scheduler remove the expected actors. A midnight step checks the date change.

| Reference observation | Grundorf | Berlin-Spandau |
| --- | ---: | ---: |
| Entry index | 3 | 36 |
| Start clock | 04∶06∶52 | 12∶10∶00 |
| Duration | 180 s | 180 s |
| Distinct local departures | 1 | 5 |
| Peak simultaneous vehicles | 1 | 5 |
| Distinct observed platform visits | 3 | 12 |
| Open-door actor ticks | 971 | 2,743 |
| Moving actor ticks | 7,729 | 28,160 |
| Largest consecutive horizontal displacement | 0.0811 m | 0.2683 m |

The optional `--sweep` pass samples 1,440 separate minute marks on Monday 1 June 1992. It uses Rathaus Spandau, a 500 m radius, a cap of 64 and no local cars or walkers. The reference run identified 776 distinct observed departures across 63 patterns with zero scheduler warnings. Nine vehicles were simultaneously eligible and clear at the busiest sample, 16∶35. These are local observations from one clock sweep. They do not count all city-wide departures or prove that every active route can complete under every traffic pattern.

The separate `--chrono` switch repeats this minute-by-minute survey using the actual layers active on five dates. The installed verifier checks that services 5 and 92 are present before the June 1991 change, that 130 and 137 are present after it, and that the opposing line names are absent in each case. It rejects any route loading warning. The two dates around the change fall on different days of the week, so the timetable and weekday selection both affect the totals.

| Date | Distinct departures | Patterns | Peak buses | First peak | Waypoint observations | Moving over 1 m/s |
| --- | ---: | ---: | ---: | --- | ---: | ---: |
| 1986-06-02 | 776 | 63 | 9 | 16∶35 | 391 | 353 |
| 1991-06-01 | 534 | 36 | 5 | 10∶07 | 151 | 138 |
| 1991-06-03 | 795 | 65 | 8 | 15∶52 | 406 | 369 |
| 1992-06-01 | 795 | 65 | 8 | 15∶52 | 406 | 369 |
| 1994-06-01 | 797 | 65 | 8 | 15∶51 | 414 | 375 |

The verifier independently loads the profile for each observed trip and checks the published timetable row against it. Each sample targeting a non-stopping point must have closed doors and no boarding state. The counts include repeats of the same vehicle in adjacent minute samples. Staging at the start or end of a trip can produce a stationary sample.

The 1991 survey exercises the [directed junction recovery](navigation.md) for changed motor-path slots at Rathaus Falkensee. Earlier unresolved links left eight active service patterns without complete geometry in that survey. Matching their shared station by road continuity, height, heading and measured station restored those patterns. Exact counts depend on the interval sampled and on how the scheduler treats non-stopping points. No protected model or authored schedule was altered.

The 180-second observations and the synthetic fixtures were also run under AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was disabled because of the execution environment. The optional clock sweep was verified separately in Release.

## Boundaries

The road implementation uses user-enabled road services. Rail replacement, private shuttle or unscheduled lines without the required road platform IDs need their own selection rules. [Scheduled trains](rail.md) use the same calendar and clock through an independent track and rolling stock controller. Service exceptions outside the holiday file, fully persistent off-screen vehicles, crew rosters and depot dispatch are outside this module. A dormant timing record preserves measured delay across compatible trips, but no off-screen body responds to traffic, signals or weather. Its return speed and door state are reconstructed from the trajectory and service clock. Explicit clock changes clear this history. Different visual vehicle lengths use the same nominal footprint. Close interactions in dense junctions can still cause delays or queues. The snapshot API allows a future engine to improve those policies without changing the renderer.
