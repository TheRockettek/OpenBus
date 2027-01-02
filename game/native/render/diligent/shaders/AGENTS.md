# Purpose

GPU programs for the Diligent desktop provider.

## Ownership

Owns GLSL vertex, fragment and compute stages and their shared definitions.

## Local Contracts

- Keep camera grading, aperture and motion taps in the top-left post pass. Match the 15 vec4 parameters in resolve_post and preserve the default disabled gain sentinel. Apply cloud scale and opacity to both procedural and textured skies.

- Use explicit stage locations and match the C++ layout for uniform blocks (std140), storage buffers (std430) and instanced vertex attributes. Diligent reflects resource names from SPIR-V.
- Use column vectors and zero-to-one clip depth. Invert clip Y for upward rows in world, mirror and shadow passes. The overlay resolves native-scale main images by integer texel coordinates and scaled world images using normalized, Y-flipped linear sampling before top-left UI. Optional spatial edge smoothing resolves the world with contrast-gated directional samples before UI. The FSR 1 wrapper uses the pinned upstream EASU and RCAS routines, writes the upward world image into a top-left intermediate, then sharpens before UI. Keep mirror panel reversal independent of render-target orientation. Invert the Panini lens using the primary horizontal tangent, distance, edge fit and vertical squeeze, after any world reconstruction. Apply source orientation exactly once; keep overlay items and motion-vector diagnostics rectilinear.
- Direct surface transforms occupy the trailing 32 mat4 slots of Params with base instance zero. For indirect surfaces, the low OPENBUS_PACKET_BITS of gl_InstanceIndex address the packet and the high bits select albedo. Use the shared packets.glsl definitions in both stages. Shadow records retain plain indices. Subtract the camera origin with precise evaluation before transforming local vertices. Keep the comparison sampler separate from the nonuniform texture array and align slots with indirect.hpp.
- Overlay instances preserve item order and top-left pixel coordinates. The minimap tile uses an aspect-correct rotated UV basis and linear filtering. Keep glyphs and generated images independent of world texture mipmaps.
- Indexed UI uses a normalized RGBA8 vertex tint. Sample the font atlas in display space and convert linear mirror previews to display space exactly once.
- Match authored alpha testing, UV addressing and material coverage between the surface and shadow passes.
- Apply the shared 8x8 ordered size-fade coverage before material alpha tests in surface and motion/depth shaders. Map motion's top-left rows to the upward colour rows, invalidate partially covered motion samples and keep the original shadow caster coverage. Full coverage skips the pattern.
- Guard enhancement-only shader math with OPENBUS_ENHANCED and compile separate program variants. Keep Vanilla equations free of enhancement branches.
- Enhanced ground wetness uses authored rain and road wetness, atmospheric scattering uses molecular and aerosol phase terms, and height fog integrates exponential density along the camera ray. Enhanced snow varies flake size and trajectory. Zero strengths preserve the authored equations.
- HDR resolve decodes extended display radiance to linear light, diffuses highlights at the selected threshold and radius, applies adapted exposure and a filmic tone curve when enabled. Native overlays remain in display space.
- Cascaded shadow sampling addresses the far and near atlas tiles with a transition wholly inside the near coverage. Vanilla retains the single-map PCF.
- Screen-space effects reconstruct view positions and normals from top-left depth, sample nearby geometry for occlusion and diffuse bounce, trace ground reflection rays and reproject clamped valid TAA history. Meter exposure from a fixed log-luminance sample grid. SMAA wrappers call the reference SMAA 1x stages at texel centres using linear lookup textures.
- Motion stages use unjittered current and previous transforms and a previous vertex stream where topology is stable, rasterized with current jitter into top-left rows. Pack current-to-previous pixel displacement, device depth and validity; the temporal input stage flips primary color once, marks effects reactive and emits the separate NGX invalid-motion sentinel.

- draw.comp expands packed 24-bit index counts and 8-bit instance counts, first index, base vertex and first instance to five Vulkan words. Pad storage to 64 threads per group and submit only live commands. For retained albedo-only scenery, maps[8..13] stores the local box, maps[14] the section length and maps[15] its validity. Reject only single instances with matching lengths wholly beyond a side plane. Keep all other commands.

- For road vehicle surfaces, keep authored environment reflections subtle and bounded at grazing angles so paint colour dominates. The vehicle bit in surface layers leaves scenery reflection equations intact.

## Work Guidance

- Cap diffuse irradiance on generated text at unity before combining the existing backlight, material emission and night layers.

- Preserve the reference lighting, atmosphere and overlay equations when changing resource layouts.

## Verification

- `cmake --build --preset desktop --target display-test`
- `ctest --preset desktop -R "^display(-direct)?$"`

## Child DOX Index

- [smaa/AGENTS.md](smaa/AGENTS.md) covers the pinned SMAA source, lookup textures and license.
- [fsr1/AGENTS.md](fsr1/AGENTS.md) covers the pinned AMD FSR 1 shader source and license.
