# Purpose

Offline documentation, analysis, packaging and profiling utilities.

## Ownership

Owns tools/ and its unlisted descendants.

## Local Contracts

Resolve inputs from explicit paths. Keep generated outputs separate from original material.

## Work Guidance

- `settings_preview.py` captures matched offline Grundorf views using the desktop executable. Keep the generated comparison gallery and PNGs in a new local output folder under ignored build output, outside the installation.
- `export_vectors.py` uses a built OpenBus executable for map discovery and guarded exports. Default to two concurrent exports under `build/vectors/`, keep going after individual failures and return nonzero on partial or failed maps. Never publish exports automatically.

- `metar_stations.py` filters a supplied station CSV against the NOAA directory modification dates for the previous 30 days. Refresh the compiled catalogue and document its validation date together.

- Include the synthetic `tests/quality/overlay.omsp`, `tests/quality/snow-braking.drive`, `tests/quality/berlin-junction.drive` and `tests/world/porto108.drive` in the explicit source fixture inventory. Keep user profiles and local driving captures private.

- Include native CMake helpers, Vulkan GLSL vertex, fragment and compute stages and shared includes, pinned SMAA source and lookup data, and root build launchers in the rebuildable source inventory. Decode the upstream Latin-1 SMAA shader only for the manual viewer; preserve its bytes in archives.
- tools/package_windows.py reads Windows x64 imports with GNU or LLVM objdump and packages runtime dependencies and notices. Include staged DiligentCore, Dear ImGui, AMD FSR 1, SMAA and meshoptimizer notices when built. Supply runtime dependency folders explicitly.

## Verification

- Run `python tools/settings_preview.py --help` and check the local gallery against installed content when available.
- `python tools/export_vectors.py --help` and the `export-vectors` CTest exercise the batch workflow.

- `python3 tools/omsi_profile.py --help`

## Child DOX Index

- [ghidra/AGENTS.md](ghidra/AGENTS.md) covers Local Ghidra export scripts.
