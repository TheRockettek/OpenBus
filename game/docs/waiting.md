# Waiting passengers at bus stops

The London defect was visible with a closed door before the first boarding. At Herne Hill Station the right-door MAN D92 produced a queue on the bus stop lettering in the road. At Streatham Station the line ran down the side of the bus. The old placement used the entrance of the selected vehicle to decide which side of the marker to use. It also ignored the positions provided by the scenery.

A waiting place now belongs to a map object. A bus door becomes relevant when somebody approaches the bus. Both tests below deliberately keep the D92, so a change of vehicle cannot explain the result.

## How to see the change

Use the existing London installation and a desktop build. Both commands exit after 12 simulation ticks with a local PNG and a JSON report. They leave traffic walkers off to isolate the current service's waiting group. The second view hides the bus and contact marks to expose the pavement behind it.

```sh
mkdir -p build/waiting
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
export OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true

./omsi-linux --map London --schedule 201.ttl --tour 0 --trip 1 --match-trip \
  --time 12:00 --frames 12 --hidden --no-ui --no-audio --no-traffic --size 960x540 \
  --look-at tile 3 -11 15 7.4 211 20.8 5 220.4 31 \
  --capture build/waiting/herne.png --scene-report build/waiting/herne.json

./omsi-linux --map London --schedule 201.ttl --tour 0 --trip 2 --match-trip \
  --time 12:00 --frames 12 --hidden --no-ui --no-audio --no-traffic --size 960x540 \
  --hide player,contacts --look-at tile -4 -21 231 15.8 163 236 8 181.4 38 \
  --capture build/waiting/streatham.png --scene-report build/waiting/streatham.json
```

For an interactive view omit `--hidden`, `--frames 12`, the output arguments and the environment overrides. Press **F6** to leave the fixed comparison camera. With a different London edition, first check `--map London --list-lines --schedule 201.ttl` for the two journey starts.

## What the measurements mean

The [London check](../tests/app/waiting.py) reads the local MAP placements, their SCO references, the passenger CFG records and the four terrain samples under each anchor. It uses a fixed list of expected objects for each stop. It reconstructs the world positions independently in Python and compares them with the `outside` rows of the native `people` table. Coordinates are measured at the foot for standing riders and the cushion for seated riders. A match requires a 3D error of at most 1 mm, the correct pose and a distinct place per rider. The test also checks that the people stand or sit on the pavement side, and exercises the neighbouring tile at Herne Hill.

| Route 201 stop | Before, road side | Current, road side | Current, matched | Seated | Maximum position error |
|---|---|---|---|---|---|
| Herne Hill Station, 673 | 8 of 8 | 0 of 8 | 8 of 8 | 2 | 0.021 mm |
| Streatham Station, 118309 | 32 of 32 | 0 of 23 | 23 of 23 | 5 | 0.016 mm |

At Herne Hill the map defines 47 places on objects 741, 753, 53876, 53877, 66018 and 742. The last object lies on the tile to the west. One rider in this run uses it, outside the close crop. At Streatham the shelter 118088 and standing markers 119075 and 119076 provide 26 positions. The origin of 119077 is 10.36 m to the side, just outside the search rectangle. Three of the 26 places conflicted with other occupants under the native spacing check. The camera shows 23 people. More people can board as places free up.

These figures measure agreement with installed coordinates. They do not establish that a particular Windows run chose the same people, random positions, clothes or exact animations. The report compares early and current Linux images for London. There is no matched Windows image for these stops.

## How a stop finds its waiting areas

1. [TerrainMap](../native/terrain.cpp) reads the map-wide `[LHT]` flag. [The world parser](../native/world/parse.cpp) follows `[passengercabin]` relative to the SCO. Active `[passpos]` entries have five values in file order. Indented documentation and driver positions are skipped.
2. The source stores lateral X, longitudinal Y, vertical Z, seat height in metres and rotation in degrees. Native coordinates are X right, Y up, Z forward. Store the first three as `{X,Z,Y}`. A positive seat height identifies a seated rider. The point is already at cushion height. Adding that height a second time would suspend the passenger above the seat.
3. [The tile loader](../native/world/loader.cpp) applies the final instance transform to each point. It rotates the facing vector separately, then recovers horizontal heading with `atan2(x,z)`. This includes terrain-relative and absolute object heights, attachments, parent transforms, spline repetitions and the map object's rotation. An `[onlyeditor]` marker contributes passenger data even when it has no visible model. A missing or malformed cabin produces a warning without removing an otherwise valid shelter or its paths.
4. [Route binding](../native/app/route.cpp) assembles the current stop layouts when the streamed regions change. The [station search](../native/world/waiting.cpp) examines the owning tile and up to eight adjacent tiles. It subtracts the stop origin in the correct tile frame. It adds each object's own tile origin once to the selected places. A negative X near a western tile seam is valid.
5. [The platform](../native/passengers/platform.cpp) keeps a distinct assignment while the door is closed. [Presentation](../native/app/presentation.cpp) supplies the seated pose with its actual cushion height and lowers the footprint to floor level. A seated passenger moves to foot height before walking toward the entrance. The remaining group keeps its places. The ID and gait phase carry into the [vehicle cabin](passengers.md) when a transfer occurs.

