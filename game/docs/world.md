# Native map, road and traffic runtime

`omsi_world` is the C++23 implementation of tile loading, scenery placement, spline generation, drivable surfaces, lane connections, traffic signals and background movement. A tile is a collection of ordinary CPU data. A client can load it without a display, use it to query wheel contact, or upload the generated meshes to a renderer. The desktop application uses all three capabilities. Diligent Engine consumes the same mesh and image data as the CPU planner.

Map files, model definitions and images stay in the user's installation. This library reads map and configuration records, generates geometry and returns canonical paths for the asset library. It has no Windows runtime dependency. The code does not launch the installed game or write into its directories. See [automatic route testing](navigation.md) for the player bus controller and station links, and [vehicle simulation](vehicle.md) for the force and suspension model.

## Running the checks

From the simulator root (`game/`), this configuration builds the world library and its checks without a window system. Set `OPENBUS_DIR` to the installation containing `maps`, `Splines`, `Sceneryobjects` and `Texture`. The CTest cases create and delete their own synthetic fixtures and work without an installation.

```sh
cmake -S . -B build-world -DCMAKE_BUILD_TYPE=Release -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON
cmake --build build-world --target world-test traffic-test world-verify -j 3
ctest --test-dir build-world -R '^(world|traffic)$' --output-on-failure
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
build-world/native/world/world-verify "$OPENBUS_DIR" Grundorf Berlin-Spandau
```

`world-verify` reads each tile with an available terrain grid. It deliberately exercises the junction fallback for every eligible surface, independent of model availability. It validates output ranges, indices, normals, UVs, coordinates, vehicle lane coverage, lamp references and ten seconds of traffic. It never opens a model file. The application chooses between usable scenery geometry and the fallback at placement time, so its live scene totals can differ. A camera or bus sees only the loaded neighbourhood.

See [road joins and visual checks](roads.md) for the independent mesh checks at junction mouths, direct spline links, the Nervenklinik stop bay and two reproducible offscreen captures. The installed checks use the ordinary Grundorf and Berlin-Spandau layouts as regression fixtures. A modified map with the same name can give different results.

The following files are useful entry points.

| Source | Responsibility |
| --- | --- |
| [world.hpp](../native/world/world.hpp) | Public CPU data, tile loader, placement, path, signal and contact interfaces |
| [traffic.hpp](../native/world/traffic.hpp) | Population, graph, time and signal interfaces |
| [detail.hpp](../native/world/detail.hpp) | Private parsed definitions, placement records and shared declarations |
| [parse.cpp](../native/world/parse.cpp) | File syntax, version handling, model metadata, ground layers and water |
| [loader.cpp](../native/world/loader.cpp) | Resolution, caching, placement hierarchy, repetition and stop records |
| [junction_grades.cpp](../native/world/junction_grades.cpp) | Vanilla approach fitting and optional junction mesh and lane adjustment |
| [geometry.cpp](../native/world/geometry.cpp) | Spline evaluation, tangent frames and indexed surface query |
| [splines.cpp](../native/world/splines.cpp) | Cross-section extrusion, visual profiles, traffic paths and physical height profiles |
| [junction.cpp](../native/world/junction.cpp) | Junction surface generation from lanes and spline mouths |
| [traffic.cpp](../native/world/traffic.cpp) | Directed lane graph, signals, spawning, movement and avoidance |
| [terrain.cpp](../native/terrain.cpp) | Global map, entry points and terrain sampling |
| [scene.hpp](../native/scene.hpp) | Backend-independent vector, matrix, mesh, material and image types |
| [content.cpp](../native/content.cpp) | Windows-style path matching and content-root checks on Linux |
| [landscape.cpp](../native/app/landscape.cpp) | Application tile origins, resource selection, streaming and vehicle surface queries |

## A first tile in C++

`Content` owns a shared, read-only directory resolver. `Loader` keeps a copy of that resolver and a reference to `TerrainMap`. The caller must keep the map alive. Each loader caches parsed object and spline definitions for the installation and folder passed at construction. It returns tiles by value, with their own vertices, indices, instances and contact data.

```cpp
#include "world/traffic.hpp"
#include <iostream>

void inspect_entry(const std::filesystem::path& installation) {
    using namespace openbus;
    Content content(installation);
    const auto folder = content.require("maps/Grundorf");
    TerrainMap map = TerrainMap::load(folder);
    world::Loader loader(content, folder, map);

    const EntryPoint& entry = map.spawns.at(0);
    world::Tile tile = loader.load(entry.tile);
    for (const auto& warning : tile.warnings)
        std::cerr << warning << '\n';

    // A geometry-only client can use lane footprints for eligible junctions.
    for (const auto& object : tile.objects)
        if (object.surface) tile.add_junction(object);

    const Point3 p = entry.position;
    const auto contact = tile.surfaces.sample(p.x, p.z, p.y);
    const auto ground = map.sample(entry.tile, p.x, p.z);
    std::cout << "ground " << ground.elevation << '\n';
    if (contact) std::cout << "road " << contact->elevation << '\n';

    world::Traffic traffic(9);
    traffic.add(tile, {});
    traffic.connect();
    traffic.set_time(12 * 3600);
    const Mat4 bus = Mat4::translation(p) * Mat4::quaternion(entry.rotation);
    traffic.step(0, bus);
    traffic.spawn(8, 10, p, 250);
    traffic.step(0.02f, bus);
    for (const auto& a : traffic.agents())
        std::cout << a.id << ' ' << a.transform.point({}).z << '\n';
}
```

A client with a model loader should first try the object's own surface mesh. Call `tile.surfaces.add(mesh, object.transform * mesh_local)` when the mesh has vertices in model space. Supply the identity transform for vertices already placed in tile space. When no usable surface mesh exists, call `tile.add_junction(object)` once before uploading `tile.roads`. Repeated calls append new geometry. Tree helpers and ordinary buildings rarely have a drivable deck. Check `Instance::surface` before inserting a model into the road index.

### Lifetime and concurrency

- `TerrainMap::grid` fills a mutable per-map terrain cache on first access. `Loader::load` also mutates definition caches. Serialize calls on a shared loader and map. A streaming worker can own both and return completed, detached tiles to the application.
- A `Tile` remains usable after the loader is destroyed. A `Traffic` instance copies paths and signal groups during `add`. It needs no pointers into the tile and retains its graph until an update.
- `Traffic::agents()` returns a reference to storage refreshed by `connect`, `spawn` or `step`. Copy the agent records or upload instance transforms before the next mutating call.
- Cache keys for definitions use resolved filesystem paths. Keep one loader per installation. To see a changed definition or a newly installed asset in a running development tool, recreate the resolver and loader.
- `Tile::index` is an index into `TerrainMap::tiles` in `global.cfg` order. It is distinct from the signed grid coordinate and the integer object ID. Use all three for diagnostics.

## File interpretation

### Text and references

Files pass through `read_text`, which accepts UTF-16 with a byte order mark, UTF-8 with or without the mark, and older Windows Western European text. The common reader recognizes section tags starting in the first column, folds their names, and reads fixed-order values after each tag. Material following the first whitespace on a numeric row is ignored. A free-form label is read as the entire line. Empty labels occupy slots, so skipping blank lines globally would misalign later records. Unknown bracketed sections are skipped. Unbracketed attachment operations have a separate pass scoped to `[new_attachment]` blocks.

`Content::find` accepts backslashes and resolves casing under the content root. It prefers an exact filesystem spelling. Ambiguous case-insensitive matches, missing paths and attempts to leave the installation yield an empty path. `require` throws for required references. The loader resolves the selected map file and global configuration with `require`. Optional textures and masks can remain empty. An absent definition produces a warning and leaves its placement unavailable. The loader preserves the ordinal of a missing spline so later local spline indexes remain meaningful.

A malformed required tile record throws with the filename and consumed line number. Errors in a referenced scenery or spline definition are reported in the tile's warning list so other objects can load. A malformed terrain grid, invalid water data or excessive generated geometry can abort the tile. The application reports the failure and can continue with other available tiles. Parsing an unknown third-party map may require support for additional sections.

### Coordinates

The common scene uses metres. Positive X points right, Y points up, and Z points forward. Heading zero faces positive Z. A positive heading turns toward positive X, so a heading of 90 degrees faces east in an unrotated map view. Map and definition angles entering the public world records are degrees. `Mat4::rotation` and `vehicle::State::heading` use radians. Grade and cant in a `Spline` are signed ratios. A 10 percent incline is stored as `0.10f`.

`Mat4` uses column-major storage with column vectors. Multiplication `A * B` applies B first. `point` includes translation and `vector` applies only the linear part. For an ordinary object, the local-to-tile transform has this order.

```text
T(position) · RotateY(heading) · RotateX(pitch) · RotateZ(bank)
```

The order on disk varies by record. These permutations account for most placement mistakes when debugging a new map.

| Record | Stored coordinates | Runtime conversion |
| --- | --- | --- |
| `[object]` | X, Z, Y | Reshuffle to X, Y, Z. Add terrain height unless the definition uses absolute height |
| `[spline]`, `[spline_h]` | X, Y, Z | Use the stored start elevation directly |
| `[splineAttachement]` | lateral X, vertical Y, chain Z | Evaluate in the chosen spline frame |
| Scenery `[path]` or `[path_2]` | X, Z, Y | Reshuffle to X, Y, Z in object-local space |
| Scenery `[splinehelper]` | X, Y, Z | Transform the helper point by the object pose |
| `attach_trans` | X, Z, Y | Reshuffle to X, Y, Z in attachment space |
| Global entry point | X, Y, Z plus quaternion X, Y, Z, W | Preserve the stored position and normalize the quaternion at use |

