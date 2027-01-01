# Steering wheels, pedals, shifters and keys

[Player manual](native.md) · [Build](build.md) · [Vehicle controls](vehicle.md) · [On-board computer](terminal.md) · [Test procedures](validation.md)

The Linux host reads SDL3 keyboards, ordinary gamepads, steering wheels and joysticks directly. A controls profile describes how the device's raw values should become inputs to a bus. You can combine a USB wheel, separate pedals, a button panel, a shifter and a keyboard. Both the raw and gamepad paths feed the same simulation controls that a drive recording uses.

## First connection

1. Attach the controllers before starting a drive. If a wheel performs a power-on calibration, wait for it to finish and center the wheel. Leave the accelerator, clutch and brake released.
2. From the project root run `./omsi-linux --list-inputs`. Count the reported axes and buttons. Every number in a device binding is zero-based. If the keyboard is your only device you can still change keys in the menu.
3. Run `./omsi-linux --input-setup`. In an existing drive press **Ctrl F1** or **keypad multiply**. You can also use **Escape → Input devices**. Simulation is paused while this panel is open. It shows the currently selected device, its raw values and the proposed mappings.
4. Use **Page Up / Page Down** or the arrows beside the device name to select the physical device. The page number starts at one for readability. Use **Up / Down**, the mouse wheel or a row click to select the control to measure.
5. Calibrate steering and pedals. Bind any physical buttons. Press **A** to try the new profile for this drive. Use **S** when you want to persist the settings. Escape leaves the screen without applying pending edits. If opened through the pause menu, return to the drive from that menu as well.
6. Start with the parking brake on. Check the center and both steering extremes, each pedal at rest and full travel, and how the brake responds to gradual input. A wrong pedal direction is easiest to detect in the live monitor before selecting drive.

