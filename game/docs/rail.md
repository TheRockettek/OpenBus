# Native scheduled rail traffic

A train is a timetable departure, a chain of directed track centre lines, a set of coupled vehicles and a clock-dependent motion plan. The Linux runtime resolves all four from local map and vehicle data. It follows the same world coordinates, calendar, Chrono layers and frame clock as [scheduled buses](scheduled-traffic.md). The rail code has no renderer dependency. A client can use it to draw rolling stock, ask which direction a coach is travelling, test a vehicle sweep, or inspect a crossing without loading the Windows process.

## Quick start

Run these from the project directory. The tests that use an installed map are separate from the synthetic test. The game directory remains read-only throughout.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build-rail -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-rail -j 3 --target omsi-native rail-test rail-verify
ctest --test-dir build-rail -R '^rail$' --output-on-failure
build-rail/native/navigation/rail-verify "$OPENBUS_DIR" --sweep

build-rail/omsi-native --headless --frames 1 --map Grundorf --spawn 6 \
    --schedule none --time 05:01:48 --trains 4 --buses 0 --cars 0 --walkers 0
build-rail/omsi-native --headless --frames 1 --map Berlin-Spandau --spawn 41 \
    --schedule none --time 04:05:55 --trains 4 --buses 0 --cars 0 --walkers 0
```

For interactive observation, use a desktop-enabled build and remove `--headless --frames 1`. For a simulation-only build add `-DOPENBUS_BUILD_DESKTOP=OFF` at configuration. The examples select a nearby bus location and a station call. Visibility from a particular cab seat depends on viewing direction, buildings and elevation. The U1 runs above street level. The headless counters report actors within the simulation radius. Use `--inspect-frame` to exercise the presentation layer in a compatible build.

| Map | `--spawn` | `--time` | Service and station | Cars | Open side in direction of travel |
| --- | ---: | --- | --- | ---: | --- |
| Grundorf | 6 | 05:01:48 | RB at Grundorf | 4 | Right |
| Berlin-Spandau | 44 | 05:01:16 | RB at Falkensee | 10 | Left |
| Berlin-Spandau | 49 | 04:03:36 | S5 at Spandau-Haupt | 6 | Left |
| Berlin-Spandau | 41 | 04:05:55 | U1 at Ruhleben | 8 | Left |

The [timetable workbench](timetable.md#ai-lists-and-vehicle-selection) can replace individual weighted formation groups through `--timetable-project`. A matching local group takes priority over the base and dated stock lists. Other groups preserve their existing selection. Only resolvable `.zug` or `.ovh` candidates are passed to the train loader. The editor supports motor track creation. It leaves existing rail track and reversal definitions in their installed locations.

The clocks above use base timetable data and the default simulation date. At 04:05:58 the U1 doors are already closing. Specify both `--date YYYY-MM-DD` and `--chrono` to use the dated map and stock variants. A map's calendar can also change service on holidays without selecting Chrono. See [calendar and date selection](scheduled-traffic.md).

`--trains` sets a concurrent formation limit, default 4, supported range 0 through 16. Setting `--buses 0` leaves trains active. Use `--trains 0` to release train actors and detector requests, or `--no-traffic` to disable the combined road, walking and timetable populations. An empty timetable, a quiet hour, missing rail configuration, an unloaded location or the absence of a nearby train can all give zero published formations.

## Source map

| Layer | Responsibilities |
| --- | --- |
| [native/app/scheduled_traffic.cpp](../native/app/scheduled_traffic.cpp) | Share the schedule catalog, service day and simulation clock between rail and road services |
| [native/app/rail.cpp](../native/app/rail.cpp) | Read groups, form trains, bind local track and stop records, cache plans, select nearby departures and publish car snapshots |
| [native/assets/rail.cpp](../native/assets/rail.cpp) | Interpret ordinary vehicle configuration for coupling, bogie and wheel metadata |
| [native/world/rail.cpp](../native/world/rail.cpp) | Orient segments, handle shunts, sample canted rails, fit the running time and evaluate a movement |
| [native/world/traffic.cpp](../native/world/traffic.cpp) | Supply crossing aspect requests and moving footprints for local traffic |
| [native/world/collision.cpp](../native/world/collision.cpp) | Sweep a player section against moving rail bodies when physical contacts are enabled |
| [native/assets/rolling_stock.cpp](../native/assets/rolling_stock.cpp) | Supply visual models or local substitute geometry and visible state for the presentation layer |

## From timetable to formation

The rail timetable uses the catalog's selected `.ttl` lines, tours, groups, departure seconds and `.ttp` profiles. Each trip also names a `.ttr` track. The map's `ailists.cfg` selects rolling stock. Active Chrono `ailists_#upd.cfg` files can replace a named group. A `[aigroup_2]` record supplies the group name, a depot line which may be empty, then vehicle or train choices. Rail candidates use `.zug` or a `.ovh` with usable rail metadata. A tab-separated integer weights each choice. The default weight is one, zero omits a choice and the reader caps each weight at 10,000. An ordinary road vehicle fails the rail metadata check.

