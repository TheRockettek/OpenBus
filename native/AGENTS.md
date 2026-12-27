# Purpose

C++20 simulator, content readers and tools.

## Ownership

Owns native/ and its unlisted descendants.

## Local Contracts

Keep library code usable without a display. Preserve file layouts, units and diagnostic context.

## Work Guidance

- Use the `openbus` C++ namespace for project APIs.

## Verification

- `ctest --test-dir build --output-on-failure`

## Child DOX Index

- [app/AGENTS.md](app/AGENTS.md) covers Session orchestration, command line, menus, saves and telemetry.
- [render/AGENTS.md](render/AGENTS.md) covers Renderer contract, OpenGL backend and capture.
- [world/AGENTS.md](world/AGENTS.md) covers Tiles, splines, surfaces, Chrono and local traffic.
- [vehicle/AGENTS.md](vehicle/AGENTS.md) covers Vehicle physics, cab, script feedback and articulation.
- [assets/AGENTS.md](assets/AGENTS.md) covers Meshes, textures, fonts, animation and visual substitutes.
