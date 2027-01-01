# Purpose

Sound graph, mixing and spatial audio.

## Ownership

Owns native/audio/ and its unlisted descendants.

## Local Contracts

Keep clip ownership and device callbacks independent. Test supported WAV inputs, trigger conditions and silence.

- Keep pitched voice interpolation state local to the callback hot loop and publish the updated cursor, gains and rate after each block. Preserve sample order and clipping behavior. Aggregate per-sample interpolation helpers into the voice mixing scope in focused traces.
- The scene Doppler preference controls mobile voice pitch modulation while retaining source and listener sampling across toggles.
- Execute sound-only scripts from elapsed simulation time. Default AI vehicles and scenery to 10 Hz at every distance; independently configurable near distances enable 50 Hz nearby when positive, and Vanilla interval 1 uses fixed 20 ms steps. Account for elapsed time in `timegap`, initialize new actors immediately and promote door, priority changes and crossing transitions. Skip redundant VM system copies on redraws. Keep voice updates independent of script cadence and count executed frame calls.

- `profile.cpp` owns WAV decoding, mobile controls and one optional reader. Stage at most eight pending or ready vehicle definitions per mixer. Share identical sound graphs and limit staged WAV data to 32 MiB per bank and 64 MiB total. Resolve profiles by file and script policy. Register only in audible order and charge decoded bytes, errors and script counters on demand. Late reads fall back synchronously without waiting for the worker. Keep the stream callback independent of the reader.

## Work Guidance

## Verification

- `ctest --preset desktop -R "audio"`

## Child DOX Index

None.