All coordinates from `Loader::load` are relative to the tile's origin. A local map uses 300 m cells. World-coordinate maps use a width that depends on the row. The geographic scale in [terrain.cpp](../native/terrain.cpp) follows the recovered calls at `0077b809` and `007f283c`, which evaluate the cosine of the Mercator latitude at zoom 16. For row `z` this gives the southern width `w(z) = (40075016.69 / 65536) / cosh(2πz / 65536)` metres.

[The application projection](../native/app/landscape.cpp) places all available rows around a fixed local meridian. The native choice of meridian and planar placement are engineering decisions. They have not been verified as the original renderer's projection. Let `west` and `east` be the minimum and maximum map columns with terrain data. The outer edges of those tiles lie at `west` and `east + 1`. The meridian `m = (west + east + 1) / 2` minimises the maximum horizontal distance to the covered edges. If all terrain files are missing, the reference column is used. For a spawn on `(x₀, z₀)`, the translation for tile `(x, z)` is

```text
X = (x − m) × w(z) − (x₀ − m) × w(z₀)
Y = 0
Z = signed sum of the row widths from min(z₀, z) up to but excluding max(z₀, z)
```

The sum uses the negative sign for southern rows. At separations of 4,096 rows or more, Z uses the row difference multiplied by the reference width to bound computation. The resulting local grid maintains exact same-row spacing in double precision before conversion to scene floats. Selecting a different entry translates all tiles by a single vector. It leaves the geometry of remote crossings consistent across spawn choices within float precision. Berlin has 329 available cells in columns 2379 through 2413. The resulting meridian is 2396.5. Including the 40 unavailable eastern entries, or using an eastern spawn as the meridian, would enlarge seams at the opposite edge. The previous spawn-dependent projection produced a 0.762 m join near Falkensee when starting in Ruhleben and disrupted scheduled service path matching.

This remains a planar approximation. Preserve original integer columns, rows and tile-local coordinates for geographic tools. A global Earth-centred transform, map heading correction and geodetic datum conversion are outside this routine. Positions from a previous version of the projection can move horizontally away from the reference row. A pre-change native journey using geographic tiles or nearby traffic can consequently diverge from its recorded state. [Journey replay](../native/app/journey.cpp) checks the reconstructed state and rejects a mismatch. Use the same build, content and selected date for deterministic playback. The local 300 m grid and the reference tile origin are unchanged.

### Ground, water and lighting

