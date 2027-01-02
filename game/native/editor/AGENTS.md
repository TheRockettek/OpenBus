# Purpose

Terrain, scenery and road network authoring, OBMap projects and OMSI map export.

## Ownership

Owns native/editor/ and its unlisted descendants.

## Local Contracts

Validate journal changes before publishing. Preserve undo/redo and source file identity.

- Use platform::utf8 and platform::path for asset browsing, commands, journal paths and UI labels. Keep native paths for file operations.
- Draw project geometry on the active tile and its available eight neighbours in active-tile coordinates. Keep selection and terrain editing local to the outlined tile. Preserve a terrain fallback for failed neighbouring layouts.
- Ctrl + left-click takes priority over viewport tools. Preview the destination coordinates, switch on the closest neighbouring terrain or create one vacant neighbour at the focus elevation as a single undoable step. Preserve camera angles and zoom. Keep panels and modals in control of their own clicks.

- The scenery browser lists installed SCO models recursively below the chosen folder. Keep folder and model scrolling independent. Count resolved placements from the active project, including additions and hides. Scan the map on demand with a private loader, publish completed counts by workspace revision and report skipped tiles.
- Treat eligible road and path models as new visual props only. Persist them as `prop` records and recheck the definition on replay. Preserve installed road, helper and service-site restrictions. Prop copies must never publish drivable surfaces, paths, signals or collision bodies.

- Store primary available tile layouts and reversible changes in `.obmap`. Keep legacy journals readable. Preserve tile order, spline ordinals, path rules and unknown sections on reshape.
- Roads mode places SLI splines and functional fixed surface junctions through the world loader. Match motor lane direction, position and elevation in tile-local coordinates. Keep reciprocal link changes in the same undo step. Explicit lane joins must fail if no compatible endpoint is in range.
- Preview endpoint and midpoint drags without changing the workspace. Keep the opposite endpoint fixed, allow cancellation and commit once on release. Generate three- or four-arm junctions in one step with editable asphalt and directed motor lane splines respecting the driving side. Optional junction levelling updates shared terrain vertices within the same undo step.
- Optimisation previews exact duplicate fixed scenery before applying reversible project hides. Preserve installed files and exclude functional or linked placements.
- Roads > Lanes uses the civilian traffic graph for selectable directed motor lanes and compatible exits, including neighbouring tiles and repaired seams. Keep the unfiltered geometry cached through lane-only edits. Make direction-specific turn choices, speed, priority and closure changes reversible and persistent. Refuse OMSI baking while custom rules are active.
- Draw link previews two tangent arcs between open motor lanes on one tile. Check road support before committing both invisible splines and any incoming turn update together. Keep the splines bakeable independently of traffic rules.
- Bake only into a new directory outside installed content. Validate exported layouts and grids before publication. Reject unsupported active edits, linked map entries and unrepresentable text.

## Work Guidance

- Use the shared platform lock and file publication APIs for project journals.
- Use the shared render theme for panels and controls. Preserve map authoring colors, selection cues and navigation geometry.

## Verification

- `ctest --preset desktop -R "editor"`

## Child DOX Index

None.
