# Purpose

Tiles, splines, surfaces, Chrono and local traffic.

## Ownership

Owns native/world/ and its unlisted descendants.

## Local Contracts

- Only vector tile loading may omit pathless spline meshes and decorative repetitions. Retain stops, path definitions, junction approaches and parents of attached objects. Scene and service loading keep the original placement validation.

Preserve tile-local coordinates, path indices and seeded traffic. Test seams and missing definitions. Decode map, Chrono and object references as UTF-8 before constructing native filesystem paths. Resolve spline textures in their authored local folders first, then installation-relative paths, with a whitespace-trimmed fallback only on a miss. Focused tracing aggregates individual junction polygon cuts and emissions under junction generation while retaining field sweeps and junction-level timings.

- Sweep bounded junction grid rectangles using stable indices. Compute lane distances with a double-precision square root within the validated local extent, preserving the field height and clipping rules.
- Label exact mesh support and accepted near-edge support separately. Preserve the elevation, normal and winning triangle for both.
- Default to the existing same-tile helper fit. Opt-in junction grades apply only to marked, fixed surface placements. Match dated motor lane endpoints on this tile and its neighbours independently of streaming order. For directly adjoining junctions, use only a fixed unmarked neighbour with an opposing helper and two matching lanes. Bind the fit to its placement across editor compaction. Keep ambiguous decks separate, preserve lane indices and limit any measured crack closure to the wheel seam margin. Use only public lane and road geometry.

- Retain completed civilian footprints and lane approach offsets across solver ticks. Recheck controlled routes as the clock advances and rebuild the cell table in population order. Invalidate retained state on changes to population, routes or driving model. Use the published agents for clearance checks whenever retained footprints are unavailable.
- Maintain population order for obstacle decisions and cell order for the first intersecting footprint. A second contact query may be skipped only when a prior neighbourhood search covers the proposed step with clearance to spare. Focused tracing folds lane lengths, footprint extents and grid helpers into their callers.
- Bound neighbour reuse by the current braking horizon and twice the accumulated maximum movement, including this slice. Cap retained entries per actor and always check the exact distance. Use the completed grid for ordinary bus clearance, with a full footprint scan for skewed poses and large queries.
- Check service buses then rail cars in supplied order. A distant footprint can still influence following anywhere along the lane tangent. Narrow exact contact tests only within the 3 m movement bound, with a complete scan on longer steps and unconditional inclusion for skewed service poses.
- Check the half-open lane sampling interval before reusing a segment hint. Reuse a stationary pose only for identical lane, progress and lateral offset. Run the current contact checks even if the footprint has not moved.
- Start previews with the actor's current pose. Stop at a red entry or route end and reject a clearance probe on its first overlap, even beyond the minimum required sample count. Public previews still return all requested available poses. Use the full graded lane tangent for turn indicators.
- Keep Vanilla civilian motion and its seeded random stream as the default. Adaptive uses per-car driver state, observes leaders along the chosen path and in the local footprint, and keeps queued cars outside blocked crossings. Use the existing speed preference for driver variation. Retain the common signal, pedestrian, collision and recovery rules. Publish moving brake lights in completed snapshots. Scheduled traffic and pedestrians keep their own motion.
- Reject disjoint junction lane and segment bounds before narrow-phase crossing tests. Retain a margin for opposing-turn closest passes and preserve the original crossing selection order.
- Publish completed traffic snapshots for presentation interpolation, including accumulated ground travel for gait and wheel animation. Preserve the previous motion snapshot when only population membership changes. The default solver runs at 50 Hz. The selectable 25 Hz mode keeps player footprint and signal updates at 50 Hz and advances civilian motion in 40 ms steps.
- Reuse unchanged tile lanes and internal junction crossings. Undo repaired seams before relinking and rebuild replaced tiles. Remap crossing, population and route indices by tile, source path and direction. Retain the original endpoint cell order and graph order within cells for seeded routing.
- Address edited motor lanes by tile ordinal, object ID, path slot and travel direction. Apply turn restrictions after geometric matching and seam repair, before retaining plans. Never fall back to a forbidden exit when a target unloads. Leave pedestrian and scheduled paths unchanged.
- Preserve valid planned lane prefixes across tile graph updates. Repair only unique, near-collinear spline seams with a small forward gap at the same elevation. Decelerate at genuine nearby spline ends and hold briefly before retirement. Release prolonged crossing waits only when the chosen arc clears the stationary conflicting body.

- The session-owned persistent civilian worker starts lazily for populations of at least 64 actors (including large replenishments) and receives copied player footprints and replenishment parameters. Smaller populations use the direct solver to avoid handoff overhead. Complete the tick before traffic queries, publication, reset or terrain streaming. Keep ordered actor movement and seeded spawning on the same solver. Measure contention and tail latency before adding workers.

- Optional seamless car spawning uses the outer population band, avoids nearby forward spawns, enters at seeded cruising speed, and reserves longitudinal space around civil, scheduled, rail and player bodies. Preserve the seeded Vanilla policy when disabled. Apply this independently of the car following model.
- After ten seconds of stationary blocking in a closed civilian-car wait chain, let one car pass only its blocker in both driving models. Use stable IDs, expire unused passes after ten seconds and restore checks on separation. Retire the passing car only if a fresh ten-second cycle traps it during the pass or against the same blocker after expiry. Space recovery actions ten seconds apart. Preserve signal queues and waits behind external vehicles.

- Traffic bounds optionally narrows the scheduled vehicle clearance search using the minimum projection of regular footprint axes. Preserve exact overlap checks and full scans for skewed or unsupported queries.

- Read spline height intervals in standard order. Accept paired endpoints only on pathless walls with multiple strips, a vertical face and an exact match to every two-point visual profile in order. Derive implicit cant width after normalization.

- Use the same tile meridian and row widths for loaded origins and vacant editor cells. Projecting a vacant cell must leave map indices and the reference meridian unchanged.

- Read project layouts before Chrono expansion for scene loading and neighbouring junction fits. Keep generated tiles without layouts empty. Report exact spline record spans when requested by the editor.

## Work Guidance

- Anticipate civilian turn indicators on the planned lane sequence without consuming additional routing randomness.

## Verification

- `ctest --preset desktop -R "world|traffic|chrono"`
- Compare `traffic-benchmark` signatures with serial and parallel preparation for each model and update interval.

## Child DOX Index

None.
