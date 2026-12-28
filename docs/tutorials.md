# Taking a driving lesson

[Player manual](native.md) · [Selecting a saved vehicle](situation.md) · [Controls](controls.md) · [Native replay](architecture.md#native-journey-format) · [Validation](validation.md)

The Linux application reads the installed lessons, their illustrations and their starting situations. It presents the instructions in an SDL window. A small control guide alongside each page translates common Windows actions into the Linux bindings. The text and pictures remain in the installation. There is no browser dependency or Internet access.

## Start with a course

```sh
./omsi-linux --menu-page tutorials
./omsi-linux --list-tutorials
./omsi-linux --tutorial 1
./omsi-linux --tutorial 2 --language HUN --lesson 2300 --camera cab
./omsi-linux --tutorial 3 --language POL --list-lessons
./omsi-linux --tutorial 4 --language DEU
```

In a running drive, press **F10** and select **Tutorials**. Page Up reaches it directly from Service. **Up / Down** selects a course and **Left / Right** changes the language of the lessons. The illustration is the installed course preview. **Enter** starts the highlighted course. **Esc** closes setup and preserves the current journey. The chooser builds and validates the replacement session before it releases the current one. Save a drive you will want to restore later.

The following table describes the installation used for development. A data set with a different version, translations or missing files can produce a different inventory.

| Course | Subject | Saved situation | Pages | First and last page IDs | Vehicle records |
|---|---|---|---:|---|---:|
| 1 | Basic controls and views | `Tutorials/STRG.osn` | 70 | 0–100000 | 2 |
| 2 | Driving | `Tutorials/FAST.osn` | 100 | 0–100000 | 5 |
| 3 | Passengers, signs and tickets | `Tutorials/LIN.osn` | 70 | 0–100000 | 2 |
| 4 | Special equipment and situations | `Tutorials/SPEZ.osn` | 45 | 0–4500 | 9 |

The four languages here are English (`ENG`), German (`DEU`), Hungarian (`HUN`) and Polish (`POL`). The course language affects the installed lesson text, menu title and companion descriptions. Linux menu buttons, action hints, errors and CLI labels are in English. A course can use an English page to fill a missing local page. The reader marks this on the page. The file inventory exposes the language used by each step.

Page **IDs** are numeric filename stems. Gaps, terminal values and intermediate pages such as 1110 matter. The counter on the top right is your one-based **position** within the sorted list. Use `--list-lessons` to find a step before using `--lesson`. The command emits tab-separated fields for page ID, effective language, paragraph count, installed picture path and heading. Many pages have no heading. The viewer then repeats the course title.

## Reading, driving and returning

| Operation | Keyboard | Mouse | Standard gamepad |
|---|---|---|---|
| Previous or next | Left / Right, Page Up / Down, Enter advances | Previous or Next button | D-pad left / right or south to advance |
| First or final page | Home / End | Use the page controls | Use the D-pad |
| Scroll long text | Up / Down | Wheel or upper / lower half of the scroll track | D-pad up / down |
| Enlarge a picture | Tab | Click the picture | Back |
| Return from the enlarged picture | Esc or Tab | Click | East or Back |
| Practise in the vehicle | Space or Esc | Practise | East |
| Return to the instructions | Shift + F1 | Click the lesson badge near the top centre | Press left stick |
| New course or service | F10 | Select a setup tab after opening F10 | Navigate the open chooser with the shoulders |
| Save or restore | F7 / F12 |  |  |

The lesson window pauses simulation. **Space** while reading closes the page. During driving the same key operates the parking brake. **Home** while reading jumps to the first page. During driving it resets to the entry point. Finish reading before applying the driving controls. Opening or closing the book preserves a separate pause set with **P**. Close a live cab panel or a timetable first if Shift + F1 appears to do nothing. An input profile can assign the `lesson` action to a physical control.

The button on the last page returns to driving. The course remains associated with the journey, so you can revisit any page. Start a regular service through F10 to leave the course. Disabling the driving overlay with F8 hides its badge. Shift + F1 can still open the reader. A launch with `--no-ui` or a separate opening panel starts with the reader closed.

### Try the map exercise

1. Launch `./omsi-linux --tutorial 1 --lesson 2300`. Read the installed explanation of the map view and the host shortcut on the right.
2. Press **Space** once. The page closes and the bus remains in its starting situation.
3. Press **F5** to display the map. The host records that the requested control was used. **Shift + F1** reopens the page and the status reads **CONTROL USED**.
4. Move to page 2400, practise again, then right-drag the ground to pan. Roll the mouse wheel to change the viewing distance. **C** centres this view on the bus again. The camera still follows the bus as it moves.
5. Return to the guide and try the next view. Use **F2** for the cab, **F3** for the exterior and **F4** for a passenger seat. The square brackets cycle through authored interior cameras.

A green status acknowledges an observed input during practice. It does not certify that a pneumatic door moved, that a restriction cleared or that a manoeuvre passed. Selecting another page clears the feedback. Pages without a measured control display a general hint. The hints describe the default layout. A custom profile can assign other keys.

### Important control differences

The original prose and pictures describe a Windows layout. Use the Linux guide for the actual keyboard controls.

| Subject | Linux control and result |
|---|---|
| Driving status | F8 toggles the driving overlay, F9 shows renderer counters |
| Selecting a bus | F10 starts a replacement journey. `--situation-vehicle` can select an individual vehicle from the course at launch |
| Position | Home returns to the entry point with a stopped bus. It also resets passenger and route accounting |
| Driving | I starts or stops the engine. 1 selects drive in automatic mode. Space operates the parking brake. W / S are the pedals. A / D steer |
| Stops and doors | F and G request front and rear operation, B requests a stop. Shift + G opens the individual door controls |
| Interior views | C resets the view. The mouse wheel zooms. Right drag changes direction. Use the square brackets to cycle viewpoints |
| Timetable and sign | Backspace shows the working timetable. Delete opens the sign editor |
| On-board controller | The grave key or keypad divide opens the console. Press Insert to change automatic sales |
| Lighting and climate | L selects headlights, J controls cab lighting, U controls interior lights, V cycles wipers, Y opens the climate controls |
| Special actions | F1 then Tab lists equipment. Some installed vehicles omit equipment used later in the original lesson |

The original program advances through branches, waits for commands, changes the active bus or camera, controls cab switches and imposes conditions on progress. This reader follows installed pages in numeric order. There is no automatic grading, automatic vehicle transfer or enforcement of every exercise. Use **Shift + I** for the native refuelling and repair controls. You may skip an unsupported action, choose a more suitable bus or revisit a page. A new page alone does not apply a new physical state to the bus.

## Choosing a vehicle

Several tutorial situations mark **more than one** vehicle as a player. Each installed course in the table begins with an SD80 numbered 1749 as vehicle record 0. The Linux course selects record 0 unless another record is requested. This is a deterministic starting choice. Check the table before selecting any other record.

```sh
./omsi-linux --tutorial 1 --list-situation-vehicles
./omsi-linux --tutorial 1 --situation-vehicle 1 --camera cab
./omsi-linux --situation Tutorials/FAST.osn --list-situation-vehicles
./omsi-linux --situation Tutorials/FAST.osn --situation-vehicle 0 --headless --frames 100
```

The last command imports the situation independently of the lesson reader. The zero-based index follows block order in the file, including trailers. The first row of the inventory contains the column names. A coupling ID of −1 in this report indicates no saved coupling value. The installed flag checks the local file reference. It cannot establish that a coupled trailer can drive independently or that every model loads. See [OSN structure](situation.md#osn-structure) for pose, schedule and override handling.

## Save and resume

```sh
./omsi-linux --tutorial 1 --lesson 2300 --save build/lesson.omsi
./omsi-linux --resume build/lesson.omsi
```

F7 writes to the specified save path or the normal quick slot. F12 restores the chosen slot. A version 6 or later checkpoint can contain an optional `@lesson` record with the course, page ID, language and reader visibility. The active page is sampled when saving. It is separate from the initial page at launch. Resuming restores the vehicle and service through the native event journal, then opens the lesson at the saved page. The reader's text offset, enlarged-picture state and last input feedback are transient. A saved course requires the relevant installed text and situation. A missing page fails early with a diagnostic.

For simulation tests, `--headless` advances the specified ticks without drawing the lesson. `--inspect-frame` constructs the actual overlay and pauses on the page. A hidden desktop can also capture a picture. The following commands use the same course with different purposes.

```sh
./omsi-linux --tutorial 1 --lesson 2300 --headless --frames 100 --save build/check.omsi
./omsi-linux --resume build/check.omsi --headless --frames 100
./omsi-linux --tutorial 1 --lesson 2300 --inspect-frame --size 1152x675
SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1 ./omsi-linux \
    --tutorial 1 --lesson 2300 --hidden --no-audio --size 1152x675 --capture build/map-lesson.png
```

## File interpretation and renderer handoff

The portable `omsi_tutorial` library depends on `omsi_script` for the content resolver and text conversion. The original text is converted to UTF-8 before parsing. The course code accepts a three-letter ASCII language name, normalized to upper case. All paths use the same read-only case-aware resolver as the rest of the application.

| Requested object | Local path rule |
|---|---|
| Preview heading | `Tutorials/menu_N_CODE.html` with English fallback |
| Preview illustration | `Tutorials/menu_N.jpg` |
| Lesson text | `Tutorials/N/CODE/ID.html` with English fallback by ID |
| Illustration | `Tutorials/N/ID.jpg`, independent of language |
| Situation | Fixed mapping in `tutorial::scenario`, listed above |

Only immediate, regular children of the expected directories qualify as pages and pictures. The reader collects canonical decimal stems from 0 through 1000000. A nonnumeric name, leading zero, extra path component or unrelated extension cannot introduce another step. English entries are indexed first and a matching local entry takes precedence. Text is limited to 128 KiB per source file, 8 MiB per course and 2,048 page IDs. A missing illustration leaves the page readable. A page with no displayable heading or text fails.

`tutorial::read_body` is a small text extractor for the installed markup. It recognizes H1–H3, paragraphs, line breaks, divisions and list items, collapses ordinary whitespace and converts supported named and numeric character references. Its numeric decoder checks Unicode scalar bounds and constructs a UTF-16 pair for a valid supplementary code point. It discards comments and skips head, script, style, iframe, object, template and SVG blocks. There is no script evaluation, CSS, navigation, document-supplied image source or link loading. This is a bounded parser for local lessons. It is unsuitable as a general browser or arbitrary HTML sanitizer.

`app::LessonPanel` wraps paragraphs into a 15-line viewport. Line breaks use approximate glyph widths independent of the GPU and retain complete UTF-16 surrogate pairs. The overlay applies a final width bound on each line. Installed pictures in this sample are 232 pixels wide with heights from 176 to 178 pixels. The viewer reserves a 340 by 260 virtual-pixel panel, or 708 by 540 when enlarged. `Setup` supplies the course preview and `Interface` renders the active page or compact badge. `Input` consumes reader navigation before driving controls. The renderer receives plain text, boxes and an ordered picture command with a local path. A future backend needs only the existing overlay and image-loading interfaces.

## Evidence and tests

The Ghidra MCP lookup and the typed export identify the following entry points in the analysed program. The address labels describe this executable revision. Use the [recovery guide](recovery.md) for provenance and regeneration.

| Address or resource | Observation and use |
|---|---|
| `00ba31f0` and `00baac18` | The two tutorial forms carry separate lesson and course-selection controls. Their five event bindings each are indexed in `recovered/metadata/events.tsv` |
| `0064c5b8` and `0064c74c` | Installed picture and language-dependent text lookup. The native reader uses independent name rules for text and pictures |
| `0064ca38` | Loads a tutorial starting situation |
| `0064d050` | Wait-for-command operation. The native host translates common actions into local hints |
| `0064d1e8` and `0064d248` | Forward and backward text actions |
| `006622e4` | Tutorial dispatch. The four situation references occur in `recovered/src/jh_tutorial/TTutorialMan.c` at lines 219, 867, 2155 and 2857 |
| `0066b968` | Further state and transition logic. The native reader allows free navigation through the installed steps |

The complete generated tutorial class listing contains 176 references to `WaitForCommand` including 130 with `TUT_OK`. These are static occurrences. They do not give a count of exercises or prove the order of a particular run.

- `tests/tutorial/course.cpp` uses a temporary synthetic directory. It checks localized precedence, sparse numeric ordering, malformed IDs, script and style removal, entities, missing images, cross-directory aliases and text limits.
- `tests/app/core.cpp` checks conflicting selections, course and language limits, page choice and HUD behaviour.
- `tests/app/controls.cpp` drives a hidden SDL window through the chooser, language selection, picture, exercise, input recognition, scrolling, first and last page, pointer activation and bookmark restore.
- `tests/app/installed.py` inventories local pages, checks a selected vehicle, rejects out-of-range selections and malformed bookmarks, compares resumed and uninterrupted drives, and renders distinct course, reading and practice screens.