Each tour makes a reproducible choice using the session seed and its zero-based tour ordinal. For new journeys, each scheduled departure also draws a reproducible length of 4 to 16 cars. OpenBus keeps the end vehicles and cycles the intermediate stock as needed. Stock made entirely of linked pairs uses even counts to keep each pair intact. OpenBus shortens the train for short track sections before calculating stops, crossing times and collision bodies. Re-entering view keeps the same train. The exact formations in the examples describe legacy journeys. A `.zug` file contains pairs of a nonempty vehicle path or group name followed by a direction flag. A group inside a formation chooses one vehicle with the same weighted generator. A reversed unit reverses both the vehicle list and each individual orientation. Blank lines and apostrophe comments are skipped when seeking a vehicle. A missing direction or a value other than 0 or 1 rejects the formation.

A `.ovh` with `[type]` 2 supplies signed longitudinal `[coupling_front]` and `[coupling_back]` coordinates. Forward is positive. Length is front minus back. `[boogies]` controls the half-spacing used for two-point placement. Extremely large or small values are bounded within the vehicle's usable leading and trailing lengths, with a 10 cm lower bound. A `[couple_back]` link can append another vehicle. A reversed child occupies its back coupling when joined, so the attachment chain ends there. This explains the reciprocal definitions in A3 pairs and the valid reversed self-reference in BR275 units. An unbounded chain of forward references is rejected, as are chains exceeding 32 vehicles, formations exceeding 128 vehicles and total lengths over 2 km.

Missing or malformed stock reports a diagnostic through `ScheduledTraffic::warnings()` and skips the affected tour. The metadata reader and path planner do not depend on whether every car has visible geometry. A local visual replacement for unavailable geometry can therefore use the same running time, bearings, lamps, platform and collision bodies as a readable model.

### Articulated coach chains with separate wheelsets

On X10 Berlin and BRT Berlin a train service group such as `S 8` describes the formation size. Its public railway line can be `S1`. A BR481/482 pair uses two coach models, one joint model and four independently rotating bogie models. The first pair starts with a further invisible control record. Treating every OVH as a passenger coach would count extra vehicles, duplicate collision bodies and reverse the assembly direction when a link points back toward an earlier axle.

Two related metadata readers serve different callers.

- `assets::rail_spec` is the ordinary single-vehicle contract. It requires opposite-sign couplers and positive length of at least one metre. Existing ordinary trains, contact dimensions and wheel fallback behaviour use it unchanged.
- `assets::rail_component` reads the unadjusted longitudinal offsets and an explicit `[model]` indicator. It requires a rail type, noncoincident couplers, finite dimensions no larger than 80 m in absolute value, a signed span no larger than 80 m in absolute value and a positive bogie offset at most 80 m. A negative span can link to an auxiliary part farther forward on the train. Use the value as a reference displacement only.

