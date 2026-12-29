# Purpose

Offline documentation, analysis, packaging and profiling utilities.

## Ownership

Owns tools/ and its unlisted descendants.

## Local Contracts

Resolve inputs from explicit paths. Keep generated outputs separate from original material.

## Work Guidance

- Include native CMake helpers, Vulkan GLSL stages and shared includes, and root build launchers in the rebuildable source inventory.
- tools/package_windows.py reads Windows x64 imports with GNU or LLVM objdump and packages runtime dependencies and notices. Include staged DiligentCore, Dear ImGui and AMD FSR 1 notices when built. Supply runtime dependency folders explicitly.

## Verification

- `python3 tools/omsi_profile.py --help`

## Child DOX Index

- [ghidra/AGENTS.md](ghidra/AGENTS.md) covers Local Ghidra export scripts.
