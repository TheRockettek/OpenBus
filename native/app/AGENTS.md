# Purpose

Session orchestration, command line, menus, saves and telemetry.

## Ownership

Owns native/app/ and its unlisted descendants.

## Local Contracts

Keep simulation ticks independent of render time. Document option defaults in help and preserve old journey readers.

## Work Guidance

- Use native/platform/ for file locks, user folders, clocks and arguments. Preserve save formats and safe publication.

## Verification

- `ctest --preset desktop -R "host|benchmark|save-slots"`

## Child DOX Index

None.