When a linked member cannot represent an independent coach, `articulated` in [the timetable implementation](../native/app/rail.cpp) examines the complete connected unit. Starting at station zero, add the front coordinate to the current station to find the component datum. For a reversed member subtract its back coordinate. The next station increases by `front − back`. This sum includes the controller and all of the auxiliary members. For example, the initial two coach datums are 9.972 and 28.260 m behind the leading reference. A later link changes the current station from 37.955 to 9.765 m. This places the first bogie 3.605 m from the same leading reference. The final sum is 37.915 m for that pair. Additional pairs can have a shorter initial offset.

The simplified assembly recogniser has a narrow acceptance rule.

1. Follow at most 32 distinct records with no cycle. A reversed attachment terminates the chain. Require at least one negative span and an overall length of 20–400 m.
2. Identify the large visible bodies by a span of at least 10 m, opposite-sign couplers and a bogie half spacing of at least 2.5 m. Require two or more bodies and at least twice that many separately visible details. A nonvisual controller contributes only a station change.
3. Sort body datums by station. Split the complete formation at midpoints between successive body datums. Each body must fit both bogie locations and span no more than 40 m. This divides overlapping references into contiguous physical footprints. A single collision body covers each coach.
4. Keep only an assembly whose smaller visible parts all lie inside the complete unit and have a bogie offset no larger than 2.5 m. Bind each auxiliary to the nearest body by its relative signed station and orientation. A rejected assembly skips the affected tour. Repeated identical rail diagnostics are reported once per loaded timetable.

`RailCar::parts` exposes these visual components as a vehicle path, a world transform and a direction flag. Each transform is evaluated on the track at the component's own station using its own bogie chord. Reversing a movement reverses the station offset along with the body. A renderer submits these components separately after the coach, sharing the same wheel travel and door state. The body already supplies the footprint, lights and exhaust. Auxiliary parts receive no substitute coach geometry. A missing attachment may leave a gap in the train's appearance. The midpoint partition is an approximation to physical coach ends, and the joint has no independently solved spring or compression force.

## Binding an authored track

