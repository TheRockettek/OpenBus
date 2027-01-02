# Purpose

C++23-compatible simulator, content readers and tools, built in C++26 mode when available.

## Ownership

Owns native/ and its unlisted descendants.

## Local Contracts

Keep library code usable without a display. Preserve file layouts, units and diagnostic context. Resolve existing content and sibling-file references through platform canonical paths before validating directory containment.

- A successful `Surface` query carries elevation, normal and a source tag. Use Terrain for a grid, Road for a triangle, Edge for a seam fallback and Other for unclassified providers. The tag is diagnostic and does not influence surface selection.

- Resolve the complete native content path first on both platforms, checking the canonical target against the installation root. Fall back to component-wise case matching when the native lookup misses. Keep timetable basenames and content-selection labels UTF-8 across filesystem boundaries.

- `log.hpp` provides a synchronized severity-filtered diagnostic sink for console and optional file records. Keep structured diagnostic messages separate from machine-readable stdout, and avoid logging within high-frequency rendering and simulation loops.

- TerrainMap carries immutable project tile layouts by ordinal. Keep the shared text reader and diagnostics equivalent for in-memory and installed layouts.

## Work Guidance

- Use the `openbus` C++ namespace for project APIs.
- Material bindings distinguish the script-selected albedo and light map texture channels.
- `scene.hpp` owns render-only `MeshLods` with thread-safe one-time generation and immutable shared variants. Keep the underlying mesh unchanged for simulation and authored geometry consumers.
- Document function contracts for non-obvious work, particularly ownership, ordering, coordinate conventions and hot paths. Explain the reason for an optimization near its implementation.
- Installed script compatibility retains reverse-linked conditional and shared-suffix behavior. Report ignored unmatched closing tags with their block name and report linked suffix entries without altering their execution.
- Keep script execution and run boundaries visible in focused traces. Aggregate individual VM operations and stack manipulation into those scopes.
- Numeric instruction indices are lookup hints. Compare the complete variable name on every indexed hit. Preserve implicit zero insertion and callbacks, invalidate borrowed nodes on erasure or replacement, and give copied machines independent storage.
- A paired numeric load and binary operation must follow the linked successor, charge both instructions separately and preserve all eight stack slots, signed zero and source diagnostics at the budget boundary.

## Verification

- `ctest --preset desktop`

## Child DOX Index

- [app/AGENTS.md](app/AGENTS.md) covers Session orchestration, command line, menus, saves and telemetry.
- [render/AGENTS.md](render/AGENTS.md) covers Renderer contract, Diligent desktop provider and capture.
- [world/AGENTS.md](world/AGENTS.md) covers Tiles, splines, surfaces, Chrono and local traffic.
- [vehicle/AGENTS.md](vehicle/AGENTS.md) covers Vehicle physics, cab, script feedback and articulation.
- [assets/AGENTS.md](assets/AGENTS.md) covers Meshes, textures, fonts, animation and visual substitutes.
- [audio/AGENTS.md](audio/AGENTS.md) covers Sound graph, mixing and spatial audio.
- [editor/AGENTS.md](editor/AGENTS.md) covers terrain, scenery, spline networks, OBMap and map export.
- [timetable/AGENTS.md](timetable/AGENTS.md) covers Timetable authoring and interchange.
- [passengers/AGENTS.md](passengers/AGENTS.md) covers Passenger demand, boarding and cabin paths.
- [navigation/AGENTS.md](navigation/AGENTS.md) covers Service route discovery and automatic driving.
- [ticketing/AGENTS.md](ticketing/AGENTS.md) covers Fare products, tender and change.
- [situation/AGENTS.md](situation/AGENTS.md) covers Installed situation records and initial state.
- [input/AGENTS.md](input/AGENTS.md) covers Input mapping and device calibration.
- [driver/AGENTS.md](driver/AGENTS.md) covers Driver identity, logbook and saved records.
- [tutorial/AGENTS.md](tutorial/AGENTS.md) covers Tutorial course reader and progress.
- [platform/AGENTS.md](platform/AGENTS.md) covers operating-system services, frame worker placement, native window handles and portable file operations.
