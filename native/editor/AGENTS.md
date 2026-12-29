# Purpose

Terrain and scenery authoring.

## Ownership

Owns native/editor/ and its unlisted descendants.

## Local Contracts

Validate journal changes before publishing. Preserve undo/redo and source file identity.

## Work Guidance

- Use the shared platform lock and file publication APIs for project journals.
- Use the shared render theme for panels and controls. Preserve map authoring colors, selection cues and navigation geometry.

## Verification

- `ctest --preset desktop -R "editor"`

## Child DOX Index

None.
