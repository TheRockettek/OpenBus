# Cab equipment, climate and doors

[Driving](native.md) · [Hardware profiles](controls.md) · [Vehicle code and scripts](vehicle.md) · [Driver report](drivers.md) · [Console and ticket printer](terminal.md)

## Try the controls

The cab has three distinct ways to operate the bus. Click a labelled interaction on the actual model in **F2** view, use an assigned key or switch, or use the native panels to see what a command did. Models with readable script actions can still respond through a panel when a physical mesh is unavailable.

```sh
./omsi-linux --camera cab --sheet climate --rain .6 --temperature 20 --dewpoint 10
./omsi-linux --camera cab --sheet doors
./omsi-linux --sheet equipment
./omsi-linux --bus VanHool_A3xx/VHA32598_Main.bus --sheet doors --camera exterior
```

The final example needs that locally installed vehicle. List alternatives with `--list-buses`. The default D92 offers only two entrances. Several of the installed articulated vehicles offer three, four or five. Confirm the count on the panel before relying on a particular shortcut.

| Entry | State while open | Leave or switch |
|---|---|---|
| **Y** in a driving view, keypad decimal in any view, `--sheet climate` | Live heating, wipers, air and stop brake | **Y**, keypad decimal or Escape closes. Page Up or Page Down changes page |
| **Shift + G**, `--sheet doors` | Live door positions, body height, retarder and gear limit | Use the same panel controls as climate |
| **F1** then **Tab**, `--sheet equipment` | Paused equipment readings and driving shortcuts | **Tab** returns to driving help. **F1** or Escape closes |
| **/**, `--sheet report` | Paused service, time and motion statistics | [Journey report and history](drivers.md) |
| Grave accent or keypad divide, `--terminal` | Live route computer and ticket printer | [Computer and printer](terminal.md) |

On a free camera **Y** descends, so use the keypad or a custom mapping to open climate. Keyboard inputs use SDL scancode positions. Shift shortcuts use the upper number row. Existing bindings for ordinary number keys take priority if a profile replaces those keys. Remap the individual functions directly through **Ctrl F1** where desired.

### Operating a live panel

1. Stop and apply the parking brake with Space before opening the panel. The vehicle scripts, air system and clock keep running while you inspect it. An automatic driver continues to make its own decisions.
2. Press **Y**. Read the current cabin and outside temperatures and relative humidities. RH is displayed as a percentage. Increase or decrease a dial with the two controls on its row. A single button sends a toggle or pulse.
3. Use **↑** and **↓**, Tab or the wheel to select a row. Use **←** and **→** to select the negative or positive button. Enter, keypad Enter or Space sends it. The arrows and Space are reserved for the panel. Regular W/A/S/D and analogue pedals or steering can still act in a driving view.
4. Alternatively click the buttons on the right. Click the other page's title in the header to switch. Click the cross or outside the panel to dismiss. A gamepad uses its D-pad, south button and either shoulder to select, apply and change pages. East or Start closes.
5. After each command wait for the measured state to change. A brief confirmation means the command reached the script or adapter. The response can take multiple updates. A dimmed row indicates that this definition lacks a recognized control. A declined command may also be at a limit or waiting for supply, pressure or a safety interlock.
6. The footer returns to showing wiper travel and stop-brake engagement or stop and parking brake status. Close the panel before resuming regular keyboard operation. Window focus loss closes live panels and requests pause.

### Shortcut and event reference

The first column shows default driving keys outside the panel. The second contains assignable [device profile](controls.md#action-vocabulary) actions. Use the third column with `tick trigger NAME` in a [drive program](native.md#write-a-small-input-program). Logical triggers map to model-specific script events. A bare action such as `wiper` in a drive program uses the ordinary vehicle action, with no `trigger` word.

| Default | Profile | Script command or equivalent |
|---|---|---|
| F, G | `front`, `rear` | `front`, `rear` use the ordinary grouped control |
| Shift + 1 through Shift + 5 | `door1` through `door5` | `vehicle_door_1` through `vehicle_door_5`, one-based |
| B | `request` | `request` operates a passenger request |
| Semicolon, apostrophe | `kneel-down`, `kneel-up` | `vehicle_kneel_down`, `vehicle_kneel_up` |
| Minus, equals or keypad minus, plus | `retarder-less`, `retarder-more` | `vehicle_retarder_less`, `vehicle_retarder_more` |
| Backslash | `retarder` | `vehicle_retarder` |
| 0 on an automatic | `range-next` | Cycle available limits, then select normal Drive |
| Panel or profile | `range1`, `range2`, `range3` | `vehicle_range_1`, `vehicle_range_2`, `vehicle_range_3` |
| V | `wiper` | `wiper` sends the normal wiper control |
| Panel or profile | `wiper-more`, `wiper-less`, `wiper-off` | `vehicle_wiper_more`, `vehicle_wiper_less`, `vehicle_wiper_off` |
| Panel or profile | `washer`, `heater`, `defrost`, `aircon` | `vehicle_washer`, `vehicle_heater`, `vehicle_defrost`, `vehicle_aircon` |
| Panel or profile | `fan-more`, `fan-less` | `vehicle_fan_more`, `vehicle_fan_less` |
| Panel or profile | `temp-more`, `temp-less` | `vehicle_temp_more`, `vehicle_temp_less` |
| Panel or profile | `stop-brake` | `vehicle_stop_brake` |

The `doors` and `climate` profile actions open the two pages. A live panel uses the same `Session::trigger` journal path as the logical events above. Opening, hovering, changing pages and moving a highlight belong to the interface. Resuming a saved journey restores the underlying inputs, not the panel focus. Use `--sheet` again when inspecting a checkpoint.

## Door and chassis readings

The door page draws each fitted doorway from front to back. Green leaves at the top move apart as the measured fraction rises. The percentage on the row comes from the vehicle's current door position after its script and actuator updates. A position near zero reads **Closed** and near one reads **Open**. A command can be accepted before that position starts changing. Watch the individual row until travel finishes.

An automatic rear release may require the stop brake, an active request, a timed clearing period and a further delay before closing. Some scripts combine aft gates in a particular operating mode. A second press can be refused or leave that controller responsible for closure. If a passenger is unable to leave, check the actual available exit in that section. The [door controller description](vehicle.md) and [fleet isolation test](compatibility.md#individual-door-probe) explain the families of linked doors. The global rear reading is the maximum of all aft openings. The summary's `door_count` and `door_N_opening` identify the actual portal. A trace has five door columns, with zero for absent ones.

The **stop brake** row distinguishes the physical switch from the measured holding state. Door or passenger logic can hold the bus with the switch reported off. This happens during normal operation on some definitions. A stop-brake command is refused above the low-speed interlock in the adapter. Space controls the independent parking brake outside the panel.

The **body height** controls request kneeling or a return to the normal ride height. Read the left and right front suspension displacements on the paused equipment page. Their signs follow the model coordinate convention. The value is a relative displacement in millimetres. It is independent of absolute road elevation and does not measure kerb height. A kneeling request alone says nothing about whether the body has completed the movement.

The **retarder** reports selected level and the number available. A separate indicator reads **Braking** when actual braking is active. The transmission, speed and service-brake logic can affect it. Use the service brake for a full stop. **Drive range** limits the top ratio on supported automatics. An older script may expose only D, a combined 2/D switch or no individual numbered ranges. The cycle advances through the supported positions and returns to full drive. Use **1** for ordinary Drive. On manual vehicles **0** still selects neutral and the explicit range bindings are ignored.

The normal HUD indicates active kneeling requests or a selected retarder. The stop and speed information remains independent of these requests. A speed shown in amber can represent a measured road warning. See the [driver thresholds](drivers.md#clocks-and-punctuality) and check `lane_match` in the trace before interpreting a missing speed limit.

## Climate, air and precipitation

The panel samples `Bus::climate()` on every draw. Heater power, selected fan and temperature, defrost, AC, wiper and stop-brake values are model-specific. The dial percentages are positions in an available control range. They are separate from a measured temperature, blower RPM, outlet temperature or cooling capacity. Some installations have switches with no complete heater simulation. The [vehicle and fleet guides](compatibility.md) track model-specific coverage.

The adapter determines which controls exist in the installed blocks. A rotary knob can require a mouse movement event, a multi-stage stalk can require consecutive switches, and a spring-loaded control can require a release several ticks later. The adapter preserves the prior mouse values around a scripted drag. A heater controller can require a fan speed before accepting a temperature change. Air-conditioning and defrost can be interlocked. The regular wiper button `V` retains the original action mapping for that bus. The stepped controls expose normalized states 0 off, 1 intermittent, 2 normal and 3 fast. Allow time for a washer cycle and final return to the parked blade position even after selecting off.

### Temperature and humidity

Use `--temperature C` for ambient Celsius from −60 to +65 and `--dewpoint C` between −100 and +65. A weather file or an imported situation can supply both. Explicit command-line values override the corresponding imported values. The simulation caps a requested dew point at the current air temperature before updating humidity. In the absence of a supplied dew point the initial outside fraction is 0.5. The cabin has its own script values. A change in the outside air does not instantly replace the cabin air.

The [Ghidra reference](../recovered/index.html) shows the weather calculation at `0075352c`. The call at `0075361b` uses `007526e8` for relative humidity. The conversions at `007527a4` and `0075283c` relate the ratio to absolute water content. The native [climate controller](../native/vehicle/climate.cpp) uses the following sequence, with temperature `T` and dew point `D` in Celsius.

```text
for T >= 0     a = 7.5      b = 237.3
for T < 0      a = 7.6      b = 240.7
s(x)           = 10 ^ (a x / (b + x))
RH             = s(D) / s(T)
saturated_g_m3 = 1323.4803266661054 × s(T) / (273.15 + T)
water_g_m3     = RH × saturated_g_m3
```

The same pair of coefficients applies to **both** arguments. At 20 °C and 10 °C dew point the measured result is about 0.52517 RH and 9.076 g/m³. The panel rounds the percentage for readability. The CLI emits a fraction and the trace uses five places after the decimal point. At saturation the external RH reaches 1. A heater can change cabin RH through temperature even at constant water content. Door opening, ventilation and passengers can change the script's cabin state over time.

### Windshield exposure

The scene precipitation intensity, the road's wetness and the script's `preciprate` measure different things. `--rain` is a weather intensity in [0, 1]. A saved weather type or the ambient temperature selects rain or snow. The condition passed to the vehicle distinguishes a dry, wet or snow-covered road. A wet surface can remain even in the absence of active precipitation.

The windshield adapter uses the following quantities in the right, up, forward convention. It supplies a rate for definitions which rely on the host. A script writing its own precipitation field retains ownership of that field.

1. Transform the local front glass normal `(0, 0.174, 0.985)` with the vehicle rotation, then normalize it. Transform `(0, 0, speed)` to obtain world vehicle velocity.
2. For intensity `q` use a downward fall velocity of `−2 − 3q` m/s in rain or approximately `−1.11111` m/s in snow. The horizontal components use the imported wind. Weather headings are converted from the source direction to velocity.
3. Form the difference between vehicle and precipitation velocities. The positive part of its dot product with the glass normal gives the incoming speed.
4. Multiply by `0.2 × q²`. A headwind or forward motion can give a result above one. In a dry state the host's script rate is **−0.05**. Neither value is a valid substitute for the scene's particle density.

The [sky guide](sky.md) describes the separate renderer controls for daylight, clouds and fog. The models and materials determine which actual glass surfaces show moisture and the wiper sweep. The script state and physical appearance can diverge on incomplete models.

## Repeatable examples

### D92 heater and glass

```sh
./omsi-linux --camera cab --sheet climate --drive examples/climate.drive \
  --temperature 20 --dewpoint 10 --rain .6
./omsi-linux --headless --drive examples/climate.drive --frames 405 \
  --rain .6 --temperature 20 --dewpoint 10 --trace build/air.csv
```

The [sample input](../examples/climate.drive) steps the wipers at ticks 0 and 30 and starts a wash at 60. It operates the auxiliary heater at 120, fan at 150, temperature at 185 and defrost at 220. It selects wipers off at 300. The locally tested D92 reported two wiper steps with moving blades, a returned washer button, heater and defrost on, both selected dial positions near 0.2 and parked wipers by tick 405. A lower-cab script update can change these readings for a different vehicle. Inspect the machine's outputs before changing the event timing.

### Five-door isolation

```sh
./omsi-linux --bus VanHool_A3xx/VHA32598_Main.bus --camera exterior \
  --sheet doors --drive examples/doors.drive
./omsi-linux --bus VanHool_A3xx/VHA32598_Main.bus --headless \
  --drive examples/doors.drive --frames 600 --trace build/doors.csv
```

The [door input](../examples/doors.drive) requests only the fourth door at tick 10 and again at 240. In the local check, peak openings in order were 0, 0, 0, 1, 0 and all were closed by the end. This command uses a particular installed script and passenger layout. Run it on a stationary, powered bus. Avoid sending the same request twice in one tick because the script may consume only a single edge.

```sh
python3 - <<'PY'
import csv
with open("build/doors.csv", newline="") as stream:
    samples = list(csv.DictReader(stream))
for door in range(1, 6):
    values = [float(row[f"door_{door}"]) for row in samples]
    print(door, max(values), values[-1])
PY
```

### Diagnose a missing response

| Symptom | Check |
|---|---|
| Dim button | Select a vehicle with that control. Compare `--verbose` with the [vehicle inventory](compatibility.md) |
| A door will not open | Confirm speed is near zero, main supply is on, pressure is available and the selected number exists. Watch an automatic door for several seconds |
| Heater is on but the temperature is unchanged | Check the selected fan speed, air outlets and cabin temperature after a longer run. The original script may require a running engine or a warm coolant loop |
| Wiper blade still moving after switch-off | Distinguish washer release, remaining automatic sweeps and the final park movement |
| Condition changes after loading | Check the checkpoint version, weather file selection and `--dewpoint`. New command-line weather choices belong to a new service |
| Panel or switch missing from a provider | Check `Frame::ui`, overlay ordering, UTF-8 glyph handling, hit-test scaling and the SDL input path before changing the scripts |

[ClimatePanel](../native/app/climate_panel.cpp) builds its rows from the latest measurements. [Input](../native/app/input.cpp) arbitrates panel focus and shortcuts. [Session](../native/app/session.cpp) dispatches and records live actions, applies weather and emits trace rows. The vehicle-side [cab controls](../native/vehicle/cab.cpp) and [equipment](../native/vehicle/equipment.cpp) contain the actual trigger mappings. The [SDL checks](../tests/app/controls.cpp) exercise keyboard, mouse, live time, door isolation and recovery of the resulting journal.
