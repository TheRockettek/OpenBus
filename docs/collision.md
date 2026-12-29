# Native bus body contacts

The native player can sweep the entire bus body between successive physics poses. A contact restricts the chassis displacement for that tick. All sections of an articulated vehicle share the earliest contact fraction. The world index runs on the CPU and does not require a renderer or GPU readback. The wheel surface queries remain independent. A curb, ramp or bridge deck that supports wheels can be usable even when the scenery has no solid wall geometry.

## Running and observing contacts

Set `OPENBUS_DIR` to the directory that contains the local installation's `maps`, `vehicles` and `sceneryobjects` directories. The following commands leave that installation unchanged.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build-contact -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-contact --target omsi-native collision-test collision-verify navigation-verify -j 3
ctest --test-dir build-contact -R '^collision$' --output-on-failure

build-contact/omsi-native --map Grundorf --collisions --verbose
build-contact/omsi-native --verify-trip --map Grundorf --collisions --verbose
build-contact/omsi-native --verify-trip --map Grundorf --collisions --trip 1 --match-trip
build-contact/native/world/collision-verify "$OPENBUS_DIR" Grundorf Berlin-Spandau
build-contact/native/navigation/navigation-verify "$OPENBUS_DIR" --collisions
```

The first application command starts the desktop version with manual control. For simulation-only builds, add `-DOPENBUS_BUILD_DESKTOP=OFF` during configuration and use the headless commands. The contact feature is opt-in. AUTO suspends player-body collision sweeps against scenery, parked vehicles and moving traffic. Returning to manual control restores the configured sweeps on the next physics tick. Wheel surfaces, route guidance, traffic clearance and the saved collision preference remain active. World loading needs the selected parked car meshes in headless mode whenever contacts are enabled. A renderer may still be absent.

Previously saved automatic journeys with enabled collisions may diverge during replay if a body contact affected their original motion.

The session statistics distinguish `contact_ticks`, the number of physics updates reporting a contact, from `impacts`, the count of new significant impacts. `collision_boxes` includes both solid scenery volumes and parked vehicle boxes. `collision_meshes` counts contributing scenery mesh instances, `collision_triangles` their indexed faces and `unavailable_colliders` instances for which an attempted mesh read failed. These are counts for the currently resident tiles. Moving traffic uses the current agent snapshots and contributes to none of those static totals.

## Data flow

| Component | Responsibility |
| --- | --- |
| [world.hpp](../native/world/world.hpp), [parse.cpp](../native/world/parse.cpp) and [loader.cpp](../native/world/loader.cpp) | Read public scenery metadata and attach resolved references to each placement |
| [collision.hpp](../native/world/collision.hpp) and [collision.cpp](../native/world/collision.cpp) | Store spatially indexed tile volumes and faces, project moving bodies, find the earliest contact |
| [landscape.cpp](../native/app/landscape.cpp) | Resolve collision geometry using the asset library, derive selected parked bounds, replace and retire tiles |
| [session.cpp](../native/app/session.cpp) | Supply an optional query to the vehicle and track contacts |
| [vehicle/collision.cpp](../native/vehicle/collision.cpp) and [dynamics.cpp](../native/vehicle/dynamics.cpp) | Predict body transforms, test each section, restrict movement and report impact telemetry |
| [traffic.cpp](../native/world/traffic.cpp) and [scheduled_traffic.cpp](../native/app/scheduled_traffic.cpp) | Publish current moving obstacle frames and velocities |

A minimal host can reuse the world module directly.

```cpp
openbus::world::CollisionIndex index;
index.add(tile, tile_origin, [&](const std::filesystem::path& file) {
    return library.mesh(file);
});
index.add_box(tile.index, car_id, car_pose, car_size, car_centre,
              openbus::world::ContactKind::parked);
