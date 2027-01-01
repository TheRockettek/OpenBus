# Drivers, journey reports and logbooks

This guide covers the native Linux driver record reader, the live journey report, timetable holds and optional long-term history. It also defines the evidence for these measurements. The original driver file and the native logbook have different formats, units and scoring assumptions.

## Native driver cards

A card gives you a display name, a stable local identity and a private logbook. It is optional. A guest can drive, use the report and save a checkpoint without creating a card.

1. Press **Shift + F4** during a drive or launch `./omsi-linux --sheet drivers`. The simulation pauses, so changing a card leaves the service clock alone.
2. Press **N** and type a display name. **Tab**, **Up** and **Down** move between name, optional marker and optional portrait. When you return to a field the first typed character replaces the existing value. **Backspace** removes one Unicode code point or clears a selected value. **Delete** clears the field. The new-card form fills the date-only birthday field with the current UTC creation date.
3. In the marker row, use **Left** and **Right** to cycle through unset, `M` and `F`. Click the row to cycle forward. This field is descriptive. It does not control physics or the passenger and driver models.
4. To add a portrait, drop a local file into the window during editing. **Remove** clears it. There is no external camera or image service. See [image handling](#portrait-import) for supported formats.
5. **Enter** or **Save card** commits the record. **Escape** cancels an edit without changing the file. A new card initially has the current simulation date as its hire date. Saving the card and choosing the active driver are separate actions. Confirming a driver stores the card ID or installed filename in `drivers/selected.txt` for the next interactive menu launch. Choose Local driver to clear the selection. Missing and archived cards fall back to Local driver.
6. Highlight the row and press **Enter** twice to use it. Read the prompt between presses. With an unrecorded drive, the whole current journey is assigned to the selected card, including any earlier driving. When the journey already belongs to a different recorded driver, this selection is staged for the next service opened with **F10**. The current driver's book still receives the current duty. Pressing **Escape** at the prompt leaves the selection unchanged.
7. Reopen the browser and press **Tab** to read the logbook. Six saved journeys are shown per page in reverse record order. **Left**, **Right**, **Page Up** and **Page Down** change pages. Switch back to the overview to see distance, calls, passenger and ticket counts. **F5** refreshes the records from disk. An unfinished drive first appears after a commit.

The browser accepts mouse clicks, wheel scrolling, keyboard and controller navigation. The controller direction pad moves the selection. The west button switches views, the south button accepts and the east button backs out. Editing names requires text input.

### Change, copy or retire a card

**E** edits the selected native card. Renaming an active card updates its label immediately. Its previous trips and saved checkpoints keep the same identity. On an installed driver, **E** starts a new local copy with the original name, hire date, birthday, marker and readable matching bitmap. Choose a distinct display name if that name is already taken. Copying starts an empty native history. The original statistics use their own field definitions and remain visible on the installed row.

**A** starts an archive or restore action. **Enter** confirms and **Escape** cancels. An archived row keeps its name, identity, image and statistics. Restore it before driving. The browser prevents archiving the active driver, the current recorded identity and the driver staged for the next service. These checks apply to this running browser. An independent process can still edit a file, which is why the writer also checks the record revision. Archiving is reversible and retains the personal data on disk. No permanent deletion is bound to this command.

### Command line

Use a unique example name if you have already run these commands.

```sh
./omsi-linux --create-card 'Evening shift' --date 1992-06-01 \
  --birthday 1968-02-29 --gender F
./omsi-linux --list-cards
./omsi-linux --driver-card 'Evening shift' --autodrive --headless \
  --frames 180 --save-slot card-example
./omsi-linux --edit-card 'Evening shift' --card-name 'Late shift'
./omsi-linux --driver-card 'Late shift' --load-slot card-example \
  --headless --frames 20
./omsi-linux --driver-card 'Late shift' --inspect-driver
./omsi-linux --edit-card 'Late shift' --birthday none --gender none --portrait none
./omsi-linux --edit-card 'Late shift' --archived yes
./omsi-linux --edit-card 'Late shift' --archived no
```

With a fresh card the inspection should show one recorded duty and 200 total ticks. A second name is unnecessary when editing individual fields. Select by the exact name or the 32-character identifier from `--list-cards`. The list uses tab-separated fields for ID, name, revision and archive status. It omits birth dates. An explicit inspection or edit prints personal fields to the terminal. Consider the command history, screenshots, console logs and backups before using personal details. A nickname with the optional fields empty is enough.

`--driver-card` supplies a book path by default. An explicit `--logbook FILE` overrides that path for this invocation and must belong to the same identity. Supply the same override next time to see that history. A bare `--resume` can preserve and replay the recorded identity on another machine without the card. The checkpoint contains the internal profile `card-<id>` and journey ID. It does not carry the card name, birth date, image, image source or logbook path. A mismatched driver cannot take over the checkpoint's logbook entry. If you resume without a book and later choose the matching card in the browser, a confirmed selection enables recording to that card.

### Portrait import

The importer accepts a regular image file up to 16 MiB. BMP, DDS and TGA use the built-in decoders. PNG and JPEG need their respective build-time decoder support. Use `--edit-card 'Late shift' --portrait /path/to/image.png` to select a file without dragging it. An invalid image leaves the last saved card unchanged. If the installed driver has a sibling `.bmp` with the same stem, the viewer reads that image through the content resolver. A simple silhouette represents missing artwork.

The importer computes `s = min(width, height)`. It crops a square with integer origin `((width - s) / 2, (height - s) / 2)` and samples the centre of each of the 128 by 128 output cells using nearest-neighbour lookup. Rows are stored top to bottom, four bytes per texel in red, green, blue, alpha order. The portrait is part of the card. Moving or removing the input file afterward has no effect on it. The active preview is an immutable entry in `Frame::images` with the key `@driver-card/preview`. A backend caches by image identity as well as key so that a newly selected portrait replaces the previous one.

### Card storage

The directory is `$XDG_STATE_HOME/omsi-native/drivers/` when the environment variable names an absolute path, otherwise `$HOME/.local/state/omsi-native/drivers/`. Each pair has the same 32-digit lower-case hexadecimal stem. `.omd` stores the local card and `.logbook` stores the independently versioned history. A history file appears after the first nonempty commit. Back up the pair together with any separately named logbooks and the [journey files](saves.md) you wish to keep. Personal details and pixels are stored in plain form. Private file permissions do not encrypt them.

```text
OMSI_NATIVE_DRIVER 2
<id> <revision> "<display name>" "<marker>" "<birthday>" <hired> <portrait> <archived>
```

Both lines are UTF-8 with LF endings. Text fields use the C++ `std::quoted` convention with backslash escapes. The two flags are decimal 0 or 1. When `portrait` is 1, exactly 65,536 binary bytes follow the second LF, with no trailing newline. When 0, the file ends at the second LF. Version 1 ends the second line at the portrait flag and is treated as active. An edit writes version 2. Dates use `YYYY-MM-DD`. The marker and birthday may be empty. The display name must be valid UTF-8, at most 256 bytes and nonempty. Outer spaces, control and direction override characters and strings that could be mistaken for IDs are rejected. Names are compared exactly. Each edit increments the revision, starting at 1, up to 999,999,999.

Metadata enumeration checks the file length, ID and fields while skipping portrait allocation. The full record must be loaded before selecting or rewriting a card with a portrait. Malformed records are skipped with a diagnostic. A stale edit, duplicate display name, mismatching filename, redirected file, file with multiple hard links or unrelated file header prevents replacement. Writes use the same directory lock, private temporary file, flush and rename protocol as the logbook. On a revision conflict, press **F5**, reopen the card and reapply the edit. Archive and restore also advance the revision.

### Evidence and implementation

The recovered driver browser binds form opening to `00661b68`, selection to `00661b74` and paging to `00661b94`. The handlers at `00661ba0`, `00661bd0` and `00661c08` lead to activation, creation and editing. The handler at `00661c74` distinguishes the active driver and asks for confirmation on removal. The native browser uses a reversible archive for this operation. In the editor, `0065e1b0` fills the form, `0065e700` handles acceptance and `0065ecd8` handles the image interaction. Follow the corresponding [form entries](forms.md) for the private recovered code and event addresses.

The [card codec and CLI](../native/app/driver_cards.cpp), [browser state and drawing](../native/app/driver_panel.cpp), [SDL event adapter](../native/app/driver_input.cpp) and [journey ownership](../native/app/drivers.cpp) are separate modules. [The synthetic test](../tests/app/cards.cpp) uses a rectangular TGA with red and green coordinate values so it can detect an off-centre crop or upside-down rows. It also checks the old record, archive flags, revision conflicts and linked destinations. [The desktop test](../tests/app/controls.cpp) feeds SDL events to a temporary state directory and checks who receives the current and next service.

## Take a timed drive

From the project root, try the following with a writable `build/` directory.

```sh
./omsi-linux --camera cab --match-trip --hold-for-time \
  --driver 'Sample driver' --logbook build/sample.logbook --save build/duty.omsi
```

Use **O** to let the native test driver operate the bus. Press **/** for the paused report. **↑** and **↓** move the highlight. **Page Up** and **Page Down** move six calls at a time. **Home** and **End** select the oldest and most recent entries. **Tab** visits the timetable and destination sign. **Enter**, **Escape** or **/** on the report returns to driving. The report also opens from the third tab on the timetable and via a `report` binding in [a controls profile](controls.md).

**F7** writes a checkpoint. A normal exit writes the requested journey and updates the external book. `--save` and `--logbook` can be used independently. The directory containing these files must already exist, outside the content installation. Without a book or a native card the report still works, with no history writes. No driver profile is mandatory.

An unattended equivalent and three ways to inspect it follow.

```sh
./omsi-linux --verify-trip --match-trip --hold-for-time --stop-report \
  --driver 'Sample driver' --logbook build/sample.logbook --save build/outbound.omsi
./omsi-linux --resume build/outbound.omsi --sheet report
./omsi-linux --headless --resume build/outbound.omsi --stop-report
./omsi-linux --inspect-driver --logbook build/sample.logbook
```

The first command adds a **new** journey each time. The second restores the checkpoints and opens the report with the simulation paused. The third rebuilds the stop table with the same local content. The fourth reads only the summary history. For a quick frame check without a graphics device use `--inspect-frame --sheet report --resume build/outbound.omsi`.

### Choose an original profile

```sh
./omsi-linux --list-drivers
./omsi-linux --driver 'OMSI-Fan.odr' --inspect-driver
./omsi-linux --driver 'OMSI-Fan.odr' --logbook build/stock-driver.logbook --camera cab
./omsi-linux --driver 'OMSI-Fan.odr' --logbook build/stock-driver.logbook --inspect-driver
```

Use an actual filename from the local listing, including `.odr`. Listing emits filenames only. Inspection of an explicitly selected original profile includes the driver's name, marker, dates and recorded counters. Treat the terminal output and any captures showing a name as private. The native book stores the original **filename** or an entered display name. It omits the original portrait, dates and counters.

A name ending in `.odr` requests one data file under `Drivers`. Paths with a parent directory or a backslash are rejected. The resolver can match an unambiguous case variation. A native name may contain ordinary UTF-8 characters, spaces and quotes. The limit is 256 bytes and blank or control-character names are refused. If the name is omitted, the existing book identifies the profile, then an identified checkpoint, then the literal `Local driver`. An inferred filename is only a label. Repeat `--driver FILE.odr` to request the private original details.

## Reading the report

The top line shows the selected name and previous mileage if a book was opened. The previous count excludes the current identifier, including when loading a saved journey already recorded in that book. The original mileage, when selected, comes from its own field. A book with multiple maps or currencies can be inspected in the terminal.

The current-drive cards report distance and simulated elapsed time, completed passenger calls, early and late calls, boardings, exits, tickets, signal entries, speed warnings and impacts. The comfort row counts braking, cornering and door events. The automatic time includes standing and passenger exchange while the test driver is engaged. Presentation time, paused menus, loading and rendering do not advance these counters.

The lower table starts at the most recent completed call. Blue-green highlighting denotes selection. A row describes one completion observed by the service logic. The UI numbers stops from one. The text export uses the zero-based schedule index used by the simulation. The same stop name can legitimately occur several times on a route. The initial and final stands of different trips in a through duty can coincide. A shared call appears once.

| Text field | Meaning |
|---|---|
| `visit` | Literal `call` for filtering rows out of a mixed console log |
| `run` | One plus the number of successful entry resets |
| `index` | Zero-based index in the current joined timetable |
| `scheduled` | Requested departure in service-day hours, including hours above 23 |
| `ready` | Clock when the passenger exchange and applicable hold completed, or the timing point was passed |
| `delay_s` | Signed schedule offset in seconds. Negative means early |
| `status` | `Early`, `On time`, `Late` or `Pass` |
| `in`, `out` | Increments of the route counts since the preceding completed row or entry reset |
| `load` | Passengers still on board at that observation |
| `elapsed_s` | Simulation seconds since the start of this journey |
| `stop` | Installed timetable name converted to UTF-8, with embedded tabs and line breaks replaced by spaces |

The displayed times and offset are rounded independently. Two rounded clocks can differ by one second from the displayed offset. Classification uses the unrounded value. The **ready** observation precedes physical door closing and pulling away. It is useful for service comparisons, and is distinct from a precise axle departure time. A manually skipped stop has no artificial completion row. Partial passenger exchanges before a skip count towards the next increment. The full [CSV trace](validation.md) separates individual ticks.

Extract just the table without editing the installed files.

```sh
./omsi-linux --headless --resume build/outbound.omsi --stop-report |
  awk -F '\t' '$1 == "visit" || $1 == "call"' > build/outbound.tsv
```

## Clocks and punctuality

A service selection alone can retain the current clock. With a morning trip and a noon start, every stop can correctly appear hours late. `--match-trip` selects the corresponding departure and a nearby viable entry point. Check the result if also overriding `--time` or `--spawn`. `--hold-for-time` is a separate policy. It keeps a served vehicle at an early passenger call until the scheduled departure. It can be used with manual driving, the test driver or a timed command file.

During an active call, the vehicle computes a signed delay against the current stop's departure. The host anchors this to the day containing the first departure using `floor(first_departure / 86400) × 86400`. The running service seconds can cross midnight while the visible clock wraps. The route uses the larger of its existing trip-change wait and the positive time remaining at this stop. The test driver waits in its passenger-exchange phase. A driver leaving the stop range manually can still trigger an early completion. The option does not forcibly move, brake or close the bus.

A passenger completion requires a valid stand approached in the correct direction, sufficiently slow travel, a door opening, over 0.6 seconds of exchange time, no remaining boarding or alighting and an expired hold. The [route guide](navigation.md) describes platform geometry, request logic, scheduled handovers and pass-through timing points. A pass-through point contributes one `passed_points` observation with status `Pass`. It is excluded from early and late passenger totals. A waypoint halt retains its own service-boundary timing.

The following thresholds are **native reporting choices**. They are deliberately easy to reproduce from a trace. They do not reconstruct an original rating or prove real-world safety.

| Observation | Enter event | Re-arm |
|---|---|---|
| Early passenger call | Signed delay below −60 s | Next completed call |
| Late passenger call | Signed delay above +180 s | Next completed call |
| Moving time | Absolute speed above 0.3 m/s | Per simulation tick |
| Hard braking | Speed magnitude above 0.75 m/s and deceleration opposing current travel above 3 m/s² | Magnitude below 0.3 m/s or deceleration below 2 m/s² |
| Hard turn | Absolute curvature times speed squared above 2.5 m/s² | Below 1.6 m/s² |
| Open door in motion | Speed magnitude above 0.5 m/s and maximum front or rear opening above 0.15 | Speed below 0.25 m/s or opening below 0.08 |
| Overspeed | Measured speed exceeds the matched limit by more than 0.5 m/s | Excess at or below 0.2 m/s |
| Impact | New contact or changed collider ID, with impact speed above 0.3 m/s | Contact ends or ID changes |

A sustained event counts once. Overspeed seconds accrue only while excess exceeds 0.5 m/s. Impact coverage depends on enabling `--collisions` and on ordinary readable colliders. Road statistics require matching lane geometry and signal metadata. `red_entries` includes **every observed non-permissive aspect below 6**, including transitional aspects. Unknown aspects are excluded from the crossing count. The source of the observation is the bus nose crossing a known gate in the forward direction. Use [the road description](world.md) and the per-tick trace when interpreting an unexpected count.

Home resets the current route, desk and passengers. Before resetting them, the native report carries their completed counters into the duty total. The next report row begins a new run. A reset clears motion latches and does not count travel between entry positions. Current-route summaries such as `served` and `tickets_sold` can therefore differ from a multi-run logbook record. A complete logbook entry requires the final route state to be complete and the current served count to equal the number of scheduled rows. `--verify-trip` has additional checks, including a parked bus and balanced passenger counts.

## Checkpoints and persistence

```sh
./omsi-linux --headless --autodrive --match-trip --hold-for-time --frames 8000 \
  --driver 'Sample driver' --logbook build/sample.logbook --save build/part.omsi
./omsi-linux --resume build/part.omsi --verify-trip --stop-report \
  --logbook build/sample.logbook --save build/end.omsi
./omsi-linux --inspect-driver --logbook build/sample.logbook
```

Recording allocates a 32-character hexadecimal identifier independently of the simulation random streams. The journey stores that identifier and the profile label. It never stores an output location for history. A restored drive updates a book when this invocation also selects the matching `--driver-card` or explicitly supplies `--logbook`. Resuming without it preserves the identity for future saves. Starting a new drive from the chooser creates a fresh identity. A journey first recorded without a book receives its identity when opened for recording. Save the resulting checkpoint if it will be resumed again.

The book merges by identity. An identical observation is a no-op. An older, shorter replay leaves the longer record intact. A longer compatible result replaces the old summary. Map, bus, date, vehicle number, starting line, currency and scale must agree. Counters such as distance, passengers, signals and comfort events must remain cumulative. Conflicting results at equal duration, or decreasing cumulative observations on a longer branch, fail. This compares summary fields, without retaining every historical input. Use separate books for intentional branches when their prefix matters. Restore the same initial checkpoint for comparable tests.

The application commits at normal exit and after a replacement ride has successfully loaded and built a scene, before switching to it. A quick checkpoint alone saves the input journal. A duty must have at least one recorded stop and one tick to enter the logbook. An interrupted application can leave the book at its last commit. Recover by resuming the saved checkpoint with the same explicit book path. See [journey format and replay](architecture.md#native-journey-format) for version and input constraints.

Recording requires a regular, singly linked destination outside the installed content tree with an existing parent. Each output must have a distinct canonical path. A driver log cannot also be the drive file, controls profile, capture, trace, checkpoint or resume file. During a commit the Linux host takes an advisory exclusive lock on the parent directory, rereads the current book, validates the profile, merges the entry and atomically replaces the file. A sibling temporary from `mkstemp` has private permissions. The writer flushes its contents with `fsync` and closes it before rename. The directory itself is not explicitly synced, so durability after sudden power loss depends on the filesystem. The advisory lock coordinates cooperating native writers. It cannot synchronize arbitrary external editors.

### Native logbook layout

The reader accepts a regular file up to 32 MiB with up to 50,000 summaries. The writer uses LF line endings. Text fields use UTF-8 and C++ `std::quoted` with double quotes and backslash escaping. Text tokens in the summary are limited to 1,024 bytes each. An individual summary line must fit in 16,384 bytes. Fields use spaces. The header and the next two logical rows are shown below. Angle brackets denote variables.

```text
OMSI_NATIVE_LOGBOOK 1
"<profile>" <count>
<id> <date> "<map>" "<bus>" "<number>" "<line>" "<currency>" <decimals> <ticks> <automatic> <moving> <resets> <stops> <early> <late> <waypoints> <boarded> <alighted> <sold> <mistakes> <revenue> <impacts> <signals> <red> <overspeed> <braking> <turns> <unsafe_doors> <metres> <peak_kmh> <overspeed_seconds> <complete>
```

Repeat the third line exactly `count` times. Each identifier must be unique. `date` is an initial calendar date in `YYYY-MM-DD`. Paths are relative to the selected content root and use Linux-style separators. The first three time counters are integer ticks of 0.02 seconds each. The next fields up to and including `unsafe_doors` are integer counters except for signed minor-unit revenue. `metres`, `peak_kmh` and `overspeed_seconds` are real values written with 17 significant digits. `complete` is 0 or 1. The reader rejects unrecognized headers, missing rows, trailing bytes, impossible dates, overlong fields, excessive totals and inconsistent counters. `Book::read` and `check` in [the implementation](../native/driver/records.cpp) contain the precise upper bounds.

Money uses the fare desk's currency name and decimal count. A value of 1690 in a two-decimal currency represents 16.90 in that currency. Separate currency names or decimal scales receive separate totals. No conversion is attempted. A duty without a configured currency has no cash group. Original profile cash has its own representation.

## Original driver format and evidence

The private [local analysis browser](../recovered/index.html) can navigate the following addresses in the analyzed executable. These references are specific to that build. `00746324` enumerates driver files. `00746458` writes the tagged Unicode lines and `007470cc` reads them. Compare the form's selection handler `00661b74` when tracing a UI lookup. The native import relies on ordinary tagged data and its public units. It never executes these instructions or saves back into the installation.

The recovered type records at `00745b8c` and `00745b08` describe a 104-byte Delphi `TDriver` and an 8-byte `TPerBus` respectively. Those are **32-bit memory layouts**. The disk file is line-oriented. The offset table is for checking a recovered field against the reader. A native 64-bit structure need not match those offsets.

| Tag | Following lines in file order | Offset(s) in `TDriver` |
|---|---|---|
| `[ident]` | Display name, `M` or `F`, birthday and hire date as `YYYYMMDD` | 0x04, 0x08, 0x10, 0x18 |
| `[busstops]` | Total, late, early | 0x20, 0x24, 0x28 |
| `[hektom]` | Total distance in hundreds of metres | 0x2c |
| `[crashs]` | Crash count, hit and run, severe hit and run, pedestrian count | 0x30 through 0x3c |
| `[tickets]` | Ticket count, original cash value | 0x58, 0x5c |
| `[rating]` | Passenger count, passenger comfort, ticket count for rating, ticket points, style number | 0x54, 0x48, 0x4c, 0x50, 0x40 |
| `[perbusinfo]` | Vehicle label and its distance in hundreds of metres | Dynamic array at 0x60 with label at +0 and distance at +4 |

The filename at offset zero comes from selection. The reader uses the shared text decoder, handles UTF-16LE with a byte order mark and accepts decimal points or commas for monetary and style values. Identity is required. Other absent groups retain zero values. A second scalar group fails. Multiple per-bus rows with the same name sum their hectometres. A text tag must begin at column zero. A malformed date or number reports the source location. The importer keeps unsigned counters independent. It does not reinterpret original comfort points as native acceleration events.

### Verification and source map

```sh
cmake --build build --target driver-test card-test
ctest --test-dir build -R '^driver(-cards)?$' --output-on-failure
python3 tests/app/installed.py --game-dir "$OPENBUS_DIR" --desktop
```

The standalone [driver test](../tests/driver/records.cpp) constructs a synthetic UTF-16 profile with a leap day and a decimal comma. It checks duplicate rows, invalid dates, motion thresholds in both directions, exact round trips, stale updates and two currencies. The optional installed test exercises real service exchange, held calls, continuation, explicit path selection, two concurrent writers and offscreen panels. The files in [the driver module](../native/driver/records.hpp) define the independent data types. [Host integration](../native/app/drivers.cpp) reads the route and fare desk. [The service sheet](../native/app/service_sheet.cpp) contains presentation and selection only.
