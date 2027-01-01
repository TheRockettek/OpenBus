# Native passenger cabins

The `omsi_passengers` library reads the chosen vehicle's passenger positions and pedestrian path graph. It turns service counts into persistent passenger identities, boarding walks, occupied seats, occupied standing places and exit walks. The [public interface](../native/passengers/passenger.hpp) uses metres and radians in the same vehicle-local space as the native bus and asset modules. It runs headlessly. A renderer chooses each passenger's appearance and applies the returned pose.

The timetable or service layer decides how many people board and alight. The cabin owns the movement from a door to a position, or from a position to a door, and publishes current occupancy to the vehicle script host. The service supplies the waiting count, platform and scheduled transfers. The cabin arranges the visible queue, carries each rider's identity from the street to a seat and returns departing riders to world space.

## Run the tests

The first check uses a small original test cabin with two seats, a standing place and a one-way aisle. It requires no installed content or graphics device.

```sh
cmake -S . -B build/vehicle-passengers -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/vehicle-passengers --target passengers-test
ctest --test-dir build/vehicle-passengers --output-on-failure -R '^passengers$'
```

Build the installed-data test explicitly or supply `-DOPENBUS_TEST_GAME_DIR=...` at configuration to include it in `ctest -R '^installed-passengers It opens the local SD202, SD200 and NL/NG vehicle definitions and walks every passenger position through a full boarding and alighting cycle. The original data remains in its installation.`. It opens the local SD202, SD200 and NL/NG vehicle definitions and walks every passenger position through a full boarding and alighting cycle. The original data remains in its installation.

```sh
cmake --build build/vehicle-passengers --target passengers-installed
game="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
build/vehicle-passengers/native/passengers/passengers-installed "$game"
```

### Installed test results

The development installation produced these counts. Passenger capacity excludes the driver. Upper-deck positions are counted here using a 2.2 m anchor-height threshold for the selected double-deckers. Walked links count unique links that carried a passenger at least once during the test. The aggregate includes a gangway for each coupled vehicle.

| Vehicle section | Capacity | Upper deck | Standing | Path points | Links traversed |
| --- | ---: | ---: | ---: | ---: | ---: |
| MAN SD202 D92 | 79 | 47 | 0 | 44 | 44 / 44 |
| MAN SD200 SD77 | 88 | 53 | 0 | 40 | 39 / 39 |
| MAN NL202 EN92 | 40 | 0 | 6 | 17 | 16 / 16 |
| MAN GN92 coupled | 59 | 0 | 6 | 28 | 27 / 27 |
| MAN GN92 trailer alone | 32 | 0 | 0 | 11 | 10 / 10 |
| Van Hool AG280/1979 coupled | 137 | 0 | 86 | 47 | 44 / 64 |
| Van Hool AG280/1981 coupled | 133 | 0 | 82 | 46 | 43 / 63 |
| Van Hool VHA32598, three sections | 182 | 0 | 131 | 50 | 47 / 50 |
| Van Hool VHA52501, three sections | 167 | 0 | 92 | 45 | 40 / 46 |

For each row the test verified that every assigned identity walked, every occupied passenger had a unique valid position after settling, and the final cabin was empty. The GN92 test fills both sections and then checks the trailer alone. The standalone trailer accepts entry at its coupling point and supports its own pair of exits. When installed, each AG280 test fills both sections using the front boarding lanes and empties them using six exit lanes. Alternative links can remain unused when the shortest legal route consistently follows a different aisle.

## Integration

Create one `Cabin` for each drivable bus using the main section and keep it alive for the duration of that vehicle instance. When a trip changes, `reset` can place an initial count immediately and synchronize the starting counter values. New identities are monotonic for the life of the cabin. Use `capacity()` to bound the timetable's boarding demand.

```cpp
#include "passengers/passenger.hpp"

void start_route(const openbus::Content& game, const openbus::vehicle::Config& config) {
    openbus::vehicle::Bus bus(config);
    openbus::passengers::Cabin cabin(game, config.bus);
    cabin.reset(8, 8, 0);

    // This service tick records one driver-authorized entry and one exit.
    // The onboard total stays at eight, while the two people change.
    constexpr float dt = 0.02f;
    bus.step(dt, {});
    cabin.update(dt, 8, bus, 9, 1);

    for (const auto& rider : cabin.riders()) {
        const auto body = rider.section == 0 ? bus.state().transform()
                                             : bus.trailers()[rider.section-1].transform();
        const auto world = body * rider.transform();
        // Select a walk, seated or standing rig using this rider's flags.
        // Apply world before the model's own per-part transforms.
    }
}
```

The fifth-argument overload consumes cumulative `total_boarded` and `total_alighted` values. Call it after the service layer updates the counts. The operator accepting a transfer has already decided whether the doors permitted it. The cabin commits that crossing even if the associated door has started to close by the next presentation tick. An alighting person continues down the aisle and waits at the sill if the live exit closes. A transfer delivered after an already accepted crossing can retire at the closed sill. A boarding person continues to the reserved position without waiting for a new door opening.

