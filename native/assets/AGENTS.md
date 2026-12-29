# Purpose

Meshes, textures, fonts, animation and visual substitutes.

## Ownership

Owns native/assets/ and its unlisted descendants.

## Local Contracts

Bound input sizes. Report missing and substituted resources separately. Keep image-format decoding, mesh section reads and procedural image generation visible in focused traces. Aggregate byte, vertex, pixel and compressed-block helpers under those operations.

- Discover optional TurboJPEG through its CMake package or pkg-config, including vcpkg shared and static targets. Enable JPEG decoding and its regression when available; retain display-free builds without the library.

- Recognize DDS, BMP, PNG, JPEG and footer-identified TGA by their signatures even under arbitrary authored extensions. Decode references to absent indexed BMP palette colors as opaque black, retaining bounds checks on the supplied palette and pixel data.

- Decode keyed O3D vertex data using the file header key and option bits before normalizing normals; accept both unencrypted key sentinels.

- Decode little-endian words with a single bounds check using unaligned-safe copies. Keep decoded installed images weakly cached. Decode outside the cache mutex and publish under the lock. Reuse model animation/visibility scratch storage under the model mutex, and preserve independent caller-owned pose history for hidden and visible parts.

- Cache installed seasonal and night texture variants and their directory lookups, including absent variants, for the life of the installation-scoped library. Concurrent model and image preparation uses the existing cache mutexes and per-model mutex. Return warning snapshots under the cache lock while speculative preparation is active.

- Cache conservative scenery bounds across every fixed-transform mesh, LOD, visibility state, flare and map light influence. Return unknown for animated transforms or missing geometry. Preserve the ICU400 script texture opacity when its unassigned alpha variable is absent. Support the Road-hog123 main and supplementary UK signal channels with deterministic flashing amber.

- Retain base material channels under [matl_change] while applying the selected [matl_item], including AI sign free textures and UV offsets.

## Work Guidance

- Convert decoded UTF-8 asset references to native paths through platform::path before lookup. Use platform::utf8 when converting path names back to asset text.

## Verification

- `ctest --preset desktop -R assets`

## Child DOX Index

None.