### Search bounds and handedness

Let `h` be the stop cube's heading in radians, clockwise from forward. Let `dx,dz` be the difference between the passenger object origin and the stop origin in scene metres. Project that difference into the stop's frame.

```text
lateral = dx * cos(h) - dz * sin(h)
forward = dx * sin(h) + dz * cos(h)
-max(10, stop.range) < forward < 10
```

The bounds are strict. The fifth stop label supplies the rear distance, normally 30 m when omitted. The sixth label is the side setting. For ordinary side values the traffic flag gives the following lateral interval.

| Map | Side 0 | Side 1 |
|---|---|---|
| Right-hand traffic | 0 to 10 m | −10 to 0 m |
| Left-hand traffic | −10 to 0 m | 0 to 10 m |

The code retains the two independent bounds for the exceptional side value 2. The recovered comparisons leave both halves open on right-hand maps and an empty interval on left-hand maps. The source for this interpretation is [FindPassengerPositions](../recovered/src/mc_station/TStationMan.c#L2519) at `00620cbc`. The stop uses the object's origin for this test. A seat can extend over an edge. Turning a standing marker around changes its occupants' headings without changing its membership. The lane tangent still controls the bus approach.

[RefreshMyPassengerCabin](../recovered/src/mc_station/TStationInst.c#L608) at `0061c6b4` collects the places, and [GetRandomFreeSeat](../recovered/src/mc_station/TStationInst.c#L761) at `0061c988` tracks occupancy. [AddMissingPassenger](../recovered/src/mc_station/TStationInst.c#L233) at `0061bdf4` checks for a nonempty occupancy array. A mapped timing point, terminal or layover with no matching area therefore has no synthetic line. A caller supplying only a pose to `Cabin::queue` can still use the map-free preview.

## Coverage of the installed maps

The following inventory uses the base placements, without a date overlay. A match means at least one place in the station search. A positive boarding label does not tell us whether a player trip uses that cube. The table includes helper cubes and terminal records.

| Map | Tiles read | Passenger objects | Standing / seated places | Matched / loaded stops | Stops using an adjacent tile | Matched / positive boarding labels |
|---|---|---|---|---|---|---|
| London | 681 | 1,451 | 8,923 / 3,256 | 555 / 800 | 21 | 499 / 660 |
| Grundorf | 19 | 17 | 77 / 26 | 10 / 14 | 0 | 9 / 11 |
| Berlin-Spandau | 329 | 322 | 1,743 / 292 | 197 / 262 | 6 | 189 / 220 |

London contains 801 raw stop records. Object 126384 in `tile_-1_10.map` references spline index −1. The loader reports the missing parent and omits that placement. Guessing a location would put a stop on an unrelated road. The remaining unmatched records need an original view or an identified service before making a claim about visibility there.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake --build build --target world-test passengers-test waiting-verify
ctest --test-dir build -R '^(world|passengers)$' --output-on-failure
for map in London Grundorf Berlin-Spandau
do
  build/native/world/waiting-verify "$OPENBUS_DIR" "$map" > "build/waiting-$map.tsv"
done
```

The [inventory tool](../tests/world/waiting_installed.cpp) prints the stop ID, tile, name, chosen side, total positions, positions on the same tile and boarding maximum, separated by tabs. Its summary goes to standard error. It retains the small waiting records after releasing tile geometry. [World fixtures](../tests/world/world.cpp) cover strict edges, both traffic systems, the opposite side, seated height, rotation, the tile seam, repeated and child attachments and malformed records. [Passenger fixtures](../tests/passengers/passengers.cpp) cover duplicates, stable assignments, approaching an open door, transfer identity, refill and an empty mapped layout. Run the [visual comparison](visual-parity.md) to include the independent London checks.

## Limits of this pass

The host shows the current player stop inside 90 m. It does not populate every station on every AI service. The simulation still owns demand, boarding counters and timing. The native display caps waiting people at 32, chooses a starting position deterministically from the rider ID and skips places within 45 cm horizontally when their floors differ by less than 1 m. These spacing and selection choices are native approximations. Native actor models can differ where the installation supplies protected meshes. A full pedestrian walk from a distant waiting area to an arbitrary bus door has separate path and timing constraints.
