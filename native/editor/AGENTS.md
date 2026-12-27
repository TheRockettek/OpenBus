# Purpose

Terrain and scenery authoring.

## Ownership

Owns native/editor/ and its unlisted descendants.

## Local Contracts

Validate journal changes before publishing. Preserve undo/redo and source file identity.

## Work Guidance

- Use the shared platform lock and file publication APIs for project journals.

## Verification

- `ctest --preset desktop -R "editor"`

## Child DOX Index

None.
