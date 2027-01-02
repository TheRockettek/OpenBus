# Purpose

Terrain and scenery authoring.

## Ownership

Owns native/editor/ and its unlisted descendants.

## Local Contracts

Validate journal changes before publishing. Preserve undo/redo and source file identity.

- Use platform::utf8 and platform::path for asset browsing, commands, journal paths and UI labels. Keep native paths for file operations.
- Draw project geometry on the active tile and its available eight neighbours in active-tile coordinates. Keep selection and terrain editing local to the outlined tile. Preserve a terrain fallback for failed neighbouring layouts.
- Ctrl + left-click takes priority over viewport tools. Preview the destination coordinates, switch on the closest neighbouring terrain or create one vacant neighbour at the focus elevation as a single undoable step. Preserve camera angles and zoom. Keep panels and modals in control of their own clicks.

- The scenery browser lists installed SCO models recursively below the chosen folder. Keep folder and model scrolling independent. Count resolved placements from the active project, including additions and hides. Scan the map on demand with a private loader, publish completed counts by workspace revision and report skipped tiles.
- Treat eligible road and path models as new visual props only. Persist them as `prop` records and recheck the definition on replay. Preserve installed road, helper and service-site restrictions. Prop copies must never publish drivable surfaces, paths, signals or collision bodies.

## Work Guidance

- Use the shared platform lock and file publication APIs for project journals.
- Use the shared render theme for panels and controls. Preserve map authoring colors, selection cues and navigation geometry.

## Verification

- `ctest --preset desktop -R "editor"`

## Child DOX Index

None.
