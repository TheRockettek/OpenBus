# Purpose

Scenario data, visual comparisons, stress runs and mutation checks.

## Ownership

Owns tests/quality/ and its unlisted descendants.

## Local Contracts

Follow README.md here. Baselines are immutable. Keep actual images, mutants and measurements in private output.

## Work Guidance

- Use separate immutable capture references for each operating system, graphics driver and renderer.

- Maintain scenario IDs and expected values in the JSON manifests.
- Capture with an explicit executable and content root. Review image differences before creating a new baseline.
- Count mutation compilation failures separately from killed mutants. Compare benchmark timings only with matching workloads.

## Verification

- `ctest --preset desktop -R quality-data --output-on-failure`
- Follow README.md for installed-content visual, mutation and stress checks.

## Child DOX Index

None.