Without a profile, the first controller classified by SDL as a wheel contributes axis 0 as steering with a 2.5% dead zone. Throttle, brake and clutch require measured assignments. A generic joystick may have a different classification. You can still choose it in the panel. The first unclaimed SDL gamepad retains the [standard gamepad mapping](native.md#gamepad). A controller claimed by a raw device block is excluded from the standard gamepad path so a single button cannot operate both mappings.

### Measure a wheel

With **Steering** selected, press Enter while the wheel is centered. The panel stores the rest position of every axis on the selected device. Turn fully left, hold and press Enter. The panel chooses the axis with the greatest absolute movement from rest. Then turn fully right, hold and press Enter. The readout should show the assigned axis. Return to center. Repeating the three steps replaces this steering calibration.

The host accepts a left endpoint that is numerically larger than the right endpoint. What matters is which physical action produced each reading. Center must lie strictly between them and be at least 512 raw units away from each end. If the wrong axis moves farther than the intended one, press Escape to cancel the current measurement. Keep all other controls still while repeating it.

### Measure pedals

Select Accelerator, Brake or Clutch. Lift the pedal, press Enter, depress the pedal to the end of travel and press Enter again. Release it after the panel reports success. The native scale is zero at rest and one when pressed. Calibration handles values that decrease with travel. Repeat separately for each pedal. If the pedals connect through another USB controller, switch to that controller before measuring.

Some devices put throttle and brake on opposite sides of a shared axis. Measure each from the same rest position toward its own end. The two logical outputs can refer to the same physical index. Each pedal ignores travel on the other side of its measured rest point. Such a combined input cannot express simultaneous throttle and brake. A controller setting that exposes separate axes can preserve that information if available.

### Tune response

Select a calibrated axis. Left and Right decrease and increase the dead zone in steps of 0.5 percentage points. The square brackets adjust the response exponent in steps of 0.05. Each row shows raw index, dead zone percentage and exponent. The meter on the right is accompanied by an integer reading and the normalized result for a mapped axis. With a shared axis the selected output takes precedence in the readout. For a long list, selecting a mapped axis scrolls the displayed range to that source.

For raw sample `r` and measured center or rest `c`, the selected endpoint `e` is the measured left/right endpoint on that side for steering and the pressed endpoint for a pedal. The nonnegative magnitude is calculated as follows.

```text
u = (r - c) / (e - c)
v = clamp((u - dead_zone) / (1 - dead_zone), 0, 1)
magnitude = v ^ exponent
```

Left steering receives a negative sign. Right steering is positive. A pedal on the wrong side of its rest point returns zero before exponentiation. For a 10% dead zone, a value at 55% of measured travel becomes 0.5. An exponent of 2 then yields 0.25. An exponent above 1 gives finer motion near center. An exponent below 1 makes small movements more pronounced. Full measured travel always reaches the maximum. A dead zone can suppress idle noise. It cannot repair a disconnected sensor, poor electrical contact or severely incomplete travel.

### Buttons and keyboard

The departure prompt, driving controls, equipment guide, lesson hints and searchable command shortcuts use the active keyboard profile. A mapped key takes priority over a built-in shortcut. A displaced key falls back to an available alternative or shows **Unbound**. Applying or saving a remap refreshes the hints. For example, if F1 selects the cab, the departure prompt points to **Ctrl+F1** for devices. Use the command menu for Driving controls. Keyboard examples in this manual assume native defaults.

Press **Tab** for **Buttons and keyboard**. Select the action on the left. **Enter** waits for a press on the selected controller. A four-direction hat can be assigned one direction at a time. Press a cardinal direction during assignment. A diagonal during driving can activate two directions simultaneously. An active switch appears in the live device pane.

Press **K** on an action instead to wait for a keyboard key. Physical positions are resolved by SDL scancode name. Escape cancels capture. Escape, F1, F7, F10, F12, Pause and keypad multiply are normally reserved for access to the host and device settings. Assigning an existing key changes its driving action. The keyboard defaults remain active at other positions until explicitly overridden. Assign the action `none` to suppress a default driving key.

### Reuse the OMSI keyboard

OpenBus reads the installed `Inputs/keyboard.cfg` automatically for interactive drives when no native controls profile has been saved. To refresh the original game's bindings or replace only the keyboard section of an existing profile, open **Ctrl+F1** and select **Import OMSI keyboard** (I). Controller and wheel calibration remain in the draft. Select **Apply once** to use the keyboard for the current drive, or **Save profile** to store the converted bindings in the native configuration. The installed keyboard file remains read-only.

Use `--controls omsi` to read the installed keyboard explicitly, even when a saved OpenBus profile exists. Use `--check-controls omsi` to print the converted native profile and inspect skipped entries. Original physical scan codes and Shift/Ctrl combinations are preserved. Driving, camera, gearbox, lighting, horn and supported vehicle script events are mapped. Editor and unsupported host commands, reserved keys and later conflicting bindings are skipped. The imported bare F1 can select the driver camera; Ctrl+F1 still opens Input devices. If the original game uses Left Alt for reverse, open the action menu with its visible arrow.

A captured physical button replaces any previous use of that switch and the previous binding of that action on the selected device. Keyboard capture replaces the chosen key, allowing several keys to share an action. **Delete** clears custom bindings for the selected action on the current device and the associated keyboard overrides. On the axes page it clears the selected axis of that device. The built-in keyboard mapping becomes available again where a custom assignment was removed.

| Input in the configuration screen | Operation |
|---|---|
| Tab | Switch between axis measurement and digital bindings |
| Page Up / Page Down | Previous or next physical device |
| Up / Down, wheel, click | Select a row |
| Home / End | First or last action on this page |
| Enter | Start measurement or listen for a controller button. In measurement, capture the requested position |
| K | Listen for a keyboard binding on the button page |
| I | Import the installed OMSI keyboard into the current draft |
| Left / Right | Decrease or increase dead zone |
| [ / ] | Decrease or increase exponent |
| Delete | Clear the selected assignment |
| A | Apply the draft to the current drive |
| S | Write a profile and activate it |
| Escape | Cancel one measurement or discard the open draft |

### Manual gearbox and H-pattern lever

A maintained gear input uses the button for as long as the lever is in that gate. Bind `gear1` through `gear6` and `gearR` individually. Depress the clutch and move the lever. The host waits until clutch travel exceeds 0.8 before sending the shift, even when both physical movements arrived in the same input frame. Releasing the active gate selects neutral. Competing edges are checked against the current gear, so the release of an old gate cannot directly neutralize a different newly selected gear.

For two momentary buttons use `shift-up` and `shift-down`. Press them after the clutch is depressed. The up command chooses at least first and at most sixth. The down command stops at neutral. Use the reverse control for reverse. A shift can still fail if vehicle speed, engine state or the installed script prohibits it. The gamepad and keyboard bindings are in [manual transmission](native.md#drive-a-manual-gearbox).

```sh
./omsi-linux --bus CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus \
  --manual --input-setup --camera cab
```

The example needs this specific bus. The default D92 has a different transmission. A manual selection on an incompatible vehicle is rejected.

## Device and profile commands

The following diagnostic commands do not need an active service, local game folder, graphics device or audio output. Listing and monitoring use SDL in a desktop build. Profile syntax checking is also available on the CPU-only build.

```sh
./omsi-linux --list-inputs
./omsi-linux --monitor-inputs --frames 100
./omsi-linux --controls none --monitor-inputs --frames 10
./omsi-linux --check-controls examples/wheel.controls
./omsi-linux --controls examples/wheel.controls --list-inputs
```

The inventory columns are `index`, `GUID`, `ordinal`, `axes`, `buttons`, `hats`, `type`, `mapped` and `name`. The first number is the position in this enumeration. The GUID is the compact 32-character SDL identifier. The ordinal starts at zero among devices with the same GUID. Two identical controllers can share a GUID. Unplugging one of those devices can change the other's ordinal. Verify device selection before continuing. The mapping column identifies raw profile ownership. A gamepad can be active on the standard path while this column is zero.

The monitor prints a device inventory, a row of raw axis values, the pressed button indices, each hat's direction mask and the normalized profile outputs. Each sample is followed by a nominal 20 millisecond wait. Terminal I/O and scheduling can extend the elapsed duration. The default is 500 samples. These rows reflect raw profile mappings. They exclude the standard keyboard, built-in gamepad and bus physics. Use the regular CSV trace to see simulated pedal and steering states after all applicable inputs and vehicle logic.

`--check-controls` parses a single file and prints its normalized contents. It validates the profile grammar, raw limits, action names and duplicate bindings. SDL resolves physical key names during desktop device configuration. Missing devices or indices are reported by the live host. A parsed file can refer to hardware which is currently disconnected.

## Storage and scope

The default location is `$XDG_CONFIG_HOME/omsi-native/controls.conf` when the variable is an absolute path and `$HOME/.config/omsi-native/controls.conf` otherwise. An interactive desktop session loads that profile if present and otherwise tries the installed OMSI keyboard. A hidden run normally ignores the implicit per-user file to keep captures independent of local mappings. An explicit `--controls FILE` loads a profile at the given location. A custom file must exist for initial loading. Run `--controls none` to omit both the saved profile and automatic wheel mapping. The ordinary keyboard and standard gamepad path remain available.

**Apply once** changes the in-memory device mappings until the drive is replaced. Starting another service or restoring a journal constructs a new input object. **Save profile** writes to the explicit profile if supplied, otherwise to the normal configuration path, including after `--controls none`. A saved profile is normalized and comments disappear. Keep an independent copy of a hand-edited profile if its comments are important. Editing the example in the source tree with Save profile would rewrite that example, so copy it first.

The native writer verifies the output location, disallows the active content tree, refuses symlinks and multiply linked files, and checks a nonempty existing file for the controls header. It writes a temporary file beside the destination, flushes it and renames it into place. Failure restores the previous live bindings and keeps the editor open. The output file is separate from the quick journey in the state directory. A save, trace or capture referring to the same location as the selected input profile is refused.

## Text file reference

[examples/wheel.controls](../examples/wheel.controls) is a complete example. The electrical layout is illustrative. Measure your own pedal endpoints. A very small two-device profile can look like this.

```text
OMSI_NATIVE_CONTROLS 1
key "Left Shift" clutch
key "U" parking
device wheel 0
axis steer 0 -31000 200 32000 0.02 1.1
button 0 horn
button 1 front
hat 0 up next
hat 0 down previous
device 00112233445566778899aabbccddeeff 0
axis throttle 0 32767 -32768 0.03 1
axis brake 1 32767 -32768 0.03 1.2
axis clutch 2 -32768 32767 0.02 1
button 8 gear1
button 9 gear2
button 10 gearR
```

| Record | Interpretation |
|---|---|
| `OMSI_NATIVE_CONTROLS 1` | First line, exact header, with no leading blank line |
| `device SELECTOR ORDINAL` | Start a block. Selector is a lowercase 32-hex-digit SDL GUID, `wheel` or `any`. Ordinal is 0–31 among matches |
| `axis steer INDEX LEFT CENTER RIGHT ZONE EXPONENT` | Measured steering endpoints |
| `axis throttle INDEX REST PRESSED ZONE EXPONENT` | Accelerator mapping. Substitute `brake` or `clutch` for the other pedals |
| `button INDEX ACTION` | Digital button assignment |
| `hat INDEX DIRECTION ACTION` | A cardinal direction, one of `up`, `right`, `down` or `left` |
| `key "SCANCODE NAME" ACTION [MODIFIERS]` | Global physical keyboard override. Quotes are required for names with spaces. Optional exact modifier mask uses Shift=1, Ctrl=2 and Alt=4; zero selects the unmodified key. Omission accepts any modifiers |
| `# comment` | Standalone comment or trailing comment after whitespace |

All device records after a block header use the current device until the next header. Keyboard entries are global. A file may consist of the header alone. Lines accept LF or CRLF. A line is limited to 1,024 bytes and a file to 256 KiB, with no embedded NUL. Profiles support up to 32 device selectors, 512 keyboard records and 512 digital bindings per device. The parser rejects duplicate device selectors with the same ordinal, duplicate keyboard chords, repeated output axes within a single device and repeated button or hat-direction slots. Overlapping selectors for the same physical device prefer the first binding block. A warning identifies a later conflicting block.

Axis indices are 0–255. Button indices are 0–511 and hat indices 0–31. Actual usable indices depend on the enumerated controller. Each endpoint must be in −32768 to 32767, with at least 512 units of usable travel. Dead zone ranges from 0 to 0.8 and exponent from 0.25 to 4. Decimal points use a period independently of desktop locale.

### Action vocabulary

| Family | Names |
|---|---|
| Held driving controls | `steer-left`, `steer-right`, `throttle`, `brake`, `clutch` |
| Gear and power | `engine`, `parking`, `drive`, `neutral`, `reverse`, `shift-up`, `shift-down`, `gear1`–`gear6`, `gearR` |
| Doors, stop and horn | `front`, `rear`, `doors`, `door1` through `door5`, `request`, `previous`, `next`, `horn` |
| Lights and weather | `headlights`, `high`, `cab-light`, `lights`, `left`, `right`, `off`, `hazards`, `wiper` |
| Cab equipment | `kneel-down`, `kneel-up`, `retarder`, `retarder-more`, `retarder-less`, `range1`, `range2`, `range3`, `range-next` |
| Climate and glass | `climate`, `wiper-more`, `wiper-less`, `wiper-off`, `washer`, `heater`, `fan-more`, `fan-less`, `temp-more`, `temp-less`, `defrost`, `aircon`, `stop-brake` |
| View | `view`, `map`, `cab`, `exterior`, `passenger`, `zoom-in`, `zoom-out`, `look-center` |
| Mouse steering mode | [`mouse-drive`](actions.md#mouse-driving) |
| Service | `lesson`, `report`, `timetable`, `destination`, `terminal`, `automatic`, `tickets` |
| Driver voice | `hello`, `thanks`, `pardon` |
| Script and suppression | `trigger:IDENTIFIER`, `none` |

The [cab and climate guide](cab.md) explains the equipment limits and the difference between a requested and an active setting. Explicit range actions have no effect with a manual gearbox. The physical **0** key still selects neutral on a manual. The [report](drivers.md) pauses while you inspect the stop history. The climate and terminal panels continue running. Arrow keys navigate the active panel and ordinary driving inputs remain available on W/A/S/D or axes.

`trigger:IDENTIFIER` is a file-only mapping. Its identifier can contain ASCII letters, digits, underscores, periods and hyphens up to 160 characters. The host sends the trigger when pressed and the matching `_off` event on release. The active bus decides whether that event is implemented. Logical terminal keys implement their own one-frame release. A direct cab control can expect a maintained physical press. The host tracks simultaneous presses of the same mapped action so releasing one binding leaves a second held binding active.

## Implementation and tests

[profile.cpp](../native/input/profile.cpp) contains the SDL-independent grammar, normalization and calibration math. [devices.cpp](../native/input/devices.cpp) enumerates SDL device handles and associates each one with a validated selector. [device_setup.cpp](../native/app/device_setup.cpp) owns a draft and edits that copy until accepted. [input.cpp](../native/app/input.cpp) merges input at the fixed step and forwards discrete changes through the same session actions used by keyboard driving. Multiple analog pedals use the largest amount for that pedal. Steering uses the largest absolute deflection. The digital left and right controls use the existing steering ramp. When a mapped device disconnects during live driving, pending holds are released and the simulation pauses.

The [calibration tests](../tests/input/profile.cpp) cover asymmetric and inverted ranges, dead zones, exponents, split pedals, grammar failures and stable writes. The [SDL test](../tests/input/devices.cpp) attaches two virtual steering devices, exercises a diagonal hat and a gear transition, releases held events, detaches and reattaches the device, and checks the restored GUID match. The [installed host test](../tests/input/host.cpp) operates the actual panel using live virtual axes, changes an H-pattern lever and the parking brake, persists a profile in a temporary directory, discards an edit, disconnects the controller and restores the native journal without it.

```sh
cmake --build build --target control-profile-test devices-test controls-verify --parallel 4
ctest --test-dir build --output-on-failure -R '^(control-profile|devices)$'
python3 tests/app/installed.py --game-dir "$OPENBUS_DIR" --build build --desktop
```

These tests do not confirm the range, button layout or hardware behavior of a particular physical controller. See [steering wheel feedback](vehicle.md#steering-wheel-feedback) for the separate opt-in effect adapter. Vendor-specific wheel range settings, mechanical end stops and driver-level calibration remain outside this module. The test host enables background joystick events only for its hidden test window. The normal interactive host relies on SDL's ordinary focus policy.
