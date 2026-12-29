# Purpose

GPU programs for the Diligent desktop provider.

## Ownership

Owns GLSL vertex and fragment stages and their shared definitions.

## Local Contracts

- Use explicit stage locations and match the C++ layout for uniform blocks (std140), storage buffers (std430) and instanced vertex attributes. Diligent reflects resource names from SPIR-V.
- Use column vectors and zero-to-one clip depth. Invert clip Y for upward rows in world, mirror and shadow passes. The overlay resolves native-scale main images by integer texel coordinates and scaled world images using normalized, Y-flipped linear sampling before top-left UI. Optional spatial edge smoothing resolves the world with contrast-gated directional samples before UI. The FSR 1 wrapper uses the pinned upstream EASU and RCAS routines, writes the upward world image into a top-left intermediate, then sharpens before UI. Keep mirror panel reversal independent of render-target orientation.
- Direct surface transforms occupy the trailing 32 mat4 slots of Params with base instance zero. For indirect surfaces, the low OPENBUS_PACKET_BITS of gl_InstanceIndex address the packet and the high bits select albedo. Use the shared packets.glsl definitions in both stages. Shadow records retain plain indices. Subtract the camera origin with precise evaluation before transforming local vertices. Keep the comparison sampler separate from the nonuniform texture array and align slots with indirect.hpp.
- Overlay instances preserve item order and top-left pixel coordinates. The minimap tile uses a rotated normalized UV basis and linear filtering. Keep glyphs and generated images independent of world texture mipmaps.
- Indexed UI uses a normalized RGBA8 vertex tint. Sample the font atlas in display space and convert linear mirror previews to display space exactly once.
- Match alpha testing, UV addressing and coverage between the surface and shadow passes.
- Motion stages use unjittered current and previous transforms and a previous vertex stream where topology is stable, rasterized with current jitter into top-left rows. Pack current-to-previous pixel displacement, device depth and validity; the temporal input stage flips primary color once, marks effects reactive and emits the separate NGX invalid-motion sentinel.

## Work Guidance

- Preserve the reference lighting, atmosphere and overlay equations when changing resource layouts.

## Verification

- `cmake --build --preset desktop --target display-test`
- `ctest --preset desktop -R "^display(-direct)?$"`

## Child DOX Index

- [fsr1/AGENTS.md](fsr1/AGENTS.md) covers the pinned AMD FSR 1 shader source and license.