const auto hit = index.sweep(from, to, body_size, body_centre, &traffic, 0.02f);
if (hit) {
    record(hit->kind, hit->id, hit->fraction, hit->normal, hit->point, hit->velocity);
}
index.remove(tile.index);
```

The index owns transformed geometry. It can outlive the source tile and any temporary mesh-reader state. Replacing a tile also removes its extra boxes. Register the additional parked bounds after `add`. The supplied `car_pose` is already world-relative, whereas `tile.objects` are tile-relative. Supplying an origin twice moves obstacles away from their visual placement. Querying while mutating the same index on another thread requires synchronization by the caller. A future renderer can stream immutable presentation snapshots independently.

## Coordinate contract

Use metres and seconds. World axes are +X right, +Y up and +Z forward. Rigid poses are affine column-vector transforms. Local dimensions are full extents, ordered X, Y, Z. The local centre offset belongs to the body and rotates with it. A rotation about the vehicle origin consequently sweeps a different volume when the body centre lies behind the origin.

The index accepts rigid orthonormal frames. It reconstructs the unit axes from right and up using cross products. Send scale through the body dimensions. Asset transforms and their scale are already applied to the corners of mesh triangles. Pose positions and dimensions must be finite and have absolute components below ten million metres. All three dimensions must be positive. The time step must be in the inclusive range 0 through 60 seconds. The reference player uses 0.02 seconds. Longer steps make the constant-velocity traffic approximation less accurate.

| Result field | Interpretation |
| --- | --- |
| `fraction` | First detected contact parameter in [0,1] along the proposed motion |
| `normal` | Unit direction from the obstacle toward the moving body, in world coordinates |
| `point` | Approximate point on the obstacle in world coordinates at the contact time |
| `velocity` | World-space obstacle velocity in m/s. Static geometry and parked cars return zero |
| `id` | Source object ID for scenery, marker ID for parked vehicles, follower or service ID for moving actors |
| `kind` | `scenery`, `parked`, `car`, `bus` or `train` |

A repeated sign or parking marker can reuse its source ID. A numeric traffic ID can also coincide with an object ID. Preserve the type and contact position for diagnostic display. The vehicle adapter currently transfers the ID, point, normal, fraction and velocity. The dynamics state also stores `contact_section`, where zero identifies the head and subsequent sections start at one. `trailer_contact` is true for any tail section.

## Choosing solid scenery

`[boundingbox]` supplies width, longitudinal length and height followed by the three components of its centre. The configuration uses X, Z, Y ordering relative to the scene. The reader permutes both triplets into X, Y, Z and then applies the placement transform. A valid box takes precedence over loading another mesh. A tiny helper box with no dimension greater than 10 cm is ignored.

The fallback order for a placement without a useful box is as follows.

1. Use an explicit `[collision_mesh]` resolved under the scenery definition's model directory.
2. If there is no explicit collision mesh, an ordinary `[fixed]` static model can supply its first visual mesh. This path excludes animated objects, helper models, trees and road surfaces. The visual geometry must span at least 40 cm on each horizontal axis, 1.3 m vertically and have side normals in all four horizontal directions. This rejects most flat backdrops, trees and two-triangle decoration.
3. If the chosen mesh is missing or the asset library declines it, leave that geometry absent. The index neither decodes protected models nor fills in a guessed wall from a filename. A designated but unresolved collision mesh prevents fallback to an unrelated visual mesh.

The object filters also exclude `[nocollision]`, helper arrows, `[onlyeditor]`, `[tree]`, `[surface]`, `[carpark_p]` markers, flexible `[crashmode_pole]` objects and `[trafficlight]` lamp heads. The last two need their own dynamic or attachment behaviour. Treating the lamp head as a rigid support caused false impacts at actual signal approaches. The static marker is replaced separately with the selected vehicle bounds when available.

One tile load reads each candidate mesh path at most once, retaining failed lookups for the remainder of that load. The index rejects empty or malformed triangle lists and references to invalid vertices. Each retained triangle uses three transformed positions. A zero-area face is skipped. Faces with absolute normal Y greater than 0.75 are excluded. This keeps ground and roof sheets from blocking travel at grade. Explicit boxes retain their complete 3D extent, including underneath an overhead span. Bridge decks and surface models are handled by the separate [wheel contact system](world.md).

For parked traffic, the scene loader applies each selected component transform before accumulating local bounds across the chosen vehicle's vertices. The result is a box in the parking marker frame. A rotated or perpendicular parking space can therefore project part of the selected vehicle onto the travel lane. A marker without an instantiated vehicle contributes no box.

The query reads ordinary car agents, scheduled buses and each vehicle in a [scheduled train](rail.md). Their local origins lie at road or rail height, so the obstacle centre is half the chosen height above that plane. Width and length come from the published agent. The approximate heights are 1.55 m for cars, 3.7 m for scheduled buses and 4 m for rail vehicles. Rail agents have 2.8 m nominal width and the measured coupling length. Each uses a member ID and a travel-aligned pose even if the rendered model faces backwards. A moving actor travels along its local forward axis at its published speed. Walkers use the separate traffic avoidance model and do not function as rigid barriers.

## How the sweep works

### Broad phase

Each tile stores one shape for every valid box or retained triangle, an axis-aligned world-space bound per shape, and a 12 m horizontal grid keyed by signed cell coordinates. Large shapes crossing more than 128 cells go into a separate overflow list. A sweep visits each tile's overlapping cells and overflow list. A query that spans more than 128 cells scans the whole tile. Large poses and query speeds therefore do not silently skip widely spaced walls. The per-region safety limit is two million shapes.

The query's broad-phase bound encloses both endpoint origins and every intermediate rotation. For half-extents `h` and body centre `c`, the greatest corner distance from the rotation origin is `R = length(abs(c) + h)`. Expanding the start-to-end origin segment by `R` on all axes contains every position of that rigid box. Each moving obstacle bound is similarly extended by its displacement. Only intersecting bound pairs proceed to the oriented test.

### Interpolating the body

The simulation proposes world positions `p₀`, `p₁` and corresponding right, up and forward frames. Translation varies linearly. For endpoint axes `aᵢ` and `bᵢ` the relative rotation uses

```text
v = sum(cross(aᵢ,bᵢ))
sine = length(v) / 2
cosine = clamp((sum(dot(aᵢ,bᵢ)) - 1) / 2, -1, 1)
angle = atan2(sine, cosine)
```

The axis is the unit vector along `v`. For a half-turn the cross products vanish. In that case the largest paired axis sum identifies the retained rotation axis. A negligible rotation takes the translation-only path. The frame at fraction `t` applies the axis rotation through `angle × t` to each initial basis axis. The local centre offset is transformed by this same frame. The shortest rotation is used, so clients should subdivide any motion that would turn more than half a revolution in one step.

### Separating axes

The calculation uses positions relative to the obstacle origin to reduce cancellation at large scene coordinates. For a box with axes `aᵢ` and half extents `hᵢ`, its radius projected on unit axis `n` is `sum(hᵢ × abs(dot(aᵢ,n)))`. A box against another box tests the three axes of each shape and nine cross products. A box against a triangle tests its three axes, the triangle normal and nine cross products with the triangle's edges. Nearly zero axes are ignored.

For each axis, form the obstacle projection interval `[lo,hi]`. A triangle's interval uses its three vertex projections. If the box centre projects to `q` with radius `r`, the two signed gaps are `q − r − hi` and `lo − q − r`. The larger gap selects the outward direction. Any positive gap separates the two shapes. When every gap is nonpositive within tolerance, the largest remaining gap selects the contact normal. The use of all three dimensions distinguishes an elevated obstacle from a ground-level one.

### Time of first contact

For an obstacle velocity `v` and a duration `dt`, relative translation over the step is `d = p₁ − p₀ − v × dt`. On a currently separating axis pointing away from the obstacle the maximum possible closing displacement is

```text
closing = -dot(d, normal) + angle × R
```

The angular term bounds the speed of any corner regardless of its orientation. If closing is nonpositive the separation cannot close on this axis during the proposed motion. Otherwise `gap / closing` is a lower bound on the earliest possible contact. The algorithm advances by the greatest lower bound across the separating axes, then recomputes the projections. It stops once the gap is within 10 micrometres or the remaining interval cannot contain a hit. A closer result from another shape truncates later queries.

For pure translation the axis projections are linear and the update reaches the interval entry time directly. Rotation requires iterative advancement. A limit of 80 evaluations per candidate and single-precision math bound the cost. An unresolved near-tangent case can return no contact. This algorithm targets short simulation steps and ordinary metre-scale vehicle geometry. A stationary or separating initial overlap permits escape, including a chassis reversing out of a wall. Tangential motion at an existing contact is allowed. A deeper motion into that overlap returns fraction zero.

The approximate contact location is obtained by alternating closest-point projections between the body and the obstacle. A box clamps local coordinates to its finite extents. A triangle first projects onto its plane, then falls back to the nearest point of its three finite edges when necessary. The normal and entry time come from the projection tests. The approximate point supplies a lever arm for angular velocity and a useful location for drawing a diagnostic marker.

### Vehicle response

The dynamics code proposes a head pose, then projects each successive section using its parent pose and the shared articulation pin. Each body is queried independently using its own centre and dimensions. The earliest fraction restricts the complete chain. For an exact tie the first section tested supplies the contact. The head therefore cannot keep advancing through an obstruction that holds a trailing section. A path-space clearance of 0.1 mm reduces chatter. Contact-point velocity includes an angular term from the heading change. Relative normal approach gives the reported impact speed. The diagnostic energy in kJ is `0.0005 × total_mass_kg × impact_speed²`.

The longitudinal response caps chassis speed to the permitted component along its one-dimensional path. A contact can reduce forward or reverse velocity. The simulation never imposes an arbitrary reversal, damage, lateral rebound or deformation through this query. Wheel slip is cleared on contact. Moving traffic remains under its own controllers. Their current constant velocity is an approximation over this tick, and collision forces are not transferred into those actors.

## Verification and known limits

[The unit tests](../tests/world/collision.cpp) exercise a 100 m sweep through a one-centimetre wall, front and reverse motion, a displaced body centre, rotation into a post with both endpoints clear, initial overlaps, a high body above a wall, an elevated obstruction, world origins, finite triangle edges, unreadable and malformed assets, box filtering and tile removal. Moving tests include an approaching bus, a bus travelling away in the same lane and an ordinary car.

[The installed verifier](../tests/world/collision_installed.cpp) indexes each available terrain tile in isolation. It probes every accepted box along its transformed local Z direction. A five-centimetre cube begins one metre from the near face. On a two-metre sweep the expected first contact fraction is `(1 − 0.025) / 2 = 0.4875`. The test compares the reported normal with the transformed face normal. For each distinct contributing mesh file, it probes the face centroid of a retained vertical triangle and checks object identity, time and normal. Tile removal must leave an empty index.

The following measurements used the local base maps and ordinary readable files. Boxes here exclude the separately instantiated parking fleet. An unavailable count describes attempted instances, including repeated uses of one file.

| Map | Tiles | Box probes passed | Mesh instances | Indexed faces | Distinct mesh probes passed | Unavailable instances |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Grundorf | 19 | 5 | 0 | 0 | 0 | 130 |
| Berlin-Spandau | 329 | 361 | 214 | 73,928 | 10 | 5,049 |

The same checks passed in a GCC AddressSanitizer and UndefinedBehaviorSanitizer build with leak detection disabled. They verify agreement with available authored geometry. They cannot establish the shape of missing assets. In particular, many protected scenery models are unavailable, so reliable wall collisions remain sparse on Grundorf. The fallback excludes animated obstacles and most low, thin or decorative objects. Surface-only bridges lack underside contact unless another selected shape supplies it. Walkers, breakaway motion, crush damage, audio response, moving gate geometry, shattering and exchange of rigid-body momentum remain separate simulation work.

The [automatic service verifier](navigation.md) also accepts `--collisions`. It applies the actual input controller through manual-mode physics ticks to validate its physical clearance and fails on any reported contact. It retains the existing traffic, stop-service, road continuity, route clipping and final parking assertions. Add `--berlin` to include longer routes. A passing run demonstrates the tested seed, clock, vehicle and timetable only. Other combinations can still encounter traffic queues, tight turns or overhanging scenery requiring operator intervention.
