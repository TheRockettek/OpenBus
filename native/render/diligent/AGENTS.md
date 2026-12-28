# Purpose

Built-in Diligent Engine desktop provider for OpenBus.

## Ownership

Owns DiligentCore integration, device lifetime, passes, resource caches, shaders and readback. SDL native handle extraction lives in native/platform/.

## Local Contracts

- Build the pinned Vulkan provider only for the built-in desktop configuration. Keep third-party code out of native tracing. Compile and embed SPIR-V at build time using a host glslang executable; discover vcpkg's host tools directory when available.
- Both visible and offscreen rendering use the same device and passes. Render offscreen without a window surface for hidden captures. Return top-left RGBA8, respecting staging pitch and color format.
- Cache pipeline states by compatible pass and raster state. Keep each submitted binding valid until the GPU retires it. Upload mesh and shadow constants in packet order to growable buffers. Respect device offset alignment in both stages and invalidate bindings on resize. Reserve discard maps for per-view data, instances, effects and UI. Cache resolved material texture views by immutable path identity within a single world pass; invalidate before each new view or attachment change.
- Instance only adjacent opaque single-part scenery with identical geometry, stage, raster state, texture views and resolved surface constants except the transform. Keep the full transform array in descriptor range even at the last offset. Use OPENBUS_VULKAN_STATS to compare planned packets with indexed draws per view.
- Preserve the planner's order, camera-relative surface precision, display-space blending, linear data maps and sRGB color decoding. Resolve the upward world image to the top-left output once before UI. Reuse the same world image when frozen.

## Work Guidance

- Keep uploads, resource transitions, presentation and timing queries on the device thread. Bound offscreen submissions with a completion fence. Use `OPENBUS_VULKAN_STATS=1` to inspect peak heap usage at shutdown. Make any unavailable required resource a diagnostic.
- Check source and shader layouts together. Review both primary and reflected results for material or projection changes.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`
- Use the installed-content suites in tests/quality/README.md for cross-provider comparisons.

## Child DOX Index

- [shaders/AGENTS.md](shaders/AGENTS.md) covers Vulkan GLSL inputs, coordinate transforms and material sampling.
