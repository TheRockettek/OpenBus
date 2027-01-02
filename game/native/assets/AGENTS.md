# Purpose

Meshes, textures, fonts, animation and visual substitutes.

## Ownership

Owns native/assets/ and its unlisted descendants.

## Local Contracts

Bound input sizes. Report missing and substituted resources separately. Keep image-format decoding, mesh section reads and procedural image generation visible in focused traces. Aggregate byte, vertex, pixel and compressed-block helpers under those operations.

- Discover optional TurboJPEG through its CMake package or pkg-config, including vcpkg shared and static targets. Enable JPEG decoding and its regression when available; retain display-free builds without the library.
- Discover meshoptimizer as an optional CMake package. `OPENBUS_MESHOPT=vertex` opts into exact vertex deduplication and fetch ordering of imported rigid meshes with at least 64 vertices and 96 indices. Preserve complete attributes, unused unique vertices, first vertex, triangle order, material ranges and skin indices. `cache` additionally prepares a separately cached triangle order for ordinary opaque scenery parts with fixed material and pose, excluding authored material rules, surfaces, trees, route markers and caller replacements. Accept a reordered section only when the library's 32-entry FIFO cache model reduces vertex transforms. Vanilla is the default; report unavailable requested support and preparation counts. The raw file cache retains triangle order for other users. Stage available package notices for installation.
- Share generated scenery LODs by immutable imported mesh. Exclude authored LOD configurations, dynamic materials and poses, surfaces, trees and skinned geometry. For at least 128 triangles, simplify each material section independently with locked boundaries and weighted normals and UVs, targeting 60%, 30% and 10% with bounded error. Keep nonempty sections and original materials; discard variants with less than 10% incremental index reduction. Compact only render variants. Prepare during asset loading when selected at startup, omitting empty results from placements, otherwise generate once on first distant demand after enabling. The original geometry remains authoritative for collision, bounds and authored views.

- Recognize DDS, BMP, PNG, JPEG and footer-identified TGA by their signatures even under arbitrary authored extensions. Decode references to absent indexed BMP palette colors as opaque black, retaining bounds checks on the supplied palette and pixel data.
- Read each asset through a scoped FileInput bounded by its actual length and the 256 MiB limit. Keep at most one 8 MiB spare block per decoder thread. Nested imports must own disjoint storage. Validate each true-color TGA packet before splitting it into row spans, including runs that cross row boundaries.
- Check complete rows before converting uncompressed 24/32-bit BGR images. Respect padded BMP strides, signed row orientation and TGA origins. Interpret an entirely zero alpha channel as opaque only for unmasked 32-bit BI_RGB.

- Decode keyed O3D vertex data using the file header key and option bits before normalizing normals; accept both unencrypted key sentinels.
- Prune invalid plain O3D positions after reading faces and skin indices. Warn on lost triangles. For a single authored material, report and bind missing slot 1 to slot 0. Keep other index checks strict.
- Skip individual OFT glyphs with out-of-bounds coordinates while retaining strict header limits. After normal texture lookup misses, try a same-stem BMP for TGA and strip a three-digit exporter suffix from DDS references.

- Decode little-endian words with a single bounds check using unaligned-safe copies. Keep decoded installed images weakly cached. Decode outside the cache mutex and publish under the lock. Reuse model animation/visibility scratch storage under the model mutex, and preserve independent caller-owned pose history for hidden and visible parts.

- Cache installed seasonal and night texture variants and their directory lookups, including absent variants, for the life of the installation-scoped library. Concurrent model and image preparation uses the existing cache mutexes and per-model mutex. Return warning snapshots under the cache lock while speculative preparation is active.

- Cache one parked layout per model. Prefer the complete exterior when the distant mesh list is a strict subset of the detailed list, retaining separate wheels. Keep dedicated reduced meshes lazy and preserve weighted selection and repaint seeds.
- Cache conservative scenery bounds across every fixed-transform mesh, LOD, visibility state, flare and map light influence. Return unknown for animated transforms or missing geometry. Preserve the ICU400 script texture opacity when its unassigned alpha variable is absent. Support the Road-hog123 main and supplementary UK signal channels with deterministic flashing amber.
- The explicit route-marker sampler may bypass the editor-only mesh filter for authored `[helparrow]` models. Keep ordinary model sampling unchanged.

- Retain base material channels under [matl_change] while applying the selected [matl_item], including AI sign free textures and UV offsets.
- Treat reflective paint with an explicitly empty [matl_transmap] and a strong environment coefficient, or a separate environment mask without a transparency map, as opaque in the absence of authored alpha overrides. Retain its gloss channels across LODs.
- A caller owns each InstanceLayout. Include every visibility and material-rule variable (including missing values), model, view, fallback and LOD in its invalidation checks. Resample animated transforms and preserve the road model's full-detail fallback. Keep delayed animation history in Pose and advance hidden parts even on layout hits. A LiveryCache borrows one presentation's immutable catalogues, checks weak mesh ownership and caches replacements independently of per-frame material state.

- Rail channels belong to one coach or attachment. Match the model, door position, platform, reversal, lamps and braking before reusing controls. Update velocity and axle rotation each sample and retain live diesel emission inputs.

- Resolve free texture commands naming the authored light map independently of the albedo texture.

## Work Guidance

- Treat FareGo O3D `IBIS*.jpg` pages and `rgb.jpg` status artwork as backlit. Preserve opacity, the housing and paper ticket lighting.

- Skip an empty animation variable without consuming the next origin command. Retain strict diagnostics for malformed numeric factors.

- Track roadwork flashes through visibility, animation, material and lamp inputs. Keep cached vehicle lights local to each caller and resample on model, view, LOD, lamp variable or attachment-chain animation changes.

- Convert decoded UTF-8 asset references to native paths through platform::path before lookup. Use platform::utf8 when converting path names back to asset text.

## Verification

- `ctest --preset desktop -R assets`

## Child DOX Index

None.
