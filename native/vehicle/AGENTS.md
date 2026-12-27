# Purpose

Vehicle physics, cab, script feedback and articulation.

## Ownership

Owns native/vehicle/ and its unlisted descendants.

## Local Contracts

Keep section-local coordinates and callback stack effects explicit. Test cold and running states.

- Initialise the Road-hog123 Powerblind input to its idle value and dispatch its authored target-selection trigger. Use the ICU400 HOF display indices independently of the advertised line.

- Let automatic rear doors complete the authored closure timer and travel after release. Repeated door commands during closure must not re-latch the hold-open control.

## Work Guidance

## Verification

- `ctest --preset desktop -R vehicle`

## Child DOX Index

- [feedback/AGENTS.md](feedback/AGENTS.md) covers Steering wheel feedback.
