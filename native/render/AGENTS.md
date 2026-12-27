# Purpose

Renderer contract, OpenGL backend and capture.

## Ownership

Owns native/render/ and its unlisted descendants.

## Local Contracts

Keep frame plans free of backend handles. Compare affected layers with fixed cameras and review timing alongside draw counts.

- Schedule mirrors per rendered frame and monotonic refresh cap. Skip planning and submission for unselected views while retaining cached color targets. Use independent camera frusta and actual primitive bounds for secondary visibility. Apply independent size-to-distance thresholds; derive the mirror pixel threshold using each actual target height. Preserve near-plane geometry, ground, cab and required shadow casters.
- Keep OpenGL geometry in persistent vertex/index buffers. Ordinary texture uploads and sampler filters honor the live mipmap preference. Mirror targets and glyphs use one texture level. Reuse depth storage by mirror attachment size.

- Keep primary view, mirror view, frame validation, cold texture loads and uploads separately visible in focused traces. Aggregate hot uniform setters, texture cache hits, packet submission, material accessors, scalar validation and per-bound frustum tests into their parent operations.

- Overlay text supports rotation around the aligned glyph centre, and filled triangles support projected minimap building faces. Overlay-only frames with sky and shadows disabled skip world/effect submission. The OpenGL device can store the world color buffer before drawing UI and blit it back for frozen redraws. The host owns invalidation on scene, viewport and settings changes. Alternate providers can render the retained frame through the default Device method.

- Express OpenGL surface positions relative to each primary or secondary camera before transforming local mesh vertices. Rebase positional lighting and ground-map inputs and compose the shadow projection in the same space to retain sub-millimetre cab geometry separation.

- Reuse prepared draw bounds across views and skip distance calculations for rejected secondary draws. Refine visible primary draws with multiple primitives and world bounds of at least 20 m radius. Retain offscreen shadow casters. Cache scalar/vector/matrix uniforms in each linked program and suppress redundant per-view depth/culling state changes. Keep color and linear texture identities separate without constructing prefixed paths.

- Read frozen draw materials through material_overrides() and material_bindings(); detach with edit_materials() before modifying them. Keep world-pass texture and vertex-array state cached only within known binding boundaries.
- The desktop host opts into concurrent image decoding. Prepare cold selected-view textures in batches of up to four, reusing the same workers for each decode pass on initial demand and streamed scenery revision changes. Reuse one CPU decode across both GPU color spaces and upload only on the GL context thread. Generated images and mirror targets use their original ownership paths.

## Work Guidance

- Keep Windows and Linux context creation in the current backend. Use explicit platform-specific visual baselines.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`

## Child DOX Index

None.
