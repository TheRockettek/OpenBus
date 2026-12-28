# Purpose

GPU programs for the Diligent desktop provider.

## Ownership

Owns GLSL vertex and fragment stages and their shared definitions.

## Local Contracts

- Use explicit stage locations and std140 blocks matching the C++ constants. Diligent reflects resource names from SPIR-V.
- Use column vectors and zero-to-one clip depth. Invert clip Y for upward rows in world, mirror and shadow passes. The overlay resolves the main image by integer texel coordinates before top-left UI. Keep mirror panel reversal independent of render-target orientation.
- Surface transforms occupy the trailing eight mat4 slots of Params. Index by gl_InstanceIndex with base instance zero. Keep the capacity and offsets aligned with constants.hpp.
- Match alpha testing, UV addressing and coverage between the surface and shadow passes.

## Work Guidance

- Preserve the reference lighting, atmosphere and overlay equations when changing resource layouts.

## Verification

- `cmake --build --preset desktop --target display-test`
- `ctest --preset desktop -R "^display$"`

## Child DOX Index

None.