`[groundtex]` in `global.cfg` supplies a main texture path, a detail texture path, the base-two logarithm of the coverage mask dimension, a base repetition count and a detail repetition count. See [TMap.LoadGlobalFile](../recovered/src/mc_mapclass/TMap.c#L4885) and the [writer](../recovered/src/mc_mapclass/TMap.c#L6708). An exponent of 9 describes a 512 × 512 mask. The unmasked base commonly uses 0. Existing DDS dimensions come directly from the image. Paths are relative to the installation. `Tile::layers` retains declaration order. The first layer is the base. For each later layer `i`, the optional mask is `texture/map/<tile filename>.<i>.dds` under the map folder. The filename includes `.map`. An absent mask gives the renderer no local coverage for that layer. `Tile::lightmap` references `<tile filename>.LM.bmp` when present. Its centre third in each axis covers the owner tile. The native host applies this light field to terrain, road splines and receiving junctions, rebuilding it in memory for changed lamp placements. See [the recovered lightmap grid](assets.md#ground-lightmap-reconstruction) and [renderer sampling](rendering.md#ground-lightmaps).

Terrain uses a fixed 60-cell grid, 61 by 61 stored little-endian heights and a shared southwest-to-northeast diagonal between the two triangles of each cell. `TerrainMap::sample` interpolates the selected plane and returns its upward normal. Free scenery placement clamps an outlying X or Z only for this height query. Its horizontal transform stays at the stored coordinates. This handles small world-grid boundary differences without moving objects along the street.

A tile with `[water]` can carry `<tile filename>.water`. Its little-endian unsigned cell count precedes `(cells+1)²` single-precision heights. The reader checks the exact byte count, finite heights and a limit of 1,024 cells per axis. The observed Berlin water tiles each store one quad. `Tile::water_mesh` has an independent translucent material and upward normals. The water sheet has no collision effect. A missing grid generates a warning. Reflections, waves, refraction and bathymetry remain client features.

## Map record reference

The tested text layouts span versions 11 through 14. Use one data line per field in the listed order. A `[version]` section must precede the first placement or spline. The spelling `Attachement` follows the installed file format.

| Tag | Fields and use |
| --- | --- |
| `[spline]` | Reserved priority, SLI path, ID, previous ID, next ID, X, Y, Z, heading, length, radius, start grade, end grade, start cant, end cant, optional skew pair, chain start, mirror line |
| `[spline_h]` | Same sequence with explicit vertical displacement inserted after end grade |
| `[object]` | Priority, SCO path, ID, X, Z, Y, heading, optional pitch and bank, label count and that many full lines |
| `[attachObj]` | Priority, SCO path, ID, parent ID, attachment mode zero, anchor index, heading, optional pitch and bank, label count and labels |
| `[splineAttachement]` | Priority, SCO path, ID, tile-local spline index, lateral X, height Y, chain Z, heading, optional pitch and bank, spacing, maximum distance, optional tangent flag, label count and labels |
| `[splineAttachement_repeater]` | Same as the spline attachment with source tile and repeat offset inserted after the priority |
| `[varparent]` | ID for the object's shared variable source. This may be a junction or a stop |
| `[rule]` | Zero-based path index, rule name, numeric value and optional group |
| `[kill_rule]` | Same layout. Removes the matching rule name and group on the selected path |
| `[spline_terrain_align]` | Marks the selected spline with alignment mode 1 or sets `align_terrain` on an object |
| `[spline_terrain_align_2]` | Reads an explicit alignment mode for the last spline |
| `[align_terrain]` | Retains the alignment flag for the last object |

Pitch, bank and the tangent flag appear from version 12, rule groups from version 13 and skew pairs from version 14. The mirror field is a line that can be empty. The word `mirror` reflects the cross-section about X, reverses triangle winding and negates V. It also changes the sign of path offsets and swaps directions 0 and 1. An editor-only spline still contributes its path metadata. A zero-length segment retains its original index and ID as an inert placeholder. It generates neither path nor mesh and needs no definition. This preserves adjoining attachment indices on edited maps such as Muenchen_DEMO_1,02. For a negative length the loader issues a warning with the tile name and segment ID, then uses the same empty placeholder. This preserves the rest of Yorkshire `tile_-4_8.map` around fence segment `242161`, which declares about −12.27 m. The intended shape and direction of that short fence are unknown. Magnitudes above 100,000 m still fail validation. Terrain alignment modes are retained for future use by terrain editing or cutting code. The loader consumes the existing terrain grid and generates the spline's explicit elevation.

### Placement and repetition

For ordinary scenery the file's Y offset is added to terrain elevation. `[absheight]` switches to absolute Y. The original object loader also promotes objects with snap points to absolute Y. The native reader treats a definition with paths as having snap points. This covers the examined junctions. A completely closed custom collection of paths could require exact coincident-endpoint reduction. Applying terrain elevation twice to Berlin crossings would raise many of them by approximately 33 metres.

A parent object must have been placed before an `[attachObj]` child. The first placed instance for the parent ID supplies the transform. Anchor numbering begins at zero. `[new_attachment]` starts with identity. Each bare `attach_trans` or `attach_rot_x/y/z` command composes a local transform. The file's rotation axes X, Y, Z correspond to runtime X, Z, Y. The child pose is `parent * anchor * childRotation`. Missing anchors use identity and generate a warning. Missing parents suppress the child with a warning.

A spline attachment's Z coordinate is a chain distance. For repeat ordinal `k`, compute `z = baseZ + k × spacing`. Positive spacing permits ordinals through `floor(maxDistance / spacing)` inclusive. Zero spacing places the initial object once. A repeater starts at its stored ordinal. The loader walks the local `next` links until `z` lies within the segment's `[start_z, start_z + length]` interval, then evaluates `distance = z - start_z`. A small tolerance covers rounded boundary values. On crossing to another tile the destination repeater supplies the next local index. The code bounds chain visits to avoid an infinite loop on corrupt cyclic input.

`Instance::id` preserves the source ID. Repeated placements can share that ID. Use the tuple of tile index, ID and `repetition` when naming instances in a renderer. `complexity` retains the map priority. `editor_only` filters helpers, including `[helparrow]` records. `help_arrow` distinguishes route arrows for clients with a guidance mode. A `[tree]` definition remains available even when its original helper mesh is editor-only. The model library generates tree geometry using placement labels. `surface` marks a candidate contact object and `collision` holds a resolved `[collision_mesh]` path if supplied. The same field can reference the first mesh on a fixed unanimated object, in which case `visual_collision` is true. The [scenery contact rules](collision.md) explain the additional checks for that case. A file path carries no guarantee that model data is readable.

### Passenger stops

`[busstop]` generates a `Stop` alongside its original instance, so the marker remains queryable when the visual helper is hidden. Its position and heading come from the placed object transform. Stop IDs are stable keys for timetable references. A service can visit more than one marker with the same name.

| Zero-based label | Native field | Empty-value behavior |
| --- | --- | --- |
| 0 | `name` | Empty string |
| 1 | `boarding_max` | 10 |
| 2 | `boarding_min` | 0 |
| 3 | `alighting` | Nonnegative mean of the two boarding presets |
| 4 | `range` | 30 metres |
| 5 | `side` | 0, with a rounded value of 1 choosing the other side |
| 6 | `suffix` | Empty string |

The world library retains the presets as data. The application controls boarding and alighting while the bus is stopped and a door is open. See [the stop policy](navigation.md) for route selection, service and completion.

## Road generation

### Centreline and elevation

A segment has a start point, heading, signed radius `R` and positive projected length `L`. The evaluator accepts a physical lateral displacement `x`, local height `y` and longitudinal station `s` in metres. With zero radius the plan position is `(x, s)`. For a circular segment define `a = s / R` in radians. The local horizontal position is

```text
dx = R + (x - R) cos(a)
dz = (R - x) sin(a)
```

The implementation computes `dx = x + 2 (R - x) sin²(a / 2)` to preserve precision on large radii. A positive radius bends toward positive X. Rotating this position by the segment heading and adding the tile-relative start gives the final horizontal coordinates. A lane displaced toward the centre of a turn has a shorter actual arc than the centreline.

Vertical height follows `h(s) = B s + A s² + C s³`. Let `g₀` and `g₁` be the start and end grade ratios and `D = g₁ − g₀`. For a normal segment, `B = g₀`, `A = D / (2 L)` and `C = 0`. The `[spline_h]` variant specifies an end elevation difference `H`. The following coefficients enforce both endpoint slopes and the elevation constraint.

```text
B = g₀
Q = H - B L
A = (3 Q / L - D) / L
C = (D - 2 Q / L) / L²
h'(s) = B + 2 A s + 3 C s²
```

A 50 m segment starting at a 10 percent grade and ending level rises 2.5 m with the ordinary formula. Supplying `H = 1.2` preserves those endpoint grades while reducing the rise to 1.2 m. The synthetic tests exercise both cases and a quarter-circle in each direction.

Cant varies linearly between the two supplied ratios. A positive cant lowers the right side. For half-width `w`, the final local elevation is `h(s) + y - cant(s) × clamp(x, -w, w)`. The `[halfcantwidth]` directive sets `w`. Otherwise it derives from the furthest signed extent of the physical height profiles. A tangential attachment uses heading plus `a`, pitch `−atan(h'(s))` and roll `−atan(cant(s))` inside the cant width. Upright attachments follow only the horizontal direction. Their origins still use the full elevation formula.

Skew displaces a cross-section longitudinally. At fraction `t` in `[0, 1]`, the profile vertex uses station `tL + x × lerp(skewStart, skewEnd, t)`. Start and end vertices can therefore extend beyond the nominal interval. The traffic paths are sampled at their declared chain stations. A shared world surface query should search all nearby loaded tiles because many segments extend outside their owner.

### Spline definition records

| Section | Parameters | Result |
| --- | --- | --- |
| `[heightprofile]` | Left X, right X, left height, right height | A physical cross-section interval used for wheel contact |
| `[halfcantwidth]` | Half-width in metres | Limits the cross-slope's vertical displacement |
| `[texture]` | Texture filename | Creates one material, searched in the spline's `texture` directory then the installation's `Texture` directory |
| `[matl_alpha]` | Mode | 1 selects alpha testing, 2 enables blending |
| `[scaleTexByLength]` | No value | Scales the last texture by segment fraction |
| `[patchwork_chain]` | Segment size, transition letters, digit weights, reverse flags | A vertically packed strip atlas with compatible neighbours |
| `[profile]` | Zero-based texture number | Starts an independent visual cross-section |
| `[profilepnt]` | X, Y, U, longitudinal V multiplier | Adds a vertex to the current cross-section |
| `[path]` | Kind, lateral X, vertical Y, width, direction | Produces a centreline sampled along the parent spline |
| `[path_2]` | Previous fields plus cant offset | Preserves the additional cross-slope metadata |
| `[onlyeditor]` | No value | Suppresses visual and height-profile extrusion while preserving paths |

Height and visual profiles are separate. A decorative wall can have visible faces with no road surface. A sidewalk may carry a raised physical interval beside a lower strip for traffic. The ordinary contact surface comes from the height intervals. The [additional contact checks](#missing-contact-surfaces-on-expanded-roads) can also use an existing visual cross-section supported by traffic paths.

Subdivision uses the largest of one interval, one per three metres of length, one per 0.06 radian of turn and one per 0.015 change in grade. The count is rounded upward. The explicit-height case samples the middle derivative as well as the endpoints. This deterministic tessellation is a native approximation. Splines and lane geometry share the same evaluator. An ordinary profile with `m` points and `n` intervals produces `(n + 1)m` vertices and `2n(m − 1)` triangles. Separate profiles retain independent edge normals. Cross products of adjacent triangles accumulate area-weighted normals before normalization. A zero-area neighbourhood falls back to positive Y.

Longitudinal V ordinarily equals `(station + start_z) × v_per_m`. A typical multiplier of 0.2 tiles once every 5 m. The length-scaled variant uses `t × v_per_m`. Each adjacent pair of patchwork transition letters describes a compatible atlas strip. The loader chooses a weighted successor matching the previous end letter. An allowed reverse traverses the same strip with the V endpoints swapped. The generator is seeded by the spline ID, so unrelated streaming operations cannot change the chosen sequence. Exact visual parity of patch choices with the original implementation has not been established.

#### Wall profiles beside sloping roads

Some wall splines list each physical endpoint as an X and height pair. Reading those values as ordinary intervals can extend a hidden ramp into the next lane. On Grande Porto 2022 route 108, the uphill bend before Soutelo could then draw a front wheel below the cobbles in manual and automatic driving.

OpenBus accepts paired endpoints only for splines without paths where two or more physical strips match the visible two-point strips exactly, in order, and include a vertical face. Other splines retain the standard field order. The correction applies when loading the map and requires no change to collision settings or installed files.

For a visual regression with Grande Porto 2022 and the Caetano e.CityGold 3D installed, run this from the simulator root (`game/`) with the desktop build. Check that the front bumper clears the cobbles and the bus continues uphill. Compare captures at the same tick from the fixed roadside camera.

```sh
./omsi-linux --game-dir "$OPENBUS_DIR" --map "Grande Porto 2022" \
  --bus "Caetano e.CityGold/e.CityGold_3D.bus" --hof GrandePorto2022.hof \
  --schedule none --place -17 27 32.70 178.58 102 --time 12:00 --range 160 \
  --look-at tile -17 27 48 77.65 171 37 76.6 177 52 --auto-start-bus \
  --drive tests/world/porto108.drive --frames 265 --size 1280x720 \
  --no-audio --hidden --driving-aids --capture build/porto108.png
```

#### Missing contact surfaces on expanded roads

Some add-ons retain the physical cross-section of an earlier narrow street after widening the visible road. In other layouts the visible spline and all of its traffic lanes live in separate files. A missing interval can briefly put a wheel on the ground beneath a bridge. The [spline builder](../native/world/splines.cpp) uses the following additional evidence before adding a wheel-contact strip.

1. Require a non-editor spline with at least one authored `[heightprofile]`. Adjacent visual profile points must span 1.8 to 22 m horizontally with an elevation change no greater than 0.12 m.
2. Test the visual segment at 10%, 50% and 90% of its width. At each sample, linearly interpolate every covering height interval. If any matching interval is within 0.12 m of the visible strip at each of the three samples, leave the strip alone.
3. For a spline with local traffic, require a motor lane at least 1 m wide with its centre inside the visual span and less than 0.12 m vertically from the interpolated profile. The material may blend with adjoining asphalt.
4. For a spline with no paths, the [tile loader](../native/world/loader.cpp) collects motor lanes from absolute-height editor-only scenery helpers on the same tile. This branch accepts opaque strips only. Probe the strip centreline a quarter and three quarters along its length, including skew and mirroring. Each cross-plane must intersect a lane segment of width at least 1 m, within half a strip width of the centre. Require vertical agreement within 0.06 m and an absolute tangent dot product of at least 0.98. Either direction of traffic qualifies.
5. Extrude the corroborated segment using the same station count as the generated road. The visible material and all authored contact layers remain in place. Height selection still uses the nearest vertical layer at the query position.

The Express 91.06 elevated busway near the 906 m point of the tested trip illustrates the external-helper case. A routing object and the visible carriageway agreed around −10.30 m. The ground was near −17 m and a partial contact profile on one side lay about half a metre high. Extending the measured strip restores support across the lane. Similar local-profile discrepancies occurred on the Hong Kong flyovers, BRT Berlin and Project Numazu. Synthetic tests in [world.cpp](../tests/world/world.cpp) also cover the cases where vertical separation, crossing angle, transparency or missing supporting paths must leave a gap intact. The extra strip is a geometric inference. A coincident service road or independently authored verge at almost exactly the same elevation can remain ambiguous.

### Parking markers

A scenery definition tagged `[carpark_p]` sets `Instance::carpark_p`. The loader retains the editor marker's placement, ID, repetition number, complexity and label values. A client can feed those to the map's parking list when placing a visual vehicle. The marker's `editor_only` field stays true if the definition includes `[onlyeditor]`. Check for a parking marker before suppressing the editor geometry. This makes the generated parking selection independent of traffic density, route selection and the player's collision queries.

### Scenery paths and signals

An object path record contains local X, Z, Y, heading, radius, length, start and end grade ratios, kind, width, direction and indicator code. `[path_2]` appends start and end cant. Object grades are already ratios, unlike the percentage rows in a map spline. The path evaluator first constructs the curve in local coordinates and then applies the complete object transform. `Path::index` is the declaration order within the owner, starting at zero. `Path::object_id` identifies the parent spline or scenery object. `Path::spline` distinguishes the two sources.

`Path::points` always follows the declared geometric order. Direction 0 uses that order, 1 traverses it in reverse and 2 permits both directions. Consumers that create travel lanes must interpret this field. Code 0 denotes road traffic and 1 denotes walking. Code 2 denotes rail and supplies the track geometry for [scheduled rail traffic](rail.md). The local population simulator creates car and walking agents. Scheduled buses and trains have separate timetable controllers.

A `[traffic_lights_group]` starts a cycle with the given period in seconds. Each `[traffic_light]` supplies a name, followed by `[phase]` pairs of aspect and duration. A zero-duration terminal phase occupies the remainder of the cycle. A `[use_traffic_light]` following a path assigns that path a local lamp index. To render an independent signal head, resolve its `[trafficlight]` marker, `[varparent]` ID and first numeric label. The result is available as `Instance::variable_parent` and `Instance::signal`. Calling `traffic.aspect(instance.variable_parent, instance.signal)` gives the current integer code. Missing groups, invalid indices and empty cycles return −1.

| Aspect | Usual vehicle lamp | Native follower interpretation |
| --- | --- | --- |
| 0–2 | Red | Stop before entering |
| 3–5 | Red and yellow | Hold |
| 6–8 | Green | Proceed when clear |
| 9–11 | Yellow | Stop before entering |
| 12 and higher | Special or flashing modes, depending on script | No fixed-cycle stop imposed |

Pedestrian scripts ordinarily use green for codes 6–8 and red otherwise. Some lamp types add a directional arrow or use a different transition code. The world runtime supplies the aspect. A particular model's own visible-part logic remains a rendering concern. General demand-driven jumps, arbitrary detector scripts and exact historic timing remain outside this simulation. Rail approach requests have a separate controller.

### Demand loops and lift bridges

The four numeric rows after `[traffic_light_jump]` are the signal index, check time, demand flag and destination time. Their order follows the local [object definition reader](../recovered/src/mc_complMapObj/TComplMapObj.c#L3934). The native implementation recognises a specific backwards jump used to repeat the road-open interval at a lift bridge until a vessel requests passage.

A candidate must have a nonzero demand flag, nonnegative signal and destination, and a destination earlier than the check time. The group must have exactly two heads, one such rewind and no earlier rail hold. The check time must lie inside the period. Every approach assigned to the detector must be a motor path with a zero density rule for traffic group 0. At least one other controlled motor lane must begin more than four metres above the highest detector lane. These conditions distinguish a lower water channel from a night program with a hidden call detector under an ordinary intersection.

When all checks succeed, the group waits at the destination phase. There is currently no vessel dispatcher to request a lift. On DBC_Map a disabled water path would otherwise run the 178-second closure every 179 seconds. A normal two-head junction, an undeclared detector, a mixed traffic group and a multi-head program retain their ordinary phase clock. This only models the resting state of the specified bridges.

### Rail approach holds

A level crossing may have a very short nominal green phase for road traffic followed by long barrier phases. In these files a `[traffic_light_stop]` can pause the entire group until a train requests passage. [The recovered setup code](../recovered/src/mc_complMapObj/TComplMapObj.c#L3879) reads the signal ordinal, position in seconds and request flag. An ordinary stop uses a negative jump target. The native parser retains the earliest nonnegative in-cycle request hold only if the referenced signal is assigned to at least one rail path of kind 2 and to no other type of path. It records that position as `SignalGroup::idle`. An idle controller uses that position until the [rail timetable](rail.md#streaming-crossings-and-collisions) requests the crossing. With trains disabled the controller remains at idle. A road detector or a mixed-use signal continues to use the normal clock. Generic request queues and `[traffic_light_jump]` commands are outside this implementation.

For example, the level crossing on Straße der Jugend near Falkensee waits at second one, with the road clear and railway closed. Cycling the group continuously gave cars only about two seconds of green in 55 and allowed a stationary queue to occupy an adjacent intersection. A scheduled train advances the phase toward the rail green. The controller holds it until the last coupling clears, completes the phase program and returns to idle. The installed rail test observes the full sequence using the morning regional train.

## Surface queries and generated junctions

### Query contract

The selected sample carries a surface source. Exact road triangles, nearby edge support across a seam and the terrain height field are distinguished in the [wheel inspector](inspector.md#check-wheel-contact). A custom query without a source remains valid and is reported as `other`. Classification leaves the surface selection and normal unchanged.

`SurfaceIndex::add(a, b, c)` accepts tile-space triangle vertices. `add(mesh, transform)` reads a triangle list and transforms each referenced vertex into tile space. An incomplete index triplet raises `invalid_argument`. Invalid vertex indexes fail a checked access. Degenerate, almost vertical, nonfinite and out-of-range faces are ignored. Triangle normals may arrive in either winding. The returned normal always points upward.

A sparse grid indexes horizontal bounding rectangles using signed 8 m cells. A triangle spanning more than 256 buckets is kept in a separate list examined on every query, bounding the insertion cost of unusually large triangles. `sample(x, z, near_y)` tests candidate triangles using double-precision barycentric determinants on the XZ projection. Each containing triangle yields an interpolated height. Among those triangles the nearest height to `near_y` wins, with the higher one winning an exact tie. This is important for stacked surfaces such as a bridge and the street beneath it.

Independent road segments on adjacent tiles can leave narrow cracks. The surface index expands the search rectangle by 25 mm on each side. Outside the triangle, it projects the contact point onto the three finite edges and accepts the nearest edge only within 25 mm horizontally. The edge interpolation receives a 50 mm penalty in the height ranking to favour a containing face at the same level. This covers tyre contact at seams without extrapolating past a corner. On the reference Berlin return trip from Fernbahnhof Spandau, the two front wheels passed over the joint between tile indices 51 and 1. At the joint the two deck samples both return 36 m. A point-only test briefly exposed terrain roughly three metres below the deck.

The return type is `std::optional<Surface>`. No hit leaves the optional empty. `Tile::road_height` offers the height alone. The default `near_y` of zero is convenient for flat tests. A live vehicle should use an estimate of its current deck height. The application transforms the query into every loaded region, samples each region's contact index, then compares the best result with terrain. Missing terrain is explicit, so the dynamics layer can stop motion safely at a streaming gap.

This index supports wheel contact. The optional [swept body index](collision.md) handles side impacts with scenery, cars and scheduled buses independently. Adding every triangle of a decorative model can produce false decks. Limit input to real surfaces or a designated surface mesh.

### Junction reconstruction from lane metadata

Where model geometry is unavailable, a junction can still expose centre lines, swept turn radii, sidewalk paths and `[splinehelper]` references. The fallback uses those public configuration records to create a connected surface. It does not read or decode a protected model.

1. Select this object's vehicle and pedestrian paths. Obtain approach positions, outward directions and physical widths from the referenced spline definitions. Include parking and shoulder profiles at approximately the same elevation as the roadway.
2. Cover the local horizontal bounds with a field sampled at 0.6 m or coarser for large objects. The longest dimension uses around 160 intervals plus a border. Each field sample stores the signed distance to the nearest road and pedestrian footprints and an elevation from the nearest lane.
3. Sweep a capsule along each sampled line segment. The vehicle radius is half the declared width plus 0.8 m, clamped to 2.05–4 m. The walking radius is half the width plus 0.85 m, clamped to 1.25–3 m. Prefer the road elevation over the elevation of a crossing footpath. Positive signed distance indicates coverage.
4. Connect compatible parallel strips. Add a short approach apron with the cross-section of the connecting spline. Record the end plane independently of the road and pavement distances.
5. Split each field cell along a diagonal. Clip the whole deck to the spline mouth first. At the new edge, recover the lateral widths from the approach. Then clip the deck against the zero crossing of the road field and its complement against the sidewalk field. Linear interpolation at the shared boundary keeps both sides coincident in XZ.
6. Raise walks by 0.15 m and close their exposed side edges with vertical kerb faces. Keep the joint with a connecting spline open. Only the top faces enter the wheel-contact index. Use independent asphalt and pavement materials with tile-space UVs.
7. Append the geometry and its primitive ranges to the road mesh. Existing spline offsets and surface samples remain valid.

Field reconstruction avoids drawing overlapping strips for all possible turn paths. It preserves drivable continuity and broad junction shape. Fine lane markings, painted stops, islands, rolling curb cuts, road furniture and the exact outlines of the unavailable model can differ from the original. Pure rail junctions and scenery without a usable walking or driving path produce no fallback geometry. Junctions marked `[crossing_heightdeformation]` can receive an approach grade from the adjoining lanes as described below. Terrain holes remain unsupported.

#### Parallel lanes and pavements

Within one junction and one height sheet, `Field::join_strips` first considers exposed ground between two neighbouring one-way vehicle lanes. Both projections must lie on the lane segments. The lanes must pass on opposite sides of the sample, face the same way with a tangent dot product above 0.96 and differ in height by less than 0.12 m. A positive gap under 1.5 m between their swept edges can receive asphalt with an interpolated height. Existing pedestrian islands retain priority. The [Nervenklinik example](roads.md#the-nervenklinik-stop-bay) shows why this matters for the view from the driver's seat.

A narrow grass strip between a generated vehicle lane and a nearby footpath can make a continuous bus platform look detached. [The field builder](../native/world/junction.cpp) saves the closest projection and tangent for each footprint separately. An extension past the endpoint of a segment does not provide a usable tangent. The optional connection requires all the following conditions.

- Both segments belong to the same placed object and both projections lie on their respective segments. Their unit tangents must have an absolute dot product of at least 0.96. Opposite travel directions are accepted.
- The sample lies between the projections. The two vectors toward the projections must have a normalized dot product below −0.90. Perpendicular crossings and the far side of each strip are excluded.
- The footpath elevation minus the 0.15 m curb must be within 0.18 m of the roadway. The uncovered horizontal distance, obtained by negating the sum of the two signed distances, must be positive and less than 3.8 m.

The result extends the raised pavement up to the road boundary. For close parallel paths the builder places the kerb halfway between the paths if this consumes at most 0.30 m of the extra sweep on the motor lane. The inward adjustment is capped at that value. A more distant footpath leaves the ordinary road width unchanged. Within the gap the supporting elevation varies linearly between the two sampled levels. An overlapping vehicle lane retains priority. The spline mouth clipping pass still takes place afterward. At the Hamburg109 Rathausmarkt entry the nearest bus path and the parallel stop-side walking path were about 6 m apart. Their 2.05 and 1.25 m swept radii left approximately 2.7 m unpaved. The connecting strip now reaches the kerb. Wider green verges remain. There is no evidence of the authored kerb outline in the path records, so a short landscaped strip can still be interpreted as a footway.

#### Enclosed corners and missing kerb strips

A curved walking path can diverge from a straight traffic lane as it approaches a crossing. The parallel test leaves the inside corner unfilled. On the supplied Grundorf map, junction 4176 on tile (0, −1) had two such pockets between the footpath and the side road. Each covered 15 field samples, approximately 5.4 m².

After trimming approach aprons, `Field::join_corners` visits samples lying outside both the walking and driving footprints. It explores all eight neighbours, including both diagonals, so any route to the outer border keeps the component open. The pass runs only for objects with pedestrian paths, one elevation sheet and a grid step of at most 0.8 m.

A pocket must touch an existing walking area and a road. Its sampled area cannot exceed 12 m² and its largest grid-aligned span, including one grid step, cannot exceed 5.4 m. Every sample must be within 3.8 m of both footprints. The footpath height after subtracting the kerb must differ from the nearest road height by at most 0.12 m. The pocket and its surrounding samples must remain within 0.06 m of the starting elevation. These are geometric tolerances chosen for the native fallback.

An accepted pocket extends the walking field slightly beyond the clipping edge, keeping the road field and elevations unchanged. This removes the narrow triangular slivers that an exact edge-only fill would leave. The pavement remains 0.15 m above the support plane. Only the new upper walking surface contributes wheel contacts. The pass adds no new lane, driving permission, placed object or collision box.

[The synthetic cases](../tests/world/world.cpp) cover a closed corner, an open verge, a road-only traffic island, a courtyard and a height mismatch. [The installed check](../tests/world/installed.cpp) verifies tile-local X 244.5 and 254.65 at Z 101.5 on the two restored walks at Y 0.25. The lane between them at X 249.5 remains at Y 0.10. To view the corner from the driver's seat, use `--map Grundorf --place 0 -1 243 117 136 --camera cab --parking 0`.

#### Multiple road levels at the same coordinates

A single object can contain both a bridge and the street below it. Assigning a single Y value to each grid point can create a steep false wall across either path. That wall can also be too steep for the wheel-contact index. The first sweep detects an overlap when two road or pedestrian footprints reach within 0.15 m of a common sample but their nominal roadway levels differ by more than 1.20 m. The same check applies to a spline apron above or below the sampled road. The ordinary one-level case needs no additional sweep.

On a conflict, the builder starts again with independent sample records at the affected nodes. Each insertion takes the nearest compatible level within 1.20 m, or creates a new level. The implementation allows four simultaneous local levels and diagnoses further ones. Each record has its own signed distances, elevation, pedestrian and vehicle projections. A mouth on an elevated deck trims that deck alone. Within a deck the mouth can set the elevation of an existing lane near the edge only when the difference is less than 0.18 m. An uncovered apron can still take the height of its port.

Each triangular field cell matches the strongest remaining covered corner to the closest compatible height at its other corners. These samples are consumed once. A missing neighbour contributes an outside sample at the seed height so the edge tapers locally. Remaining levels of the same triangle are processed independently. Separate vertex indices preserve normals and UV interpolation, and the material is double-sided for visibility from below. This creates road sheets with no structural detail beneath them. Heights separated by less than the matching threshold can merge. A near-height wheel query still selects the deck independently of drawing order.

The synthetic [world tests](../tests/world/world.cpp) cross a sloping road, a level street and a lower deck in both declaration orders. They check contact heights and ensure no face spans two decks. A separate upper apron terminates above a through lane. A fifth level exercises the limit and diagnostic. Parallel pedestrian fixtures cover both directions of travel, deliberately wide verges, different elevations, open ends and an unrelated cross path.

#### Isolated path outliers

An ordinary configuration can contain a short local arc kilometres from every other part of an otherwise valid junction. The [object path appender](../native/world/splines.cpp) skips a vehicle or pedestrian path shorter than 8 m on a surface object only if **every** transformed point lies more than 4,096 m horizontally from both the object origin and the tile origin. Other path types, long connections and paths transformed back near the tile are retained. A warning identifies the object and its original zero-based path index. The next declaration keeps its original index for rules and service references. A remaining collection wider than the 4,096 m field limit still fails the ordinary bounds check.

The affected references on the sampled Hamburg maps were `290539:127`, `96447:132` and `97229:68`. Each arc was less than 4 m long. The farthest lay over 600 km from its nominal centre. Skipping the isolated entries restored three usable junction footprints per map. The fallback neither teleports those arcs nor guesses where they were intended to connect.

### Fitting a junction to a sloping approach

Some junctions have flat text paths and attach to an elevated road through a separate deformation model. The original [object setup](../recovered/src/mc_complMapObj/TComplMapObj.c#L1995) and [height lookup](../recovered/src/mc_progMan/TProgMan.c#L923) identify the role of this model. The native reader uses the presence of `[crossing_heightdeformation]` as a hint. It derives the ramp independently from measured text paths. The routine neither resolves the model name nor reads the model.

In Vanilla, [`fit_approach`](../native/world/junction_grades.cpp) runs after applying the junction transform, before building the junction field or publishing paths for traffic and navigation. It operates on each `[splinehelper]` mouth and searches only splines on the same tile. The tests below are geometric acceptance conditions for this native approximation.

1. Use the helper's horizontal outward unit vector `n` and lateral vector `r = (n.z, 0, −n.x)`. Require a vehicle spline endpoint within 0.35 m of the mouth plane and within half a metre of its lateral range. The segment away from the mouth must advance more than 0.01 m with a direction cosine of at least 0.98 along `n`.
2. Find a vehicle path endpoint inside the junction within 0.35 m horizontally of that spline endpoint. Collect the elevation difference and the grade along `n`. If any new difference disagrees with the running mean by more than 0.15 m, abandon the fit. This prevents a single ramp being assigned across conflicting bridge levels.
3. Let `h` and `g` be the mean difference and grade. Require `0.06 ≤ |h| ≤ 12` m. Compute `A = min(120, 0.8 × dot(mouth − origin, n))`. Require at least 10 m available and `|h| ≤ 0.12 A`.
4. Use a blend length `D = clamp(2h/g, 10, A)` if `hg > 0.001`. Otherwise use `D = A`. Set `k = clamp(gD/h, 0, 3)`. The unclamped case with `k = 2` is a parabolic vertical curve. The more general cubic has a flat start and bounded end slope.
5. For each junction road or footpath point `p`, evaluate `u = clamp(1 + dot(p − mouth, n)/D, 0, 1)`. Raise it by `h u² [(3 − k) + (k − 2) u]`. Outside the sidewalk edges multiply this by `1 − v² (3 − 2v)`, where `v` increases from zero to one across the next 10 m. Apply this same field to every helper of this object, including the current mouth where the displacement is exactly `h`. Collect the helpers before attempting any correction, so a side street entering partway down the ramp receives the same displacement as its own lane endpoints even when the side street was listed first.

The same corrected points feed guide heights, agent paths, the generated asphalt and the wheel contact triangles. This also matters for a side road on Berlin object 3210258. Prior to applying the ramp field to all helper positions, the side road still had an apron at 34.2 m while its four adjusted paths ended near 33 m. The native midpoint check then reported eight mismatches exceeding 0.2 m. With consistent elevations those eight samples pass. Sparse junction paths, a neighbouring tile that supplies the only connecting spline, skewed mouths, compound ramps, an absent helper or inconsistent endpoint heights can leave a discontinuity. The interpolation preserves the supplied XZ projection. It cannot infer the exact surface between widely spaced lane samples.

On the installed Berlin base map, tile index 46 contains junction 323570. Six vehicle paths at elevation 33.4 m meet the approaches of splines 315345 and 2278390 at about 35.897 m. The measured grade of about 6.44% gives roughly 77 m of blend. Before fitting, a depot run on `5 & 5N` experienced a 1.26 m vertical change within one 20 ms tick near 2.14 km. After fitting, no change over 0.35 m appeared in the first 31,000 ticks of the same drive. The two-trip run continued through all 44 rows. [Navigation checks](navigation.md#night-lines-and-depot-moves) describe the command and the distinction between passenger calls and pass-through markers.

### Fitted junction slopes

Choose **Settings → General → Junction slopes → Fitted** before starting a journey or use `--junction-grades`. Choose **Vanilla** or `--no-junction-grades` to return to the standard behaviour. This is an experimental reconstruction using public lane geometry. It leaves installed files unchanged.

This mode addresses a particular discontinuity. A junction with `[crossing_heightdeformation]` may have a flat visible mesh and flat text paths even when the road reaching it is at a different height. A tyre crossing the seam can abruptly change level. A [wheel inspection](inspector.md#check-wheel-contact) distinguishes that step from changes in suspension travel.

1. Read motor lane ends from the owning tile and its eight neighbours with the same Chrono date. This uses the tile projection and spline profiles without loading adjacent scenery or waiting for the neighbour to stream. The loader caches endpoint data. The fit skips skewed splines, editor-only splines and splines without height profiles.
2. Match the fixed surface object's motor lane ends within 0.35 m horizontally, with a direction cosine above 0.95. This also works when a helper points the wrong way. If two junctions touch directly on the same tile, require facing helpers and at least two corresponding lanes. Only the unmarked junction may provide a fixed reference.
3. Reject conflicting levels. Blend height differences of at least 6 cm across up to 120 m of available approach, with a maximum mean grade of 10%. A cubic joins the level interior to the mouth, with a bounded slope derived from the road. Blend overlapping approaches and fade over 10 m outside the road profile. Apply the field to the vehicle and walking paths and to the helpers. An unsupported fit retains the usual path handling.
4. Check static model geometry 10 cm inside each matched lane end. When the original surface is missing or differs from the starting lane height by over 5 cm, skip that arm's mesh adjustment. This protects already graded decks. Otherwise transform the displacement and normals into model coordinates on an independent mesh copy. Close a measured longitudinal seam only for vertices within the 25 mm wheel margin and within 5 mm of the predicted gap. Both rendering and wheel contact use that copy. Animated models keep their authored meshes. The path-based fallback uses the fitted paths.

The result depends on the original mesh detail and lane coverage. Independent buildings, lamps and other scenery keep their authored positions. The setting does not attempt to smooth every curb or bridge. Review the [route audit](inspector.md#audit-a-route) and check the appearance before choosing it for a map.

The [Berlin ride case](../tests/quality/README.md) puts the D92 astride a tile boundary on Seegefelder Straße. At tick 400 the range of road heights under the four wheels fell from 900 mm to about 4 mm in the fitted run. The same map's line 5 drive with `--match-trip --seed 1 --collisions --verify-trip` served all 30 stops in both modes. Its peak wheel step fell from 0.900 to 0.152 m and peak absolute spring travel from 1.284 to 0.266 m. These are comparisons of the two OpenBus modes on the installed map.

## Traffic engine

### API sequence

Populate the graph using `Traffic::add(tile, origin)`. An add for an existing `tile.index` replaces that tile's data. Remove unloaded IDs with `remove`. Finish each batch with `connect()`. Both `step` and `spawn` also complete a pending rebuild. `stats()` and `aspect()` read the last connected graph.

```cpp
void update(openbus::world::Traffic& traffic, const openbus::Mat4& bus,
            float length, float width, unsigned tick) {
    traffic.step(0.02f, bus, length, width);
    if (tick % 150 == 0)
        traffic.spawn(16, 24, bus.point({}), 500.0f);
}
```

Use `step(0, bus, length, width)` to register the bus footprint before an initial population. A call to `spawn` retains existing agents within 1.4 times the requested radius up to the new target count. It then fills available space. Crowded areas and sparse networks can produce fewer than the requested numbers. Supplying zero for both counts removes the local population. Time advances with `step` and can be reset using `set_time(seconds)`. Signal time is reduced modulo each group's period.

### Graph construction

A source path produces one directed lane for each permitted travel direction. Reversing a path reverses its sampled points. Repeated points closer than 1 mm are omitted. The graph stores cumulative three-dimensional distances, which allow binary search for the two samples surrounding an agent's path station. Longitudinal speed is measured in m/s.

The path rule reader preserves names, values and groups. Later definitions with the same name and group replace earlier ones. The background car policy uses group zero. A `no_cars` rule excludes a vehicle path. A positive `speedlimit` is interpreted in km/h. The default car limit is 50 km/h. `trafficdensity` weights placement and outgoing choices. Zero density suppresses new placement and outgoing choices. If all outgoing lanes have zero weight, an existing agent reaches an exit. The source geometry stays available to service routes. `priority` influences conflicting movements. Bus-only, truck-specific and additional traffic groups remain available to clients in `Path::rules`.

Starts are partitioned into 2 m spatial buckets. Each lane end searches its own bucket and the eight neighbours. Candidates must have the same kind, come from a different source path, and be within 0.45 m vertically. A car connection permits a total gap up to 0.65 m and tangent dot product of at least 0.60. Walking connections allow 0.85 m and a dot product of at least −0.75. These are empirical matching thresholds. They permit rounded crossings and small tile seams while limiting jumps to adjacent lanes. If a spline has no matching endpoint, accept a unique forward continuation within 1.2 m along its tangent, 0.2 m laterally and 0.15 m vertically, with tangent alignment above 0.98. Extend the existing lane to that endpoint so the vehicle travels through the gap continuously. A source has no incoming connection. An exit has no outgoing connection. Map boundaries, deliberately restricted lanes, missing scenery and alignment errors can all produce these endpoints.

A rebuild identifies existing followers by tile index, original path ordinal and travel direction. It preserves the distance of a follower whose lane still exists, retains the valid connected prefix of its planned route and drops agents whose lane disappeared. Loading order is deterministic because the graph rebuild traverses tiles in index order.

### Spawning, motion and avoidance

The spawner intersects each line segment with the requested radius. Intersections contribute their available length multiplied by the lane's density. Sampling this cumulative distribution prevents a path split into many short pieces from receiving disproportionate traffic. It skips currently red lanes and rejects candidates too close to the focus, bus or existing agents. At most 16 attempts per requested addition are made.

A seeded generator chooses permitted successors up to 65 m ahead, with at most 64 queued lanes. A typical car has a 4.35 by 1.8 m footprint. A walking agent has a 0.50 by 0.54 m footprint. Two-way walking paths displace followers to the right by 0.36–0.48 m so opposite directions can pass. `Agent::transform` places the local ground centre and aligns positive Z with travel. `Agent::object_id` and `path` identify the current owner and slot. `blinker` uses the current lane's indicator code or anticipates the next marked turn or bend within 25 m. `stopped` indicates speed below 0.05 m/s.

Car corner speed is limited by a sampled curvature estimate and approximately 2.5 m/s² lateral acceleration. The nominal walking speed is 1.5 m/s. The spawner chooses a speed factor per agent. Each update subdivides time into steps of 50 ms or less, examines upcoming lights and limits, and computes a stopping envelope from available distance. Vanilla car acceleration is bounded at 2.1 m/s² and ordinary braking at 3.5 m/s². Walking bounds are 1.5 and 2.5 m/s². A final clearance clamp can force a faster stop to avoid an overlap.

Every candidate position is checked against the bus and other nearby followers using oriented rectangular footprints and separating axes. A vertical separation greater than 2 m suppresses interaction. Approaching traffic can yield to a crossing pedestrian, a higher-priority lane or a vehicle approaching from the right at equal priority. A predicted overlap holds the follower at its previous pose. An externally moved bus may already occupy a follower's position. In that case the follower is removed and a later population update can replace it. The bus remains under the vehicle simulation's control. At a nearby spline exit with no permitted continuation, cars slow and wait at the end for up to eight seconds before retirement. Exits outside that area retire agents at the end of their last available lane.

Both driving models use local routes. Civilian cars have no global origin-destination assignment, overtaking or articulated trailers. Walking agents have no journey goals. Scheduled road and rail services use separate controllers. Check traffic paths and lamp transitions separately for custom maps.

#### Adaptive car following

Choose **Traffic → Car following → Adaptive (IDM)** for the next drive or pass `--traffic-model adaptive`. Adaptive is the default. The [following controller](../native/world/following.cpp) adapts the [Intelligent Driver Model](https://traffic-simulation.de/info/info_IDM.html) to the simulator's fixed updates. The model affects civilian cars at both 50 and 25 Hz. It shares spawning, walking, signal and right-of-way rules with Vanilla.

The independent **Seamless car spawning** preference (`--seamless-traffic`) uses the outer population band, avoids the nearby forward cone and starts cars at their seeded lane cruising speed. Candidates must leave braking clearance for existing road traffic, player and service vehicles and rail bodies. The requested population is a target; a map with insufficient clear road length may supply fewer cars. The spawn policy uses simulation geometry so it works with manual and AUTO control.

- Each driver uses its seeded speed preference to choose a desired time gap between 1.15 and 1.80 seconds, a comfortable braking rate and a delay before pulling away from a stop. This adds no random draws to route selection.
- A car checks for a leader along its planned lanes, including bends. It considers the leader's speed and closing rate. It also checks for a separate stationary constraint such as a red light farther along the lane. A slow queue can hold a car outside a crossing even on green.
- The controller limits ordinary changes in acceleration, permits stronger braking for a sudden obstacle and integrates motion only until standstill. A brake-light threshold with hysteresis avoids flicker. The ordered solver still checks actual body clearance before committing the move.
- The [journey journal](saves.md) records Adaptive selection. Compare a replay using the same model, tick count, traffic interval and seed. Changing the model can change later route decisions and population counts.

#### Horn clearance and priority warnings

A car's `Agent::horn_distance` defaults to −1 each step. It reports physical clearance when the nearest limiting obstacle is the player crossing or opposing the lane, with heading cosine below 0.70, clearance below 32 m and at least 0.10 m lateral overlap. The output excludes the 1.3 m following allowance and is clamped at zero. Other traffic, walking pedestrians, red signals and ordinary same-direction queues do not by themselves request a horn. The audio system decides whether a particular vehicle can sound it at that speed and distance.

`Agent::priority_warning` indicates a nearby signal, indicated turn, branch or conflicting path on the planned approach. The preview extends 30 m, including crossings up to 5 m behind the actor. A direct obstacle up to 22 m ahead and within 1.5 m of lateral overlap can also set it. This is advice for a vehicle with an appropriate warning sound. It does not grant right of way or change the lane's priority value.

#### Footpath queues and converging traffic

On two-way footpaths the ordinary lateral separation starts at a quarter of the path width, constrained to 0.36–0.48 m to the traveller's right. Intersecting one-way walks can still leave two people facing each other. After 1.5 seconds below 0.05 m/s, a walker may move laterally away from the nearest person in its path, provided the other walker is less than 1.4 m ahead and their direction cosine is below 0.45. An exact tie favours the right. Side motion is limited to 0.6 m/s and a further 0.48 m from the ordinary path position. After five seconds of obstruction that allowance grows to 0.82 m.

For an oblique approach with direction cosine above −0.96, both walkers moving sideways at once can move the intersection along both paths. If the other walker has also stopped for a quarter second, the walker with the higher stable identifier may take a short step back at 0.85 m/s for up to 1.1 seconds. It stops at the start of its present segment and leaves a 1.25-second gap for the other person to pass. This is a local manoeuvre and never removes a person from the active population. The actor's forward speed stays zero while yielding. A queue behind can prevent the retreat. Lateral separation is held until both shoulders clear. Return to the path is limited to 0.24 m per metre of forward travel. Every proposed step still passes the ordinary footprint checks. The [pedestrian fixtures](../tests/world/traffic.cpp) track antiparallel and oblique encounters through the final exit.

A pedestrian whose oblique path reaches the front corner of a stopped car can take the same bounded lateral step. This requires both agents to have waited at least 1.5 seconds and the walker to be ahead of the car's centre, facing partially against it with a direction cosine below −0.15. The corner must lie within 4 m ahead along the walking path. The offset persists until both bodies have passed one another. The car keeps its own lane, ordinary braking rules and footprint checks. This manoeuvre applies to civilian cars, outside the player's and scheduled buses' collision response. A 130-degree crossing fixture verifies lateral movement and two clear exits without body overlap.

A scheduled bus turning beside a walker can leave the walker facing along the flank with no forward clearance. After 1.5 s stalled and a failed footprint check including 0.20 m margin, the walker tries a step away from that side while its lateral offset is under 0.82 m. It holds this offset until clear of the body. A separate final footprint test still rejects any step intersecting the scheduled bus.

Two nearly parallel stopped cars on converging paths can both measure the other centre slightly ahead. When the projected forward distance is less than a metre, the heading cosine exceeds 0.9 and the overlap in projected order is reciprocal, a car stalled for over one second may yield priority by stable ID. The lower ID may proceed only if at least twelve half-metre samples of its selected path are available and every sample, up to seventeen, clears the other footprint by 4 cm. A similar projection against an opposing scheduled or player bus checks up to 25 poses and requires 8 cm clearance. Both decisions retain the final physical footprint test for the actual step.

### Crossing and scheduled traffic integration

The civilian solver checks scheduled buses in order, followed by rail cars. Even a distant vehicle can influence a driver's braking if it projects into the lane ahead. A separate bound limits which bodies require a final collision check after a short step. Steps over 3 m check every external footprint. Skewed external axes always use exact tests.

Two cars can be on intersecting paths without facing each other until both have entered the same turn. To prevent a queue at the point of conflict, the graph builder groups car and walking paths by tile and junction object. Within a group it checks each pair containing at least one car lane for a segment intersection in XZ. It ignores common entrances or exits, parallel segments, crossings vertically separated by more than one metre and intersections within 0.25 m of a lane endpoint. Each conflicting pair stores its first crossing station in both directions. A native clearance rule adds `2.65 + 2.5 / max(0.3, |sin θ|)` metres on either side. Here `θ` is the angle between the crossing segments.

A second case covers two indicated turns whose centrelines pass close enough to put the cars nose to nose without intersecting. The entry tangents must have a direction cosine below −0.85. The closest interior stations must be within 1.8 m in space and 1 m in height, with local tangent cosine below −0.8. These turns use 11 m clearance on each side, rounded from the shallow-angle bound above. Ordinary parallel lanes and opposite straight lanes receive no such reservation.

A car considers its current and planned lanes up to 65 m ahead. A red signal ends the preview of conflicting traffic approaching on a later lane. An actor already inside the reserved area receives priority to clear it. Outside that area, higher lane priority wins. Equal-priority through movements take precedence over indicated turns. A stable vehicle ID breaks the remaining tie. The spawner rejects candidates already within a crossing's clearance area. This local check prevents the observed standstill where a turning car and an approaching through car stopped nose to nose in the same Grundorf junction. It does not schedule multiple simultaneous junctions or guarantee that every network will clear.

The solver indexes each actor by its current lane and reachable planned lanes, and uses a local spatial grid to select nearby bodies. Index entries are refreshed in actor order after each movement. A car can reuse its ordered list of nearby bodies while its query radius plus a bound on both parties' motion stays inside the original search. Population changes invalidate that list. Large or unsuitable queries use the full candidate search. At 256 or more actors a persistent worker can prepare lane approaches while the simulation thread prepares the body grid.

The default 50 Hz solver preserves ordered stepping. The optional 25 Hz mode advances civilian motion in 40 ms steps while player envelopes and the signal clock still update every host tick. Presentation interpolates completed snapshots and travelled distance without using those poses for collision decisions. Replenishment preserves prior poses of surviving agents. The player and attached camera use the same motion delay as the civilian solver.

A car yields to pedestrians entering an open crossing within about three seconds, leaving room for them to pass its front bumper. A separate projection checks the moving player bus. Car motion transverse to the bus advances toward the lateral edge of its footprint. The model predicts the bus longitudinal position when the car reaches that edge, looking up to 2.5 seconds ahead. The bus speed estimate comes from the previous observed pose. Speeds greater than 60 m/s are treated as a reposition and ignored. These checks reduce last-moment blocking at junctions. They leave manual steering and braking with the player.

A car passing alongside a moving bus can still be beside its flank when the car's own lane begins to merge. When travel headings have a dot product above 0.93 and the car lies 1.5–4 m laterally from the bus centre, the follower samples its chosen lane every 0.5 m. The range is one metre plus braking distance at 3.5 m/s², constrained to 1.5–8 m. Only a turn toward the bus can cause this check to hold the car. For an approaching nose, the model compares the two projected longitudinal intervals at the car's estimated arrival, and reserves 0.22 m beside the full moving flank. The stop target is 0.65 m before the earliest such sample. Occupied-road checks at the actual step remain in effect. The synthetic merge test exercises both sides and three starting positions. Each driver yields and re-enters behind the bus. Keeping the lanes parallel permits all six cars to pass.

The player may occupy several linked bodies. `app::step_traffic` projects each section's box centre onto the road, keeps its own rotation and signed speed, and supplies the bodies in coupling order. Ordinary cars and walkers check every player body before spawning or advancing. The scheduled controller also checks every rear body before acquiring an actor or moving it. The traffic object publishes these sections separately through `Traffic::trailers()`. Collision queries therefore never treat a player's own trailer as an AI opponent. A later rigid-vehicle step clears this extra occupancy. Tests cover an angled second trailer crossing a motor lane, spawn exclusion, waiting until the obstruction clears, an elevated section and rejection of a malformed box.

`Traffic::preview(id, poses, spacing)` samples the actor's current pose and planned positions spaced in metres. The caller supplies a writable span and reads only the returned number of frames. An unknown or retired ID returns zero. Zero, negative and non-finite spacing are rejected. This query consumes no random numbers and makes no route decisions. It stops at the first red entry, an exit or the end of the existing branch plan. It describes possible locations along a lane and carries no prediction of arrival times.

A car close to an opposing bus on a bend may have the bus nose in its projected straight-ahead clearance despite a clear curved lane. With less than 1.5 m projected gap and a heading dot product below −0.5, the car checks up to 12 m of that planned curve at 0.5 m spacing. At least three samples must be available. Each body must remain separated by 8 cm from the observed bus before the straight headway restriction can be lifted. The normal per-step footprint test always applies. The [scheduled service module](scheduled-traffic.md) also uses planned lane samples to yield before crossing oncoming traffic.

`Traffic::agents()` owns ordinary followers. `Traffic::buses()` exposes additional service bus footprints supplied by `set_buses`. Those buses have kind 2 and continue to be positioned by the [scheduled service module](scheduled-traffic.md). The lists are disjoint so a renderer can submit separate bus models and line signs. The automatic player controller checks both lists. A simulation tick first updates followers against the previous bus footprints. The service module then updates its own actors against the new follower poses, the player and each other. Both owners check `footprints_overlap` before moving close vehicles. For an integration without scheduled services, leave the external vector empty.

### Observing lane speed and stop signals

`Traffic::road(nose,forward)` queries a point on a vehicle's front centreline. Use the same world coordinates as `Traffic::add` and an outward unit direction. `RoadReading` reports the current speed limit in m/s, unsigned horizontal offset from the matched lane, and optionally the object, slot, distance, plane origin and normal for a signal ahead. The default speed limit of zero means no lane matched. Signal distance and slot use −1 for absence.

The observer is independent of the local agent population. It requires the connected lane graph, even with zero spawned cars. It excludes pedestrian and railway paths and honors the road graph's `no_cars` exclusions. Each lane caches the coordinate bounds of its samples. Reject an entire lane when the nose lies more than 2.5 m outside the horizontal bounds or 2 m above or below the vertical bounds. For each remaining segment project horizontally to the clamped nearest station. Require horizontal alignment of at least 0.72 and the same position tolerances. Minimize `squared 3D offset + 4 × (1 − alignment)`. A group 0 positive `speedlimit` rule supplies the limit in km/h. In its absence the current fallback is 50 km/h. Tight bends can reduce the desired follower speed independently of this reported limit.

From the winning segment, follow the directed graph up to 100 m or 48 successor edges. The first change into a controlled path supplies a stop plane at its entrance. Consecutive spans sharing object and signal remain one controlled interval. At a fork, the immediate branches must all have the same controlled object and slot for the query to continue. Unknown or conflicting movements end the signal search. A known [timetable guide](navigation.md#road-report-and-driver-feedback) can resolve this ambiguity for a bus on its itinerary.

`RoadMonitor::step` accepts the traffic engine, current nose and vehicle direction, signed speed, tick duration and an optional guide reading. A guide reading with positive limit wins. Otherwise the monitor performs the local lane query. A client that already drives `app::Session` can read `session.route.road()` directly. The host steps the monitor after traffic movement, including when the vehicle has no timetable.

The monitor saves the last approach plane. A forward crossing moves the front centre from the negative to the nonnegative side, at positive speed and with a heading cosine above 0.6. The crossing must stay within 2.8 m horizontally of the lane centre and within 2 m vertically. A pending signal within 1 m of the nose can survive a brief change of nearest span at a junction seam. A discontinuous step of at least 3 m, a zero tick or a duration over 0.25 s cancels crossing detection for that interval. A signal whose program has unloaded supplies no event. At crossing, `aspect` returns the current displayed program slot. Values 0–5 count as red or red-yellow entries. A yellow crossing still increments the total signal count.

`Traffic::direct_red` reports remaining green seconds for a periodic aspect whose next phase is a direct change to red or red-yellow. It handles a final green spanning the cycle boundary, including the zero-duration sentinel. A missing light, red phase, regular green followed by amber or train-request program returns an empty optional. This is a short prediction for the [automatic driver's braking controller](navigation.md#stops-and-traffic). The displayed aspect and crossing counters always use the actual sampled phase.

## Rendering and engine integration

A renderer can allocate immutable vertex and index buffers per tile after object placement and junction generation. `Mesh::indices` consists of unsigned 32-bit triangle-list indices. Each `Primitive` holds a first index, index count and material index local to that mesh. Its first index is an element offset. Convert to a byte offset only if the backend requires one. Preserve material indexing when concatenating meshes.

`Vertex` contains tile-local position, unit normal and two UV floats. Use C++ `offsetof` and `sizeof` when defining a Diligent vertex layout to avoid assumptions about packing. The scene uses a top-left image origin and straight-alpha RGBA8 for decoded images. Spline UVs can exceed one cycle and normally require repeat addressing. Ground masks should use tile-local normalized coordinates and clamp addressing. Keep a separate treatment for masks and colour textures in a linear-light pipeline.

Use a per-region transform for `Tile::roads` and `water_mesh`. Applying the same region transform twice will place roads hundreds of metres from their objects. Ordinary scenery uses `region * instance.transform * mesh_local`. Followers already contain the origin passed to `Traffic::add` and can use `agent.transform * mesh_local`. An asset may need a vehicle-specific correction for model centre or visual scale. Keep that correction outside the world graph.

The world runtime makes no assumption about a graphics API's clip-depth convention, matrix register packing or front-face setting. Establish one backend conversion and use it consistently for positions, normals, frustum tests, shadows and picking. A practical smoke test draws a straight road with visually distinct left and right curbs, adds a right-hand curve and checks that a lamp head remains on the intended approach. Use a sloping deck and a subterranean test plane to check the near-height query independently of visual depth.

For a future asynchronous renderer, publish world and traffic snapshots after completing the simulation tick. Retain live buffers until submitted draws retire. Texture content can be shared using canonical paths while transforms, actor state and dynamic labels remain instance-specific. The native player controller consumes CPU contact queries. It needs no GPU readback.

## Validation and evidence

The following totals came from a Linux Release build using the installed Grundorf and Berlin-Spandau base map data. Each eligible surface object was passed to the path fallback. The traffic test used seed 2026, a 550 m radius, the first entry point, 24 cars, 24 pedestrians and ten simulated seconds.

| Measurement | Grundorf | Berlin-Spandau |
| --- | ---: | ---: |
| Tiles with terrain | 19 | 329 |
| Water tiles | 0 | 34 |
| Placed instances including helpers and repeats | 1,196 | 40,757 |
| Map spline records | 60 | 2,486 |
| Path definitions after placement | 577 | 12,493 |
| Stop markers | 14 | 262 |
| Fixed-cycle groups | 10 | 88 |
| Resolved signal heads with numeric labels | 28 / 28 | 1,034 / 1,041 |
| Junction or walking surfaces generated | 14 | 233 |
| Road vertices | 131,044 | 3,099,929 |
| Road triangles | 148,186 | 3,478,851 |
| Indexed contact triangles | 77,756 | 1,656,742 |
| Generated junction mouths checked | 36 | 722 |
| Transverse wall triangles within those lanes | 0 | 0 |
| Mouths with a road or pavement gap above 1 mm | 0 | 0 |
| Vehicle lane midpoint samples | 4,184 | 122,518 |
| Missing surfaces at those samples | 0 | 0 |
| Vertical differences above 20 cm at those samples | 0 | 0 |
| Directed lanes | 846 | 15,188 |
| Directed connections | 969 | 16,185 |
| Sources / exits | 7 / 7 | 564 / 546 |
| Agents moving after ten seconds | 43 / 48 | 42 / 48 |

Berlin contains an attachment with ID `627931` referencing local spline index `-1`. It produces a warning and no instance. Seven signal heads have a numeric selection without a resolvable parent binding. Berlin's active terrain coverage differs from the full global tile list. The verifier skips entries lacking terrain. It tests the installed base layout, including its genuine dead ends. Pass a service date to `Loader` to activate [Chrono layers](chrono.md). Those layers can alter lane counts, traffic-density rules, object labels and the positions or availability of route markers.

The same verifier accepts additional installed maps. These figures count eligible lane midpoints on each base layout after the local path check and include every generated surface independently of available model meshes.

| Map | Generated surfaces | Lane samples | Missing | Height differences above 20 cm |
| --- | ---: | ---: | ---: | ---: |
| DBC_Map | 119 | 97,239 | 0 | 2 |
| Hamburg109 | 121 | 77,483 | 0 | 6 |
| Hamburg109_2 | 119 | 75,761 | 0 | 6 |

The former single-height field missed 402 Chicago samples and had 51 further differences above 20 cm. Both remaining differences belong to the short path `189576:19`, whose XZ projection also coincides with a longer lane roughly 0.8 m higher. The Hamburg differences cluster around the lane joins on objects `290539` and `157262`. A zero missing count describes sampled centres only. It cannot rule out gaps at tyre offsets, errors in very steep turns or incorrect placement of an authored surface.

The midpoint metric tests lane and drivable-surface consistency. The fallback itself is built from paths, so this metric cannot prove that an unavailable mesh had a particular curb shape. Complementary checks include synthetic quarter circles, signed radii, cubic heights, placement with terrain, absolute-height junctions, lamp attachments, repetition across linked splines, mirrored UVs, stacked decks, malformed records, signal timing, lane transitions, removal of loaded tiles and a live vehicle obstacle. See [world fixtures](../tests/world/world.cpp), [traffic checks](../tests/world/traffic.cpp) and [the installed verifier](../tests/world/installed.cpp).

The implementation was also exercised with AddressSanitizer and UndefinedBehaviorSanitizer on both synthetic tests and the installed verifier. The execution sandbox disallows the process inspection needed by LeakSanitizer. Those runs used `ASAN_OPTIONS=detect_leaks=0`, which leaves leak detection unverified.

### Tracing the file conventions

The local Ghidra export supplies method names, records and call sites. Addresses below identify the examined build. For another build, start from the named method, string tags and field layout in [the recovered metadata](../recovered/metadata/). The C++ algorithms for field rasterization, graph connection, traffic behaviour and steering are independent engineering choices.

| Address or exported type | Evidence used |
| --- | --- |
| `007922a0`, `TMapKachel.loadMapFile` | Placement field orders, version gates, mirror line, repeaters, parent IDs, rule groups and shared variable IDs |
| `0079aa04` | Segment origin, stored chain station, grade and cant percent conversion |
| `0079cc30` | Scenery absolute-height condition, rotation order, repeat count, local spline links and attachment points |
| `007b432c`, `TComplMapObj` | Object metadata, path and attachment coordinate permutations and absolute height after listing snap points |
| `007ba1e8`, `TComplMapObj.ListSnappoints` | Object paths as sources of snap endpoints |
| `005ab9b8`, `TSplineObject.Create` | Cross-sections, heights, texture, path and half-cant-width parameters |
| `005ab1b8`, `TCoordSystem.SetGradient` | Vertical curve constraints and coefficients |
| `005ab260` and `005ab57c` | Signed radius evaluation, horizontal rotation, elevation, cant and tangent orientation |
| `005aafa4` and `005aeeb0` | Linear skew interpolation, UV units and mirroring |
| `005b30b8`, `TSplineSegment.spline2normcoord` | Chain station interval and local station conversion |
| `007a0f6c`, `TMapKachel.RefreshPathSegments` | Lane offsets, direction reversal, object gradients and signals |
| `0077a2c0`, `TFileObject.initstrings` | Stop string count and defaults |
| `00620108`, `TStationMan.InitStation` and `TStationInst` | Boarding presets, alighting, stop range and side |
| `TAmpelPhase` and `TAmpelGroup` | Signal aspect, phase time, period and additional dynamic controls |
| `007a795c`, `007a8170` and `007f283c` | Terrain file layout, diagonal and world-row scale |

The active scope excludes modification of the original installation, decoding protected model payloads, reimplementing the Windows editor and reproducing unavailable asset content. The native fallback remains usable with synthetic and independently authored maps following the same record conventions.
