# Purpose

Offline documentation, analysis, packaging and profiling utilities.

## Ownership

Owns tools/ and its unlisted descendants.

## Local Contracts

Resolve inputs from explicit paths. Keep generated outputs separate from original material.

## Work Guidance

- Include native CMake helpers, Vulkan GLSL stages and shared includes, and root build launchers in the rebuildable source inventory.
- tools/package_windows.py packages Windows runtime imports and third-party notices. Include the staged DiligentCore notices for the built-in provider. Supply runtime dependency folders explicitly.

## Verification

- `python3 tools/omsi_profile.py --help`

## Child DOX Index

- [ghidra/AGENTS.md](ghidra/AGENTS.md) covers Local Ghidra export scripts.
