# Purpose

Input mapping and device calibration.

## Ownership

Owns native/input/ and its unlisted descendants.

## Local Contracts

Keep profile decoding independent of SDL devices. Validate bounds, direction and dead zones. Import OMSI Inputs/keyboard.cfg read-only by DirectInput physical scan code and Shift/Ctrl flags. Preserve exact chord bindings in native profiles alongside existing any-modifier bindings. Dispatch key-up to the action selected at key-down; release all held actions on focus loss. Report skipped unsupported, reserved or conflicting entries.

- `Devices::values` can exclude scancodes captured by the active camera. Keep joystick axes and release handling intact.

## Work Guidance

## Verification

- `ctest --preset desktop -R "control-profile|devices"`

## Child DOX Index

None.
