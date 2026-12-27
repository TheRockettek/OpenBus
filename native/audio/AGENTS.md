# Purpose

Sound graph, mixing and spatial audio.

## Ownership

Owns native/audio/ and its unlisted descendants.

## Local Contracts

Keep clip ownership and device callbacks independent. Test supported WAV inputs, trigger conditions and silence.

- Keep pitched voice interpolation state local to the callback hot loop and publish the updated cursor, gains and rate after each block. Preserve sample order and clipping behavior. Aggregate per-sample interpolation helpers into the voice mixing scope in focused traces.

## Work Guidance

## Verification

- `ctest --preset desktop -R "audio"`

## Child DOX Index

None.
