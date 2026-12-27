# Purpose

Tiles, splines, surfaces, Chrono and local traffic.

## Ownership

Owns native/world/ and its unlisted descendants.

## Local Contracts

Preserve tile-local coordinates, path indices and seeded traffic. Test seams and missing definitions. Focused tracing aggregates individual junction polygon cuts and emissions under junction generation while retaining field sweeps and junction-level timings.

- Sweep bounded junction grid rectangles using stable indices. Compute lane distances with a double-precision square root within the validated local extent, preserving the field height and clipping rules.

## Work Guidance

## Verification

- `ctest --preset desktop -R "world|traffic|chrono"`

## Child DOX Index

None.
