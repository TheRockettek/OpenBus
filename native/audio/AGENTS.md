# Purpose

Sound graph, mixing and spatial audio.

## Ownership

Owns native/audio/ and its unlisted descendants.

## Local Contracts

Keep clip ownership and device callbacks independent. Test supported WAV inputs, trigger conditions and silence.

- Keep pitched voice interpolation state local to the callback hot loop and publish the updated cursor, gains and rate after each block. Preserve sample order and clipping behavior. Aggregate per-sample interpolation helpers into the voice mixing scope in focused traces.
- Execute sound-only scripts from elapsed simulation time. Default AI vehicles and scenery to 10 Hz at every distance; independently configurable near distances enable 50 Hz nearby when positive, and Vanilla interval 1 uses fixed 20 ms steps. Account for elapsed time in `timegap`, initialize new actors immediately and promote door, priority changes and crossing transitions. Skip redundant VM system copies on redraws. Keep voice updates independent of script cadence and count executed frame calls.

## Work Guidance

## Verification

- `ctest --preset desktop -R "audio"`

## Child DOX Index

None.