For a simpler simulation, call `update(dt, target, bus)`. It uses the bus's current front and rear door fractions and updates the same script occupancy and physical payload. The overload `update(dt, target, front, rear)` takes just the two fractions. This last form is useful for previews, unit tests or an alternative service host. It leaves the bus and its VM untouched.

### Count and identity semantics

| Value | Meaning |
| --- | --- |
| `capacity()` | Authored passenger seating and standing positions in the loaded section |
| `onboard()` | Accepted passengers, including those walking toward a reserved position |
| `riders()` | Body-local passengers, including those walking to the exit and the current ticket customer |
| `outside()` | World-space queue members and pedestrians who have left the vehicle |
| `Rider::section` | Zero for head-local coordinates, then 1 through N in `Bus::trailers()` order |
| `Rider::trailer` | True for any positive section index. Use the numeric field to distinguish multiple linked bodies |
| `Rider::id` | Stable identity for appearance selection and animation history |
| `Rider::buying` | True while a rider is approaching or waiting at the counter for an open sale |
| `Rider::seat` | Index into `layout().seats` or `passengers::none` for an outgoing rider |
| `Rider::link` | Index into `layout().links` while travelling a path link, or `none` on a connector or at rest |
| `Rider::cycle` | Normalized two-step gait phase, advancing with actual travelled distance |
| `Rider::heading` | Yaw in radians, local to the supporting section for `riders()` and world-space for `outside()` |
| `walking`, `seated`, `alighting` | Pose and travel state. When walking and seated are both false, use the standing pose |

### Station demand and time of day

`--passenger-factor PCT` scales new boarding demand. The default 100 preserves the unscaled demand at a map multiplier of one. Zero suppresses new boarders, while 200 doubles the predicted count. This changes the number of people approaching and boarding. It never changes the vehicle's seating layout, physical payload per accepted rider, alighting rules or the background pedestrian limit.

