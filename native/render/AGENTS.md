# Purpose

Renderer contract, shared planning and capture.

## Ownership

Owns native/render/ and its unlisted descendants.

## Local Contracts

Keep frame plans free of backend handles. Compare affected layers with fixed cameras and review timing alongside draw counts. For busy frames, prepare up to two due mirror plans on persistent workers alongside the primary view, with isolated per-view scratch and immutable input. Keep original sequence as the tie-breaker when sorting equal stage and distance runs.

- Bucket packet groups by the fixed render-stage domain before sorting each stage. Use stable byte passes for large nonnegative float distance groups, preserving Vanilla order and authored ties. Skip uniform bytes, normalize both zero signs and use comparison sorting outside the 32-bit histogram range. The optional Batched opaque scenery implementation groups identical primitive identities in first-occurrence order only within opaque, depth-testing and depth-writing road or scenery runs. Retain all packets and preserve blend, stage and depth-write barriers.

- Schedule mirrors per rendered frame and monotonic refresh cap. Stagger multi-frame mirror groups regardless of frame rate when enabled. Skip planning and submission for unselected views while retaining cached color targets. Use independent camera frusta and actual primitive bounds for secondary visibility. Apply independent size-to-distance thresholds; derive the mirror pixel threshold using each actual target height. Preserve near-plane geometry, ground, cab and required shadow casters.
- Temporal reconstruction and generated-frame options require actual device/API capability detection, previous rendered camera and moving-object history, correct depth and pixel motion, history resets on discontinuities, native UI composition and independent authoritative simulation ticks. Keep vendor SDKs optional.
- The Diligent temporal path consumes jitter-free current-to-previous render-pixel motion, depth, top-left world color and invalid-history/reactive masks. Preserve real-frame capture and simulation statistics while displaying generated frames. Keep temporal vendor and generation selections independent and optional.
- GraphicsEffects carries optional HDR, lighting, atmospheric, precipitation and screen-space enhancement settings. Default values preserve the Vanilla world resolve and lighting. Changes invalidate frozen world rendering. Native screen-space effects consume primary world colour, depth and motion. Native UI remains at output resolution. Keep temporal history independent of simulation state and discard it on scene, camera, resolution or effect changes.
- Frame display preferences carry the primary world render scale, opt-in supersampling and spatial edge smoothing independently of output and mirror dimensions. Anisotropy defaults to 8x subject to adapter limits. Optional FSR 1 performs spatial upscaling below native resolution with no temporal history. A native-scale frame with edge smoothing disabled keeps the existing exact pixel resolve.
- The host can set the live swap interval through `Device::set_vsync`; alternate providers may keep their creation-time setting. Preserve uncapped bounded and benchmark submissions.
- Keep desktop geometry in persistent vertex/index buffers. Ordinary texture uploads and sampler filters honor the live mipmap preference. Mirror targets and glyphs use one texture level. Reuse depth storage by mirror attachment size.

- Keep draw-bound preparation, primary view, mirror view, packet ordering, mirror worker waits, frame validation, cold texture loads, uploads and world submission batches separately visible in focused traces. Aggregate per-draw buffer updates, texture cache hits, individual packet submission, material accessors, scalar validation and per-bound frustum tests into their parent operations.

- Overlay text supports rotation around the aligned glyph centre, and filled triangles support projected minimap building faces. Overlay-only frames with sky and shadows disabled skip world/effect submission. The desktop device can store the world color buffer before drawing UI and restore it for frozen redraws. The host owns invalidation on scene, viewport and settings changes. Alternate providers can render the retained frame through the default Device method.
- `theme.hpp` owns application UI colors separately from authored content. Optional indexed UI follows ordinary overlay items. Use immutable frame-owned geometry, top-left drawable pixels, half-open scissors and either raw RGBA atlas snapshots or named frame images. Keep ImGui and device types outside the shared contract.

- Express surface positions relative to each primary or secondary camera before transforming local mesh vertices. Rebase positional lighting and ground-map inputs and compose the shadow projection in the same space to retain sub-millimetre cab geometry separation.

