# Purpose

Built-in Diligent Engine desktop provider for OpenBus.

## Ownership

Owns DiligentCore integration, device lifetime, passes, resource caches, shaders and readback. SDL native handle extraction lives in native/platform/.

## Local Contracts

- Build the pinned Vulkan provider only for the built-in desktop configuration. Keep third-party code out of native tracing. Compile and embed SPIR-V at build time using a host glslang executable; discover vcpkg's host tools directory when available.
- On clang-cl, forward DiligentCore's GNU-style warning interface options through `/clang:` in their original order, preserving its warning exclusions. Remove its unsupported MSVC `/MP` option because Ninja schedules compile jobs. Leave fetched source untouched.
- Treat DiligentCore interface headers as system includes when compiling the OpenBus provider. Preserve diagnostics for OpenBus sources and DiligentCore's own compilation.
- Both visible and offscreen rendering use the same device and passes. Render offscreen without a window surface for hidden captures. Return top-left RGBA8, respecting staging pitch and color format.
- Cache pipeline states by compatible pass and raster state. Keep each submitted binding valid until the GPU retires it. Upload mesh and shadow constants in packet order to growable buffers. Respect device offset alignment in both stages and invalidate bindings on resize. Reserve discard maps for per-view data, instances, effects and UI. Cache resolved material texture views by immutable path identity within a single world pass; invalidate before each new view or attachment change.
- Vanilla instances adjacent opaque single-part scenery with identical geometry, stage, raster state, texture views and resolved surface constants except the transform. Keep the full transform array in descriptor range even at the last offset. Use OPENBUS_VULKAN_STATS to compare planned packets with indexed draws per view.

- Batched opaque scenery also permits instancing adjacent depth-testing, depth-writing road and scenery primitives, including multi-part meshes, when the resolved state matches. Resolve immutable material and binding identities once per view, including the night-enabled state. Apply each draw's tint, transform, ground lighting and receive flags independently.

- Preserve the planner's order, camera-relative surface precision, display-space blending, linear data maps and sRGB color decoding. Resolve the upward world image to the top-left output once before UI. Reuse the same world image when frozen.
- Keep primary and mirror rendering and the world packet submission batch visible as named trace boundaries. Keep per-packet material preparation in the enclosing world pass.
- Cache up to 128 MiB of successfully decoded installed file pixels by path in least-recently-used order, independent of GPU color space and residency. Keep generated images and failed loads out of this cache. Lookup and publication occur on the device thread in request order; workers only decode missing pixels. Clear the cache on scene or season reset. Preserve the GPU eviction policy and trace actual file decoding separately from uploads.

- Pump native window messages at bounded intervals during cold texture batches and immutable mesh uploads on the SDL main thread. Leave event dispatch to the desktop host after rendering.

## Work Guidance

- Keep uploads, resource transitions, presentation and timing queries on the device thread. Bound offscreen submissions with a completion fence. Use `OPENBUS_VULKAN_STATS=1` to inspect peak heap usage at shutdown. Make any unavailable required resource a diagnostic.
- Check source and shader layouts together. Review both primary and reflected results for material or projection changes.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`
- Use the installed-content suites in tests/quality/README.md for cross-provider comparisons.

## Child DOX Index

- [shaders/AGENTS.md](shaders/AGENTS.md) covers Vulkan GLSL inputs, coordinate transforms and material sampling.