[Passenger balance](vehicle.md#optional-driving-responses) can distribute this weight by cabin position. The cabin records each admitted rider’s section and local X and Z, including movement to a seat. People waiting to buy a ticket and those already counted as alighting are excluded. A vehicle without usable cabin positions still carries the full weight in the standard centred distribution.

Three separate inputs determine demand.

1. The [route](../native/app/route.cpp) and prior-service estimator share a stable base count for each stand. The [common draw](../native/passengers/density.cpp) rounds the stop's minimum and maximum, bounds them between zero and 120, then uses the route seed and stop ID to select an integer in that inclusive range. Pass-through waypoints and final stops have no boarding demand.
2. `[AIPassFactor]` in an imported `options.cfg` supplies the percentage. The original [reader](../recovered/src/mc_Form_Main/TForm_main.c#L4829) accepts an integer and [initializes](../recovered/src/mc_Form_Main/TForm_main.c#L3563) it to 100. [TrackBar14](../recovered/metadata/controls.tsv#L907) in the form at `00aee274` has maximum 200, initial position 100 and tick frequency 10, as checked against the form data in Ghidra. The [label formatter](../recovered/src/mc_form_options/Tform_options.c#L239) displays percent. The native CLI and preferences support 0–500, extending the original slider for stress tests.
3. The selected map's `global.cfg` can have any number of `[trafficdensity_passenger]` records. Each has two following lines, a decimal local hour and a multiplier. The [map loader](../recovered/src/mc_mapclass/TMap.c#L5155) stores the hour times 3,600. The [fallback](../recovered/src/mc_mapclass/TMap.c#L5963) is a single point at noon with value 1. `--no-map-demand` uses constant 1 while preserving the percentage. `--map-demand` enables the time curve, which is the native default. The road-traffic curve is a separate input.

The [density reader](../native/passengers/density.cpp) resolves the directory or file below the selected content root. It accepts decimal points or commas. The [recovered function evaluator](../recovered/src/mc_hilfsfunktionen/TFuncClass.c#L26) uses stored point order and selects the first strictly greater horizontal coordinate after the first point, clamping outside the first and last coordinates. The native `interpolate` function follows that search. A repeated hour can form an instantaneous step. A descending segment can shadow later records. London has both, so sorting would alter the result. `Density::at(seconds)` wraps service times into a civil day before evaluation, so 25:00 samples 01:00.

The [station update](../recovered/src/by_address/0061.c#L1225) multiplies the target count by the user percentage divided by 100 and [the active map factor](../recovered/metadata/fields.tsv#L4654). One branch also multiplies by the sum of timetable arrival factors, capped at one. `passengers::demand` accepts the optional `short_time` multiplier as its fourth argument. The current route supplies one because the host does not estimate each vehicle's original arrival factor. The original station also uses a continuous random variation around the midpoint. Retaining the native route's deterministic integer base keeps the predicted queue reproducible during approach and across a replay.

```cpp
const auto density = openbus::passengers::Density::load(game, "maps/Grundorf");
const float multiplier = density.at(7 * 3600);
const auto predicted = openbus::passengers::demand(10, 50, multiplier);
const auto boarding = std::min(predicted, free_positions);
```

The example yields six prospective riders before the vehicle limit. All factors are applied before one nearest-integer conversion. Halfway results round to even, so 50% of five gives two and 50% of seven gives four. The helper clamps the percentage at 500 and the short-time multiplier at one. Nonpositive and nonfinite factors give zero. Overflow saturates at the maximum unsigned count. The route then limits accepted demand to remaining capacity. It evaluates the curve on approach, freezes the outstanding count on arrival and decrements it at each accepted boarding.

The [installed test](../tests/passengers/installed.cpp) evaluates all 1,440 whole minutes of a civil day, independently requesting a base of 10 at every observation. With the map factor disabled the reference sum is 14,400. These totals measure interpolation and rounding independently of vehicle capacity or service frequency.

| Map | Curve points | Sum at 100% using the map |
| --- | ---: | ---: |
| Grundorf, Berlin-Spandau, DBC_Map, HK West Kowloon, Muenchen_DEMO_1,02 and Yorkshire | 11 | 9,541 each |
| BRT Berlin and X10 Berlin | 11 | 10,968 each |
| Hamburg109 and Hamburg109_2 | 11 | 11,784 each |
| Berlin 300 | 11 | 14,908 |
| Project_Numazu | 14 | 12,182 |
| London | 17 | 10,473 |
| Express 91.06 | 1 | 14,400 |

Grundorf has a factor of zero at 04:00, 0.5 at 05:00, one at 06:00 and 08:00, 1.2 at 07:00 and 0.6 at 10:00. The first full hour of the day is independent of the previous day's duty selection.

### Estimate the starting load on a duty

A [scheduled bus](duties.md) supplies its service and lane position. Its lightweight traffic actor does not keep individual riders. By default a driver change therefore starts with an empty cabin. With `--estimate-load` the host estimates how many people would already be travelling at the handover. It uses the scheduled arrival time at each previous passenger stop. This choice works for a moving handoff and for a later stationary relief.

```sh
./omsi-linux --time 04:08:10 --take-duty 1 --estimate-load --no-map-demand \
  --headless --frames 1
./omsi-linux --time 04:08:10 --take-duty 1 --estimate-load --no-map-demand \
  --verify-trip --stop-report --collisions
```

The Grundorf example starts on line 76 heading toward Nordspitze. Two passenger calls precede the handoff. At the default seed of one, with the normal capacity and 100% demand, the first two calls produce four people with constant map demand. With the dawn density curve enabled, both calls together produce zero. Moving the same schedule's first arrival to 07:00 in the installed test produces five. Passing a different percentage, changing the route seed or selecting another vehicle can change the estimate. A zero count is a legitimate estimate. Check `estimated_load` and `initial_load` in the host output to distinguish it from the default empty start.

#### How the transfer is computed

The [history builder](../native/app/scheduled_traffic.cpp) obtains the ordered stops from the exact departure accepted by the duty validator. Only indices before the selected call contribute. The current or next call remains available for the new driver. A repeated stop object contributes once for each previous visit. A passing point contributes nothing. The calculation begins empty at the selected departure, even when the preceding trip in that tour used the same physical bus. A missing earlier passenger marker prevents a requested estimate. The history builder never fills an unresolved stop with generic boarding figures.

Each [Call](../native/passengers/demand.hpp) contains the platform object ID, labelled boarding minimum and maximum, alighting value, scheduled arrival in seconds on the operating day and a terminal flag. Arrival is the trip departure plus the unadjusted schedule offset. The active service date selects the timetable. `Density::at` maps that time into the 24-hour curve, including schedules later than 24:00. A delayed takeover still uses scheduled previous arrivals. Exact historical delays, fare refusals, traffic perturbations, passenger identities and previous-trip loads are unavailable.

The [common exchange calculation](../native/passengers/density.cpp) supplies both live transfers and the estimate. Let `n` be the pre-stop load and `C` the vehicle's capacity, including any standing positions and linked bodies.

1. A terminal call returns zero boarders and `n` departures. Otherwise round the authored minimum and maximum to the nearest whole passenger with half cases away from zero. Limit the minimum to 0 through 120 and the maximum to the minimum through 120.
2. Choose a base integer inclusively between those limits from the route seed and platform ID. Apply the passenger factor and that call's map density using the ordinary single rounding described above. The number allowed aboard is at most `C − n`.
3. Use the same integer draw with the seed incremented by one and limits from zero to twice the labelled alighting value. Cap the result at `n`. Neither the density nor the passenger percentage creates additional departures.
4. The new count is `n − leaving + boarding`. Both limits use the load from **before** anybody crosses a door. If a full bus loses three people, those three newly vacant places can first be used at the next call. This matches the live service's frozen boarding count.
5. Fold the previous calls in order. Only the resulting count is transferred. The estimator sends no door, ticket, voice, fare or stop event and does not consume a VM random value. At a live approach the same function instead samples the current simulation clock and the route admits people gradually.

The platform draw uses unsigned 32-bit arithmetic. Calculate `h = ID + seed × 2654435761`, then `h = (h XOR (h >> 16)) × 2246822519`. The draw is `low + ((h XOR (h >> 13)) mod (high − low + 1))`. This preserves the native route driver's reproducible platform counts. It is independent of any previous vehicle script random draws.

#### API and accounting

```cpp
#include "passengers/passenger.hpp"

void transfer(const std::vector<openbus::passengers::Call>& completed,
              openbus::vehicle::Bus& bus, openbus::passengers::Cabin& cabin,
              const openbus::passengers::Density& curve,
              unsigned seed, int percentage, unsigned& onboard) {
    onboard = openbus::passengers::estimate_load(
        completed, seed, cabin.capacity(), percentage, curve);
    cabin.restore(onboard, bus, seed);
}
```

Complete a [rolling start](vehicle.md#rolling-service-handoff) before this call. Supply only completed passenger calls, oldest first. For a vehicle without a usable cabin the host can still apply the route's count and payload through `bus.set_passengers`. This fallback yields no visible riders or per-seat occupancy. `Cabin::restore` checks capacity before replacing its population. Ordinary `reset` keeps the existing ordered placement behavior.

The [restoration code](../native/passengers/passenger.cpp) shuffles the combined list of passenger positions once using a private 32-bit sequence initialized with the seed. Each descending Fisher–Yates step advances `r = 1664525 × r + 1013904223` modulo 2³². With `m` positions left, select `floor(r × m / 2³²)` using the high half of the integer product. Visit all actual seats first and standing places second in that order. This distributes riders across decks or coupled sections, while respecting the original script seat numbers. A restored person is already settled at the appropriate local anchor. The placement has no entry walks, platform queue or pending customer.

Restoration synchronizes `humans_count`, passenger mass at 75 kg each and the occupied seat table before the next script tick. Both cumulative crossing counters start at zero. The first accepted alighting can therefore leave `alighted > boarded` during the new driver's service. The accounting identity throughout the service is

```text
initial_load + boarded = onboard + alighted
```

Earlier boardings, fares and visits do not count toward the new driver's results. At the terminus all remaining riders alight, so the expected difference between departures and new boardings equals the initial load. A journal with an estimated handoff records the starting count. Replay regenerates the estimate from the same content and rejects a changed count. The estimator provides a deterministic reconstruction of the load and fresh identities, independent of whether any historical passenger could have occupied that particular seat.

The [synthetic tests](../tests/passengers/passengers.cpp) verify the platform integer draw, seed wrap, simultaneous transfers, capacity, overnight timing, terminal discharge, silent restore and over-capacity rejection. The [installed probe](../tests/passengers/installed.cpp) loads actual Grundorf marker data and all eight calls. It compares each prefix with incremental exchanges at several capacities. Restoring 36 people to each of the D92, GN92 and three-section A325 also checks the VM occupancy table, section assignments, repeatable seat order, different seeds and a first alighting with no credited boardings.

### Integrated demand comparison

With `OPENBUS_DIR` set, run `build/native/omsi-native --verify-trip --time 07:00 --passenger-factor 50`. Change the percentage and start time or add `--no-map-demand` to reproduce the following Grundorf line 76 observations. All runs used Easy mode and the standard D92. Each served eight stops, reached the parking state, had no outstanding fares and recorded equal boarding and alighting counts.

| Initial clock | User percentage | Map factor | Boarded | Sold | Stamped | Passes |
| --- | ---: | --- | ---: | ---: | ---: | ---: |
| 04:00 | 100 | Active | 0 | 0 | 0 | 0 |
| 07:00 | 50 | Active | 14 | 6 | 4 | 4 |
| 07:00 | 100 | Active | 27 | 8 | 6 | 13 |
| 07:00 | 200 | Active | 55 | 13 | 17 | 25 |
| 07:00 | 100 | Disabled | 23 | 7 | 6 | 10 |
| 10:00 | 100 | Active | 14 | 6 | 4 | 4 |
| Default | 100 | Active | 17 | 7 | 5 | 5 |
| Default | 100 | Disabled | 23 | 7 | 6 | 10 |
| Default | 0 | Active | 0 | 0 | 0 | 0 |

A multiplier applies per stand at its own simulation time. At 04:00 the active curve remained sufficiently low for all of this trip's requests to round to zero. An empty vehicle can still complete the service. At 07:00 rounding and the varying arrival times explain why doubling the user percentage can yield 55 riders after a 27-rider baseline. In the final report `demand_multiplier` samples the clock at report time. It cannot stand in for the individual stop factors. To compare the effect of the payment workflow, see [installed mode comparisons](ticketing.md#installed-mode-comparisons).

### Waiting at a platform

The session uses [Route::waiting](../native/app/route.cpp) for a deterministic prediction during approach. At the stop, that same call supplies the remaining number of boarders. This gives the route authority over terminal and waypoint rules, passenger demand, loads and the fare desk. The cabin accepts these decisions and owns the visible people.

```cpp
cabin.set_ground([&landscape](float x, float z) -> std::optional<float> {
    if (const auto s = landscape.sample(x, z)) return s->elevation;
    return {};
});

// After updating the route and desk on each simulation tick.
if (const auto* stand = route.current()) {
    cabin.queue(route.waiting(), stand->position, route.stand_heading(), route.leaving, stand->waiting);
} else {
    cabin.queue(0, {}, 0);
}
cabin.buyer(desk && desk->sale());
cabin.update(dt, route.onboard, bus, route.boarded, route.alighted);

for (const auto& person : cabin.outside()) {
    const auto world = person.transform();
    // For seated people, pass person.waiting_height to the seated pose.
}
```

The optional ground callback is used for the map-free queue, doorway and departure. Authored waiting points already include their height. The callback receives X and Z in the same world frame as the platform. Its return value is the absolute Y elevation or `std::nullopt`. Invalid samples and differences of 2 m or more fall back to the supplied elevation to reduce level jumps under bridges. Samples are cached per slot until it has moved more than 12 cm in plan, the callback changes or a different stand is selected. A callback must remain valid while installed. The desktop session supplies the same landscape query used for vehicle contact. Resetting the cabin clears the current crowd, counters and seat reservations.

The stand position is the stop marker in session coordinates. The [waiting areas](waiting.md) come from the map's traffic direction, stop side, standing markers and shelters. The stop's own heading defines the search. The lane tangent gives the approach direction in radians from +Z. The host supplies the current stop inside 90 m. It clears upcoming demand when the route ends or no relevant stop is in range. A shift of more than 1 m, a heading change with a forward-vector dot product below 0.97 or a changed set of waiting places starts a new layout.

The visible group is capped at 32 people and the number of usable places. Further demand can fill vacancies as people board. A mapped stop with no places shows no waiting group. A further 32 people can walk away at once.

- A person assigned a map position keeps the authored height, heading and pose until approaching the open door. A seated person moves down to foot level for walking. A released position can be filled without shifting the other occupants.
- The map-free version of `Cabin::queue` uses a procedural line. A large mapped crowd uses the same spacing when staging near the open entrance. The two waiting columns begin 1.45 m and 2.46 m toward the sidewalk from the marker. Successive rows move back 1.10 m. The offset between columns is 0.51 m along the platform. Individual lateral and longitudinal adjustments use the stable ID. The head of the first column begins 0.62 m back, leaving room for the stop sign.
- A stationary group holds its position until the bus faces the platform, is within 16 m at its entrance, reaches a speed magnitude no greater than 0.35 m/s and opens its front door at least 60 percent. Only the lead rider moves to the open threshold. With more than two people waiting, up to six mapped riders stage in two columns near the door. The map-free group advances in its two columns as people board. A deterministic reaction delay and a 0.76 m following check limit bunching within a column.
- The map-free preview varies initial orientation. Both modes vary gait phase, speed from 1.08 to 1.45 m/s and stride from 1.24 to 1.52 m. These variations derive from the ID and consume none of the script VM's random numbers. Time stepping and transfer order still need to match between a saved journey and replay.
- A rider joining a sale or confirming boarding leaves the outdoor vector and enters the body-local vector with the same ID and gait phase. The current inverse body transform carries their exact foot position into the walking path for same-side approaches within 6 m horizontally and vertically combined and less than 1.5 m above or below the sill. Distant, opposite-side or inconsistent handovers start beside the authored threshold. Calls that change the count without providing an outdoor queue retain the original local-entry path.
- Departures through a still-open doorway retain their ID. The exit pose comes from the actual supporting section, including a turning trailer. Departing riders first walk outward toward the sidewalk, then proceed along it for 1.8 to 3.1 m. A live alighting passenger waits at the sill if the exit closes and continues requesting the selected doorway. A late counter transfer accepted before the exit closed may retire at the sill without reopening it.

A queue member contributes no vehicle payload or seat occupancy. At the start of a sale one person moves to the fare counter. The visible outdoor count then excludes this customer while the service can still count them as waiting for acceptance. The current outside and cabin vectors are snapshots after `update`. Their storage can change as people move. Render them with the same model and paint selection keyed by `Rider::id`. The 3D position of an outside actor is already in world space.

### Passenger request lanes

The original loader registers eight `PAX_EntryN_Open` and eight `PAX_ExitN_Open` variables, plus corresponding `_Req` inputs. See [TRoadVehicle](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L2596), [TRoadVehicleInst initialization](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1561) and [the frame reset](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L5029). The native host exposes `bus.request_entry(lane)` and `bus.request_exit(lane)` for lanes 0 through 7. These are zero-based entrance or exit indices in file order, independent of the one-based physical doorway numbers. Requests persist until the next vehicle frame consumes them. Requests for an index above seven return false. The installed program supplies the open flags.

The recovered [human approach](../recovered/src/mc_human/THumanBeingInst.c#L1935) checks the assigned entrance's open value against 0.5 and sets its request on arrival or while waiting. [Exit selection](../recovered/src/mc_human/THumanBeingInst.c#L2687) uses the exit list and request index. [Walking to an exit](../recovered/src/mc_human/THumanBeingInst.c#L3287) sets the selected request and releases the seat. The native solver publishes nearby entrance requests when a stopped bus is aligned with the platform. It requests already released exits for the service's remaining alighters, then pulses the exact selected exit lane on a confirmed departure. When at least one eligible lane has a script open flag above 0.5, the planner restricts that direction to those flags. Otherwise the measured physical doorway remains the fallback. This allows a route's already accepted transfer to finish when a script reports open later than the host acceptance threshold.

The [synthetic test](../tests/passengers/passengers.cpp) checks the lane limits, script reads before reset, a closed-door approach, separate facing angles and phases, ground elevation, initial spacing, bounded pool size, outdoor-to-vehicle continuity, visible departures and cleanup. The [installed test](../tests/passengers/installed.cpp) exercises the D92's actual door script and three-person queue. It verifies the first person's trip to the counter, queue size during the pending sale, the paid handover, the next two identities and the final three seat occupants. The separate door tests cover sections through the second articulated joint.

### Fare counter and boarding

For the live route, `Cabin::prepare_boarding` first waits for the lead passenger to reach the doorway, stages one rider at the validator or fare position, and holds the next rider until the previous one clears that area. The desk issues its validation or sale events before the route credits the passenger. A ticket sale can keep one customer visible while the service clock waits. Call `cabin.buyer(desk && desk->sale())` after the [fare desk](ticketing.md) has processed this tick, then pass the accepted cumulative counts into `update`. If a ticket point and a usable entry path exist, the cabin creates one customer at an eligible entrance. Calling `buyer(true)` repeatedly keeps that same customer. It follows the shortest usable path to the ticket point, faces the service position and remains standing. Its seat index is `none` and it adds no payload. A configuration without an available ticket path can still process fares through the service layer.

When a completed purchase is followed by a boarding increment, the existing body starts the route to the newly selected position. Its identifier stays the same. A two-second grace period bridges the interval between completing the sale and the next service tick. If the sale disappears and no accepted crossing arrives, the temporary customer is retired. This keeps cancellation and resets from leaving an extra person at the counter.

### Passenger events

A bus-aware update publishes both occupancy and audio events. A departing rider who reaches the outer exit issues `voice_at` with their current section, exit position plus 1.55 m of head height, numeric ID and the cue `goodbye`. The position stays local to that body so a moving or turning trailer carries the departure sound. Packs without a farewell stay silent. A tagged path link provides a step sound pack, validated against that physical section's list before any rear indices are offset. Walking distance advances the gait phase. Crossing zero or one half selects the next step variant by rider ID and footfall count. Untagged links, empty packs, seats and stationary riders produce no step. The cabin bounds its pending list to 32 per update, and [the audio mixer](audio.md) applies the final per-frame limit. The callback payload uses the section and position at the instant of impact. The position-only preview overload dispatches no events.

During turnover, the visible collection can be larger than `onboard()`. This avoids disappearing occupants at the start of a walk. The existing seat reservation is released as the departing passenger stands up, so the next arrival can reserve a place while the previous passenger is leaving. A matched pair of counter increments causes an exchange even with constant demand. A decreasing cumulative counter indicates a newly initialized route and rebuilds the current population. A target larger than the available capacity is clamped.

A reference to `riders()` is borrowed. Positions and gait phases change every update. Store `id` for long-lived associations. References to particular vector elements can change when people enter and leave.

### Rendering

The passenger and driver transforms contain only translation and local yaw. A walking or standing model must have its local origin at the feet. A seated model must put the origin on the seat cushion. The [live pose cache](actors.md#live-pose-cache) uses these anchors for full rigs. The asset library's `walk(cycle)`, `standing()` and `seated()` also use them for simple fallback poses. In an exterior view, a driver can be placed with `layout().drivers.front().transform()` when a driver record exists. Cab cameras can omit the driver or use their own body-visibility rule.

For Diligent or another rendering backend, cache meshes and materials by the chosen human model and cache animation state by rider ID. Submit the same vehicle matrix multiplied by the per-person placement, then the animated body part's matrix. A draw culler can discard distant or occluded bodies without changing the simulated occupancy.

## Pose inspection

Use the [native human pose inspector](actors.md) to test a specific local actor, reach targets and seat height in isolation. Its `omsi_actors` library also exposes the reference CPU skinning path and the palette and vertex inputs for a Diligent renderer. The cabin continues to supply the rider identity, movement phase and attachment transform independently of the graphics backend.

## Layout reader

[layout.cpp](../native/passengers/layout.cpp) resolves `[paths]` and `[passengercabin]` relative to the selected `.bus` directory through the read-only `Content` resolver. This includes Windows-style separators and case differences. The loader reads only column-zero directives and accepts decimal comma or point notation. Indented examples in the introductory notes remain inactive.

| Record | Meaning and stored data |
| --- | --- |
| `[pathpnt]` | One waypoint with file coordinates X, Z, Y converted to scene X, Y, Z |
| `[pathlink]` | Two path point indices traversable in both directions |
| `[pathlink_oneway]` | A directed link from the first point to the second |
| `[next_roomheight]`, `[next_stepsound]` | Room clearance and step sound pack assignment for subsequent links |
| `[stepsoundpack]` | Counted list of authored footstep filenames |
| `[entry]`, `[exit]` | A door threshold identified by path point index |
| `{noticketsale}` | Flags the preceding entry as a lane without ticket sale |
| `[passpos]`, `[drivpos]` | Attachment position, cushion height and heading in degrees. Height zero means a standing position |
| `[illumination_interior]` | Four interior lighting references on the previous seat |
| `[stamper]`, `[ticket_sale]` | Validator and ticket handover point with adjacent path index |
| `[ticket_sale_money_point]`, `[ticket_sale_change_point]` | Counter positions and horizontal spread. The `_2` forms include an attachment name |
| `[linkToPrevVeh]`, `[linkToNextVeh]` | Path node at the boundary with the adjacent vehicle section |

The original seat list includes driver records. Each native passenger seat retains its original `script_index` while the public driver and passenger lists are separate. Invalid point references fail during layout construction. The reader limits the layout to 4,096 path points, 16,384 links, 64 entries and 64 exits, and 1,000 positions per seat list. Recognized malformed records produce diagnostics containing the filename and line number.

A seat's floor point is its attachment lowered by the cushion height. For the final aisle connector, the loader chooses the closest waypoint using squared horizontal distance plus nine times squared vertical distance, with an extra cost for door thresholds. This keeps most upper-deck destinations on the upper aisle while permitting raised seats over wheel arches.

## Route planning and motion

[passenger.cpp](../native/passengers/passenger.cpp) stores forward and reverse adjacency lists. A bidirectional link contributes edges to both lists in both directions. A one-way link contributes its legal direction in the forward graph and the inverse search direction in the reverse graph.

Boarding uses a shortest-path search from a selected entrance. Entrance lanes alternate across successive passenger identities. The search cost is link length plus 0.4 times the absolute height change. Selection adds the final walking distance to the seat's floor point and a 30 m preference cost for a standing place. When one lane cannot reach any free position the planner tries all entrances. Reversing the resulting predecessor chain produces the boarding itinerary.

For alighting, the planner searches backward from the available exit nodes. Following that predecessor chain from a seat leads to a legal door in the forward graph. This distinction matters on a double-decker. The front staircase can carry boarding passengers upward while the rear staircase carries them down. An open rear exit is preferred. The front entrance can provide a fallback exit when route rules allow. Settled riders receive priority over passengers still boarding.

Door-only control admits one transfer about every 0.72 s. The front threshold is 0.65 of door travel and the rear threshold is 0.60. Confirmed service deltas bypass this throttle because the service clock already applied it and waited for the door approach. The solver divides longer calls into intervals of at most 1/30 second, follows the polyline in three dimensions, slows on steep steps, limits yaw change, and attempts to keep 0.44 m between passengers moving in the same direction on one link. Walking speeds vary deterministically by ID. A complete gait cycle spans 1.38 m of movement.


### Doorway selection

`Layout::door_map()` returns one number per path point. Interior nodes receive zero. The reader adds each body's straight alignment offset to the local Z of every entry and exit, then sorts the portals from front to rear. The next doorway starts when the span would reach 1.45 m from the first lane of the current doorway. The fixed span groups two walking lanes and the two directions at one door. It avoids a series of nearby points merging otherwise distinct exits. This is a native interpretation of the paths. An unusual custom layout with wider openings, an entrance on each side at the same longitudinal station or two vertically stacked boarding decks may need a separate policy.

The vehicle target compiles [layout.cpp](../native/passengers/layout.cpp). The passenger target links the vehicle target. As a result both controllers can derive doorway numbers from one implementation without an additional library cycle. Existing callers continue to include `passengers/passenger.hpp` and link `omsi_passengers`.

When a matching `vehicle::Bus` is supplied to `update`, the cabin samples [the individual openings](vehicle.md#individual-doors). It enables the front lanes at a fraction of 0.65 and the remaining exits at 0.60. Opening the fourth door alone on an AG280 does not enable seats to route through the second and third doors. The selected exit stays attached to an alighting rider. If it closes, the rider retires at that exit's sill even when another exit is still open. A confirmed crossing delivered after closure reuses the last observed open portals. A caller switching to the offline two-fraction overload, resetting a simulation or supplying a bus with an incompatible count clears the prior selection. The offline overload keeps the aggregate rear-door convention.

The [installed passenger test](../tests/passengers/installed.cpp) fills three layouts and opens each of their nine aft doorways separately. It checks the final local Z and section carried by the departure voice event against an authored exit of the requested doorway. It repeats each case with the cumulative transfer delivered after the last door closed. The GN92 contributes two exits, the 1979 AG280 three and the three-body A325 four.

### Gangways and section-local coordinates

`Layout::load` reads a single section. `Layout::linked`, used by the cabin constructor, starts at the selected head's `[linkToPrevVeh]` and follows `[couple_back]` links. Every child must resolve within the bus directory, have a corresponding `[linkToNextVeh]` point and share the head's scripts. A child can declare its own `[linkToPrevVeh]` for the next joint. Reject cycles, unsupported orientations, malformed gangways, more than 32 sections or more than 1,000 total passenger positions.

The combined layout appends seats, path points, links, exit lanes and step packs from each body. Initial boarding uses the head's entrance lanes. Following sections supply additional exits. `Layout::point_sections` records a section for each path point and `Layout::section(point)` returns its index. `Seat::section` identifies the assigned position. `Rider::section` identifies the current walking or seated body. These values can differ during boarding or alighting. The original `trailer` flags remain true for all attached bodies.

Each joint contributes a bidirectional graph edge between the authored portals. `Layout::gangways` contains those graph indices in ascending order. A synthetic edge never appears in a script path query. For subsequent real links the script index excludes prior synthetic edges. Seat indices count the head driver position before appending the rear positions. The singular `gangway`, `trailer_point` and `trailer_offset` members describe the first joint for existing two-section users.

All positions remain in their authored local frames. At each crossing the motion code maps the feet and facing through the current source-body pose into world space, then projects them onto the destination body's three basis vectors. Walking continues toward the destination portal from that transformed local position. A GN92 rider traverses the approximately 0.385 m gap between the pin and the first authored rear point. Live [vehicle dynamics](vehicle.md) supply every rotated pose. `Layout::section_offsets` holds cumulative straight, level hitch offsets for offline previews.

The three-section fixture checks passage across both joints in both directions with the bus bent in a turn. The installed VHA32598 test reserves 112 positions beyond the head and exposes eight exit lanes. VHA52501 contributes 97 positions beyond the head and six exit lanes. Both installation tests exercise a full cabin and complete unloading.

The linked fixture drives through a turn before admitting two riders. Its second rider walks from the head to a reserved rear seat, then returns across the joint to the only exit. The test checks both transitions in world coordinates, stable identity, separate occupied seat indices and a final empty cabin. The installed checks also count each person crossing into the rear section. They observed 32 on GN92, 64 on the 1979 AG280 and 60 on the 1981 version.

### Script feedback

The bus overloads publish occupancy into `VehicleHost::path_occupants` and `seat_occupants`. `GetHumanCountOnPathLink` uses the authored link index. `GetHumanCountOnSeat` uses the original seat index including any driver positions that preceded it. Only passengers physically settled at a position contribute to its seat count. The driver avatar is managed separately by the application. `Bus::set_passengers` updates `humans_count` and the physical payload. In a loop that evaluates the bus before updating passengers, scripts consume this feedback on the following vehicle tick.

### Verification sources and limits

The implementation uses the locally analyzed Ghidra export and the user's installed configuration records. `TPassengerCabin.LoadFromFile` at `005ce730` identifies the seat flags, attachments and door metadata. `TPathManager.LoadFromFile` at `00724404` distinguishes one-way links and step metadata. `TPathManager.GetNearestPoint` at `00725170` provides the reference for height-aware point selection. `TRoadVehicleInst.ScriptCallback` at `007d2aec` handles the script occupancy queries. The exported `TSeat` record is 40 bytes, with position, orientation, flags, height and four lighting references. The native layout represents these values as typed fields.

Route costs, admission thresholds, gait speeds and spacing are native policy choices. Collision-free crowd simulation, opposing passenger avoidance, authoritative door interlocking for every custom layout, per-seat suspension load distribution and hand animations for ticket sales remain outside the current cabin solver. Ticket anchors are available to a renderer. A disconnected cabin path can leave a transfer waiting for an eligible entrance or exit.