The [recovered timetable reader](../recovered/src/mc_timetable/TTimeTableMan.c#L334) distinguishes the object ID, the path slot on that object and a historical tile-local ordinal. The rail adapter resolves each `[track_entry]` against the indicated map tile with the pair `(Path::object_id, Path::index)`. Only kind 2 paths qualify. The old local ordinal can change as other paths on the tile change. The following relative length belongs to the track's distance convention. [Trailing allowed-train records](../recovered/src/mc_timetable/TTimeTableMan.c#L484) are skipped. No direction decision uses those counts.

The cache copies just the rail paths and stop markers needed by an indexed track. A streamed tile can supply these directly. For other tiles the ordinary world loader applies the same date and geometry rules without adding that tile to the displayed scene. Each path receives its own map origin before assembling the track. Missing references, nonfinite values, zero-length paths and tracks above 50,000 entries are rejected. A section has a 200 km and 500,000-sample ceiling.

`RailLine::build` resolves direction over the entire chain. A direction code of 0 admits the path's point order, 1 admits the reverse and 2 admits both. The algorithm retains two possible landing costs per piece and records the previous choice for each valid connection. It rejects endpoint gaps above 0.85 m and tangent dot products below 0.5 at ordinary joints. The cost adds the gap in metres plus `0.05 × (1 − |dot|)`, then backtracks the lower-cost ending. Considering both alternatives on the first piece matters on bidirectional tracks. A nearest-end greedy pass has no earlier heading from which to decide that direction.

A pair of accepted boundary samples is replaced by its midpoint. Cant is averaged there and the lower speed limit wins. Reversing a path reverses the cant sign. Each nonzero declared length maps linearly onto the actual three-dimensional travel interval. This allows a station distance to remain meaningful when a sampled curve or tile seam differs slightly from its nominal length.

A bidirectional A–B–A sequence, with A and B different, is treated as a shunt onto B and back. The second traversal of B is inserted explicitly and the movement is split into two sections. The train brakes to rest, waits eight seconds and continues with the opposite end leading. At every two metres along the formation the outgoing track must match the preceding section in reverse within 0.85 m. A mismatch rejects the plan. A shunt can be shorter than a whole train because the remainder can stay on the shared approach. The Berlin freight track `GZ_W-Reuter` exercises this structure.

## Stations, sides and timing

The [station reader in the recovered listing](../recovered/src/mc_timetable/TTimeTableMan.c#L877) stores the formal ID separately from the track entry, display name, tile, `x_path`, distance and `dist_relpath` fields. The native adapter first reads the formal ID, name, tile and cumulative distance. It then looks for that marker in the stated tile and, if necessary, among other rail tiles already queried for this network. This handles a stale tile number without scanning the whole map every frame.

The stop is projected onto the nearest qualifying line segment in the horizontal plane. The marker must be closer than 16 m horizontally and within 6 m vertically and laterally. The absolute dot product between heading and travel must reach 0.7. A qualifying projection replaces the cumulative distance by converting its actual station back to the declared length convention. A nonempty local marker name also replaces the historic label. For example, on the installed Grundorf track the projected stop is approximately 989 m from the track origin while an older record places it about 200 m earlier. A U1 approach to Ruhleben retains an older name and tile, yet resolves to the present platform by formal ID.

For the travel tangent `d`, the horizontal right vector is `(d.z, 0, −d.x)`. An offset greater than 0.7 m in absolute value determines the platform side directly. Otherwise the stop's side flag determines the side, flipped for a marker facing against travel. Left is −1, right is +1. A marker without a qualifying projection retains its file distance, file name and side 0. A distance outside the track's declared intervals creates no call. The host may apply an explicit visual default for side 0.

The ordinary schedule parser supplies the chosen profile's stopping durations. A fixed stop uses the difference between departure and arrival, clamped to 10–180 seconds. The profile duration sets the target for the whole movement. Intermediate profile times influence dwell, while geometry and feasible running speeds determine the arrival clock at each individual call. Unsupported mixed station formats reject the affected plan. Freight trips can have no station calls.

### Motion plan

Distances refer to the leading coupling. The first pose has that coupling one full formation length into the section. At a route boundary the complete train lies on authored track. An initial platform too close to the beginning is served at the first feasible position. A final platform within one metre of the last point is served at the end. Without an explicit boundary stop, through trains can enter and leave the simulated network in motion.

1. Generate candidate speed knots every 2 m, plus all valid station positions and section ends. Combine knots within 5 cm using the more restrictive speed.
2. Cap speed at 160 km/h and the applicable positive group-zero `speedlimit` in km/h. Approximate curvature from the change in heading between two chords of up to 9 m on each side. Bound curve speed to `sqrt(1.4 / max(curvature, 0.0001))` m/s.
3. Force zero speed at calls and shunts. A forward sweep applies `v₁² ≤ v₀² + 2 × 0.95 × Δs`. A backward sweep applies `v₀² ≤ v₁² + 2 × 1.1 × Δs`. These are native estimates of acceleration and service braking for the formation.
4. Each interval takes `2 × Δs / (v₀ + v₁)` seconds under constant acceleration. Two distinct zero-speed endpoints without an intervening moving knot are invalid. Dwell adds a second knot at the same station after the pause.
5. Bisect the cruise ceiling 23 times between 0.1 m/s and the upper speed limit, targeting the selected profile's duration. If the requested duration is too short the train takes the physically feasible time. Very long requested durations can reach the minimum speed bound. No position jump compensates for a missed time.
6. At a query time, binary search the enclosing knots, interpolate speed in time, and integrate the mean of the starting and current velocities. Doors open linearly over 1.3 seconds after arrival and close over 1.3 seconds before departure. Shunting pauses have no door cycle.

`RailMotion::at` accepts seconds since this departure and clamps queries to its duration. A placement plan is independent of render rate. A clock seek can reconstruct movement immediately without replaying every preceding tick. This analytic approach currently ignores inter-train delays and applies the same acceleration envelope across stock types.

## Position, orientation and identity

All positions are metres in right, up, forward order. Each car is located by subtracting its front coupling from the current head station, or adding its signed back coupling for a reversed member. The next car's leading coupling moves back by the current length. The pose origin is the midpoint of the two rail samples spaced a bogie half-distance to either side of the nominal vehicle centre. Their chord sets the forward vector, including grade. The flat right axis is tilted using average signed cant and normalized. Up is reconstructed with a cross product. This yields a rigid pose on a curve, so the mesh does not deform. The rigid chord can leave a small gap between model couplers on a tight curve.

`[trainreverse]` and every alternate shunt section reverse the order of members and the facing of each vehicle. The two transformations cancel when both apply. Positive vehicle Z can then point opposite travel. The public `direction` field always points along the current movement. The collision body uses the midpoint between physical couplings and faces travel even when its visual model is reversed.

`ScheduledTraffic::trains()` exposes snapshots until the next update or restart. Each `ScheduledTrain` includes the source service name, display line, destination, group, trip name, zero-based tour and trip, next call index and name, speed in m/s, braking and stopped flags, platform, door fraction and a vector of cars in travel order. The first car has `headlights`, the last `taillights`. A one-car formation carries both. Each car supplies a canonical vehicle path, complete world transform, positive travel vector, length and orientation flag. The ID starts at `0xc0000000 + 128 × departure ordinal`. The road-traffic body's ID adds the underlying member ordinal, so a shunt keeps the same physical body's identity. The index is local to this catalog and stock selection.

```cpp
for (const auto& train : session.scheduled.trains()) {
    for (const auto& car : train.cars) {
        const int side_in_car_space = car.reversed ? -train.platform : train.platform;
        submit_train_car(car.vehicle, car.transform, car.direction, train.speed,
                         car.headlights, car.taillights, train.doors, side_in_car_space);
    }
}
```

`submit_train_car` is an example application callback. A future engine should copy any snapshot fields it needs on another thread before the next simulation step. `car.transform` already contains the map origin and reversal. Adding the tile origin again or applying a second 180° rotation misplaces the vehicle.

## Preparing approaching trains

The desktop renderer reads nearby model names from the active service scan every 25 ticks. It considers departures up to eight seconds ahead and trains up to 240 m beyond the normal search radius. These hints do not publish a train, request a crossing or load terrain. [RailModels](../native/app/rail_models.cpp) prepares at most two models concurrently and offers texture paths to the normal seasonal image loader. A missing result uses the same demand lookup.

Each visible coach and attachment has its own controls and pose. The renderer reuses the mesh and material selection while the view and relevant channels match. Axle rotation, speed, attachment placement and light positions remain live. A new destination or fleet number refreshes the display. Independent captures retain a fresh sampling path for comparison.

## Streaming, crossings and collisions

The catalog is indexed by track name and by the combination of trip name, profile, group and tour ordinal. The shared service-day helper chooses the calendar day for a departure near midnight and accepts timetable hours beyond 24. The scheduler refreshes eligible movements once per simulation second, extending the candidate window by 60 seconds before and after the run for crossing requests. Per tick it evaluates actual elapsed movement and filters by squared distance from the observer to the formation midpoint. The search range is `max(80 m, configured range) + half the train length`. At least one of the leading, middle or trailing track samples must lie on a loaded tile. Nearest departures win, with ID as the stable tie breaker.

A path assigned to a traffic signal records its object's ID, local lamp number and occupied track interval. Consecutive pieces with the same signal are joined. The leading coupling enters at the interval start. The last coupling clears when the leading one reaches the interval end plus the full formation length. The motion plan converts these stations to seconds with the same speed interpolation. `RailRequest` publishes both signed times relative to the current clock. Requests are prepared before distance and display-cap filtering so the road controller can close a barrier in advance.

At a [rail-only detector hold](world.md#rail-approach-holds), the authored `[traffic_light_stop]` position normally keeps the road permissive. A request advances the controller from that idle point toward the first positive-duration rail-green phase with aspect 6–8. The lead time comes from the phase program. While the train occupies the crossing, the phase clock stays inside that green interval until the final coupling is clear. The remaining phases then run and the controller returns to idle. Ordinary fixed-cycle lights and mixed-use detectors retain their independent clock. The native controller exposes the signal aspect to vehicles and rendering. The mechanism models a detector request and lamp state. It does not reproduce arbitrary dispatcher jumps, moving barrier hardware or a full railway interlocking.

The installed Falkensee crossing on Straße der Jugend uses controller 3215389. On the base morning run the road is green before the approach, yellow around 05:01:10 and red by 05:01:24. The rail lamp is green at 05:01:40. The road clears around 05:02. The installed test checks the sequence and reversion after removing trains, avoiding dependence on a single fractional second of transition.

Road traffic receives one `Agent` of kind 3 per car, separate from ordinary car, walker and scheduled bus populations. Its footprint uses the measured coupling length and an estimated 2.8 m width. With `--collisions`, the [player sweep](collision.md) uses a 4 m high box and the signed forward velocity of the rail body. Passenger and freight car cross sections can differ from this approximation. The train follows its timetable when obstructed. It has no collision impulse or emergency train-driving controller.

## Verification

[The synthetic rail test](../tests/world/rail.cpp) creates a reversed first path, a 20 cm seam, grade and cant, a speed restriction, two stations, a terminal, a shunt and an idle crossing. It rejects a direction mismatch, excessive gap, wrong path kind and a missing path. A 7,500-update motion check at 50 Hz measures monotonic travel, the speed restriction, bounded acceleration, fixed stopping positions and closed doors during travel. Other checks place the full train across a reversal, verify leading and trailing crossing times, hold the rail phase, clear the road and exercise the swept player contact with a moving train.

[The installed verifier](../tests/navigation/rail.cpp) starts 28 seconds before each time in the quick-start table and advances for 4,200 updates of 20 ms. It compares every published vehicle with its corresponding collision body, checks coupling lengths against local metadata, verifies forward and reversed orientation and requires lamps at both ends. Each service must be moving for at least 100 updates and more than half open for at least another 100. At the example time it must be stationary, have the expected car count, station and platform side and have doors more than 99% open. The test fails on a continuous 20 ms step or a connected coupler gap of 1 m or more. It also restarts the scheduler with a zero train limit and checks that trains, footprints and the active crossing request are gone.

| Reference entry | Visible updates | Moving updates above 1 m/s | Doors above half open | Largest 20 ms step in m | Largest coupler gap in m |
| --- | ---: | ---: | ---: | ---: | ---: |
| Grundorf 6 | 4,200 | 3,602 | 435 | 0.195 | 0.165 |
| Berlin 44 | 4,115 | 3,517 | 435 | 0.537 | 0.245 |
| Berlin 49 | 3,548 | 2,950 | 435 | 0.456 | 0.112 |
| Berlin 41 | 1,612 | 1,067 | 435 | 0.342 | 0.053 |

These are local measurements with the default vehicle and base timetable. An installed test with GCC AddressSanitizer and UndefinedBehaviorSanitizer produced the same four results. Leak detection was disabled in that environment.

The optional `--sweep` samples every 20 seconds through 24 hours at Berlin entry 49 with a 1,200 m requested range, a 16-formation cap and road populations disabled. Each row below represents 4,320 clock samples. The departure count is the number of distinct published run IDs in that location's loaded area. A short or distant movement can escape this sampling window.

| Date and layers | Distinct departures | Stock groups | Simultaneous peak | Observed long-distance group |
| --- | ---: | ---: | ---: | --- |
| Base | 218 | 7 | 2 | Interzonen, BR132 |
| 1991-06-03 with Chrono | 276 | 9 | 2 | IC_IR, BR132 |
| 1992-06-01 with Chrono | 276 | 8 | 2 | IC_IR, BR218 |

The survey also requires S5, freight and both loaded-coal and tank-wagon groups. The independently selected locomotive change exercises the AI-list layer as well as the timetable change.

### Additional BR481 service checks

The following checks use the installed X10 Berlin and BRT Berlin content. Either line can be examined from the Zehlendorf Rathaus spawn. The station tracks are about 250 m away. These directions assume a configured Linux build and the local game directory in `OPENBUS_DIR`.

```sh
cmake --build build --target rail-verify
build/native/navigation/rail-verify "$OPENBUS_DIR" --articulated

build/omsi-native --inspect-frame --map 'BRT Berlin' --spawn 37 \
  --schedule none --time 00:02:10 --cars 0 --walkers 0 --buses 0 --trains 4
build/omsi-native --inspect-frame --map 'X10 Berlin' --spawn 37 \
  --schedule none --time 00:01:50 --cars 0 --walkers 0 --buses 0 --trains 4
```

The optional verifier uses a 1,000 m radius, up to 16 trains, no road followers and no selected bus service. It samples from 00:01:30 over 3,600 fixed 20 ms steps, then checks additional clock positions. Both installations supplied 14 distinct readable component models. All were sampled without stand-ins. BRT Berlin produced 4,103 moving train observations and a maximum part displacement of 0.1574 m in one tick. X10 Berlin produced 4,004 moving observations and a maximum of 0.1627 m. Concurrent movements can produce multiple observations per frame.

| Service group | Bodies | Extra pieces | Measured total in m | Door-open observations near Zehlendorf |
| --- | ---: | ---: | ---: | --- |
| S 4 | 4 | 10 | 74.845 | BRT Berlin 06:49:30 |
| S 6 | 6 | 15 | 111.775 | BRT Berlin 05:13:20 and X10 Berlin 00:01:50 |
| S 8 | 8 | 20 | 148.785 | BRT Berlin 00:02:10 and X10 Berlin 00:01:50 |

Each sample checks one collision body per coach, its speed and orientation, the count and placement of the attached pieces, door state at a named station, and continuity between corresponding components. The extra times are immediate clock changes and are excluded from displacement tests. The optional content and author-supplied timetable determine which formations can be observed. A full day scan with 10 s sampling had no rail warnings on either local map. The counts are local observations rather than a guarantee about third-party variants.

## Limits and extension points

* The train controller serves timetable traffic. There is no player train cab, manual switching, block reservation, conflict dispatcher or interaction between train acceleration and electrical supply. Two conflicting timetable services can occupy the same track.
* The first and final full-formation poses are constrained by the available authored rails. The runtime cannot infer off-map sidings or complete missing track geometry. At a trip boundary a new departure is evaluated from its own profile. There is no persistent roster or driver between train trips.
* The [historic stopping flag](../recovered/src/mc_timetable/TTimeTableMan.c#L1460) is read per profile. Code 2 suppresses a passenger dwell, including intermediate pass-through rows. Other positive flags use the ordinary stop rule. The native planner does not simulate passenger demand inside a train.
* The projection rule assumes the platform lies near its own track. A repeated marker beside several parallel, overlapping strands can be ambiguous. Route-specific metadata could disambiguate that case.
* The first rail-green phase controls an idle crossing. Multi-detector junctions, overlapping conflicting requests, alternating routes and barrier motion require additional state. The nominal width and height used for traffic are approximations.
* Car poses fit measured bogie chords. The planner does not model spring deflection, coupler slack, wheel slip or compression waves. These can be layered on the published motion without changing the local configuration readers or renderer contract.
