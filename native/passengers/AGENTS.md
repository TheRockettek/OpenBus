# Purpose

Passenger demand, boarding and cabin paths.

## Ownership

Owns native/passengers/ and its unlisted descendants.

## Local Contracts

Preserve stop and path identity, capacity and section-local coordinates. Track pending doorway crossings separately from interior walking to seats, so automatic services can hold doors safely.

- Board through authored front entries and discharge through authored available exits. Wait for the visible lead passenger to approach the doorway and the staged rider to reach the fare point before committing admission. Allow the preceding rider to clear that position. Stage the first six riders of large waiting crowds near an open entrance while retaining authored resting positions when the doors are closed. Respect declared exit-open signals for live transfers, request the selected exit while an alighting passenger is still approaching it, and retain authored exit identity for accepted transfers.

## Work Guidance

## Verification

- `ctest --preset desktop -R "passengers"`

## Child DOX Index

- [actors/AGENTS.md](actors/AGENTS.md) covers Human pose, animation and skinning.
