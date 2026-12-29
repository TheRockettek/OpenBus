# Purpose

Vehicle physics, cab, script feedback and articulation.

## Ownership

Owns native/vehicle/ and its unlisted descendants.

## Local Contracts

Keep section-local coordinates and callback stack effects explicit. Test cold and running states.

- Initialise the Road-hog123 Powerblind input to its idle value and dispatch its authored target-selection trigger. Use the ICU400 HOF display indices independently of the advertised line.

- Let automatic rear doors complete the authored closure timer and travel after release. Repeated door commands during closure must not re-latch the hold-open control.
- New app journeys run authored player frames at 60 Hz using integer phase scheduling over the authoritative 50 Hz motion clock. Supply a 1/60 s timegap and distinct monotonic script timestamps. Preserve the legacy 50 Hz and optional 25 Hz rates, hold startup at 50 Hz, and retain passenger input until script consumption. Release script-latched controls after an executed frame. Native motion and controls remain at 50 Hz.

- Resolve encoded HOF line and suffix codes for alphanumeric services, preserving legacy plain numeric route codes. Keep onboard timetable callbacks relative to each trip’s explicit first and last stops, including distinct terminal transfers.

- Refresh the stock matrix's side and plug-in running boards with its authored scheduled-target trigger when it calls the board-selection macro. Preserve the player electrical master and battery values across that trigger.

## Work Guidance

- Enable the numeric local index for the long-lived player machine. Keep the public read-only script variables and execution order identical to unindexed machines.

## Verification

- `ctest --preset desktop -R vehicle`

## Child DOX Index

- [feedback/AGENTS.md](feedback/AGENTS.md) covers Steering wheel feedback.
