# Purpose

Renderer contract, shared planning and capture.

## Ownership

Owns native/render/ and its unlisted descendants.

## Local Contracts

Keep frame plans free of backend handles. Compare affected layers with fixed cameras and review timing alongside draw counts. For busy frames, prepare up to two due mirror plans on persistent workers alongside the primary view, with isolated per-view scratch and immutable input. Keep original sequence as the tie-breaker when sorting equal stage and distance runs.

- Bucket packet groups by the fixed render-stage domain before sorting each stage. Use stable byte passes for large nonnegative float distance groups, preserving Vanilla order and authored ties. The optional Batched opaque scenery implementation groups identical primitive identities in first-occurrence order only within opaque, depth-testing and depth-writing road or scenery runs. Retain all packets and preserve blend, stage and depth-write barriers.

- Schedule mirrors per rendered frame and monotonic refresh cap. Stagger multi-frame mirror groups regardless of frame rate when enabled. Skip planning and submission for unselected views while retaining cached color targets. Use independent camera frusta and actual primitive bounds for secondary visibility. Apply independent size-to-distance thresholds; derive the mirror pixel threshold using each actual target height. Preserve near-plane geometry, ground, cab and required shadow casters.
- Keep desktop geometry in persistent vertex/index buffers. Ordinary texture uploads and sampler filters honor the live mipmap preference. Mirror targets and glyphs use one texture level. Reuse depth storage by mirror attachment size.

- Keep draw-bound preparation, primary view, mirror view, packet ordering, mirror worker waits, frame validation, cold texture loads, uploads and world submission batches separately visible in focused traces. Aggregate per-draw buffer updates, texture cache hits, individual packet submission, material accessors, scalar validation and per-bound frustum tests into their parent operations.

- Overlay text supports rotation around the aligned glyph centre, and filled triangles support projected minimap building faces. Overlay-only frames with sky and shadows disabled skip world/effect submission. The desktop device can store the world color buffer before drawing UI and restore it for frozen redraws. The host owns invalidation on scene, viewport and settings changes. Alternate providers can render the retained frame through the default Device method.

- Express surface positions relative to each primary or secondary camera before transforming local mesh vertices. Rebase positional lighting and ground-map inputs and compose the shadow projection in the same space to retain sub-millimetre cab geometry separation.

- Reuse prepared draw bounds across views and cache local primitive radii with mesh bounds. Skip distance calculations for rejected secondary draws. Refine visible primary draws with world bounds of at least 20 m radius, including single-part meshes. Cull shadow packets against the actual light projection with a texel margin, retaining casters outside the camera frustum that can affect the image. Avoid redundant pipeline and material changes within each pass. Keep color and linear texture identities separate without constructing prefixed paths.
- Reuse prepared world bounds across frames only for the presentation-owned immutable draw prefix, identified by its shared stamp, original frame and draw storage. Revalidate rebuilt or copied prefixes and prepare any newly required mirror or shadow primitive bounds. Layer filtering invalidates the stamp. Dynamic draws and independent frames always receive normal preparation.

- Combine contiguous opaque road and scenery indices only within one draw and pass after visibility checks. Compare resolved materials and bindings. Keep merged ranges alive separately for each view through plan consumption. Preserve original mesh sections and independent shadow packets.
- Read frozen draw materials through material_overrides() and material_bindings(); detach with edit_materials() before modifying them. Keep world-pass texture and geometry bindings cached only within known binding boundaries.
- The desktop host opts into concurrent image decoding. Prepare cold selected-view textures in batches of up to four, reusing the same workers for each decode pass on initial demand and streamed scenery revision changes. Reuse recently decoded file pixels across both GPU color spaces and GPU texture retirement with a bounded CPU cache. Upload only on the render thread. Generated images and mirror targets use their original ownership paths.

## Work Guidance

- Keep device creation in the provider and platform handle extraction in native/platform/. Use explicit platform-specific visual baselines.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`

## Child DOX Index

- [diligent/AGENTS.md](diligent/AGENTS.md) covers the built-in Vulkan device, dependency integration, resources, shaders and pass execution.
