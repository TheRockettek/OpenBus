# Purpose

Tiles, splines, surfaces, Chrono and local traffic.

## Ownership

Owns native/world/ and its unlisted descendants.

## Local Contracts

Preserve tile-local coordinates, path indices and seeded traffic. Test seams and missing definitions. Focused tracing aggregates individual junction polygon cuts and emissions under junction generation while retaining field sweeps and junction-level timings.

- Sweep bounded junction grid rectangles using stable indices. Compute lane distances with a double-precision square root within the validated local extent, preserving the field height and clipping rules.

- Prepare lane approach and spatial body indices independently, using a persistent worker for large populations. Reuse occupied grid cell lists across ticks and retire vacant cells. Update existing lane approach offsets in place and remove only departed lane memberships after a committed move. Maintain population order for obstacle decisions; binary footprint overlap checks can stop at the first intersection. Refresh indices after every committed actor move. Preserve seeded collision and crossing decisions. Focused tracing folds lane lengths, footprint extents and grid key helpers into their callers.
- Reject disjoint junction lane and segment bounds before narrow-phase crossing tests. Retain a margin for opposing-turn closest passes and preserve the original crossing selection order.
- Publish completed traffic snapshots for presentation interpolation, including accumulated ground travel for gait and wheel animation. Preserve the previous motion snapshot when only population membership changes. The default solver runs at 50 Hz. The selectable 25 Hz mode keeps player footprint and signal updates at 50 Hz and advances civilian motion in 40 ms steps.
- Preserve valid planned lane prefixes across tile graph updates. Repair only unique, near-collinear spline seams with a small forward gap at the same elevation. Decelerate at genuine nearby spline ends and hold briefly before retirement. Release prolonged crossing waits only when the chosen arc clears the stationary conflicting body.

- The session-owned persistent civilian worker starts lazily for populations of at least 64 actors (including large replenishments) and receives copied player footprints and replenishment parameters. Smaller populations use the direct solver to avoid handoff overhead. Complete the tick before traffic queries, publication, reset or terrain streaming. Keep ordered actor movement and seeded spawning on the same solver. Future parallel work can partition read-only approach and spatial preparation, with stable actor-index outputs and ordered collision commits. Measure contention and tail latency before adding workers.

- Detect closed civilian-car wait chains after ten seconds of stationary blocking. Retire one member at a time, with a ten-second recovery interval before reconsidering the remaining cars. Preserve ordinary signal queues and waits behind external vehicles.

## Work Guidance

## Verification

- `ctest --preset desktop -R "world|traffic|chrono"`

## Child DOX Index

None.
