# Purpose

Service route discovery and automatic driving.

## Ownership

Owns native/navigation/ and its unlisted descendants.

## Local Contracts

Preserve service day, direction and stop identity. Validate guide continuity and route completion. Automatic departure waits for accepted passenger entrance crossings and alighting to finish before closing the doors.

- Align the automatic driver with the authored passenger berth lane before its front door reaches the station. Preserve curved approaches and obstacle clearance while braking at the authored station.

- Use authored rear-door controls when passenger departures require a rear exit. Hold the automatic service until accepted crossings finish and close both door groups before leaving.

## Work Guidance

## Verification

- `ctest --preset desktop -R "catalog"`

## Child DOX Index

None.
