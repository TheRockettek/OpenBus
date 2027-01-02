# Purpose

Terrain and scenery authoring.

## Ownership

Owns native/editor/ and its unlisted descendants.

## Local Contracts

Validate journal changes before publishing. Preserve undo/redo and source file identity.

- Use platform::utf8 and platform::path for asset browsing, commands, journal paths and UI labels. Keep native paths for file operations.
- Draw project geometry on the active tile and its available eight neighbours in active-tile coordinates. Keep selection and terrain editing local to the outlined tile. Preserve a terrain fallback for failed neighbouring layouts.

## Work Guidance

- Use the shared platform lock and file publication APIs for project journals.
- Use the shared render theme for panels and controls. Preserve map authoring colors, selection cues and navigation geometry.

## Verification

- `ctest --preset desktop -R "editor"`

## Child DOX Index

None.
