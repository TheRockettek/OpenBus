# Purpose

Synthetic and installed-content regression tests.

## Ownership

Owns tests/ and its unlisted descendants.

## Local Contracts

Keep default CTest offline with synthetic fixtures. Gate installation tests on explicit local content. Use temporary output directories.

## Work Guidance

## Verification

- `ctest --preset desktop --output-on-failure`

## Child DOX Index

- [quality/AGENTS.md](quality/AGENTS.md) covers Scenario data, visual comparisons, stress runs and mutation checks.
