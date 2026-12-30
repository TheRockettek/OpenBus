# Native bus simulation

The C++23 library **omsi_vehicle** owns a player bus. It loads the selected installation's vehicle specification and original script files, runs the native stack machine, drives wheels over a supplied road surface, and exposes the resulting state to the application. The public header is [vehicle.hpp](../native/vehicle/vehicle.hpp). The library has no dependency on a window system, a graphics API, an audio device, Windows libraries, or an external process.

The stock MAN SD202 D92 and SD200 SD77, low-floor MAN NL202 EN92 and articulated NG272 GN92 provide repeatable powertrain and service tests. Van Hool AG280s from 1979 and 1981 exercise a second articulated design. The VHA32598 and VHA52501 each add a second joint and a third body. The most detailed control and service checks use the D92 and Grundorf. Independent tests use original constant-torque, manual and articulated fixtures in [tests/vehicle](../tests/vehicle). Installed vehicles, maps, fonts, skins, sounds and script files remain in the user's installation.

## Driving the bus

See [script compatibility](compatibility.md) for loader policies and the complete installed-fleet diagnostic. The default warm start turns on the electrical system, precharges the known MAN pneumatic circuits, and operates the starter through the installed scripts. The engine is running in Neutral with the parking brake applied. Select Drive, release the parking brake, pause briefly for engagement, and apply the accelerator. A torque converter can cause idle creep. Brake to a standstill before selecting Reverse. The selector and the gear actually transmitting torque have separate state fields.

Closing the front doors can take several seconds. The rear door uses the stopped-bus brake, the passenger request and the installed automatic closing timer. The reported door positions are fractions of travel. A switch event can succeed while the door is still moving. The native controller releases its stop brake switch only when the requested leaves are closed. The model may keep the brake applied briefly after that switch changes. A door opened with a raw model trigger can have a separate switch that the user must also release.

Cold start keeps the initial bus script's fuel and pneumatic state. Select Neutral and command StartEngine once. Allow about four seconds for the D92. Some electronic dashboards need over 12 seconds to finish pre-start tests. The script can reject the starter if the vehicle is in gear, its electrical supply is unavailable, or the starter is still active. The pressure gauges and compressor are part of the simulation. Low pressure can delay parking brake release and shutdown operation.

### Control interface

These are application actions. The desktop layer decides which keys, buttons or axes generate each action. Continuous controls go to `Bus::step` each update. Send a discrete `command` on a press or release. Repeating toggle commands every rendered frame will oscillate the switches.

| Input | Range or action | Effect |
| --- | --- | --- |
| `Controls::throttle` | 0 to 1 | Driver accelerator pedal |
| `Controls::brake` | 0 to 1 | Service brake pedal, including the script's dead zone and air pressure response |
| `Controls::steer` | −1 to +1 | Desired left to right steering lock. Zero returns toward centre |
| `Controls::clutch` | 0 to 1 | Clutch depression if the selected script uses it |
| `set_gear` | `Neutral`, `Drive` or `Reverse` | Operates automatic selection, passing through Neutral for direction changes. On manuals these choices request 0, 1 and −1 |
| `shift` | Integer −1 through 6 | Select a latched manual gear through the installed lever triggers. Unsupported positions fail |
| `trigger("vehicle_range_N")` | One press for N = 1, 2 or 3 | Select a fitted automatic forward range. Request Drive again to remove the limit |
| `trigger("vehicle_retarder")` | One press | Toggle direct retardation, or request the installed lever's initial position |
| `trigger("vehicle_retarder_more")`, `trigger("vehicle_retarder_less")` | One press per step | Move a lever by one accepted position. The script can impose its own repeat delay |
| `trigger("vehicle_kneel_down")`, `trigger("vehicle_kneel_up")` | One press per direction | Operate the fitted air-suspension rocker. The host releases a held rocker automatically |
| `StartEngine`, `StopEngine` | One request per press | Timed startup or shutdown sequence |
| `ToggleParkingBrake` | One press | Operates the installed parking brake trigger |
| `ToggleDoorFront` | One press | Requests the stop brake and operates the front door button or pair of buttons |
| `ToggleDoorRear` | One press | Opens or releases the requested rear doors using the combined button or rear door interlock |
| `DoorRequest` | One press | Passenger stop request. The scripts decide which lamps and chimes activate |
| `HornOn`, `HornOff` | Press and release | Distinct edges for held horn sound |
| `ToggleHeadlights`, `ToggleHighBeam` | One press | Operates the corresponding dashboard or stalk switch |
| `IndicatorLeft`, `IndicatorRight`, `IndicatorsOff` | One press | Sets or cancels the direction indicator. The script can cancel after steering returns |
| `ToggleHazards` | One press | Warning flasher switch |
| `WiperNext` | One press | Advances the wiper switch |
| `ToggleCabLight`, `ToggleInteriorLights` | One press | Driver and lower deck lighting controls |
| `NextStop`, `PreviousStop` | One press | Advances the selected timetable and synchronizes the depot route and IBIS, or operates IBIS directly when no timetable is selected |

Some installed selectors require the **service brake** before the gear request and for about two seconds afterwards. A press can set the selector while the transmission remains in Neutral until that delay expires. Check `antrieb_getr_gangwahl` separately from the requested `antrieb_getr_gangvorwahl`. Give the parking brake and the idle control a second to settle before opening the doors.

The high-level controller inspects trigger and macro operands in the compiled program. It recognizes conventional battery and starter buttons, a three- or four-position `StartMode` key, a separate starter standby switch, auxiliary dashboard boot delay, timed key interlocks, the C2 rotary switch and the Urbino electric key. It requests script transitions in their authored direction. Some use `kw_m_enginestart` to turn the key down one position. The native host also reads scripted brake self-test and wait-to-start flags before cranking. Warm startup seeds the known air circuits in their own units, including pressure in pascals and `Vorratsdruck_Kreis1/2` in bar. Cold startup leaves them to the vehicle.

Door controllers vary by layout. A manual aft control can operate several door pairs. A Masterbus controller can declare a middle and back door independently or just a front door with separate open and close triggers. The C2 reports local panel positions. Coach definitions can use `door_0` for entry and `door_1` for the first exit. Electric and frame-latched door switches hold their active edge for five ticks. `has_rear_door()` returns false for a detected single-door controller. An unrecognized layout retains the standard front and rear request path. The service code reads actual opening fractions after script execution.

A passenger request uses the first available trigger among `door_haltewunsch`, `int_haltewunsch` and `StopBell`. A script that accepts the button can still reject a request due to low voltage, an open door or an existing request. The controller allows the script to hold, clear or repeat its own chime. Read `State::stop_requested` after a tick. It includes `haltewunsch`, `haltewunsch_2`, `haltewunsch_3`, `haltewunsch_4`, the C2 rotary layout's `C2_CP_Stop` and a declared `StopRequest` latch. The installed moving-vehicle test checks this separately from opening the door. The fleet audio test checks it from rest.

### Equipment and starting sequences

The controller reads the compiled blocks and their operands once at startup. These profiles describe behavior observed on the installed definitions. A differently configured vehicle of the same make may select a different path.

| Profile | Control sequence and feedback |
| --- | --- |
| Standard automatic | Operate `automatic_d`, `automatic_n` or `automatic_r` and release the button. Read `antrieb_getr_gangvorwahl` as selector and `antrieb_getr_aktugang` as current gear |
| Legacy Dennis | The older ATE supplies `kw_m_engine_startbutton` and `kw_a_d`, `kw_a_n` and `kw_a_r`. These alternatives apply only when the standard names are absent |
| Serial hybrid | Hold the first half-press while the installed standby timer runs. Release and press again once `engine_standby_serialhybrid` is active. The script owns ignition, traction and accessory power |
| Removable key | Insert the declared `key_inout` key before toggling the master. Numazu's cockpit ignores the master when the key is absent |
| ELFA2 hybrid | Enable the master and ignition, wait for `elfa2_powered`, then issue the starter command. The door supply is `elec_busbar_ignition`. The selector uses the sign of `zfgearselector_requestedgear`. Hybrid traction can occur with no numbered mechanical ratio |
| Timed electrical supply | The Evociti's ignition check requires an energized bus. Wait for `elec_startuptimer` to finish before cranking |
| Scania parking interlock | A matching gearbox block tests the parking switch against zero and writes `antrieb_getr_forwardgearengaged`. If the driver requests release before the shift completes with service pressure above 10 percent pedal travel, keep the handbrake applied until a gear engages. Cancel the pending request after two seconds, on lifting the pedal, shutdown, another toggle or a different selection |
| Chicago terminal | The service-ready sequence supplies the installed simulation's two fictional dispatcher fields through its own keypad controls. Each confirmation gets up to 60 stationary ticks for the UI to advance. The terminal itself decides when the transmission is available. A live high-level start operates the same panel over time. Manual keypad input cancels that assistance |

The Scania exercise holds the brake for two seconds after selecting Drive. If the parking brake remains active, shift to Neutral, hold the service pedal, select Drive again and wait for engagement. A raw cockpit action bypasses this convenience queue.

#### Cold starts and shutdown

