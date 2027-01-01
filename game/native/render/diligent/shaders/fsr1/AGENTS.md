# Purpose

Pinned AMD FidelityFX Super Resolution 1 shader implementation.

## Ownership

Owns the unmodified MIT-licensed source headers and notice from GPUOpen FSR v1.0.2, commit a21ffb8f6c13233ba336352bdff293894c706575. The `.glsl` suffix keeps these exact source bytes in the native source inventory.

## Local Contracts

- Keep the AMD copyright and MIT notice. Upgrade only to a specific verified upstream revision and compare the shipped headers byte-for-byte.
- The OpenBus wrapper and passes live in the parent shader/provider directories. Do not edit the upstream algorithm in place.

## Work Guidance

## Verification

- `ctest --preset windows-clang-desktop -R "^display(-direct)?$"`

## Child DOX Index

None.
