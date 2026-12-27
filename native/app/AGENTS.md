# Purpose

Session orchestration, command line, menus, saves and telemetry.

## Ownership

Owns native/app/ and its unlisted descendants.

## Local Contracts

Keep simulation ticks independent of render time. Document option defaults in help and preserve old journey readers.

- Mirror settings expose maximum resolution, projected-size adaptation, frame interval, absolute FPS cap and optional staggering. Ignore vehicle mirror visibility radii and include secondary camera frusta when assembling visible scenery and traffic. Stabilize smaller resolution requests before reallocating. Persist live display and mipmap settings in preferences.

- Interactive startup menus own content, selection and driver/preferences state before creating a Journey. Defer vehicle previews and service catalogues until selection pages require them. Keep menu controls usable without a Session. Explicit finite captures, benchmarks and resumed sessions preserve their scene diagnostics.
- Wait for SDL events in static menus, redraw after visible changes and release wheel feedback while frozen. Cache frozen scene backgrounds only while the drawable and scene state are valid. Skip spatial audio preparation while paused and restore normal updates on resume.

## Work Guidance

- Use native/platform/ for file locks, user folders, clocks and arguments. Preserve save formats and safe publication.

## Verification

- `ctest --preset desktop -R "host|benchmark|save-slots"`

## Child DOX Index

None.
