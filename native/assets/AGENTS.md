# Purpose

Meshes, textures, fonts, animation and visual substitutes.

## Ownership

Owns native/assets/ and its unlisted descendants.

## Local Contracts

Bound input sizes. Report missing and substituted resources separately. Keep image-format decoding, mesh section reads and procedural image generation visible in focused traces. Aggregate byte, vertex, pixel and compressed-block helpers under those operations.

- Decode little-endian words with a single bounds check using unaligned-safe copies. Keep decoded installed images weakly cached. Decode outside the cache mutex and publish under the lock. Reuse model animation/visibility scratch storage under the model mutex, and preserve independent caller-owned pose history for hidden and visible parts.

- Cache installed seasonal and night texture variants and their directory lookups, including absent variants, for the life of the installation-scoped library. Concurrent model and image preparation uses the existing cache mutexes and per-model mutex. Return warning snapshots under the cache lock while speculative preparation is active.

## Work Guidance

## Verification

- `ctest --preset desktop -R assets`

## Child DOX Index

None.
