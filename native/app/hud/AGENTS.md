# Purpose

Driving overlay elements, placement, template expansion and the portable layout editor.

## Ownership

Owns native/app/hud/. The parent owns journey instruments, the minimap, settings profiles and desktop input.

## Local Contracts

- Share bounds and scaling between editor and runtime. Keep nine anchors, offsets in screen pixels, 32 px default edge padding and optional mirror avoidance.
- Edit only the settings draft. Group one drag or text edit into one undo step and retain up to 64 edits. Read completed simulation values without changing the ride.
- Preserve saved elements and legacy dimensions. Append text size and alignment together only for non-default styles. Keep the common tasks accessible with a pointer and make precision shortcuts optional.
- Keep text boundaries UTF-8 safe and support token insertion at the caret. Use the same fields for sample and live text. Full preview uses live instruments when a journey is available.
- Keep direct numeric entry between the step buttons. Accept valid whole numbers on Enter or focus change, show the permitted range, and discard on Escape. Launch flags open the editor only on initial entry.

## Work Guidance

- Use matching layout geometry for pointer targets and drawing. Keep SDL out of portable UI code.

## Verification

- Run `ctest -R "hud-editor|host"`, installed controls and the `ui-hud-` visual cases, including compact and wide layouts.

## Child DOX Index

None.
