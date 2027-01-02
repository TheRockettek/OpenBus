# Purpose

Vehicle physics, cab, script feedback and articulation.

## Ownership

Owns native/vehicle/ and its unlisted descendants.

## Local Contracts

Keep section-local coordinates and callback stack effects explicit. Test cold and running states.

- Share the normalized steering rate between fixed-tick dynamics and the navigation preview. Dynamics owns the actual steering state.

- Publish wheel contacts from the last complete survey in script axle order, left then right, with patch coordinates, support, raw travel, load and slip. Clear the view on a missing survey. Preserve head and attached body identities.
- Tyre response, suspension response and passenger balance are independent 0–100 percentages, default zero. Retain the Vanilla grip and spring path at zero. Interpolate spring input only between consecutive surfaces and clear history after placement or loss of contact.
- `payload.cpp` owns the 75 kg rider mass, section reactions and local first moments. Keep gross mass independent of rider position. Use centred weights if the cabin is absent, incomplete or cannot be supported. Verify both static and dynamic equilibrium.

- Driving assists use the latched indicator and hazard switch state, and authored passenger light and window controls. Pulse supported switches only when the requested state differs, in deterministic order; unsupported controls remain untouched.

- Initialise the Road-hog123 Powerblind input to its idle value and dispatch its authored target-selection trigger. Use the ICU400 HOF display indices independently of the advertised line.

- Let automatic rear doors complete the authored closure timer and travel after release. Repeated door commands during closure must not re-latch the hold-open control.
- Detect parking and auxiliary handbrake requirements from direct opening controls and frame-derived door permissions independently for front and rear doors. Engage and release authored station-brake and rear-door permission switches for direct door buttons that require them.
- Preserve authored door sequences for split opening and closing buttons, kneeling controls sharing the rear-door trigger name, timed button holds, and all-door closure preceded by the warning bell.
- New app journeys run authored player frames at 60 Hz using integer phase scheduling over the authoritative 50 Hz motion clock. Supply a 1/60 s timegap and distinct monotonic script timestamps. Preserve the legacy 50 Hz and optional 25 Hz rates, hold startup at 50 Hz, and retain passenger input until script consumption. Release script-latched controls after an executed frame. Native motion and controls remain at 50 Hz.

- For paused time advances retain the unwrapped timetable clock across midnight. Replacing a completed trip resets the timetable cursor and service boundaries while preserving the live vehicle and refreshing its signs.
- Resolve encoded HOF line and suffix codes for alphanumeric services, preserving legacy plain numeric route codes. Keep onboard timetable callbacks relative to each trip’s explicit first and last stops, including distinct terminal transfers.

- Refresh the stock matrix's side and plug-in running boards with its authored scheduled-target trigger when it calls the board-selection macro. Preserve the player electrical master and battery values across that trigger.

- Dispatch the MMC rotary headlight switch through its authored upward and downward triggers, traversing the parking-light detent for the common headlight toggle.

## Work Guidance

- Enable the numeric local index for the long-lived player machine. Keep the public read-only script variables and execution order identical to unindexed machines.

## Verification

- `ctest --preset desktop -R "vehicle|passengers"`

## Child DOX Index

- [feedback/AGENTS.md](feedback/AGENTS.md) covers Steering wheel feedback.