Refer to the [installed cold launch probe](compatibility.md#ignition-and-cold-launch-probe) for the measured timing range. The MAN [tutorial state machine](../recovered/src/jh_tutorial/TTutorialMan.c#L4095) enables the physical button and ordinary starter controls, checks for a shaft speed above 450 rpm, then waits for it to drop below 50 rpm during shutdown. The diagnostic reports those thresholds alongside the script's own `engine_on` transition. The two can occur on different ticks, particularly on the serial hybrid and ELFA2 controllers.

Use `Bus::ignition()` for a read-only snapshot after a command or simulation step.

| Member | Units and interpretation |
| --- | --- |
| `starting` | A high-level start sequence is active, including dashboard boot, key hold and starter release |
| `stopping` | A high-level shutdown control is held. A motor may keep spinning after the button has returned |
| `holding` | The host has dispatched the starter edge and has yet to release it. Observe `State::engine_on` and `rpm` to check what the installed engine actually did |
| `powered` | The main bus reading exceeds 0.3. The ELFA2 uses its ignition circuit instead. Installed controllers mix normalized voltage with readings in volts, so this flag represents circuit availability |
| `elapsed` | Seconds in the active key sequence at 50 Hz. Returns to zero at rest |
| `starter_delay` | Seconds since the start command while waiting for the first starter edge. The value stays at that delay until the next start |
| `pressure_1_bar`, `pressure_2_bar` | The script reservoirs `bremse_p_tank01` and `bremse_p_tank02` in Pa divided by 100,000. Fall back to `vorratsdruck_kreis1` and `vorratsdruck_kreis2` already in bar. A missing or invalid circuit reports −1. A reading of 0 is a valid empty circuit |

The [tutorial brake exercise](../recovered/src/jh_tutorial/TTutorialMan.c#L833) seeds both observed tank variables to 625,000, equivalent to 6.25 bar. Installed circuits can have different thresholds and separate parking, trailer or door reservoirs. Observe the model's warning indicators and actual braking effort. A released dashboard switch alone does not guarantee that the spring brakes have released.

An accepted start first enables the applicable supply and key position. At 0.6 seconds the controller checks the installed wait-to-start, ABS self-test, electrical boot, timed key and standby requirements. While a recognized test is pending, the corresponding timer pauses. A two-step standby controller can require a release and a second press. A normal starter releases at 3.3 seconds plus the time actually spent waiting. Repeated start commands and non-neutral selections are refused during the sequence. A stop request before the first starter press cancels the pending press.

Shutdown uses `kw_m_engineshutdown` on the conventional D92. The Hamburg controller supplies a separate `kw_m_engine_stopbutton` with speed and ignition interlocks. The DL05 rotary key, NG313 combined key and Chicago main switch move in the stopping direction on `kw_m_enginestart` when already running. The high-level stop refuses to fire a combined starter on an already stopped vehicle. The standard hold is 1.8 seconds. On C200 and C400 controllers the release handler cancels a still-positive `engine_stoptimer`. The host waits for the script countdown to finish, allowing up to 60 seconds for a defective controller. No script engine state, RPM or injection flag is forced by the key sequence.

The Chicago 40LF and 60LF use `clever_logged_in` to authorize the transmission. A high-level cold start gives the installed simulation's dispatcher up to ten seconds to open its two input screens. The controller uses each scenario-defined numeric field only on the matching screen. Number buttons and Enter are separated by at least five 20 ms ticks. The script decides whether to advance. A raw `clever_click_*` control, unexpected input length, motion above 0.1 m/s, release of the parking brake or a stop command cancels further entries. The simulation clock continues normally throughout the sequence. Direct raw engine triggers leave keypad operation with the driver.

#### Hybrid traction

`State::engine_on` remains the installed script's `engine_on` flag. `State::rpm` follows `engine_n` and may coast down after that flag turns off. `State::traction_ready` answers a different question for the driver controls. A vehicle is ready when its engine is on or when a recognized electric drive is armed. Check the gear, parking brake, doors, pedal inputs and actual wheel torque separately. Readiness alone cannot guarantee forward motion.

| Controller | Additional readiness evidence | Engaged gear feedback |
|---|---|---|
| Conventional engine | None | `antrieb_getr_aktugang` for a conventional automatic |
| Volvo ISAM hybrid | The compiled `antrieb_frame` macro consumes both `ISAM_EngineEnabled` and `emotor_power`. The script must arm ISAM, mark the vehicle hybrid, reach key position 2 or above and energize the main bus. | `antrieb_getr_gang` while `antrieb_getr_forwardgearengaged` is set |
| ELFA2 | The starter references `ELFA2_Initialised`. The drive must be powered, initialized and have more than 500 V on `ELFA2_busbar_drive_V`. | The sign of `ZFgearSelector_requestedGear` supplies the selector. An unnumbered traction motor can report mechanical gear zero. |

The ISAM behavior is visible in `Script/Gearbox/Volvo_iShift_12R.osc` and `Script/Volvo/cockpit.osc` of the local G3Pack. Under appropriate reservoir pressure, load and timer conditions the diesel shuts down in Drive. The electric motor can still produce wheel torque and the generator can restart as the vehicle accelerates. The London NRM's `Script/main_script.osc` connects the selector and motor to the ELFA2 controller. Its `Road-hog123/ELFA2/script.osc` tests drive voltage before applying throttle. The host does not set the high-voltage supply or fabricate diesel rpm to make a launch succeed.

Use `traction_ready` for a drive-or-start hint and ignition-toggle choice. Use `engine_on` and `rpm` for combustion/shaft indicators and engine-specific effects. `StartEngine` declines a second start on an already armed vehicle. `StopEngine` allows the recognized shutdown control to turn an armed hybrid off while the diesel is stopped. Shift interlocks remain in force during key motion. An installed test launches both hybrids, brakes to rest, selects Neutral, engages the parking brake, shuts down and restarts.

#### Selector and stop interlocks

A displayed **D** is a lever request. Distinguish `State::gear` from `State::transmission_gear`. A delayed automatic can display Drive before its gearbox accepts the command. In particular the installed DIWA and Ecolife controllers with `antrieb_gear_EngageOnlyWhenBrakesApplied` enabled sample the service brake **when the selector timer expires**. A quick jab at the moment of selection can leave Drive displayed with neutral still engaged.

1. Keep the vehicle stationary, hold the brake pedal, select Drive and wait with the pedal held. The tested delayed selectors required 27 simulation ticks, about 0.54 s. The host follows the script's actual selector field, so another timer value can use a different delay.
2. Release the parking brake once the relay has sampled the pedal. On a missed sample, return to Neutral, continue holding the brake through its delay, then select Drive again.
3. For doors with a handbrake interlock, set the parking brake before operating the front door. Keep it set for the closing command too. The installed door script still decides whether pressure, power, speed and the other interlocks permit movement.
4. On ADL 400MMC, hold the service brake until both leaves have closed and the station brake clears. If the bus remains stationary after closing, depress the brake again in Drive. The Scania variant of the same door controller releases its station brake on a throttle request with the doors closed.

`Bus::shift_requires_brake()` returns a live pedal request for automatic selectors outside Neutral. The selector branch requires the enabled constant and the compiled `antrieb_frame` references to the forward engagement flag, selector timer, actual selector and brake. It remains set while `antrieb_getr_gangwahl` still reads 1. After a missed sample it can go false with no engaged gear. For that reason use a gear readout alongside this instruction. The station branch recognizes the separate `door_frame` references to `StationBrake`, `DepressBrake`, `Is_Scania`, `Brake` and `antrieb_getr_gangwahl`. It requests the pedal only for the non-Scania controller with both flags active and less than 10% front travel remaining. The script clears the latch when each leaf reaches at most 1% opening. A manual clutch and the ordinary D92 automatic never use these special prompts.

`Bus::front_requires_parking()` describes an installed capability irrespective of present handbrake position. The controller recognizes a true `fdoor_handbrakerequired` constant or a positive `bremse_feststell` conjunction in `bus_doorfrontopen`. This avoids treating any read of a handbrake lamp as an opening requirement. Both queries are observations. The [automatic driver](../native/navigation/autodrive.cpp) operates the same pedal and parking commands as the player, leaving the VM in charge of engagement and door motion.

### Door controls by layout

The driver-facing API has one front group and one following group. Models retain independent animation channels and passenger release interlocks.

| Layout evidence | Front operation | Remaining entrances and exits |
| --- | --- | --- |
| Single `bus_doorfront0` trigger | Press to toggle | `has_rear_door()` is false |
| Separate open and close buttons on ATE | Button 1 opens both front leaves and the close-all button closes them | Independent open and aft-close controls |
| Separate rear enable on VHA120 051 | Button 0 operates both leaves | Enable `cp_tuerfreigabe_sw` once, then use button 1 |
| Manual VHA120 60 and articulated AG280 | Button 0 | The aft command handles the second exit. A separate middle button is needed when `combinedbackdoors` is off |
| VDV four-door faceplate | Press and hold button 0 for five ticks | Controller mode 2 holds buttons 1–3. Other modes use the scripted stop brake, one direct pair where applicable, and passenger requests for subsequent pairs |
| Hamburg memory switches | Button 0 | Button 1. When closing both groups together defer front closure until rear travel is below 5 percent, with a six-second cancellation limit |
| Chicago multi-position lever | Select the front detent while preserving the rear release | Set the rear detent, then issue a passenger touch. The installed timer can close an idle exit while release remains enabled |
| London open-all and separate close buttons | Request all then close previously closed groups | Operate the independent middle and rear close buttons. A second rear command closes both |
| Combined rear button | Press the appropriate front pair | Button 1 invokes the aft macro directly on compatible Evociti and Numazu scripts |

These controls preserve the installed obstruction checks and timing. The host samples the resulting door fractions from the VM. Direct writes to target or position variables would bypass those checks. `State::door_rear` combines the following exits into a single fraction. Call `Bus::door_opening(n)` with a one-based physical doorway number to inspect them independently. Passenger movement and footsteps are described in [passengers.md](passengers.md).

#### Individual doors

Use `bus.door_count()` for the installed layout and `bus.door_opening(n)` for the measured fraction at the nth doorway. Numbering runs from the driver toward the tail, beginning at 1. The physical front pair counts as one doorway. Set the parking brake, leave the bus powered, keep speed at or below 0.35 m/s, then send a control edge. For example, on the GN92 the following requests the third doorway without admitting passengers at the middle one.

```cpp
if (bus.door_count() >= 3 && bus.trigger("vehicle_door_3")) {
    // In the application's simulation loop, after advancing fixed ticks,
    // admit passengers when bus.door_opening(3) is at least 0.60.
}
```

A missing index reads zero and its command returns false. The layout reader combines entry and exit lanes by longitudinal position across all sections using the [same mapping as the passenger solver](passengers.md#doorway-selection). Without a readable layout, the control interface keeps the standard front and rear count for a two-button controller or one for a detected single entrance. The native controller exposes up to five doorways. A spare script channel alone does not establish a physical exit.

| Controls | Effect on a stationary service-ready bus |
| --- | --- |
| `vehicle_door_1` | Uses the existing front leaf, pair or handle control |
| `vehicle_door_2` on a two-door vehicle | Uses the existing grouped aft control |
| `vehicle_door_2` through `vehicle_door_5` on a vehicle with three or more doors | Operates the individual control or requests that stop's passenger release for the selected exit |
| `ToggleDoorFront` and `ToggleDoorRear` | Continue to use the grouped panel logic described above. The aft action may select a single middle door or release several pairs depending on that vehicle |

The individual command uses a button edge. A manual switch requires a second press to close. Automatic controllers can close without any further command after their scripted passenger-clear interval. A second press while an automatic door is moving or open may only acknowledge that the script already owns closure. A successful return confirms dispatch. Monitor the fractions to detect physical success. Air pressure, stop release, vehicle setup, key state, emergency handles and obstruction logic can all affect travel. Allow full travel before pressing a second time. Some Dennis rear-door and IVECO front-door controls take more than three seconds.

| Three- to five-door family | How an individual aft request reaches the controller |
| --- | --- |
| MAN GN92, DN95 and DL | Set `bus_dooraft` if the stop switch is not already on, then pulse `door_haltewunsch` or `door_haltewunsch_2`. The host gives a newly acquired stop switch at least 25 simulation ticks to catch the request. It releases only its own switch and waits for the front and rear targets and measured positions to clear |
| MAN NG313 VDV | Select panel buttons in manual mode. In the customary mixed mode, hold the middle button for five ticks. Request the automatic aft release through its own passenger trigger |
| Van Hool AG280 and three-door A120 | Use the numbered manual aft button for the required pair. A combined-only setup can decline an isolated request |
| Van Hool A3xx | Follow `AllDoorManual`. In release mode use the selected hand switch and its associated passenger request. The driver-only modes use the corresponding numbered key |
| Urbino IV electric | Press the associated electric door button, followed by the release edge after five fixed ticks |
| Eclipse Masterbus | The middle key and aft lever address distinct pairs |
| London NRM | Use open-all and cancel the unrequested, previously closed groups during the same command. Closing an individual door uses its dedicated close key |

For conventional paired scripts the values are the maximum of each leaf pair `door_0/1`, `door_2/3` through `door_8/9`, clamped to [0,1]. The C2 rotary and coach layouts use their distinct local positions. `State::door_rear` remains the maximum of all doors after the front. Use `door_opening` where the exact portal matters. The [fleet isolation test](compatibility.md#individual-door-probe) watches other doors as well as the commanded one.

### Heating, ventilation and windshield controls

Read `bus.climate()` to obtain a `vehicle::Climate` snapshot. Use each capability flag to decide which buttons to display. For example `fan` means that a compatible switch or dial is recognized, `fan_setting` is the selected fraction, and the script's blower RPM can still be zero. All `vehicle_` names here are passed to `Bus::trigger` as single press edges. The adapter recognizes script instructions and the fields the controls actually write. A literal installed trigger with the same name takes priority.

| Command suffix after `vehicle_` | Capability | Feedback | Behavior |
| --- | --- | --- | --- |
| `heater` | `heater` | `heater_on` | Toggle the available heater fan, cab heat or auxiliary heater. The exact source depends on the bus |
| `fan_more`, `fan_less` | `fan` | `fan_setting` | Advance one discrete blower setting or 20 percent of a dial |
| `temp_more`, `temp_less` | `temperature_control` | `temperature_setting` | Adjust a heat dial or press the temperature key. A setting of 0.5 is halfway along the control travel. It is not a temperature in degrees |
| `defrost` | `defrost` | `defrost_on` | Toggle the demister, windshield heater, defrost panel mode or extreme dial position as equipped |
| `aircon` | `aircon` | `aircon_on` | Request the vehicle's cab cooling control |
| `stop_brake` | `stop_brake` | `stop_brake_on`, `stop_brake_active` | Toggle a recognized 20 h or stop-brake switch. Engagement requires speed magnitude no greater than 0.2 m/s. The latter flag reads the applied brake independently |
| `wiper_more`, `wiper_less`, `wiper_off` | `wiper_modes` greater than zero | `wiper_mode`, `wiper_position` | Step the selector or park the blades |
| `washer` | `washer` | `washing` | Hold the wash button for 35 fixed ticks, then send the release edge |

Use these controls in order for the MAN D92 or EN92. Start the engine and wait until the master supply is available. Toggle the heater. Increase the fan and advance simulation by at least one tick. Increase the temperature and allow the panel time to react. On an EN92, a stopped fan or active defrost mode can inhibit temperature adjustments. The MAN push-button panel uses keys `taster_heiz_l0` to `l3` with a one-tick press, defrost for one tick and temperature for 25 ticks. The MMC variants use 25 ticks for the fan and 20 for heat. Triggering a timed key while it is held can postpone release. The D92 uses rotating controls. The host reads the mouse axis, sign and scale from the compiled drag handler, sends a relative motion and restores both original mouse values even on exceptions. It then reports the script's resulting control value. The Chicago temperature dial spans −1 to +1 and is exposed as 0 to 1. Hamburg blower keys report the highest selected level. Engine and key conditions can limit actual `frontvent_mode`.

The normalized windshield selector uses 0 for off, 1 for intermittent, 2 for continuous and 3 for fast continuous. The adapter handles separate switches, ordered or signed selectors, rotating stalks and the C2, Hamburg and Chicago arrangements. The generic `WiperNext` action remains the vehicle's authored `kw_wipermode_up` edge, whose order varies. `wiper_position` measures the greatest recognized blade fraction. It may keep moving while `wiper_mode` is zero as the linkage parks. Washing rejects manual selector changes during the 0.70 s press. Controllers with a special mode 5 own the subsequent cleaning sweeps. On those vehicles `wiper_mode` continues to report the driver's previous setting until the scripted return. A new press does not force a mechanical position, rainfall amount or fluid level.

A heater switch can energize the passenger heat exchanger while a separate dial controls the driver's blower. Watch `cabin_temperature`, `relative_humidity` and `absolute_humidity` to observe the resulting cabin. On the D92 the [installed control test](../tests/vehicle/drive.cpp) observes two independent fan RPMs, then verifies increased exchange flow and lower cabin moisture after opening the front door into colder, drier air. The EN92 test uses the panel fan and its defrost interlock. The [climate probe](compatibility.md#climate-and-windshield-probe) separates switch responses from such physical checks.

### Kneeling, retarder and automatic ranges

[The equipment controller](../native/vehicle/equipment.cpp) reads the installed program at construction. Recognition uses the variables written by each button and relevant options referenced in its instructions. Empty triggers and switches wired only to a lamp do not establish a working suspension. When a script defines a real block with exactly the same name as a logical control, the installed block retains priority. Regular cockpit hotspots can still operate the underlying raw trigger and release pair. `Bus::equipment()` reads these values without issuing any command.

| Reading | Meaning |
| --- | --- |
| `kneeling` | The controller recognizes a pair of lowering and raising controls. Some use the same toggle for both directions |
| `kneeling_requested` | The request input is in its lower position. A momentary switch can return to centre while the suspension remains lowered |
| `suspension_left` and `suspension_right` | Signed front suspension displacement in metres. Greater compression gives a more negative value. Compare readings on the same ground and with the same passenger load |
| `retarder`, `retarder_levels` | A dedicated retarder control is available and the highest requested position. The off position is zero |
| `retarder_level` | Direct or staged lever position. The value can remain positive with no negative torque at low speed or under power |
| `retarder_active` | Script indication `antrieb_retarder` or `retarder_active`, or absolute `antrieb_retardermoment` over 1. A pedal-activated retarder can operate with the hand control at zero |
| `ranges` and `range` | Available numbered forward ranges and current limited selection. Zero selection means no numbered limit. Consult `State::gear` separately to distinguish Neutral, Reverse and unrestricted Drive |

#### Lowering and raising the bus

Come to rest, keep the engine on, apply the brake and allow reservoir pressure to build. The generic down request rejects a speed magnitude over 0.2 m/s. Scripts may impose a tighter limit. Most models take the down command with the doors closed. On the DL05 and Japanese entrance-controlled variants open the entrance first. Check the actual front suspension values after lowering. The bus may drop on the left or right according to its entrance side. Request up when boarding finishes and close the doors. If a controller refuses to rise while open, close the doors and press up again.

The host recognizes latching MAN and C2 switches, Hamburg on and off keys, paired momentary buttons, parking-brake-gated manual rockers, Japanese toggles and lever-operated systems. A latching control gets a five-tick release when its script defines one. A held rocker gets up to 125 ticks, or 2.5 seconds. An opposite command releases the first button before operating the second. An IVECO model using the `cp_kneel_down_mode_pos` travel curve receives `cp_kneel_down_toggle_drag` each tick until the script reports full travel, the input is released, the engine stops, speed exceeds the limit or 250 ticks elapse. The [two-reservoir variant](compatibility.md#two-reservoir-kneeling-control) uses a separate installed-mode adapter. Suspension motion comes from script spring factors, road samples and the native suspension solver.

#### Direct retarder and stepped levers

A direct switch sends `cp_retarder_direkt_toggle`. It is independent of an enable switch for automatic retardation under pedal braking. The Hamburg rocker retains `cp_retarder1_targeton` until the dedicated off action. The IVECO six-position lever uses `retarder_aufschalten` and `retarder_abschalten`. The toggle uses the model's preset, typically position two or three. The three-position electric controller advances one step on activation and walks down the remaining positions on cancellation. A `hebel_ratardera` lever is exposed only when its `reczny_retarder` option is active. Stepping past either stop returns false. A rejected step leaves the lever where the script set it. The fleet test spaces commands by 160 ms to allow physical repeat locks to clear.

The D92 comparison accelerates under full throttle for 12 seconds, releases the pedal for half a second and runs two otherwise identical buses for a further two seconds. The coasting case finished at **39.79 km/h**. The direct retarder case finished at **35.46 km/h** with negative retarder torque in the script. This test measures the resulting motion. The fleet probe separately exercises lever positions while stationary.

#### Selecting an automatic range

Apply the service brake. Some definitions require a stationary bus with the pedal held above 12 percent. The high-level request rejects an engine that is off, starting or shutting down, a manual transmission, Reverse or backward motion faster than 0.2 m/s. Each recognized `automatic_N` key must write `antrieb_getr_gangvorwahl`. A selected value of 2, 3 or 4 corresponds to forward range 1, 2 or 3 on equipped selectors. The installed powertrain chooses the actual gear. Returning to Drive while a range is active reissues the ordinary D trigger without passing through Neutral. Check the return value and selector after the tick. A script can decline D while the vehicle is moving.

In this installation the SD80 offers two limited ranges, the Hamburg HHA three and a selectable IVECO automatic two. On the D92 the D-only option disables numbered selection. The older alternating 2/D selector needs a different operation and retains its raw script controls.

### Manual gearbox

The installed six-speed test uses `Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus`. With a desktop-enabled build in `build` and the game directory stored in `game`, run [the deterministic drive](../examples/manual.drive) from the project root.

```sh
./build/omsi-native --game-dir "$game" --map Grundorf \
  --bus 'CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus' --manual \
  --headless --drive examples/manual.drive --frames 800
```

`Config::manual_transmission` requests the selectable manual preset. A compatible definition supplies `kw_s_1`, `kw_s_r` and `kw_s_n` writing `antrieb_getr_gang`. A definition that also supplies automatic selectors needs a call to `antrieb_frame_manual` in its powertrain frame. The host sets `gearbox_sv_req` to 1 for that selectable family. The script handles its own gearbox initialization. When a `klappern_frame` variant selector rewrites this request, the host runs that selector in an isolated copy of the initialized VM with host callbacks and events disconnected. A nonzero `gearbox_sv` in this family means the configuration selected an automatic. This rejects 15 of the 39 installed IVECO definitions, including `0_02_0_busId6.bus`, before any live simulation tick. All 24 supported definitions pass a cold launch with manual selection. See the [cold start diagnostic](compatibility.md#ignition-and-cold-launch-probe). A manual-only script can select the manual path without a flag. Explicitly selecting a manual on an incompatible definition fails at construction. A bus with only numbered automatic range buttons cannot qualify.

Hold **left Ctrl** or press the **left gamepad stick** for the clutch. Number keys 1–6 select a forward gear, 0 or N selects neutral and R selects reverse. On the gamepad use D-pad up or down to change position, left for neutral and right for reverse. The drive file accepts `clutch` with a value from zero to one and `shift` with an integer gear.

* The pedal moves toward the requested value by at most 7 per second when depressing and 1 per second when releasing. From rest allow at least six 20 ms ticks to exceed 0.8. Full depression takes eight ticks. Release from full depression takes approximately one second. Continuous axes use the same limits.
* The high-level selector refuses a new nonzero gear with clutch travel at or below 0.8, during a starter or shutdown command or with opposite movement faster than 0.2 m/s. Neutral remains available. A missing individual gear trigger returns false. The manual selector uses the latching `kw_s_N` family. A physical-shifter `_fest_off` pulse would immediately return to neutral.
* `State::manual_gear` is the selected position. `State::transmission_gear` samples the installed ratio index after the next powertrain frame. The gear number can remain nonzero while the clutch is fully disengaged and transmitting no torque. `State::clutch` is actual travel. The script sets clutch torque, including its wear or variation factor, the selected ratio, engine speed, drive force and stall response.
* Apply some accelerator while lifting the clutch. To change up, release the accelerator and hold the clutch before shifting. When braking to a stop, depress the clutch before the engine reaches idle and select neutral. The host does not provide automatic rev matching, downshift protection or stall recovery.

On flat ground, the 50 Hz installed test holds both pedals for 0.30 seconds, selects first, waits another 0.30 seconds, releases parking, then releases both pedals under 60 percent throttle for three seconds. It reached **13.93 km/h**. A 0.26-second lift with clutch down, selection of second and two seconds of 60 percent throttle reached **21.32 km/h**. The test brakes with the clutch depressed for 0.4 seconds, selects neutral for three seconds and launches in reverse with 45 percent throttle for three seconds. It reached **−8.05 km/h**. These values are regression observations on the selected profile.


The generic interface `trigger("horn")` accepts a case-insensitive trigger identifier with an optional `trigger:` prefix. It fires exactly that block. For a held switch, callers should also send its release identifier. A false result indicates an absent handler or a high-level request rejected by a precondition. A true result indicates dispatch. Check the resulting script locals or `State` to confirm the actuator moved.

## Build and verify

A headless build only needs the native script dependencies and C++23. Run these commands from the project root.

```sh
cmake -S . -B build/vehicle-check -DOPENBUS_BUILD_DESKTOP=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/vehicle-check --target vehicle-test vehicle-drive
ctest --test-dir build/vehicle-check --output-on-failure -R '^vehicle$'
```

The small CTest opens the repository's test vehicle and test script. It checks physical units, an analytically known 6,000 N wheel force, braking and hold, reverse, payload, steering geometry, road grade, missing terrain, clock rollover, sound trigger dispatch and callback lifetime after a move. It checks that 500 calls of 20 ms produce the same result as one ten-second input. It runs without an installation.

For the installed-data test, supply the directory containing `Vehicles` and `maps`. The executable reads the original data and prints summary measurements. It does not start the Windows executable, modify the installation, or require desktop devices.

```sh
game="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
build/vehicle-check/native/vehicle/vehicle-drive "$game"
```

The installed test requires the four MAN vehicle files, Grundorf's first entry, depot, line 76, fonts and the Berlin 1 ticket pack. It exercises cold start, both door groups, parking and service brakes, indicators, headlights, horn edges, stop request, display text, timetable progression, a changed destination, shutdown and automatic shifting. The D92 includes a check for unhandled callbacks and a turnaround with both directions of line 76 in one vehicle. Three MAN models and the optional Hamburg HHA exercise live console entry and, where fitted, five complete ticket cycles.

Optional installed definitions add both AG280 models, both three-body vehicles, a manual IVECO and fifteen targeted control profiles. These cover the BRT C2, Chicago 60LF, two Dennis generations, Hamburg HHA, Evociti, NRM, MAN NG313, Gen 3 B5LH, Urbino electric, VHA120 60, Numazu, two 400MMC variants and a single-door Streetdeck. Missing local add-ons are skipped. Flat movement tests run without traffic or obstacles. See the [fleet probes](compatibility.md#reproducible-fleet-diagnostic) for the broader diagnostic and counts.

### Measured reference run

A release build on the development Linux installation, vehicle number 3899 and script seed 1, yielded the following results. The flat test waits one second after selecting Drive and releasing the brake, accelerates for 20 seconds, brakes for seven seconds and then holds 80 percent throttle in Reverse for 3.5 seconds. Reverse speed is signed.

| Vehicle | Forward km/h | Gear | Reverse km/h |
| --- | ---: | ---: | ---: |
| MAN_SD202/MAN_D92.bus | 59.48 | 3 | −5.50 |
| MAN_SD200/MAN_SD77.bus | 58.65 | 3 | −5.49 |
| MAN_NL_NG/MAN_EN92_main.bus | 62.17 | 3 | −5.11 |
| MAN_NL_NG/MAN_GN92_main.bus | 54.13 | 4 | −4.03 |
| VanHool_A120_AG280/VHAG280-1979_Main.bus | 56.81 | 4 | −4.01 |
| VanHool_A120_AG280/VHAG280-1981_Main.bus | 56.81 | 4 | −4.01 |

At Grundorf spawn 0, Nordspitze Bauernhof, the D92 covered 21.89 m at 25.97 km/h after a one-second wait and six seconds at full throttle. This measurement used `TerrainMap::sample` on the spawn tile. A road mesh, grade, payload, different build of the vehicle, weather or traffic will change the result. The controls test recorded 40 distinct script sound identifiers. These figures describe the native implementation and provide regression targets. Original Windows measurements were unavailable.

## Embedding in a game loop

A minimal host can create a bus with a surface callback. This example keeps the map alive while the bus exists and uses coordinates relative to the entry tile. The world integration can provide road geometry across tile boundaries using the same callback.

```cpp
#include "content.hpp"
#include "vehicle/vehicle.hpp"
#include <cmath>
#include <stdexcept>

using namespace openbus;

void simulate(const std::filesystem::path& game_directory) {
    Content game(game_directory);
    auto map = TerrainMap::load(game.require("maps/Grundorf/global.cfg"));
    const auto& entry = map.spawns.at(0);
    const auto forward = entry.transform({0, 0, 1}) - entry.position;

    vehicle::Config config;
    config.bus = game.require("Vehicles/MAN_SD202/MAN_D92.bus");
    config.depot = game.require(config.bus.parent_path(), "Grundorf.hof");
    config.schedule = game.require("maps/Grundorf/TTData/76.ttl");
    config.tickets = game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    config.fonts = game.require("Fonts");
    config.position = entry.position;
    config.heading = std::atan2(forward.x, forward.z);
    config.surface = [&](float x, float z) -> std::optional<Surface> {
        try {
            return map.sample(entry.tile, x, z);
        } catch (const std::out_of_range&) {
            return std::nullopt;
        }
    };

    vehicle::Bus bus(config);
    bus.set_gear(vehicle::Gear::Drive);
    bus.command(vehicle::Action::ToggleParkingBrake);
    for (int i = 0; i < 350; ++i)
        bus.step(0.02f, {.throttle = i >= 50 ? 1.0f : 0.0f});
    const Mat4 model_to_world = bus.state().transform();
    const auto& script_variables = bus.machine().locals;
    // Pass the transform and variables to a renderer here.
}
```

`Config::bus` is the selected file. The paths for depot, schedule, tickets and fonts are optional and resolved by the caller. Each selected input is read on construction. Supplying `Config::prepared_schedule` takes precedence over a file and selection. Missing or invalid requested content raises an exception. `Config::parent` passes through to the script loader for verified `[scriptshare]` associations. For a drivable articulated vehicle, select the main file in `Config::bus`. Each subsequent `[couple_back]` appends one section.

`Config::number` controls script vehicle-specific random values. `seed` initializes the script random generator. `time` is seconds after midnight and wraps at 86,400 seconds. The default `Config::date` is 1 June 1992. A valid `std::chrono::year_month_day` sets the Gregorian service date. `State::date` advances through midnight. The host refreshes the day, month, year and one-based ordinal day in the script machine while retaining the elapsed service time for timetable delay. Calling `set_time` explicitly resets the time of day and delay reference on the current date. Calling `set_date` changes the date only. Initial and explicit time values outside a single day wrap to the selected date. `temperature` is in degrees Celsius. `set_weather` changes temperature, precipitation intensity and road condition. Road condition 0, 1 or 2 selects dry, wet or low-grip friction respectively. Inputs are clamped to the supported range.

`set_event_sink` installs an immediate synchronous receiver on the script machine. The two string views specify event kind and payload. Copy them before storing or queuing work. The [sound graph](audio.md) consumes `sound`, `soundfile`, `announcement`, `voice`, `voice_at` and `step`. The [fare desk](ticketing.md) consumes `change` synchronously. The caller can also collect debug messages. Startup runs before an event sink is attached. This keeps the constructor from replaying a burst of old switch sounds on the first frame.

`Bus` is movable. Its implementation and VM callbacks reside at stable addresses until it is destroyed or replaced. Use one owner thread for commands, stepping, and query callbacks. The public references to the machine, host, state, and program are borrowed. Copy data needed by another thread before stepping again. Do not call `step` recursively from callbacks.

### Rolling service handoff

A scheduled vehicle may already be moving when control changes. A new playable bus needs wheel feedback, a selected gear, released brakes and a settled transmission. Setting only its world velocity would present a stationary driveline to the next script frame.

Call `Bus::rolling_start(metres_per_second, &reason)` **immediately after construction**. The helper accepts finite, positive forward speeds through 13.4 m/s (48.24 km/h) on a warm automatic. This is the scheduled traffic speed range used by this port. Zero means a stationary start and the caller should skip the helper. Manual drivetrains, cold starts and unsupported initial states require a stationary takeover. A missing supporting surface also prevents rolling. The optional reason receives a diagnostic on refusal and is cleared on success.

Rigid vehicles start straight. Articulated vehicles also require [approach poses](articulation.md#rolling-handoff) in `Config::approach`. The host supplies them when validating a moving duty. The vehicle projects the entire chain onto the recent approach, seeds steering and rear speeds, checks the joints and samples the road under every axle. With collision handling enabled it also tests one proposed 20 ms motion of all bodies. A blocked or unsupported candidate stays parked. Ordinary stationary assignments retain their straight initial alignment and need no lane history.

```cpp
openbus::vehicle::Config config;
config.bus = vehicle_path;
config.position = duty_position;
config.heading = duty_heading;
config.date = local_date;
config.time = local_seconds;
config.service_day = scheduled_date;
config.prepared_schedule = schedule;
config.surface = sample_road;
config.approach = recent_lane_poses;  // optional for a rigid vehicle
openbus::vehicle::Bus bus(config);
std::string reason;
if (speed_mps > 0 && !bus.rolling_start(speed_mps, &reason))
    throw std::runtime_error(reason + ". Select a stationary relief stop.");
bus.set_stop(next_stop);
bus.set_passengers(onboard);
bus.set_event_sink(events);
```

The operation is transactional at the vehicle boundary. A candidate gets the same validated configuration and seed and runs in isolation. If the selector, brake or propulsion checks decline the handoff, the original parked vehicle has not changed. An exception while loading or executing a candidate is reported to the caller. External configuration callbacks can be queried again and should be deterministic. The vehicle discards the startup configuration on the first mutable operation, including a non-const `machine()` or `host()` access. Read-only inspection through a `const Bus&` is safe. Reacquire all borrowed references after a successful handoff because the candidate replaces the original implementation.

The [startup sequence](../native/vehicle/vehicle.cpp) operates in 20 ms script ticks.

1. Hold the service brake for 15 ticks. Select Drive using the normal installed control. If necessary request parking release through the same delayed interlock used at a stand.
2. Continue holding the service brake for 100 ticks. Require a ready driveline, Drive and a released parking brake. Run 45 zero-input ticks for pneumatic release.
3. Publish a wheel-speed ramp with `ceil(speed / (1.6 × 0.02))` steps at 48% throttle. [Dynamics](../native/vehicle/dynamics.hpp) publishes road speed in km/h and each axle's angular velocity in rpm using the installed tyre diameters. Steering stays fixed during the ramp. Slip starts at zero. An engine or traction dropout rejects the candidate.
4. Hold the exact target wheel speed for 60 zero-input ticks. Require an engaged positive ratio or the verified powered ELFA2 forward selector. Check doors closed to within 2%, pedals released, finite shaft and wheel values and an engine speed below 3500 rpm. A running conventional engine must exceed 200 rpm.
5. Sum the nonnegative service and individual axle brake forces. Require the sum to be below `500 + 6 × speed²` N. This guard leaves room for the aerodynamic term in controllers such as the D92. A drum-clearance formula can publish a negative raw force before shoe contact. The tyre solver clips this to zero as well.
6. Commit the candidate and continue with normal variable setup, service seeking, event sinks, passengers and the first physics step. Keep the accepted speed with the duty when saving and replaying.

Startup frames run the scripts and advance their internal timers, electrical state, counters and fuel use. The ramp covers no physical distance, adds zero to the odometer and leaves the player's simulation and timetable clocks fixed. The first integrated tick evaluates drag, engine torque, grade and steering as usual. The original AI's steering history, transmission history, passenger identities and nearby contacts are unavailable to this helper. The session separately establishes the route and load.

The [original vehicle picker](../recovered/src/mc_form_searchBus/Tform_searchBus.c#L25) selects an existing instance by ID and refreshes the active sound and helper state. The [scheduled initialization routine](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L14484) carries line, tour, path and next-stop state. The original instance already has [wheel bindings](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1493). The ramp and numerical acceptance limits above are native reconstruction choices for the handoff from a lightweight scheduler into a newly created script VM. They are measured separately by the [rolling service probe](compatibility.md#rolling-service-probe).

### Fixed simulation clock

The host accumulates elapsed seconds into 50 Hz simulation ticks. In Vanilla mode each tick supplies a 0.02 s `timegap`, advances the ignition and door controllers, executes the installed `frame` block, consumes propulsion and braking outputs, integrates the native dynamics, and publishes feedback for the next script tick. Controls remain constant across all ticks in one call. Fractional time remains queued. A pause should skip stepping or supply zero elapsed time. Inputs outside 0 to 3,600 seconds and nonfinite time inputs throw an exception.

New journeys default to `--player-script-hz 60`. After the normal 50 Hz startup, an integer phase accumulator executes six authored frames per five native ticks, each with `timegap = 1/60` and its own monotonic script timestamp. Native physics, ignition, passenger requests, door control and simulation time continue at 50 Hz. A physics tick can publish two script updates together; presentation consumes the completed state. Use `--player-script-hz 50` for the legacy cadence or `--player-script-hz 25` for the lower-rate experiment with 40 ms script steps. Passenger requests remain latched until an authored frame consumes them. Journals preserve the selected rate, and add-ons that assume a fixed 20 ms step can still use the legacy rate.

The application owns frame pacing. A long update executes all the requested ticks. For an interactive window, the application can cap a pause caused by a debugger or window drag. Recorded input playback should replay exact step intervals. If a supplied float exactly matches a whole number of 20 ms ticks converted to float, the accumulator preserves that count. This makes `step(1.9f)` run exactly 95 ticks and retains any earlier sub-frame remainder. A standard warm start operates the installed scripts for 200 fixed ticks with movement held. A timed ignition sequence can insert additional wait ticks, bounded at 3,000 ticks for electrical or self-test delay and 1,500 for standby. `gettime` includes this scripting time while `State::elapsed` and `distance` start at zero. `State::time` starts at the requested scenario time.

The initial service date comes from `Config::date` as a Gregorian `std::chrono::year_month_day`. The default is 1 June 1992. `set_date` rejects invalid dates and years below one. The VM receives `day`, `month`, `year` and the one-based `dayofyear`. An integer service-tick counter derives local time without accumulating 0.02-second rounding drift. A midnight crossing advances the Gregorian date, including leap days. `State::time` and VM `time` wrap to the new local day. Timetable delay uses the continuous elapsed service time so that an overnight trip does not acquire a spurious negative day.

### Solar elevation for scripts

A renderer or weather service can supply `Config::sun_altitude` as a `std::function<float(std::chrono::year_month_day, float)>`. It receives the active Gregorian date and local seconds since midnight. Return the signed geometric elevation of the sun above the horizon in **degrees**. The host bounds the script value to −90 through +90 degrees. A nonfinite return publishes zero. With no callback, the host leaves the VM's existing `sunalt` handling intact.

The host first publishes `sunalt` before the vehicle's `init` block. A script frame sees the sun and calendar for the start of its 20 ms interval. After stepping, the VM and `State` expose the following interval's values. Manual `set_time` and `set_date` calls refresh `sunalt` immediately. Midnight advances the civil day before querying the new local time. Script startup ticks can repeat the same civil time. A callback should be deterministic, inexpensive, free of externally visible side effects and safe to invoke on the simulation thread. If the sky model uses radians, convert its elevation once at this boundary. A direction vector's Y component is a sine, so use the arcsine before converting a normalized vector to elevation.

The [calendar fixture](../tests/vehicle/vehicle.cpp) uses a synthetic day-dependent function. It reads the value from both `init` and `frame`, crosses February 29 and a year boundary, resets date and time, and checks the invalid-result and upper-bound cases.

### Weather and cabin humidity

The [climate controller](../native/vehicle/climate.cpp) separates weather outside the vehicle, the cabin atmosphere controlled by the vehicle program and the precipitation reaching its windshield. All updates run synchronously on the bus owner thread. A host can use the following sequence at spawn and whenever its weather changes.

```cpp
bus.set_weather(12.0f, 0.8f, 1);
bus.set_dewpoint(8.0f);
bus.set_wind(2.0f, -4.0f);
const auto observed = bus.climate();
```

- `set_weather(T,p,s)` sets outdoor air in °C, precipitation amount in [0,1] and the street condition clamped to 0 through 2. Invalid precipitation is treated as zero. Dry gives `preciptype` 0. With moisture, above-freezing air selects 1 for rain, the remaining values 2 for snow. A host with explicit precipitation type can write the local before `set_wind` or before the next tick. Street condition is separate from whether precipitation is currently falling. The normalized amount `p` also goes to `vm.system["weather_precipitation"]` for the outdoor [rain layer](audio.md#coupled-and-nearby-vehicles), independent of the vehicle's projected windscreen flux.
- `set_dewpoint(D)` selects an outdoor dew point in °C that continues to apply across later temperature changes. `set_humidity(r)` instead selects a fixed outdoor relative fraction clamped to [0,1] and clears any dew point. The default is 0.5. Air temperature, humidity, dew point and wind inputs must be finite. The desktop host can constrain a file's dew point to ambient temperature before supplying it.
- `set_wind(x,z)` accepts world velocity in native horizontal metres per second, positive X toward the right and positive Z along the level, zero-heading bus. Each component is limited to ±100 m/s. A headwind on that bus has negative Z.
- `Climate::outside_temperature` reads `weather_temperature`, `outside_absolute_humidity` reads `weather_abshum` in g/m³ and `outside_relative_humidity` returns the computed fraction. The three cabin fields use the corresponding `cabinair_temp`, `cabinair_abshum` and `cabinair_relhum` locals. Ratios are unit fractions. Multiply by 100 for a percentage.
- The host starts the vehicle with 20 °C and 9 g/m³, then calls the original initialization script. Some vehicles, including D92, immediately copy the outside conditions into the cabin. Subsequently the installed vehicle's heat, ventilation, door, engine and passenger equations own its temperature and water content. The host updates the relative fraction after each frame only when no installed block stores it. A controller that already writes `preciprate` keeps ownership of that value as well.

#### Humidity calculation and verification

The recovered [weather update](../recovered/src/mc_weather/TWeather.c#L228) calls `007526e8` and `007527a4`. The [vehicle initialization](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1539) binds the cabin air and precipitation locals. [Vehicle calculation](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L6159) uses `0075283c` to derive the cabin fraction. The [decompiled humidity helpers](../recovered/src/by_address/0075.c#L515) do not retain every x87 stack operation. Read-only Ghidra memory inspection of those functions recovered the floating-point operands, including the extended-precision scale and absolute-zero offset. The native implementation evaluates the following expressions in single precision.

```text
(a,b)       = (7.5,237.3) for T >= 0, (7.6,240.7) for T < 0
P(t)        = 10 ^ (a*t / (b+t))
saturated   = 1323.4803266661054 * P(T) / (273.15 + T)
outdoor RH  = P(D) / P(T)                 when a dew point is supplied
water       = RH * saturated              g/m³
cabin RH    = cabin water / saturated     using cabin T
```

The dew point and air temperature use the same coefficient pair selected by the air temperature. Inputs to the saturation math are bounded to −100 through 120 °C to avoid singularities. Computed ratios above one are retained, which allows scripts to detect supersaturation. At 20 °C with a 10 °C dew point, the expected results are 52.5168 percent and 9.07618 g/m³. At −5 °C with a −10 °C dew point they are 67.8875 percent and 2.31157 g/m³. The [vehicle test](../tests/vehicle/vehicle.cpp) checks both, the direct humidity input, moisture retention, script overrides and invalid arguments.

#### Rain and snow reaching the front glass

The [front-window vector](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L292) uses file coordinates. In native Y-up coordinates it is `(0,0.174,0.985)`. The host normalizes and rotates it using the body's current heading, pitch and roll. The [precipitation renderer](../recovered/src/mc_weather/TWeather.c#L1513) supplies the vertical fall speeds. The [vehicle rain calculation](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L2282), address `007d2500`, projects relative velocity toward this surface. The scale operand is 0.2. Native weather supplies a continuous normalized amount `p` in place of the original byte divided by 255.

```text
fall            = 2 + 3*p for rain, 1.1111112 for snow
precip_velocity = (wind_x, -fall, wind_z)
bus_velocity    = bus.transform().vector((0, 0, signed_speed))
incoming        = max(0, dot(bus_velocity - precip_velocity, window_normal))
preciprate      = 0.2 * incoming * p * p
```

Dry glass uses −0.05. The stationary level bus at full precipitation and zero wind receives about 0.173956 for rain or 0.038657 for snow. A tailwind can reduce this to zero and a headwind can raise it above one. This is the quantity exposed as `Climate::precipitation_rate` and used in scripts. Read the host weather state for the intensity slider. A frame recomputes exposure before executing the installed program. The native model uses longitudinal body speed and constant horizontal wind over the bus. It does not simulate individual droplet impacts, shelter under bridges, localized gusts or a three-dimensional cabin fluid field.

## Data and numerical model

### Vehicle specification

[spec.cpp](../native/vehicle/spec.cpp) uses the existing Unicode reader. It supports a decimal comma or point in numeric vehicle parameters. Directives begin at column zero. Immediate parameter lines are significant. Recognized tags are read individually, leaving historical values and descriptive text without a directive untouched. An incomplete directive reports the file and line. The loader allows up to 32 axles and checks positive dimensions, spring rates and force limits before constructing contact points.

| On-disk field | Native interpretation |
| --- | --- |
| `[friendlyname]` | Manufacturer, model and livery |
| `[mass]` | Empty tonnes converted to kilograms |
| `[kmcounter_init]` | Base year and annual distance in kilometres. The defaults are 1980 and 60,000 km per year |
| `[momentofintertia]` | The historical spelling is accepted. Input order X, Z, Y. Values converted to kg m² |
| `[boundingbox]` | Size and centre in metres, each reordered to X, Y, Z |
| `[schwerpunkt]` | Centre-of-mass height used for inertial load transfer |
| `[rollwiderstand]` | Total rolling resistance in newtons |
| `[rot_pnt_long]` | Longitudinal turning pivot in metres |
| `[inv_min_turnradius]` | Maximum signed steering curvature magnitude in inverse metres |
| `[newachse]` | Starts one axle, with one contact patch per side |
| `achse_long`, `achse_raddurchmesser` | Longitudinal coordinate and tyre diameter in metres |
| `achse_maxwidth`, `achse_minwidth` | Mean of outer and inner widths determines the centre-to-centre track |
| `achse_feder`, `achse_daempfer`, `achse_maxforce` | kN/m, kN s/m and kN converted to newton-based SI units |
| `achse_antrieb` | Driven axle flag |
| `[add_camera_driver]`, `[add_camera_pax]` | Position, offset, FOV, yaw and pitch |
| `[add_camera_reflexion]`, `[add_camera_reflexion_2]` | Reflection camera, with an additional distance parameter for the second form |
| `[set_camera_std]`, `[set_camera_outside_center]` | Initial driver camera index and external orbit centre |

The stock D92 specification gives 10,930 kg, a 5.8 m wheelbase, 0.94 m tyre diameter, 1,000 N rolling resistance and a maximum curvature of 0.13/m. The front and rear axle centres lie 3.1 m forward and 2.7 m aft respectively. Each front spring supplies 240,000 N/m and each rear spring 280,000 N/m at unit script factors. Resting travel is close to −0.10 m. The model origin is therefore below the road. Adding another arbitrary ride-height offset in the renderer makes tyres float.

### Surface contacts and suspension

[Dynamics](../native/vehicle/dynamics.cpp) queries every wheel location in the horizontal plane. `Surface::elevation` is absolute in the same frame as the bus. Normals are normalized and oriented upward. Missing data returns `std::nullopt`. The solver commits the new position only after obtaining every contact, so an unloaded neighbour tile cannot leave part of an axle on a different floor. A missing or nonfinite elevation stops motion and sets `surface_missing`. Returning valid data resumes simulation. An empty query uses a flat plane at the configured placement elevation.

At placement the solver computes the weighted least-squares support plane whose springs balance the bus weight and produce zero net roll and pitch moments. A patch at local coordinates `x, z` has suspension travel `u = body_y + x × roll + z × pitch − surface_y` in the small-angle approximation. During motion the solver advances four spring and damper substeps per tick. A patch supplies `clamp(−k × u − c × du/dt, 0, maximum_force)`. Script `axle_springfactor` multiplies the local spring stiffness. Positive acceleration unloads the nose. A positive lateral acceleration increases the load on the left. Bump-stop bounds keep the reduced model stable when a wheel encounters an abrupt height discontinuity.

`set_passengers(n)` updates `humans_count` and adds 75 kg per passenger, up to 1,000 for the generic numerical guard. The application decides actual seating capacity and boarding. The default distribution centres the weight in each body, in proportion to its unladen mass.

### Drive and steering

The installed engine and gearbox scripts own fuel, idle control, starter, torque conversion, gear changes, pneumatic circuits and auxiliary equipment. They read wheel speed and write a total wheel torque `M_Wheel`. For driven axle diameter `D` and `N` driven axles the requested force per axle is `2 × M_Wheel / (D × N)`. Each side receives half. The solver shares nonnegative `Brakeforce` and rolling resistance across all patches and adds each nonnegative `Axle_Brakeforce_i_side`. The MAN brake script already contributes speed-dependent resistance.

The supplied road normal projects gravity along the bus forward direction. Total tyre effort is constrained by estimated grip, wheel load and lateral demand. Default friction coefficients are 0.85, 0.55 and 0.25. The maximum lateral demand is 90 percent of available friction acceleration. Excess torque or brake demand affects wheel slip and therefore the next RPM input to the scripted traction and antilock logic. A resistive impulse can bring velocity to zero without reversing it. Drive torque and gravity can initiate motion in either direction.

Steering has finite slew and centre-return rates. For curvature `κ`, longitudinal position `z`, pivot `p` and lateral offset `x` the wheel angle is `atan2(κ × (z − p), 1 − κ × x)`. The inner wheel turns further than the outer wheel. Travel at the pivot integrates an arc with signed heading change `distance × effective_curvature`. The model origin follows at its offset from that pivot. Horizontal position and heading accumulation use double precision. Each wheel's path velocity determines its individual spin. Driven RPM averages wheel RPM weighted by tyre diameter and uses the first axle diameter as reference.

### Optional driving responses

Choose independent strengths in [General](preferences.md#driving-realism). Each percentage becomes a fraction from 0 to 1. A zero setting keeps the existing calculation. These experimental controls use the vehicle's authored geometry, spring settings and script inputs. The blend has no calibration for a specific bus.

- **Tyre grip** uses the current `streetcond` class. At strength `t`, multiply wet grip by `1 − 0.25 t v²` or snowy grip by `1 − 0.15 t v²`, with `v = min(|speed| / 25 m/s, 1)`. The speed term leaves dry and stationary grip unchanged. On all roads, multiply each patch's available force by `1 − 0.1 t clamp(load / average_load − 1, −1, 2)`. An unevenly loaded axle has less total grip at the limit.
- **Suspension** blends between applying the new height immediately and advancing from the previous sample to the new one in equal increments across the head's four spring substeps. Each tick finishes at the measured height. A new contact after a gap starts from the available surface. Trailer attitude retains its own pin and axle solver.
- **Passenger balance** uses the existing 75 kg per admitted rider. A fraction follows the rider's current cabin position. The remainder keeps the centred distribution. The cabin supplies a count and signed sums of local X and Z for each section. These first moments determine roll, pitch and the reactions at the pins. During a crossing, the mean position stays within the section's bounds, using support geometry where dimensions are absent. Incomplete positions, inconsistent counts or unsupported loads fall back to the centred distribution. The script count, total mass, boarding decisions and capacity are unchanged.

`Bus::wheel_contacts()` returns the last sampled patches in script axle order, left then right. It includes linked sections. Each record carries the sample position, surface normal and source, signed travel, normal load and slip. The [wheel inspector and route audit](inspector.md#audit-a-route) expose those values without advancing the vehicle.

### Steering wheel feedback

The [wheel input guide](controls.md) covers axes, pedals, calibration and profiles. Force effects are **off by default**. To inspect a calculated signal without actuating any hardware, use a headless run. On a desktop build, list devices first and identify the desired **index** in the leftmost column. The configuration pages number devices from one, whereas `--list-inputs` starts at zero.

```sh
build/omsi-native --game-dir "$OPENBUS_DIR" --headless --frames 5 --wheel-feedback 0
build/omsi-native --list-inputs
```

The headless example prints one `wheel_signal_port=0` line at the end, even in a simulation-only build. This is the final requested signal. A nonzero period with zero amplitude is normal when the script computed an engine-cycle period but requested no vibration. For example, the local warm D92 on dry ground after five ticks requested `spring=0 saturation=0 centre=0 friction=0.1328 vibration=0 period_us=1030`. The command needs no connected controller.

For an interactive drive, substitute the verified index for `0` and start with small gains.

```sh
build/omsi-native --game-dir "$OPENBUS_DIR" --wheel-feedback 0 \
  --wheel-gain 0.10 --wheel-vibration 0.05
```

| Option | Effect |
|---|---|
| `--wheel-feedback INDEX` | Opt in for this launch. The index must be in 0–255. Only an SDL wheel with a valid mapped steering axis is eligible. |
| `--wheel-gain G` | Scale the spring and steering drag. Default 0.25, range 0–1. Zero mutes both. |
| `--wheel-vibration G` | Scale the script's periodic amplitude. Default 0.15, range 0–1. Zero mutes the periodic effect. |

Specifying a gain alone is an error. The host does not import wheel gains or opt-in from saved journeys or Windows controller files. The host keeps reading the controller if effects are absent or rejected. On first active output the desktop reports `wheel_feedback_id`, hardware effect flags and the number of simultaneous effect slots. The ID in this second diagnostic is the live SDL instance ID. The initial numeric index can change on reconnection. If the selected wheel is removed, feedback stays off for the rest of the launch. Recheck `--list-inputs` before starting another session. There is no running-session switch that can arm another device.

#### Signal calculation

The portable library provides `vehicle::Feedback Bus::feedback(float spring_scale=1, float effects_scale=1) const`. Its [implementation](../native/vehicle/feedback.cpp) samples the most recent completed 50 Hz vehicle step. It neither advances the machine nor consumes the contact or random state. Code that needs every collision impulse should sample once per completed tick. A host that polls once after several ticks may miss an intervening impulse.

The recovered [vehicle defaults](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L250) set the spring ceiling to 0.6 at 80 km/h and the drag ceiling to 0.5 at standstill, falling to zero by 10 km/h. The [instance initialization](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L383) copies these values and [publishes the vibration fields](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1534). [TInputMan](../recovered/src/mc_input/TInputMan.c#L2608) scales the local longitudinal speed, the wheel coefficient and the two user gains. Reading the executable's floating constants at `0064A2FC` and `0064A308` gives 3.6 and 0.8.

Let `v` be the absolute forward speed in m/s, `k = 3.6 v`, `g` the spring gain, `e` the effects gain and `μ` the surface coefficient. The table uses `Q` for clamping to [0,1] and rounding to 1/10,000, with ties rounded to even.

| Field | Native calculation |
|---|---|
| `spring` | `Q(0.6 × min(k / 80, 1) × g)` |
| `saturation` | `Q(0.6 × min(k / 80, 1))` when spring output is enabled |
| `centre` | Zero except for a qualifying front-side impact. Negative is left, positive right. |
| `friction` | `Q(0.5 × max(1 − k / 10, 0) × μ / 0.8 × g)` |
| `vibration` | `Q(FF_Vib_Amp × e)` if the script supplies a finite positive period |
| `period_us` | Rounded `10,000 × FF_Vib_Period` in microseconds, limited to 1–65,535,000 when enabled. Nonpositive and invalid inputs yield zero. |

The native tyre solver currently shares the road coefficient across wheels, using 0.85 on dry ground, 0.55 on wet and 0.25 on snow. The recovered formula reads the first wheel's own coefficient. Both directions of travel produce the same steady-state strengths. The simulation makes zero a true mute, including at standstill, and suppresses the complete signal on missing terrain. The local D92 `Script/forcefeedback.osc` computes an amplitude from engine speed and throttle. It usually writes `60 / abs(engine_n)` for the period and has a separate rattle branch writing 8. The [recovered conversion](../recovered/src/mc_input/TInputMan.c#L2745) passes a value multiplied by 10,000 to the [periodic effect](../recovered/src/mc_input/TInputMan.c#L2861). This maps the value 8 to 80 ms. Scripts without suitable vibration fields still receive steering drag and spring through the vehicle solver.

The [original impact calculation](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L12026) uses a side probe at a wheel. The native implementation approximates it with a new head-body collision above 0.3 m/s closing speed. The contact must lie on the outside of a non-pivot axle, within one radius longitudinally, from −0.2 m to one wheel diameter vertically and at least 40% of the track width from the centre. The lateral normal must oppose the side of the hit with magnitude at least 0.25. A negligible forward component, a lever arm of at most one metre or zero steering curvature limit suppresses the kick. For a qualifying impact, with local normal components `nx` and `nz`, axle offset `a` from the rotation pivot and maximum curvature `c`, the normalized spring centre is `clamp(−nz / (a × nx × c), −1, 1)`. The [original transient](../recovered/src/mc_input/TInputMan.c#L2667) sets saturation to 0.5 and spring to full strength. This implementation retains the user spring gain even on that tick. Repeated contact with the same obstacle does not retrigger while continuous.

#### SDL adapter and engine integration

[The SDL adapter](../native/vehicle/feedback/wheel.cpp) resolves the chosen wheel by instance ID on every active update. The controller profile determines the measured neutral and left and right endpoints. For an offset, the adapter inverts the steering exponent and dead zone before converting back to the raw signed axis. A reversed wheel therefore receives a reversed offset. The two directions use matched coefficients, with the condition on the wheel axis. The adapter scales coefficients and sine magnitude to 32,767, saturation to 65,535, and rounds the periodic duration to milliseconds with a minimum of 1 ms. It checks both available and simultaneously playable slot counts. If capacity is limited it assigns active effects in spring, friction, sine order. It skips unsupported effects.

Only focused interactive manual control can produce commands. Pause, a modal setup or command screen, minimizing, focus loss, active automatic driving, demo and drive-file control release the adapter's own effects. Hidden, benchmark, headless and fixed-frame runs do not create the adapter. A session replacement releases the old effects before loading another bus. A lost mapping or failed effect operation disarms the device. Each effect has a finite 180 ms lifetime and receives a fresh run command every 80 ms while active. A blocked presentation thread thus cannot leave an infinite command running. The code never calls a device-wide stop or changes hardware gain, autocentre, wheel range or firmware calibration explicitly. Actual force, waveform bandwidth and motor behaviour depend on the particular Linux driver and device.

A Diligent host can keep `omsi_vehicle` independent of its renderer. Poll `feedback` on the simulation side, copy the six scalar fields into a frame snapshot, and forward that snapshot with foreground and control-mode state to an input backend. Do not serialize SDL handles or port choices in the journey. The optional `omsi_wheel` target supplies the existing desktop implementation.

#### Feedback checks

```sh
cmake --build build --target vehicle-test vehicle-wheel-test vehicle-feedback
ctest --test-dir build -R '^vehicle(-wheel)?$' --output-on-failure
build/native/vehicle/vehicle-feedback "$OPENBUS_DIR" < fleet.tsv > feedback.tsv
```

The desktop-only `vehicle-wheel-test` attaches two virtual SDL wheels and routes commands to a test double. It verifies reversed calibration, neutral position, finite refresh, effect ID zero, muted channels, unsupported effects, limited slot replacement, pause, focus, disconnection, playback failure, profile removal and destruction without commanding a physical wheel. The portable `vehicle-test` covers forward and reverse falloff, surface coefficients, invalid channels, period scaling, an oblique impact and missing terrain. The optional fleet probe uses the [vehicle-fleet inventory](compatibility.md), with one second of warm idle, one second selecting Drive on the brake and six seconds of throttle. It records measured pedal and parking predicates, peak drag, spring, vibration, periods and speed. A zero vibration sample in this short test does not establish that a bus lacks effects at other speeds or over rough surfaces.

### Swept collision query

The CPU solver can consult a caller-supplied `Config::collision_query`. Use `Bus::set_collision_query` to replace or clear it when switching world data. [collision.cpp](../native/vehicle/collision.cpp) supplies the old and proposed vehicle-origin matrices, full box dimensions, local box centre, rear flag and tick duration. X is right, Y up and Z forward. The matrices already include the vehicle's current pitch and bank. The sweep projects the new planar pose, and the later suspension step resolves vertical movement.

A function returning `std::nullopt` permits the entire step. An intersecting path returns `Contact` with a fraction from zero to one, an outward obstacle normal, world contact point, obstacle velocity at that point and an obstacle ID. A nonfinite value, out-of-range fraction or degenerate normal raises an error. The provider should omit pre-existing overlaps if the proposed motion is tangential or separating. The vehicle layer sweeps every body and retains the earliest contact. A tie favors the first body in front-to-back order. `State::contact_section` identifies the body, zero for the head, then 1 through N. The legacy `trailer_contact` flag is true for all positive indices.

The motion fraction is reduced to leave 0.1 mm along the travel path. The solver recomputes its arc at that shorter distance. It estimates contact speed from translation plus yaw velocity crossed with the contact lever arm. The normal component of obstacle motion limits the rolling velocity. A stationary obstruction stops the bus. A slower lead vehicle can limit it to that vehicle's speed. The projection cannot reverse or accelerate the bus. Wheel-slip accumulators clear and the longitudinal acceleration passed to the suspension is capped at one gravity.

`impact_speed` is relative normal closing speed in metres per second. `impact_energy` is the estimated kinetic energy in kilojoules, `0.0005 × total_mass × impact_speed²`. The script `collision` trigger fires when a new obstacle ID is contacted above 0.3 m/s. VM `coll_pos_x`, `coll_pos_y` and `coll_pos_z` are expressed in the head's local lateral, forward and vertical axes. `coll_energy` carries the estimated energy. An uninterrupted contact with the same ID suppresses repeated collision triggers. The solver models longitudinal blocking without impact deformation, lateral rebound or a full rigid-body impulse exchange.

### Fuel, maintenance and repair

The [maintenance controller](../native/vehicle/maintenance.cpp) connects the chassis to the installed fuel, electrical, door, light and collision programs. Rendering and the desktop journal need only the typed methods in [vehicle.hpp](../native/vehicle/vehicle.hpp). A `Maintenance` snapshot reports capabilities separately from faults. For example, `repair` can be true while the quoted time is zero.

| Query or action | Meaning |
| --- | --- |
| `bus.maintenance()` | Read a fresh report without advancing the live VM, consuming its random sequence or firing sounds |
| `bus.set_fuel_fraction(f)` | Initialize a stationary vehicle's scripted tank to a finite fraction in [0,1]. Stop any active pump. Cumulative consumption remains intact |
| `bus.maintain(MaintenanceAction::Refuel)` | Request repeated `veh_tank` calls at 50 Hz while parked at an eligible site |
| `bus.maintain(MaintenanceAction::StopRefuel)` | Stop an active pump, preserving the contents reached so far |
| `bus.maintain(MaintenanceAction::Repair)` | Apply `malfunction_reset` once while stationary. Read `repair_minutes` **before** this call for the clock adjustment |

The logical trigger equivalents are `vehicle_refuel`, `vehicle_refuel_stop` and `vehicle_repair`. They use the same checks. Calls return false for an unsupported operation or a failed precondition. Simulation code should preserve the initial wear index and tank override plus the ordered command inputs for replay. The commands require vehicle speed below 0.1 m/s in either direction, except that an active pump may always be stopped. A stored pump request is cancelled if the next frame is moving, outside the depot, full or no longer gaining contents. An engine cutout or restart uses the engine program's normal interlocks. Refilling an empty tank alone does not turn the starter.

#### Fuel accounting

- `fuel` means a positive capacity and an initialized `engine_tank_content` are available. `refuel` additionally requires a compiled `veh_tank` store to that tank. `refuelling` is the current pump request. `on_depot` comes from the configured location query.
- `litres` is nonnegative tank content. `capacity` is the installed pump's limit. `fraction` is their ratio clamped to [0,1]. `litres_per_hour` reads `engine_consumption_h` and `litres_used` reads cumulative `engine_fuel_used`. Startup ticks can consume fuel before the first user-controlled frame. For trip usage, subtract a snapshot taken at departure. The D92 reference run idled at about 3.17 L/h and took about 0.00088 L in one simulated second.
- The host recognizes a numeric or constant upper bound immediately before `min` and a store to `engine_tank_content` in `veh_tank`. Otherwise it uses `engine_tank_capacity` when valid. A literal may differ from this nominal constant. For example, the DL05 pump limits its tank to 250 while a constant says 400. A C2 can limit pumping to 210 but still divide by 250 for the scripted gauge. The host's usable fraction follows the pump and the installed dashboard keeps its own calculation.
- Fuel names and units here follow the compiled controllers. Some CNG, hybrid and electric profiles inherit a conventional `engine_tank_content` model. Those values are the model's fuel-equivalent units. They do not measure the true pressure of a CNG vessel or charge in a traction battery. The `battery_fraction` field below belongs to the low-voltage starting circuit.
- Trigger the full installed block each tick. On the D92, the pump adds `3 × Timegap` litres up to 250. A tested IVECO gas configuration selects a rate of 1.2 using `bus_cng`. Other programs can replenish a secondary AdBlue, DEF or screenwash reservoir in the same block. The controller stops when the main tank reaches its cap. It does not maintain a separate hose or secondary-only filling state.
- For the explicit initial setting, the host synchronizes the tank and `tank_percent`. Where already initialized, it also updates the previous-content fields `engine_tank_content_last` and `engine_tank_delta` so the new level does not appear as a sudden consumption event. From the next frame the script owns the gauge again. Off-site capacity changes are intended for scenario initialization and testing. The physical pump still requires a matching location.

Several profiles lose fuel at idle more slowly than one half of a single-precision tank increment every 20 ms. A direct rounded subtraction can therefore leave the tank unchanged indefinitely. In installed mode the native controller keeps two small fractional remainders. It enables this only for a compiled block that writes the tank, instantaneous flow and cumulative fuel. Each frame validates **both** stores against the measured rate before applying the remainder.

```text
d                  = engine_consumption_h × Timegap / 3600
expected_tank      = tank_before_frame - d
expected_used      = used_before_frame + d
exact_value        = expected_value + previous_remainder
published_value    = round_to_binary32(exact_value)
new_remainder      = exact_value - published_value
```

The admissible discrepancy for each unadjusted store is `0.501 × ULP(observed) + 0.000001 × d`, where the step is measured toward zero. Empty tanks, zero flow, an independent adjustment or a script that uses another relationship preserve the script's own result. A level or usage discontinuity resets the remainders. Strict mode preserves every single-precision store. The synthetic check uses an idle flow of 0.72 L/h starting from 200 L. After two seconds the installed calculation reports approximately 199.9996 L. The strict script alone remains at 200 L.

#### Service footprint and time

Supply `Config::on_depot` as a callable taking the current head matrix, local full box dimensions and local box centre. The boolean result identifies an eligible station. The default with no callable is false. In the recovered [location check](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L4216) at `007d4fb4`, the program examines depot-marked scenery instances on the active tile and tests the transformed object and vehicle bounds. The [scenery reader](../recovered/src/mc_complMapObj/TComplMapObj.c#L2063) accepts both `[depot]` and `[petrolstation]`. This spatial flag is independent of the HOF depot used by the destination display. [TRoadVehicleInst.Tank](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L4278) at `007d5120` dispatches `veh_tank` only for that flag.

`Config::repair_time_min` is the nonnegative callout time in minutes. The recovered map [initializer](../recovered/src/mc_mapclass/TMap.c#L4000) sets 10, and [global.cfg parsing](../recovered/src/mc_mapclass/TMap.c#L4743) reads `[repair_time_min]`. The native constructor rejects nonfinite, negative or 100,000-and-above values. The selected map should supply its own setting. The [repair dialog](../recovered/src/mc_progMan/TProgMan.c#L17743) at `0070dd58` asks the vehicle for `malfunction_gettime`. A positive duration below 100,000 is eligible. The off-site team delay applies only to a positive quote. The dialog then calls `malfunction_reset` on confirmation and adjusts the clock.

A snapshot calls the compiled estimate on a separate VM with a zeroed stack, the same random seed, system values and reachable numeric locals. The query copies inputs discovered by following macro calls. It cannot mutate the vehicle through callbacks. An unsupported callback, a runtime error, an invalid duration or an absent estimator yields a zero quote. The reset block can still work on a vehicle with no time estimator. `callout_minutes` identifies the included travel component. `repair_minutes` gives the **total**. A driver interface should show that number before applying the repair, then pass it to the application clock and timetable logic. The vehicle-level method applies the mechanical reset immediately and leaves time advancement with the application.

#### Exterior and glass washing

The public vehicle variables `DirtRate` and `Dirt_Norm` are bound by [TRoadVehicleInst](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1541). The [movement calculation](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L13666) integrates the full-body coverage. The application uses lowercase keys in `bus.machine().locals`, and `Dirt_Wiped` can be supplied separately by the installed glass controller. On the D92, `[alphascale]` entries address the respective exterior and windscreen materials. Rendering still depends on the local model's materials and its available artwork.

| Conditions in precedence order | Ghidra x87 operand | Coverage per kilometre |
| --- | --- | ---: |
| Ground snow | `007e5da8` | 0.1 |
| Rain without ground snow | `007e5dc4` | 0.02 |
| Other weather | `007e5dd0` | 0.005 |

The weather object's active record begins at offset 8. Its [precipitation field](../recovered/metadata/layouts.hpp#L60579) is at record offset `0x24` and the [ground snow field](../recovered/metadata/layouts.hpp#L60588) is at `0x4c`. The decompiled reads consequently appear at offsets `0x2c` and `0x54`. The host accepts the optional system input `weather_snow_cover`, positive for snow cover. Otherwise it uses `streetcond == 2`. The rain case uses `preciptype == 1`.

At each physics tick, `dirtrate = abs(speed_m_s) × coverage_per_km / 1000`. The host integrates `dirt_norm` using the tick duration in seconds and clamps the result to [0,1]. Forward and reverse travel contribute equally. The script sees the same rate and controls `dirt_wiped`. The synthetic check uses 10 m/s for one tick under each condition and observes a total normalized increase of 0.000025.

Use `bus.trigger("vehicle_wash")` to begin exterior cleaning and `bus.trigger("vehicle_wash_stop")` to interrupt it. `vehicle_washing` is 1 during the operation. The same stationary and site checks as refuelling apply. Pumping and washing are mutually exclusive. A repair request stops both. The [original wash method](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L4292) at `007d5158` dispatches `veh_wash` and subtracts the elapsed milliseconds divided by 1,000 from full-body dirt. A complete layer therefore takes one simulated second to remove. A clean vehicle declines a redundant request. The native controller releases the request once the full-body layer is clear and the installed `veh_wash` has cleared the separate glass layer or stopped making progress. A missing script can still leave the exterior clean. This service is distinct from the driver's washer pump and blade controls.

The installed D92 test starts with 0.75 body and 0.50 glass coverage. After 0.20 seconds at the depot the readings are 0.55 and 0.30. It stops the operation, restarts it, then verifies both layers are zero and the request is released.

The `Maintenance` snapshot exposes `washing` while the site service is running. Use `dirt` for the body layer and `dirt_wiped` for the windscreen. Both are fractions in [0,1]. `dirt_rate` is the current increase per simulated second from travel, before any cleaning. The separate `Climate::washing` signal belongs to the driver's windscreen washer. The [maintenance census](compatibility.md#maintenance-probe) exercises body and glass removal across the installed fleet.

#### Fault indications and parked tests

The [collision input](#swept-collision-query) feeds the installed damage thresholds. `engine_fault`, `transmission_fault` and `electrical_fault` read the three general failure latches. `door_fault` checks the automatic rear door reopen probability and recognized front, back and combined door failure variables. `failed_lamps` counts negative script-owned `lights_*_lifetime` values. `battery` indicates a scripted `elec_battery_load` and `battery_fraction` reports that charge clamped to [0,1]. `flat_battery` follows the MAN repair test of internal resistance above 0.05 Ω and engine speed below 400 rpm. An old battery can satisfy this condition with more than zero reported charge.

The following deliberate scenario events are optional. Supply the names through `Bus::trigger` while stationary and with the pump inactive. The vehicle must have runtime loads and repair stores for the relevant fields. The battery also requires its resistance in the estimate. An unsupported, already active or blocked incident returns false. The host sets an initial fault state only. Subsequent consequences run through the original scripts and can depend on power, engine state, current door travel or transmission selection.

| Logical event | Initial change | D92 depot quote |
| --- | --- | ---: |
| `vehicle_fault_engine` | Set `engine_failure_general`, allowing the combustion controller to disable injection | 75 min |
| `vehicle_fault_transmission` | Set `antrieb_failure_general` | 75 min |
| `vehicle_fault_electrical` | Set `elec_failure_general` | 20 min |
| `vehicle_fault_door` | Set the remaining automatic rear-door cycles to −1 and the reopen threshold to 100, covering its `random 100` draw | 5 min |
| `vehicle_fault_lamp` | Expire the first supported low beam, main beam or left indicator bulb by setting its lifetime to −1 | 5 min |
| `vehicle_fault_battery` | With the engine off and below 400 rpm, set starting-battery load to zero, age to five and initial resistance to 0.096 Ω | 40 min |

The battery program recomputes the next resistance and voltage from its installed curves. The D92 replacement script changes the battery age, restores charge and requests a jump start. That action can turn the engine back on. A light replacement can draw a new lamp lifetime. The collision reset also draws new damage thresholds. Inspect the next snapshot and vehicle state after the reset. A successful call alone cannot guarantee every warning on a particular dashboard will clear.

The installed test also exercises a scripted low rear impact of 1,100 kJ at local longitudinal −5 m and height 0.9 m. On this D92 it sets electrical and transmission failures. The transmission branch stores a one on the top of the stack before the subsequent engine comparison, so the engine latch stays clear in that run. The measured quote is 95 minutes in the depot and 105 minutes off site. Separate tests verify engine cutout on a deliberate engine failure and on an empty tank, a one-second refill delivering three litres, manual restart, battery replacement, a lamp failure and the rear-door malfunction.

#### Wear setting

The original [options translation](../recovered/src/mc_Form_Main/TForm_main.c#L5159) and [vehicle setup](../recovered/src/mc_progMan/TProgMan.c#L16295) supply a lifetime multiplier to the initialization scripts. Set `Config::wear_lifespan` to a settings **index** from 0 through 4 before constructing the bus.

| Index | `wearlifespan` passed to scripts |
| ---: | ---: |
| 0 | 1,500,000 |
| 1 | 0.01 |
| 2 | 0.1 |
| 3 | 1, the native default |
| 4 | 10 |

Large multipliers extend scripted life. The D92's routine wear trigger also checks for values below one million. Index 0 consequently suppresses that periodic calculation. It does not prevent explicit scenario faults or damage from a collision. Index 3 keeps the previous native initialization. Profile scripts decide how to scale lifetime, cycle count, battery age and lamp wear. This host adds no independent random failure timer. A replay needs the same settings index, vehicle number, seed and script content.

See the [installed maintenance survey](compatibility.md#maintenance-probe) for the fleet measurements and unsupported cases.

### Articulated buses

[articulation.cpp](../native/vehicle/articulation.cpp) and [dynamics.cpp](../native/vehicle/dynamics.cpp) follow a chain of forward-facing sections. Each child has one axle, a type 1 joint and shared script state. A link resolves relative to its parent and must stay inside the original head directory. Cycles, a combined total above 32 axles, unsupported orientations, incompatible joint types, a missing anchor and nonphysical link geometry fail at load time. All bodies use one machine, throttle and gearbox. `Bus::trailers()` returns a borrowed span in front-to-back order. `trailer()` returns a pointer to the first linked body or null for a rigid vehicle.

| Record | Interpretation |
| --- | --- |
| `[couple_back]` | Linked filename and reverse flag |
| `[coupling_back]` | Parent anchor in the file's lateral, longitudinal, vertical order |
| `[coupling_front]` | Rear-section anchor in its local frame |
| `[coupling_front_character]` | Maximum relative yaw, minimum and maximum pitch in degrees, then coupling type |
| `[scriptshare]` | Rear section shares the parent's numeric and string variables |

The GN92 has two unpowered front-section axles. Its 7,200 kg rear section contains the only driven axle. A straight vehicle places the section origins about 8.5 m apart. The distance from the pin to the driven axle is 4.556 m. Both tested AG280s instead drive the second axle under the head. In each case rear wheel variables use index 2. The host computes driven RPM, available grip and braking over all six contact patches. The physics layer can run even when exterior meshes cannot be read. In the development installation the GN92 exterior meshes were unavailable to the native reader. Both AG280 exterior sections loaded normally.

**Supporting the chain.** The unladen centre of mass is the origin of each rear body. Work from the last section toward the head. Let `m` be that section’s loaded mass, `f` its front anchor coordinate, `a` the axle coordinate, `b` the rear anchor coordinate and `P` the downward load transferred from the child in kilograms of equivalent mass. Start with `P = 0` at the last body. The passenger moment `M_z` in kg·m is zero with the standard distribution.

```text
drawbar = f − a
axle_mass = (m f + P (f − b) − M_z) / drawbar
P_next = P + m − axle_mass
```

The final reaction loads the head at its pin, contributing to pitch and roll moments. A section with no supported axle mass or a head lifted off its axles fails validation even after falling back to the centred distribution. For one trailer with centred weight the rear axle carries the fraction `f / (f − a)` of that section's loaded mass.

**Steering and force transfer.** Work forward from the head. Initialize the signed distance factor `u = 1` and change in heading per head metre `w = curvature`. For a parent pin at `x,z`, parent pivot `p`, relative yaw `α`, child front-anchor lateral offset `h` and child drawbar `L`, propagate the ratios below.

```text
forward = u − w x
right   = w (z − p)
w_child = (forward sin α + right cos α) / L
u_child = forward cos α − right sin α + w_child h
```

Each following step uses its parent's new ratios and axle pivot. Tractive work is weighted by `u_child` and braking by its absolute value. The grade contribution sums the load and slope under each section. The host reads each wheel’s surface before committing the candidate pose. A missing sample at any axle halts the entire chain without leaving partially updated positions.

**Following the coupling.** Let `d` be the displacement of a parent pin, `R` and `F` the child's previous right and forward directions, and `Lh` its horizontal pin-to-axle distance. The no-sideways-displacement condition at the midpoint heading yields `2 atan2(dot(d,R), 2 Lh + dot(d,F))` for the yaw increment. It applies in forward and reverse travel. Relative yaw is clamped to the authored limits. The limit allows lateral slip without modelling damage.

**Suspension and feedback.** The two spring-supported wheel heights set the target bank. The pin and average target axle height define pitch. A first-order response at 12 per second smooths attitude changes. Each origin equals the world-space parent pin minus the rotated child anchor. Parent and child pins remain coincident under pitch and roll. `Trailer::joint_yaw` and `joint_pitch` are the immediate parent angle minus the child angle in radians. The VM receives the same signed angles in degrees. Visual AG280 steering animation can include an additional factor. The mechanical model uses a passive rolling axle.

```cpp
std::size_t section = 0;
for (const auto& rear : bus.trailers()) {
    ++section;
    const auto world = rear.transform();
    const auto& file = rear.bus;
    const auto& animation = bus.machine().locals;
    // Cache file resources at load. Multiply world by animated part matrices.
}
```

The rear door control inspects the aft trigger for a direct call to the third door group. The 1979 manual panel maps one front switch to both boarding leaves and the aft switch to all remaining pairs. Automatic controllers instead use the passenger request and hold triggers for the available groups. The installed tests open and close the third door, release the brake and turn at 42 percent steering with 80 percent throttle for eight seconds. The measured joint angles were 19.00° on GN92, 19.49° on AG280/1979 and 19.47° on AG280/1981. The synthetic coupled test also verifies pitch and yaw bounds, a heading wrap through π, reverse tracking, a missing rear tile, bank and pin coincidence. [Passenger routing](passengers.md) covers walks across the joint.

For both three-body models the ten-second turning test used 90 percent throttle and 40 percent steering. The 325 reached 30.53 km/h with relative yaw 21.42° and 20.31°. The 525 reached 30.53 km/h with 21.42° and 20.31°. Each test checks both pins every tick to 0.1 mm. The synthetic chain also exercises a missing final ground contact, reverse tracking and a collision affecting only the last section. The render and sound hosts use the same transforms for the meshes, footsteps and installed rear sound graphs.

### Feedback consumed by scripts and graphics

| Signal | Units and meaning |
| --- | --- |
| `State::speed`, `speed_kmh` | Signed ground speed in m/s and km/h |
| `velocity`, `velocity_ground` | Script speedometer from driven wheels and ground speed in km/h |
| `n_wheel`, `wheel_rotationspeed_i_l/r` | Reference and individual tyre RPM |
| `wheel_rotation_i_l/r`, `axle_steering_i_l/r` | Radians, suitable for installed animation scale factors |
| `axle_suspension_i_l/r` | Signed spring travel in metres |
| `a_trans_x`, `a_trans_y`, `a_trans_z` | Lateral, longitudinal and vertical acceleration in m/s², preserving script axis order |
| `kmcounter_km`, `kmcounter_m` | Initial reading plus absolute travel, split as described under [odometer wheels](#odometer-wheels) |
| `State::drive_force`, `brake_force` | Delivered traction and available braking after contact limits in newtons |
| `State::gear`, `transmission_gear` | Requested selector and scripted transmission gear |
| `State::door_front`, `door_rear` | Largest fraction among the two front leaves or among all remaining leaves respectively |
| `articulation_i_alpha`, `articulation_i_beta` | Signed relative yaw and pitch in degrees, with i starting at 0 for the first joint |
| `State::manual`, `manual_gear`, `clutch` | Active manual gearbox, lever position and physical pedal travel |
| `State::indicator_left`, `indicator_right` | Instantaneous flashing lamp state |

The scene basis is X right, Y up, Z forward. `State::transform()` uses column vectors and composes translation, yaw about +Y, nose-up rotation about −X and roll about +Z. Multiply this by each model-part transform. For a cab camera transform the local position as a point and the viewing direction as a vector. Camera yaw and pitch are radians. FOV remains in degrees for conversion at the projection boundary. A Diligent backend can read the same matrices and animation channels. Handedness and clip-space conversions belong in that backend.

### Odometer wheels

The odometer belongs to the vehicle. `State::distance` counts the absolute metres travelled since the native session began, including reverse movements. The imported vehicle in `Situations/Linie 5.osn` therefore starts with a dashboard reading of 152207.886 km and zero journey distance. Teleporting the bus preserves both counters. The [situation importer](situation.md#saved-instrument-inputs) restores a reading only for the original vehicle and number.

For a newly placed vehicle the [BUS reader](../native/vehicle/spec.cpp) accepts a pair of whole numbers in `[kmcounter_init]`. The base year may be 0–9999 and annual mileage 0–10,000,000 km. The [original loader](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L277) initializes both defaults before [applying the two authored values](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L1850). The [instance constructor](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1968) adds delivery distance and applies a random variation to accumulated annual mileage.

```text
age_years = max(0, year - base_year + day_of_year / 365)
delivery_km = 8 + draw_1 / 10
factor = 1 + 0.2 * (draw_2 - 50) / 50
start_km = delivery_km + age_years * annual_km * factor
```

January 1 is day 1. Leap years retain the denominator 365. Both draws are integers from 0 through 99. The native implementation isolates them from the vehicle scripts so changing an odometer cannot move the script random sequence. Starting with the configured unsigned 32-bit seed, it folds in each unsigned fleet-number byte using `seed = 31 * seed + byte`. Each draw advances `seed = 0x08088405 * seed + 1` modulo 2³² and returns the upper 32 bits of `100 * seed` computed at 64-bit precision. A new placement is reproducible on the same date with the same seed and number. The saved or generated reading remains fixed across midnight. The original executable used shared random state, so a newly generated value can differ from one generated by a Windows session.

The [publisher](../native/vehicle/dynamics.cpp) follows the [independent truncations in the vehicle](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L5532).

```text
kmcounter_km = floor(start_km) + floor(distance_m / 1000)
kmcounter_m  = (start_km - floor(start_km)) * 1000 + fmod(distance_m, 1000)
```

With a 152207.999 km start and 2.2 metres of travel, the first channel is 152207 and the second is 1001.2. The mechanical wheel script combines both, carries the rollover and animates the tenths wheel. Reducing the second channel modulo 1000 a second time would drop one kilometre. Inputs use double precision up to the script boundary. Individual script values and model animation channels use single precision. [Synthetic checks](../tests/vehicle/vehicle.cpp) cover the carry, the fleet draws, reverse travel, a date before delivery, invalid readings and independent journey distance.

### Timetables, signs and stops

The existing [depot](../native/depot.cpp) and [service](../native/service.cpp) code supplies the vehicle callbacks. `Config::selection` chooses the tour and trip in a `.ttl` line file or the profile and start time of a direct `.ttp` trip. At startup, the schedule's destination name selects a matching depot terminus. Numeric lines and terminus codes identify the depot route. The host publishes line, route, terminus and current stop inputs to IBIS. Installed scripts generate the matrix strings. Bitmap flips take simulated time.

`set_stop(index)` addresses the timetable. When a route has a matching stop name the IBIS index uses the depot's stop list. Grundorf line 76 illustrates why the indices differ. Two starting stands both use Bauernhof in the timetable. Nordspitze is timetable index 2 and depot route index 1. The host computes delay as current service time minus the selected stop's planned departure. A false result from `set_sign(line, code)` preserves the existing sign when the code is absent. The basic line encoder expects a decimal line number. Unusual suffixes and roller displays can require the installed model's specific triggers.

#### Following an ordered stop list

When two adjacent entries use the same name, an advance still changes the timetable index and associated departure. The driver panel stays at that name and receives no additional button press. A later visit separated by other stops can have the same name. The matching routine walks the current leg's HOF route in order from the leg origin. It advances only after a match. A final unmatched name falls back to a whole-route search so that manually selected stops can still display.

For a distinct name the host publishes the incoming timetable index and delay **before** pressing `IBIS_vor` or `IBIS_rueck`. A script reading `GetTTBusstopIndex` sees the incoming schedule entry. A different script can increment its own previous IBIS index during the same trigger. The host then synchronizes the HOF cursor, calls `IBIS_RefreshBusstop` if present and writes the actual timetable name to `act_busstop`. An out-of-bounds advance returns false. Explicit `set_stop` raises `std::out_of_range` for an invalid index.

At warm startup some printers erase the sign on their first powered frame. The vehicle restores the selected destination after stabilization when the route or terminus code was cleared. A recognized EFAD printer also receives the line and terminus index in `efad_int_linie` and `ziel_aktuell`. Its frame script uses both values to decide whether automatic progression is active. The explicit-select path synchronizes `efad_stopno`, the ATRON current and last stop, `IBIS_TTBusStop` or `IBIS_LastAnnouncementPlayed` for the families using those fields. Controllers that track `index_przystanek` receive the current HOF stop ID in both the current and previous fields. This prevents a second automatic advance on the next frame. A distinct forward advance can supply a [local announcement candidate](audio.md#stop-announcements) to the audio graph. Silent positioning and reverse selection supply no such candidate. Entering a scheduled `stopping == 2` waypoint uses the silent IBIS button if available and suppresses the announcement hint. The simulated clock, absolute dispatcher stop, local script stop and depot cursor still advance. The following ordinary passenger stop is eligible for spoken output again.

#### Consecutive trips in one bus

The route planner can prepare a merged `Schedule`, typically a chain of consecutive trips on the same tour. Supply it as a `std::shared_ptr<const Schedule>` in `Config::prepared_schedule`. The constructor takes a private value copy, so a change in one bus cannot mutate another bus's shared input. The caller owns the decision to join trips and must preserve a monotonically ordered sequence of service-day arrival and departure values. The host does not deduplicate the route planner's stops.

```cpp
openbus::vehicle::Config config;
config.bus = vehicle_path;
config.depot = depot_path;
config.prepared_schedule = merged;
config.service_boundaries = {7, 13};  // Inclusive ends in this 14-stop example
config.time = local_time;
openbus::vehicle::Bus bus(config);

// At the shared terminal, with the current stop already selected.
bus.set_service(next_trip.line, next_trip.target, next_trip.profile, 1);
```

`set_service` updates line, destination and profile on the host schedule. It preserves the stop vector and current index, simulation time, vehicle pose, current engine and gearbox state, script memory, passenger load and articulated bodies. The method clears the old IBIS input and stop cursor, looks up the new HOF terminus and refreshes the displayed stop. If no terminus matches, it clears the old sign and route indices and retains the new text in the operating state. Calling it without a timetable raises `std::runtime_error`. The route planner separately manages layover, passengers, fare choices and departure permissions.

`Config::service_boundaries` contains the inclusive last absolute stop of each leg. The list may be empty. Otherwise the bus requires nonempty timetable stops, strictly increasing end indices and an end index equal to the final timetable index. The start of leg zero is zero. The start of a later leg is the preceding end. These overlapping intervals let two duties call at a single shared stop with one arrival and one departure. With the example above, the dispatcher keeps absolute index 7 throughout the change.

| Query or consumer | Before `set_service` | After `set_service` |
| --- | ---: | ---: |
| `Bus::state().next_stop`, `Bus::host().next_stop` | 7 | 7 |
| Script `GetTTBusstopCount` | 8 | 7 |
| Script `GetTTBusstopIndex` | 7 | 0 |
| Script lookup of Krankenhaus by `GetTTBusstopName` | 7 | 0 |
| First valid script arrival/departure index | 0, absolute 0 | 0, absolute 7 |
| Last valid script arrival/departure index | 7, absolute 7 | 6, absolute 13 |

The optional fourth argument of `set_service` is the zero-based leg. Pass it when seeking backward, restoring a save or waiting at a shared terminal before departure. If omitted, the first leg ending strictly after the current stop wins, clamped to the final leg. An explicit index that excludes the current stop raises `std::out_of_range`. With no boundaries, callbacks see one timetable and a change uses the current stop as its HOF search origin.

[The vehicle callback](../native/vehicle/vehicle.cpp) handles `GetTTBusstopCount` and `GetTTBusstopIndex` directly for a segmented timetable. `GetTTBusstopName`, `GetTTBusstopArr` and `GetTTBusstopDep` convert the script's top numeric stack entry to an absolute one before delegating to `VehicleHost::handle`. A negative or out-of-range input is forwarded as −1. During a seek outside the active leg, the local current index is −1 until the caller selects a compatible service. The original arrival and departure seconds stay unchanged. These rules keep the trip printer and announcement logic in step with the selected service while preserving absolute dispatcher progress.

The installed test joins both directions of Grundorf 76 into 14 timetable stops. The D92 changes service at index 7, Krankenhaus. Its next distinct return call is Einsteindorf Ausbau. The independent fixture checks a loop with two visits to the same name, a duplicate starting stand, an unmatched sign, const-input ownership and both directions of script index publication.

#### Service-day arithmetic

`GetTTDelay` reports seconds, positive when late. Let `D = floor(first_departure / 86400) × 86400`, `t` be the local time at startup or the last explicit clock change, and `k` be the number of service ticks since then. For the selected entry the host computes `D + t + k / 50 − departure` in double precision, then converts once to the script's float. This preserves fractions near midnight without changing the timetable. A 25:12 departure at local 01:12 starts at zero delay. A 23:59:59 start followed by 1.5 s of motion reaches 00:00:00.5 on the next calendar date and gives −1.5 s against a 24:00:02 departure. The same service-day anchor remains in effect across the merged legs.

For an in-progress duty, supply `Config::service_day` explicitly. The selected stop's service time then uses `(current_civil_date − service_day) × 86400 + local_seconds`. The difference is a signed count of calendar days. The host subtracts the unmodified scheduled departure. A trip beginning yesterday can already be 24 hours into its service clock when the wall clock shows 00:00:01. Joining 12 seconds before a trip starting at midnight tomorrow instead gives service time −12. The date override remains effective after `set_date`, `set_time` and midnight rollover. Invalid dates fail construction. Without the override the first-departure rule above is unchanged.

## On-board controls and displays

For keyboard and controller operation, read the [console walkthrough](terminal.md). [TerminalController](../native/vehicle/terminal.cpp) is a CPU-side adapter over the bus's installed script program. It takes no dependency on SDL, the desktop panel, a renderer or a ticket counter. A Diligent application can draw the numeric values and UTF-8 strings returned by `Bus::terminal()` with its own text pipeline, or draw the separate scripted textures described below.

### Reading a panel

The returned `Terminal` is a value snapshot. Call it on the simulation thread after applying trigger input or advancing the simulation. A second call can reflect a transition even if the overlay is closed. Display strings are copied, converted from UTF-16 to UTF-8, split on the script's `@` line separator and stripped of trailing blanks and empty lines. Embedded line breaks remain newlines.

| Field | Meaning |
| --- | --- |
| `ibis` | Both line selection and confirmation triggers exist |
| `efad`, `afr4`, `ticketer`, `atron`, `wayfarer` | The corresponding group of printer and frame or take controls exists |
| `printer` | A regular button printer or an alternate adapter is available. Power, a suitable screen and a sale are separate conditions |
| `mode` | Numeric IBIS mode, EFAD mode, ATRON mode or AFR4 display panel. Values are specific to the script family |
| `input`, `digits` | Current numeric IBIS value and number of entered digits. EFAD and ATRON use their own input text. Keep the count to reconstruct leading zeros |
| `line`, `route`, `destination` | Script's numeric line, route and terminus code. These can show provisional values while input is invalid. Use `State::line` and `State::destination` for the last accepted sign |
| `panel`, `interior` | Operator display and passenger-facing text when supplied. A model can expose only one |
| `fare`, `printing`, `ticket_display` | Controller's selected or submitted ticket, busy state and text. A negative fare usually means empty. A handover may leave the script's default selection highlighted |
| `fare_mask` | Bit `i` identifies a supported logical product key for `0 ≤ i < 12`. Intersect with the loaded ticket count. A bit remains set while another page, power loss or an active print job temporarily blocks selection. ATRON skips product 6, AFR4 maps the first five keys and a WF150 with both scroll controls can reach rows beyond the first four |

### Applying buttons

`Bus::trigger` accepts case-insensitive names with an optional `trigger:` prefix. Use the real installed trigger for an authored cockpit hotspot. Send its corresponding release trigger if present. Logical names beginning with `terminal_` map through the adapter. A successful logical press queues at most one matching `_off` entry until the next complete script frame. This is important for ALMEX and EFAD, whose frame code samples button latches. Raw controls preserve their own press and release edges.

A false return indicates an unsupported button, rejected button precondition or an attempt to advance beyond the active timetable. A true return indicates that the command reached its handler. The vehicle script can still decline the request, beep, enter an error mode or wait for power. Check the subsequent snapshot. Never assume a valid ticket or sign from the return value alone.

```cpp
// The D92 on Grundorf 76, with the parking brake engaged.
for (const auto* key : {"line","0","7","6","0","0","enter","route","0","2","enter"}) {
    if (!bus.trigger(std::string("terminal_") + key))
        throw std::runtime_error("missing IBIS button");
    bus.step(.04f, {});
}
const auto panel = bus.terminal();
const auto displayed = bus.state().destination;     // Bauernhof
const auto assigned = bus.host().schedule->target;  // Krankenhaus
```

This example advances simulated time. Interactive callers should send one press per real input and let the existing game loop advance the bus. [The recorded example](../examples/terminal.drive) spaces the keys over several simulation ticks. The [fleet diagnostic](compatibility.md#console-and-printer-probe) tests the same entry with a local depot for each vehicle.

### Sign, duty and stop ownership

* `terminal_line`, `terminal_route`, `terminal_destination`, `terminal_0` through `terminal_9`, `terminal_clear` and `terminal_enter` map to the installed fields, digit triggers, erase and confirm actions. On the standard IBIS, line/course, route and destination use modes 1, 2 and 3. A successful return to 0 or 8 allows the adapter to adopt the sign. A HANO controller can route through a transient mode 10. Its pending next mode 8 denotes an accepted route. Its line-only transition also requires the stored complete line to equal the submitted value.
* Confirmation publishes the accepted line and HOF route name. A terminus must have an in-range index and matching code before it replaces the accepted destination. An invalid route can leave the panel in its own error state with the previous valid sign intact. A zero line can clear the selected sign. The adapter leaves the dispatcher target, timetable and passenger progress alone during a manual sign change.
* `terminal_previous`, `terminal_next` and `terminal_silent` select IBIS back, advance or silent advance. When a powered idle panel still indicates the assigned service, the normal IBIS triggers also advance the host timetable. The same linkage applies to logical EFAD up and down. A distinct forward stop may request an announcement. A different manually signed route can progress on its own HOF list. The next explicit service selection resynchronizes the sign.
* The EFAD uses `efad_klikrs` and `efad_ksonderz` for line and destination entry. The script applies `efad_kok` during a frame. The adapter adopts a confirmed line on leaving mode 14 and a valid destination index on returning from 17 to 0. The line and target memory fields also receive service assignments to survive a delayed boot. This family lacks the same numeric route field as the standard IBIS.
* The Hamburg ATRON and the London Wayfarer have distinct service-ready start sequences. The former selects the loaded tour and keeps its own last-stop cursor. The latter shares the console with iBus. It presents four fare rows with scroll controls. The [printer notes](ticketing.md#other-service-ready-panels) cover availability and timing.
* Printer aliases are `terminal_fare_0` through `terminal_fare_11`, `terminal_print`, `terminal_cancel` and `terminal_take`. The actual fare pack, controller and current screen limit the accepted set. See the [counter protocols](ticketing.md#issuing-the-ticket) for handover and change.

## Script-controlled displays

The EN92 sign uses the script texture callback family. [script_texture.cpp](../native/vehicle/script_texture.cpp) supplies per-bus CPU images with straight RGBA bytes in top-left row order. Supply the declared model dimensions and a glyph lookup before constructing the bus so its initialization block and warm start see the correct canvases. The library callback below returns the original font atlas and coordinates from the installation-scoped asset library.

```cpp
auto model = library.model(config.bus);
config.script_textures = model->info().script_textures;
config.glyph = [&library](std::string_view name, char16_t ch)
    -> std::optional<openbus::vehicle::ScriptGlyph> {
    auto g = library.glyph(name, ch);
    if (!g) return {};
    return openbus::vehicle::ScriptGlyph{
        g->atlas, g->x, g->y, g->width, g->height, g->advance
    };
};
```

`Config::fonts` identifies the directory used for `GetFontIndex`. Its ordinal maps back to a font name for the glyph query. A custom host may provide `Config::texture_source` for `STLoadTex` to resolve named bitmaps in the installation. A missing replacement leaves the previous image available.

For each bound script texture, cache `texture_revision(index)` and upload `*script_texture(index)` after that revision changes. An absent index returns zero and a null pointer. The borrowed image is mutable across ticks. A rendering thread can retain an immutable copy for each new revision. `MaterialBinding::script_index` drives an ordinary material texture. `script_alpha_index` supplies the alpha channel for a transparency map. A graphics backend can regenerate mipmaps on upload.

| Callback | Operand order from the script | Behavior |
| --- | --- | --- |
| `STNewTex` | index | Clears the base level and advances the revision |
| `STLock`, `STUnlock` | index | Enables pixel access, then publishes changed pixels in one revision |
| `STFilter` | index | Preserves the CPU base level. Filtering is performed by the renderer |
| `STSetColor` | index, alpha, red, green, blue | Sets a per-canvas drawing color with channels in the range 0 through 255 |
| `STDrawPixel`, `STReadPixel` | index, x, y | Writes or reads the current color at one pixel |
| `STDrawRect` | index, x0, y0, x1, y1 | Fills the clipped rectangle including its final column and row |
| `STCopyColor` | source, destination | Copies the current color between slots |
| `STGetR`, `STGetG`, `STGetB`, `STGetA` | index | Replaces the numeric top of stack with the selected channel |
| `TextLength` | font index and string stack top | Returns glyph widths plus spacing between characters |
| `STTextOut` | index, x, y, font, mode, spacing and string stack top | Copies glyphs, using texture RGB in mode 1 or drawing RGB otherwise. Mode 2 skips zero-mask pixels |
| `STLoadTex` | index and string stack top | Resolves and scales an optional source image |

The implementation follows the local Ghidra callback at `TComplMapObjInst.ScriptCallback`, address `007bb224`. The Ghidra MCP function queries for `005d6cb0`, `005d6dc0` and `005d686c` confirmed text width, extra spacing and per-glyph mask behavior. Two stack effects deserve care. `STDrawRect` reads five numeric arguments and pops three. `STTextOut` reads six numeric arguments and pops five plus one string. These effects are covered by the synthetic vehicle test. Drawing clips to the image boundary. The CPU host limits each surface dimension to 8,192, the combined base levels to 32 Mi pixels and each frame to 8 Mi pixel operations.

For an installed-data check that also exercises the asset library, build and run the optional `vehicle-sign` target.

```sh
cmake --build build/vehicle-check --target vehicle-sign
build/vehicle-check/native/vehicle/vehicle-sign "$game"
```

On the local EN92, line 76 toward Krankenhaus lit 1,480 pixels on the 128 × 32 red-channel source and 72,520 nonzero alpha pixels on the 1,024 × 256 panel. Selecting Bauernhof produced 1,358 source pixels and 66,542 panel pixels. Both outputs preserve the installed script's 7 × 7 illuminated squares. The test verifies that the revision advances and that the integrated machine reports no unhandled callbacks for this sequence.

### Saved cab verification

The [installed-data test](../tests/vehicle/cab_parity.py) uses the SD84 in `Situations/Linie 5.osn`, Berlin-Spandau on 29 September 1986 at 15:10. Point `OPENBUS_DIR` at the read-only game directory. The first invocation needs only Python and the native host. The second also needs Pillow, a Vulkan driver and the matching local Windows capture. Both isolate preferences and saved journeys in a temporary directory. Choose a new output filename to keep earlier captures.

```sh
host=build/vehicle-dev/cmake/omsi-native
python3 tests/vehicle/cab_parity.py "$host" "$OPENBUS_DIR"
SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1 \
  python3 tests/vehicle/cab_parity.py "$host" "$OPENBUS_DIR" \
  --reference build/lab/gl-cab/cab.png \
  --capture build/vehicle-dev/cab-views/cab-parity.png
```

The first 30 ticks use the [saved instrument inputs](situation.md#saved-instrument-inputs). The odometer shows 152207 km with another 886 metres on the lower wheel. The tank contains 111 litres. Battery power lights the battery, master warning and parking brake lamps. The key selects parking lights. The engine remains stopped until the driver presses **I**. The IBIS retains destination 231, line and route zero and route index −1. The exterior line remains 5. The wet glass starts at 1 on all three authored channels. The test also checks script callback handling, a 30 + 30 tick resume against a continuous 60 ticks, malformed instrument rows, and the fleet number, cold start, demonstration, fuel and rain overrides.

For the optional comparison, the host uses `--camera cab --frames 30 --size 946x672 --hidden --no-ui --no-audio`. The script accepts a 946 × 672 client image or strips the two-pixel side borders, 19-pixel title area and two-pixel bottom border from the 950 × 693 window. Each score averages the absolute differences of all red, green and blue bytes in its rectangle. No image registration, rescaling or colour correction enters the scores. Lower values indicate closer agreement. These measurements include the concurrent changes to weather, lighting, draw order and vehicle controls.

| Region | Earlier native `sd84-linie5.png` | Revised native `lighting-v2.png` |
| --- | ---: | ---: |
| Full client | 13.29 | 8.12 |
| Dashboard | 10.13 | 5.21 |
| Gauges | 11.18 | 6.45 |
| Odometer | 19.65 | 13.47 |
| Warning lamps | 13.31 | 5.44 |
| IBIS | 12.38 | 9.43 |
| Steering wheel | 9.32 | 4.65 |
| Road through glass | 11.60 | 3.86 |
| Sky through glass | 14.83 | 6.33 |

A separate ±4 pixel search found its lowest error at zero offset for the gauges, warning lamps, IBIS, steering wheel and left mirror. The test fails if any best offset exceeds two pixels on either axis. Disabling mirrors changed 9,591 pixels by more than five levels in at least one channel. Their enclosing rectangle ran from (0, 300) to (52, 583), excluding the right and bottom edges. This checks the placement and clipping of the reflection. The reflected scene can still differ.

The measured view has residual differences in lamp intensity, wheel lettering, gauge readings, rain distribution and reflected light. The simulator primes the pneumatic circuits and lets the original scripts settle, so the pressure and battery voltage can differ from the saved snapshot. Glass with no script value for `Envir_Brightness` uses full material opacity scaling. The SD84 scene report records `vehicle_body=partial` and `vehicle_substitute=0`. Three protected meshes in `MAN_SD200/Model/SD_Generic` remain unavailable, namely `seitenschild.o3d`, `seitenschklemme.o3d` and `schildFrnt_t.o3d`. They concern a side sign, its clip and a front sign interaction. The forward view shows no corresponding hole. The comparison does not cover those side views or the interaction.

## Evidence and limits

The native design uses read-only Ghidra analysis of the locally supplied executable, installation metadata and live behavior of the interpreted input scripts. The addresses below identify the examined build. Different builds may move them. They can be located by class and method using `recovered/metadata/methods.tsv` and the corresponding per-class files under `recovered/src`. The native implementation contains independent C++ code.

| Original method | Address | Relevant observation |
| --- | --- | --- |
| `TComplMapObj.LoadFromFile` | `007b432c` | Mass, inertia spelling and X, Z, Y file order |
| `TRoadVehicle.LoadFromFile` | `007cb520` | Vehicle-specific geometry and axle fields |
| `TRoadVehicleInst.Initialize2` | `007d00e4` | Numeric script bindings, pedals, tachometer, acceleration axis mapping and occupancy |
| `TRoadVehicleInst.InitScript` | `007d21d0` | Script initialization stage |
| `TRoadVehicleInst.ScriptCallback` | `007d2aec` | Host callback dispatch |
| `TRoadVehicleInst.Calculate` | `007d5374` | Per-frame control and vehicle update context |
| `TRoadVehicleInst.CalculateMue` | `007e0368` | Separate tyre friction evaluation |
| `TRoadVehicleInst.CalculateFree` | `007e2860` | Torque-to-force scaling, brake distribution, steering, driven wheel feedback and ground speed |

The model uses a reduced road-constrained chassis with spring, pitch and roll motion. Friction coefficients, yaw saturation, steering rates, passenger weight and wheel-slip response are native approximations. Wheel lift, rollovers, lateral impact impulses, reversed sections, linked sections with multiple axles, independent trailer scripts, custom mesh contact shapes and arbitrary gearbox button layouts need further implementation. A custom vehicle requires a player `frame` block and compatible wheel variables. Unsupported triggers return false and callback misses appear in `Machine::unhandled`.

For a stationary vehicle, inspect `engine_on`, `antrieb_getr_gangvorwahl`, `antrieb_getr_aktugang`, `m_wheel`, `bremse_feststell`, `bremse_halte`, the per-wheel brake forces and `surface_missing` in that order. A gear selected at the console can still be waiting for the transmission delay. A blank sign can result from an unmatched depot, a route without a numeric line, missing font callbacks, insufficient electrical power or an unfinished matrix refresh. Use the installed-data drive test to separate content or script issues from graphics issues.
