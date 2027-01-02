# Save and restore native journeys

The native program records an initial selection, scheduled inputs, manual actions and a final observation. It replays these events to restore the drive. A save can cover a trip, a timetable layover, a training course or practice with no schedule. The file does not embed meshes or map files. Keep the content, edited projects and compatible executable available. The [journal specification](architecture.md#native-journey-format) describes the exact records. For original `.osn` situations see [the import guide](situation.md).

## Save from the desktop

1. Drive to a place you want to revisit. Press **Shift + F7**. The simulation pauses and the current time, distance, passenger count and tick are shown on the right. If you opened another sheet, closing the browser returns to it.
2. Select **New save** and press Enter, or press **N**. Type a name such as `Spätdienst 1`. Press Enter. A new save writes immediately. If the name already exists, check the preview of the **previous** journey, then press Enter again to replace it. Escape cancels a pending replacement.
3. To restore a slot, press **Shift + F12**. Select the name. Check the date, time, map, sign, vehicle, distance, stops, passengers and tick. Press Enter to request the load, then again to confirm that you want to leave the current journey. Save your current drive first if you want to keep it.
4. The host prepares a replacement journey, checks its replay observation and builds a frame before switching. A different installation, edited timetable or conflicting map project can prevent the load. A failure keeps the current ride available. Correct the cause, select a compatible slot, or press Escape to return to driving.

Open either page directly with `./omsi-linux --sheet save` or `./omsi-linux --sheet load`. This starts a session behind the panel. For a direct restore without an intermediate desktop, use `--load-slot`.

| Action | Keyboard | Other input |
|---|---|---|
| Open or switch to the save page | Shift + F7 | Save tab when the panel is open |
| Open or switch to the load page | Shift + F12 | Load tab when the panel is open |
| Switch between pages | Tab | West face button on the gamepad |
| Choose a row | Up or Down | Click a name, use the mouse wheel or D-pad |
| Skip eight rows, first or last | Page Up, Page Down, Home, End | Scroll the list |
| Name a new slot | N | Click New save. Use keyboard text entry for the name |
| Edit a name | Backspace | Erases one UTF-8 code point |
| Refresh the directory | F5 | Reopen the panel |
| Proceed or confirm | Enter or keypad Enter | Bottom right button or south face button |
| Cancel, back or close | Escape | Back or Close button, or east face button |

The list is newest modification time first with names breaking ties. Use **F5** after a separate process writes a file. If the selected file's size or modification time has changed since listing, the browser declines the action and asks for a refresh. A new name that has appeared in the meantime also requires a refresh. This catches common stale selections. Concurrent processes can still write between checks. Use separate slots for concurrent drives.

## Quick save and explicit paths

- **F7** uses an explicit `--save` or `--save-slot` destination when configured. Otherwise it writes the quick slot. A new named save from the browser is a one-time checkpoint. It leaves the running session's command-line output setting alone.
- **F12** tries the configured save target, otherwise the current resume source, otherwise the quick slot. If the selected file is missing, the host displays an error. Use Shift + F12 to choose another file.
- Choosing **Load** in the named browser starts a replacement drive with the current camera mode and no inherited final save destination. This prevents the new run from overwriting an unrelated drive on exit. The loaded slot becomes the resume source. A subsequent F7 writes the quick slot. Use Shift + F12 to select that quick slot explicitly.
- A command-line `--save` or `--save-slot` writes at normal journey finish as well as when using F7. A `--resume` or `--load-slot` by itself leaves its source unchanged. To advance a slot in place, explicitly use the same source and destination. The desktop confirmation applies to the browser. Explicit command-line saves and the quick-save key are direct actions.
- The browser shows the standard quick file and named slots. To open a journal elsewhere use `./omsi-linux --resume /path/to/file.omsi`. Copy a checked external journal into a slot by restoring it headlessly and supplying `--save-slot`. The resulting journal uses the current format.

## Command-line examples

The following commands isolate the test files under the current build directory. Omit the first two lines to use your ordinary Linux state directory. Run in a subshell to keep the variable local to this example.

```sh
(
  mkdir -p build/save-practice
  export XDG_STATE_HOME="$PWD/build/save-practice"
  ./omsi-linux --list-saves
  ./omsi-linux --headless --autodrive --frames 430 --save-slot 'Spätdienst 1'
  ./omsi-linux --headless --load-slot 'Spätdienst 1' --frames 70 --save-slot quick
  ./omsi-linux --list-saves
  ./omsi-linux --headless --load-slot quick
  ./omsi-linux --headless --autodrive --frames 500 --save build/save-practice/direct.omsi
  cmp build/save-practice/direct.omsi "$XDG_STATE_HOME/omsi-native/quick.omsi"
)
```

A headless restore with no extra ticks checks the recorded journey and reports the result. In the two-step example the original named slot stays at tick 430. The quick save ends at tick 500. The uninterrupted and continued final files should match within one build. To check a project-based save, provide the same content and matching `--project` and `--timetable-project` inputs as when recording. The journal cannot select arbitrary project files on your behalf.

### Storage rules

New journeys with rail traffic use version 17. The version selects seeded train lengths using the stored simulation seed. Versions through 16 retain authored lengths even after saving again. With rail traffic disabled, OpenBus writes the oldest version that supports all active settings.

Journeys using **Adaptive (IDM)** without seamless spawning write version 12, which records both the traffic model and the player script rate. Versions 1–11 restore Vanilla car following even if Adaptive is selected for new journeys. Vanilla saves without seamless spawning retain their previous formats, using version 9 for 50 Hz scripts, 10 for 25 Hz and 11 for 60 Hz. Older builds without the Adaptive model cannot replay version 12. Seamless spawning uses version 13, which adds its Boolean after the Adaptive flag. Earlier versions disable seamless spawning.

Enabling any [optional driving response](preferences.md#driving-realism) requires at least version 16. It records automatic headlights, all three percentages, Junction slopes and AUTO clearance. Versions 1–15 replay with Vanilla responses. With all five settings at Vanilla, automatic headlights select version 15 and the other four driving assists use version 14 when headlights are manual. Earlier versions restore absent assists disabled. Drag events record the control and relative motion. Applied METAR weather replays offline.

| Item | Location or rule |
|---|---|
| Base directory | `$XDG_STATE_HOME/omsi-native` when XDG_STATE_HOME is absolute, otherwise `$HOME/.local/state/omsi-native` with an absolute home |
| Quick slot | `quick.omsi` below the base. The exact lowercase name `quick` selects this file |
| Named slots | `journeys/NAME.omsi` below the base |
| Display names | 1 to 64 UTF-8 bytes. Use the basename alone, without an extension. Spaces inside a name are supported. Spellings and case are preserved |
| Rejected names | Leading dot, outer spaces, slash, backslash, control and directional override characters, invalid UTF-8 or a supplied `.omsi` suffix |
| Existing files | One regular file with a single hard link. The slot path and named subdirectory cannot be symlinks. The content installation and project data trees cannot be output directories |
| File replacement | Check the destination and supported header, create a temporary sibling, write and synchronize it, check the output path again and rename into place |
| Recovery | Save to a new name before experiments. An overwritten slot has no automatic backup. The browser has no delete operation |

To change machines, copy your own journals, map sidecars and timetable projects together with the required installed data through your normal installation process. Driver logbooks, wheel profiles, edited weather and preferences are separate files. A named journey does not store the audio queue, camera orbit, device objects or the currently selected overlay. See [driver history](drivers.md), [control profiles](controls.md), [preference files](preferences.md) and [weather export](conditions.md).

## Preview and replay internals

`--list-saves` prints tab-separated text. The first line contains `name`, `status`, `version`, `ticks`, `date`, `clock`, `map`, `bus`, `number`, `tour`, `trip`, `line`, `destination`, `stops`, `onboard`, `metres`, `automatic` and `bytes`. The map and bus are basenames. Tour and trip identify the starting selection. For a through service the final trip can be different. The tick and automatic choice come from the journal header. The final clock, date, distance and stop counters come from the observation. The first two versions have no final destination fields. File size is in bytes. A zero-row listing still has a header and leaves absent directories untouched.

The [preview reader](../native/app/journey.cpp) checks file type and size, reads six bounded header lines, and seeks to the last 65,538 bytes at most. It parses only the common observation prefix and the sign fields where present. This avoids allocating the event history or loading a second map for each row. An unsupported, truncated or inconsistent preview appears as `unreadable`. The browser blocks replacement of that entry. Use a different name and inspect the original file separately.

A `preview` row establishes just those readable fields. A fully successful restore also requires parsing the intervening records and replaying them to the matched observation. A changed script, incompatible build or different service can make replay fail despite a valid preview. Use `--headless --load-slot NAME` to diagnose a slot before a desktop session.

- [Storage functions](../native/app/save_slots.cpp) handle name validation, listing and path selection. The [user-file writer](../native/app/user_files.cpp) handles replacement.
- [Panel logic](../native/app/save_panel.cpp) owns selection, confirmation and display. [SDL input handling](../native/app/save_input.cpp) starts text input only during name entry. The [desktop event loop](../native/app/desktop.cpp) owns replacement of the active ride.
- [Fixture tests](../tests/app/saves.cpp) exercise headers through version 17, both line endings, malformed observations, output locations and linked paths. Their long filler records deliberately fail the full parser after a successful preview.
- [Installed controls](../tests/app/controls.cpp) check Unicode typing and deletion, list selection with the mouse, stale destination handling, cancellation, pause and a restored drive. [Host integration](../tests/app/installed.py) checks the two-step command sequence and both rendered tabs.
