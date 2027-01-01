# Purpose

Service route discovery and automatic driving.

## Ownership

Owns native/navigation/ and its unlisted descendants.

## Local Contracts

Preserve service day, direction and stop identity. Validate guide continuity and route completion. Automatic departure waits for accepted passenger entrance crossings and alighting to finish before closing the doors.

- Align the automatic driver with the authored passenger berth lane before its front door reaches the station. Confirm longitudinal, lateral and heading alignment before automatically opening the doors. Preserve curved approaches and obstacle clearance while braking at the authored station.
- Constrain guide projections to the requested distance window. Test the chosen civilian lane arc and elevation for crossing forecasts. Reserve distance for service brake response and retain emergency braking when a signal or obstruction requires it.

- Use authored rear-door controls when passenger departures require a rear exit. Clear the front request retry timer once the front door opens past 25% so it cannot delay a separate rear request. Hold the automatic service until accepted crossings finish and close both door groups before leaving.
- Secure the parking brake before requesting front or rear door opening and closure when the authored controller requires it. Report the brake and rear-opening stages while waiting for an available exit.
- Before AUTO selects Drive on any automatic gearbox, stop below 0.05 m/s on full service braking and confirm the parking brake is applied. Hold full pedal through selector engagement and parking brake release. Leave manual clutch and lever control independent.

- When AUTO takes control with doors already open away from a passenger call, close the doors before releasing the parking brake. Wait for moving door leaves to finish before retrying a close command. Account for the front entrance when evaluating the authored stopping radius on a long vehicle. Follow authored lane speeds with sufficient braking preview at higher speeds and compensate uphill throttle for road pitch.

- AUTO initializes the selected timetable and HOF sign when taking control. AUTO selects supported climate controls using cabin temperature and humidity and adjusts wipers for current precipitation.
- When automatic heating assistance is enabled, the session owns heater, temperature, fan and air-conditioning decisions. AUTO retains wiper and defrost control.
- Keep predictive AUTO clearance opt-in for slow forward turns with rigid buses. Use the actual steering rate, pivot and recent guide demand. Accept only a bounded bias that clears the predicted front corner and traffic check. Retain Vanilla steering in the absence of a clear alternative. Leave manual driving, braking and stop identity unchanged.

## Work Guidance

## Verification

- `ctest --preset desktop -R "catalog"`
- Compare the five Berlin services and both fixed-camera clearance turns with `tests/quality/run.py`. Verify installed replay across a steering correction.

## Child DOX Index

None.
