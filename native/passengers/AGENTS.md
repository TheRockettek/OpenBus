# Purpose

Passenger demand, boarding and cabin paths.

## Ownership

Owns native/passengers/ and its unlisted descendants.

## Local Contracts

Preserve stop and path identity, capacity and section-local coordinates. Track pending doorway crossings separately from interior walking to seats, so automatic services can hold doors safely.

- Board through authored front entries and discharge through authored available exits. Request exit lanes before doors open, and retain authored exit identity for accepted transfers.

## Work Guidance

## Verification

- `ctest --preset desktop -R "passengers"`

## Child DOX Index

- [actors/AGENTS.md](actors/AGENTS.md) covers Human pose, animation and skinning.
