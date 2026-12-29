# Purpose

Built-in Diligent Engine desktop provider for OpenBus.

## Ownership

Owns DiligentCore integration, device lifetime, passes, resource caches, shaders and readback. SDL native handle extraction lives in native/platform/.

## Local Contracts

- Build the pinned Vulkan provider only for the built-in desktop configuration. Keep third-party code out of native tracing. Compile and embed SPIR-V at build time using a host glslang executable; discover vcpkg's host tools directory when available.
- On clang-cl, forward DiligentCore's GNU-style warning interface options through `/clang:` in their original order, preserving its warning exclusions. Remove its unsupported MSVC `/MP` option because Ninja schedules compile jobs. Leave fetched source untouched.
- Treat DiligentCore interface headers as system includes when compiling the OpenBus provider. Preserve diagnostics for OpenBus sources and DiligentCore's own compilation.
- Both visible and offscreen rendering use the same device and passes. Render offscreen without a window surface for hidden captures. Return top-left RGBA8, respecting staging pitch and color format.
- Apply VSync changes through Diligent's presentation interval, including generated-frame presentation pairs. Reset the presentation pacing timestamp when the interval changes.
- Cache pipeline states by compatible pass and raster state. Keep each submitted binding valid until the GPU retires it. Upload mesh and shadow constants in packet order to growable buffers. Respect device offset alignment in both stages and invalidate bindings on resize. Reserve discard maps for per-view data, instances, effects and UI. Cache resolved material texture views by immutable path identity within a single world pass; invalidate before each new view or attachment change.
- Vanilla instances adjacent opaque single-part scenery with identical geometry, stage, raster state, texture views and resolved surface constants except the transform. Keep the full transform array in descriptor range even at the last offset. Use OPENBUS_VULKAN_STATS to compare planned packets with indexed draws per view.
- On eligible live frames the persistent world worker runs the planner while the host completes audio and HUD. The device thread owns mirror selection, late image validation, submission, cancellation and error propagation.
- On warm frames that can skip texture prefetch, submit published casters and completed reflections in order on the device thread during primary planning. Cold frames wait for a full plan. Join all planning before primary submission or releasing the frame, including after exceptions. Keep the dynamic lighting offset fixed within one indirect pass and rebind between views.
- Prefer ordered Vulkan indexed indirect submission on capable hardware. Check the native feature and descriptor limits, keep direct submission available through `OPENBUS_VULKAN_INDIRECT=0` and test both paths. Append geometry to persistent arenas and bound fragmentation. Split before exceeding storage, indexed draw or sampled image limits. Keep per-packet firstInstance offsets, instancing barriers and original order.
- Within one draw, share a solid caster transform in the indirect shadow pass. Combine only contiguous whole triangle lists and preserve every cutout boundary and skipped range.
- Indirect opaque packets write alpha one so source-over can share the same depth and cull state with adjacent translucent packets. Keep authored opacity, alpha testing, depth writes and instance eligibility independent of this pipeline choice. Drop cached mesh offsets on expiry or compaction.
- Index retained materials by original section across the immutable prefix. Bound CPU lookup slots by the packet address space and reserve at most half of the surface record buffer for immutable static inputs. Upload newly resolved entries and dynamic suffixes separately. Preserve the uploaded prefix on growth. Invalidate retained surfaces and their geometry ranges on prefix, file generation or lighting mode changes and whenever arena compaction can relocate live meshes. Keep camera-relative subtraction ahead of the vertex transform.
- Cache at most eight immutable descriptor sets per indirect program. Match all ordered texture views including sampler identity, the shadow attachment and packet buffer view. Recommit at each table boundary. Release stale sets and clear on scene reset. Keep generated images and mirror targets out of retained static material lookups. Invalidate borrowed file entries before eviction.
- Reuse indirect arguments within a single pass, raster state and image table. Match immutable section identities, merged index counts, day/night switches, opaque batching and raster state. Replay textures in first-use order and remap only the albedo slot when prior draws change descriptor indices. Preserve instance boundaries, refresh file residency and invalidate all borrowed blocks with the prefix. Bound reuse to 1,024 runs of 8–128 packets. `repeated` reports the packets copied in each view.
- Batch adjacent overlay instances only for matching image, topology and blending. Preserve item order, point-aligned UI scaling and glyph bounds.
- Allocate indexed debug UI resources on first use. Validate index ranges and scissors, preserve every clip rectangle, and keep atlas textures separate from the named world texture cache. Ordinary draws must render without a stale scissor.

- Batched opaque scenery also permits instancing adjacent depth-testing, depth-writing road and scenery primitives, including multi-part meshes, when the resolved state matches. Resolve immutable material and binding identities once per view, including the night-enabled state. Apply each draw's tint, transform, ground lighting and receive flags independently.