- Reuse prepared draw bounds across views and cache local primitive radii with mesh bounds. Skip distance calculations for rejected secondary draws. Refine visible primary draws with world bounds of at least 20 m radius, including single-part meshes. Cull shadow packets against the actual light projection with a texel margin, retaining casters outside the camera frustum that can affect the image. Avoid redundant pipeline and material changes within each pass. Keep color and linear texture identities separate without constructing prefixed paths.
- Providers may accept a guarded early world plan. Read only immutable geometry, views and environment while the host completes audio and overlays. Validate the final image table before submission and join abandoned work before releasing the frame. Preserve synchronous fallback.
- The optional shadow and mirror callbacks publish immutable ranges on their completing workers. Publish the mirror range once, after every slot has completed or been cleared. Keep the spans and draw bounds valid through plan consumption. Split caster selection from primary and mirror ordering on busy frames with enough cores, including dense planner-only workloads. Index nearby immutable casters with 32 m of spare range. Rebuild after 24 m or a prefix change and recheck current distance, projection and every selected section.
- Partition large moving color views at draw boundaries on hosts with eight or more logical processors. Use prior visible draws and submission counts in 128-draw intervals only to estimate work. Collect each candidate once, publish isolated work lists in source order before sorting, and keep caster selection separate. Join every worker on cancellation or failure.
- Reuse prepared world bounds across frames only for the presentation-owned immutable draw prefix, identified by its shared stamp, original frame and draw storage. Revalidate rebuilt or copied prefixes and prepare any newly required mirror or shadow primitive bounds. Layer filtering invalidates the stamp. Dynamic draws and independent frames always receive normal preparation.
- Keep static occlusion off by default. Cache candidate wall faces with validated meshes, then check per-instance depth, winding, alpha and size before covering a cell. Each view tests complete, inflated immutable scenery, road and parked bounds against nearer solid cells. Invalidate for a changed prefix, cutoff or excessive camera motion. Preserve shadow selection, dynamic draws and generated feedback exclusions.
- Keep each view's prefix submissions across skipped reflections and worker changes. Match the prefix, effective size cutoff, shadow projection and applicable mirror target names. When a camera changes, reuse its visibility only with occlusion disabled and identical whole-object and section decisions. For small primary camera changes without size culling, retest all uncertain bounds. A moved origin requires fresh distances and a separate shadow pass when shadows are enabled. Retain the dense permutation only after recomputing keys, testing every old tie and verifying stable order between groups. Report candidate and group counts, partitioning and reuse in the view plan. Merge the current dynamic suffix in stable distance order. After repeated reuse of a dense view, copy the static packet arrays in spans between moving groups, reconstructing clipped pass boundaries and retaining separate immutable index ranges. Check adjacent material matches only for consecutive original sections from the same draw. Reuse comparisons across prefix replacements only for the same mesh and original or identical immutable material set.

- Apply the enlarged frustum list only to sparse immutable views with separate shadow selection. Retest candidates in source order and count omitted draws as culled. Refresh when the prefix or projection changes, or when motion exceeds the conservative bounds.
- Combine contiguous opaque road and scenery indices only within one draw and pass after visibility checks. Consecutive matching static parts share one submission after clipping and independent caster selection. Use the first original prefix section as the persistent color packet identity. Test part sizes and mirror feedback even when the enclosing sphere fits entirely inside the frustum. Compare resolved materials and bindings. Keep merged ranges alive separately for each view through plan consumption. Preserve original mesh sections and independent shadow packets.
- Read frozen draw materials through material_overrides() and material_bindings(); detach with edit_materials() before modifying them. Keep world-pass texture and geometry bindings cached only within known binding boundaries.
- The desktop host opts into concurrent image decoding. Prepare cold selected-view textures in batches of up to four, reusing the same workers for each decode pass on initial demand and streamed scenery revision changes. Reuse recently decoded file pixels across both GPU color spaces and GPU texture retirement with a bounded CPU cache. Upload only on the render thread. Upcoming installed paths without pixels are hints for the same seasonal reader. Generated images and mirror targets use their original ownership paths.
- A device may accept a separate, lifetime-safe speculative image loader. Keep alternate providers functional without it. The ordinary loader owns errors and publication on demand. Providers may stage upcoming file pixels for the same installation and season, and report installation-scoped color residency to tile readers. Count demanded files separately.

## Work Guidance

- Cache blend, generated-texture and adjacent material decisions only for immutable material sets. Reject expired mesh owners at lookup even between periodic sweeps. Preserve original submission order when distances tie, including across radix and comparison sort paths.

- Keep device creation in the provider and platform handle extraction in native/platform/. Use explicit platform-specific visual baselines.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`

## Child DOX Index

- [diligent/AGENTS.md](diligent/AGENTS.md) covers the built-in Vulkan device, dependency integration, resources, shaders and pass execution.
