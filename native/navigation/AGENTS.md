# Purpose

Service route discovery and automatic driving.

## Ownership

Owns native/navigation/ and its unlisted descendants.

## Local Contracts

Preserve service day, direction and stop identity. Validate guide continuity and route completion. Automatic departure waits for accepted passenger entrance crossings and alighting to finish before closing the doors.

- Align the automatic driver with the authored passenger berth lane before its front door reaches the station. Confirm longitudinal, lateral and heading alignment before automatically opening the doors. Preserve curved approaches and obstacle clearance while braking at the authored station.
- Constrain guide projections to the requested distance window. Test the chosen civilian lane arc and elevation for crossing forecasts. Reserve distance for service brake response and retain emergency braking when a signal or obstruction requires it.

- Use authored rear-door controls when passenger departures require a rear exit. Hold the automatic service until accepted crossings finish and close both door groups before leaving.

- AUTO initializes the selected timetable and HOF sign when taking control. AUTO selects supported climate controls using cabin temperature and humidity and adjusts wipers for current precipitation.

## Work Guidance

## Verification

- `ctest --preset desktop -R "catalog"`

## Child DOX Index

None.
