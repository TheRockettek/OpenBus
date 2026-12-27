# Purpose

Renderer contract, OpenGL backend and capture.

## Ownership

Owns native/render/ and its unlisted descendants.

## Local Contracts

Keep frame plans free of backend handles. Compare affected layers with fixed cameras and review timing alongside draw counts.

## Work Guidance

- Keep Windows and Linux context creation in the current backend. Use explicit platform-specific visual baselines.

## Verification

- `ctest --preset desktop -R "render-|sky|display"`

## Child DOX Index

None.