- Allocate a separate matching world depth target when world rendering differs from native output size. Resolve scaled color with linear filtering before native UI, retaining the integer resolve at 100% when edge smoothing is disabled. Optional edge smoothing estimates a contrast-gated image gradient and filters along its tangent. When FSR 1 is selected below native resolution, lazily allocate the EASU intermediate and two-pass spatial upscaler; apply RCAS before native UI. Release optional resources when disabled. Stage the AMD MIT notice in `fsr-licenses` for CMake install and Windows packaging. Invalidate frozen background reuse on scale, supersampling, mipmap and anisotropy changes. Change anisotropy by replacing immutable sampled views and invalidating retained file bindings; never mutate a recorded view.
- Preserve the planner's order, camera-relative surface precision, display-space blending, linear data maps and sRGB color decoding. Resolve the upward world image to the top-left output once before UI. Reuse the same world image when frozen.
- Motion history owns only the previous rendered meshes and camera. Match immutable mesh/source/placement identities and exact static duplicates; accept previous deformed actor vertices for a unique source and identical topology and UVs. Invalidate new, ambiguous, blended and mirror samples, and reset history on camera cuts, target changes, scene resets and frozen/overlay transitions. Match camera-relative geometry, alpha testing, culling and depth in the motion pass.
- Split packed motion/depth into SDK textures at world resolution and flag pixels changed by post-world effects. Use unjittered transforms for motion, jittered raster positions for color/depth, and top-left SDK image coordinates. Preserve an invalid-motion sentinel for NGX generation. SDK calls record into the device thread command buffer; flush before invalidating Diligent state to preserve submitted work and duration queries. Rebuild contexts on relevant resize/quality changes.
- FSR 3 direct generation dispatch uses optical flow and motion/depth at the current real frame, composes native UI on each image, then presents the intermediate before the real image. Offscreen capture returns the real frame. Use swap interval pacing or a bounded inter-present wait. NGX generation is capability-gated and requires compatible extensions/queues; verify on supporting hardware before release. Intel XeFG requires a D3D12 presentation provider. Device warnings and SDK errors go to the common log sink.
- Keep primary and mirror rendering and the world packet submission batch visible as named trace boundaries. Keep per-packet material preparation in the enclosing world pass.
- Cache up to 128 MiB of successfully decoded installed file pixels (256 MiB on hosts with at least 12 GiB of RAM) by path in least-recently-used order, independent of GPU color space and residency. Keep generated images and failed loads out of this cache. Pipeline up to four decodes with ordered device-thread publication. After a burst of cold files, continue checking for a full mirror interval so alternating views both get a chance to load in parallel. Clear the cache on scene or season reset. Retire inactive demanded textures on the existing 300-frame schedule and separate decoder time, device wait and upload time in statistics.
- Spread speculative scans of primary and reflected views with a 180 m margin over frames. Finish a sweep before restarting after movement of 24 m, a turn of about 11 degrees or a mirror count change. Reserve at least half the batch for unfinished static work when handling path-only traffic and lighting hints. Decode up to four files in one CPU batch, share pixels through the decode cache and retry failures on demand. Join the reader on replacement or reset.
- Stage at most two upcoming uploads per frame on the device thread. Cap the separate staging FIFO at 768 textures and 1/32 of discrete or 1/64 of shared device memory, clamped to 16–256 MiB including mip levels. Use 512 MiB on discrete adapters with at least 8 GiB. Recycle retired installed textures only in spare space. Promote matching file and color-space entries on demand. Discard staged resources on reader, season and mipmap changes. Track active color residency separately from linear, generated and upcoming files.
- Use `OPENBUS_VULKAN_STATS=1` for submissions, descriptor reuse, static and animated packet counts, pipeline transitions, retained runs and cache limits, read-ahead, staging occupancy, demand decode and upload timings.

- Pump native window messages at bounded intervals during cold texture batches and immutable mesh uploads on the SDL main thread. Leave event dispatch to the desktop host after rendering.

## Work Guidance

- For retained installed materials distinguish day and night selection. Track every referenced file, invalidate sampler views on mipmap changes and resolve the current table indices for secondary maps. Keep generated and camera-dependent inputs live. Texture lookup hits are scoped to one pass.

- Keep uploads, resource transitions, presentation and timing queries on the device thread. Bound offscreen submissions with a completion fence. Use `OPENBUS_VULKAN_STATS=1` to inspect peak heap usage at shutdown. Make any unavailable required resource a diagnostic.
- Check source and shader layouts together. Review both primary and reflected results for material or projection changes.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`
- Use the installed-content suites in tests/quality/README.md for cross-provider comparisons.

## Child DOX Index

- [shaders/AGENTS.md](shaders/AGENTS.md) covers Vulkan GLSL inputs, coordinate transforms and material sampling.
