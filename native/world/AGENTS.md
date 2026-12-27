# Purpose

Tiles, splines, surfaces, Chrono and local traffic.

## Ownership

Owns native/world/ and its unlisted descendants.

## Local Contracts

Preserve tile-local coordinates, path indices and seeded traffic. Test seams and missing definitions. Focused tracing aggregates individual junction polygon cuts and emissions under junction generation while retaining field sweeps and junction-level timings.

- Sweep bounded junction grid rectangles using stable indices. Compute lane distances with a double-precision square root within the validated local extent, preserving the field height and clipping rules.

- Prepare lane approach and spatial body indices independently, using a persistent worker for large populations. Maintain population order and refresh indices after every committed actor move. Preserve seeded collision and crossing decisions. Focused tracing folds lane lengths, footprint extents and grid key helpers into their callers.
- Reject disjoint junction lane and segment bounds before narrow-phase crossing tests. Retain a margin for opposing-turn closest passes and preserve the original crossing selection order.
- Publish completed traffic snapshots for presentation interpolation. The default solver runs at 50 Hz. The selectable 25 Hz mode keeps player footprint and signal updates at 50 Hz and advances civilian motion in 40 ms steps.

## Work Guidance

## Verification

- `ctest --preset desktop -R "world|traffic|chrono"`

## Child DOX Index

None.
