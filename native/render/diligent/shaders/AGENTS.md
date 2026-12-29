# Purpose

GPU programs for the Diligent desktop provider.

## Ownership

Owns GLSL vertex and fragment stages and their shared definitions.

## Local Contracts

- Use explicit stage locations and match the C++ layout for uniform blocks (std140), storage buffers (std430) and instanced vertex attributes. Diligent reflects resource names from SPIR-V.
- Use column vectors and zero-to-one clip depth. Invert clip Y for upward rows in world, mirror and shadow passes. The overlay resolves the main image by integer texel coordinates before top-left UI. Keep mirror panel reversal independent of render-target orientation.
- Direct surface transforms occupy the trailing 32 mat4 slots of Params with base instance zero. For indirect surfaces, the low OPENBUS_PACKET_BITS of gl_InstanceIndex address the packet and the high bits select albedo. Use the shared packets.glsl definitions in both stages. Shadow records retain plain indices. Subtract the camera origin with precise evaluation before transforming local vertices. Keep the comparison sampler separate from the nonuniform texture array and align slots with indirect.hpp.
- Overlay instances preserve item order and top-left pixel coordinates. The minimap tile uses a rotated normalized UV basis and linear filtering. Keep glyphs and generated images independent of world texture mipmaps.
- Indexed UI uses a normalized RGBA8 vertex tint. Sample the font atlas in display space and convert linear mirror previews to display space exactly once.
- Match alpha testing, UV addressing and coverage between the surface and shadow passes.

## Work Guidance

- Preserve the reference lighting, atmosphere and overlay equations when changing resource layouts.

## Verification

- `cmake --build --preset desktop --target display-test`
- `ctest --preset desktop -R "^display(-direct)?$"`

## Child DOX Index

None.
