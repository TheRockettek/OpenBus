# Purpose

Offline documentation, analysis, packaging and profiling utilities.

## Ownership

Owns tools/ and its unlisted descendants.

## Local Contracts

Resolve inputs from explicit paths. Keep generated outputs separate from original material.

## Work Guidance

- Include native CMake helper scripts and root build launchers in the rebuildable source inventory.
- tools/package_windows.py packages Windows runtime imports and third-party notices. Supply dependency folders explicitly.

## Verification

- `python3 tools/omsi_profile.py --help`

## Child DOX Index

- [ghidra/AGENTS.md](ghidra/AGENTS.md) covers Local Ghidra export scripts.
