# Purpose

Operating-system services for the shared C++ simulator.

## Ownership

Owns native/platform/ and platform-specific filesystem, environment, process arguments and local time behavior.

## Local Contracts

Keep Windows and Linux semantics aligned for root containment, temporary files, exclusive publication, file locks and Unicode paths. Preserve the original file when validation or publication fails.

## Work Guidance

- Use wide Windows APIs for filesystem operations. Keep content and command strings UTF-8 at the engine boundary.
- Keep platform headers independent of SDL and the graphics backend.

## Verification

- `ctest --preset desktop -R platform`
- `ctest --preset windows-desktop -R platform`

## Child DOX Index

None.
