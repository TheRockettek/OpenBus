# Script runtime and data readers

[Overview](../README.md) · [Build](build.md) · [Vehicle host](vehicle.md) · [Compatibility](compatibility.md) · [Recovery evidence](recovery.md)

## Pick the right entry point

Use **`omsi-core`** to reduce an unexpected result to an expression, script block, data file or callback. Use **`omsi-native`** to test a driving outcome. Both link the same C++23 library, `omsi_script`. The first can run a standalone script without a game directory, GPU, audio device or window system. The second supplies a vehicle, ground contacts, passengers, clocks, signals, sound events and a journey.

| Question | First command or source file |
|---|---|
| Why does a subtraction, condition or string conversion produce that value? | `./build/omsi-core eval '10 3 -'` and [machine.cpp](../native/machine.cpp) |
| Which triggers did the vehicle declare? | `./build/omsi-core run "$BUS" --list` and [program.cpp](../native/program.cpp) |
| How did an unreadable constant or curve get into the program? | Add `--strict-scripts`. Read the source file and line in the first diagnostic |
| Which callback changed a stack? | [depot.cpp](../native/depot.cpp) for the base host, [script_texture.cpp](../native/vehicle/script_texture.cpp) for surfaces |
| How do I establish the relevant service or elevation? | The `timetable` and `map` commands below |
| Where are the engine, door and axle calculations? | [Vehicle](vehicle.md) describes the installed script and native components separately |
| Is the original code being executed? | The VM interprets local text and native instructions. No game executable, plugin DLL, Delphi binary or Ghidra process participates in these commands |

### First ten minutes without installed content

From a configured build, run the following commands in the project root. Single quotes protect the dollar signs from the shell.

```sh
./build/omsi-core eval '12 4 / 2 + d *'
./build/omsi-core eval '23 "04" $IntToStrEnh'
./build/omsi-core eval '"ab" 5 $*'
./build/omsi-core eval '10 0 / 1 + %stackdump%' --events
./build/omsi-core run examples/counter.osc --list
./build/omsi-core run examples/counter.osc --frames 4 --at 2:double \
    --events --strict --get count --get '$status'
```

The first result is `25`. The numeric stack contains `3` after division, `5` after addition, two fives after `d`, and `25` after multiplication. The strings in the next two examples are `0023` and `ababa`. Division by zero yields zero, so the fourth example reports one at the top of its stack. The counter emits one `sound counter_updated` event and finishes with `count=6` and `$status="Threshold reached"`.

Open the complete [counter script](../examples/counter.osc) and [C++ embedding example](../examples/console.cpp). They use the same order of execution. At the start of tick 2, the counter is 2. The trigger doubles it to 4, then the frame macro takes it to 5 and the condition changes the label. One further tick produces 6. The C++ code checks both values and the event count and returns a nonzero status on a mismatch.

```sh
cmake --build build --target native-example omsi-core
./build/native-example examples/counter.osc
ctest --test-dir build -R '^(demo-script|demo-cli|expression|script)$' --output-on-failure
```

The example executable and its CTest entries are built when `BUILD_TESTING` is enabled. The `omsi-core` application remains available for release builds with tests disabled. For a working frame loop with actual vehicle dynamics use the [host architecture](architecture.md).

### Inspect an installed bus and map

Here `OPENBUS_DIR` is a content directory as in [the build guide](build.md#pointing-the-program-at-the-content). The core commands take filesystem paths directly. They do not search Steam libraries or infer an installation from the current working directory.

```sh
BUS="$OPENBUS_DIR/Vehicles/MAN_SD202/MAN_D92.bus"
MAP="$OPENBUS_DIR/maps/Grundorf"
LINE="$MAP/TTData/76.ttl"
DEPOT="$OPENBUS_DIR/Vehicles/MAN_SD202/Grundorf.hof"

./build/omsi-core run "$BUS" --list
./build/omsi-core map "$MAP/global.cfg"
./build/omsi-core map "$MAP/global.cfg" --spawn 0
./build/omsi-core map "$MAP/global.cfg" --check-terrain
./build/omsi-core timetable "$LINE" --tour 0 --trip 0
./build/omsi-core run "$BUS" --frames 10 --number 3899 --sys time=43200 \
    --map "$MAP/global.cfg" --spawn 0 --hof "$DEPOT" \
    --schedule "$LINE" --tour 0 --trip 0 --next-stop 0 --delay 0 --events
```

The final invocation executes the program on a stationary host. There is no axle integration, player input, scheduled AI, door automation, audio output or rolling contact in this probe. A trigger that starts a motor in the driving host can depend on system variables, timers, press and release events or an air supply absent from this probe. The `instructions` and `unhandled callback types` counters are the first useful comparison.

## Execution contract

### Commands, clocks and diagnostics

The command parser is in [native/main.cpp](../native/main.cpp). `eval` wraps the expression in an `{init}` block and defaults to zero frames. `run` defaults to one frame. A file ending in `.osc` is treated as an independent script. A vehicle file supplies its own script and constant lists.

| Option | Action |
|---|---|
| `--list` | Print the sorted block keys and exit before executing a block |
| `--entry NAME` | Execute only this exact block key, such as `init`, `frame`, `macro:increment` or `trigger:double`. No automatic initialization precedes it |
| `--frames N` | Execute this number of frames after initialization. Zero is useful for inspecting initialization |
| `--ai` | Use `frame_ai` as the frame key. A missing block is diagnosed |
| `--trigger ID` | Append a trigger to the post-init sequence. Use its name without the `trigger:` prefix |
| `--at N:ID` | Fire the trigger just before frame `N`, starting at zero. Multiple entries at the same tick preserve insertion order. The tick must exist and the option conflicts with `--entry` |
| `--dt SECONDS` | Set a positive `timegap`. Default 0.02. This command changes the probe step only |
| `--sys ID=NUMBER` | Initialize a system variable, for example `time` or `gettime` |
| `--set ID=NUMBER` and `--text ID=TEXT` | Seed numeric and string locals before initialization. A script can overwrite either |
| `--seed N` and `--number TEXT` | Set the 32-bit simulation seed and the host's vehicle number for `NrSpecRandom` |
| `--events` | Print each sound, soundfile, message, change or stack request at the time it is emitted |
| `--get ID` | Print a numeric local. Use `--get '$name'` for a string. A variable never read or assigned is an error |
| `--parent FILE` | For a `[scriptshare]` trailer, verify the selected front section lists that exact trailer |
| `--strict-scripts` | Enforce strict vehicle script parsing. Standalone scripts and expressions already use strict loading |
| `--strict` | Return code 3 if the host received any unsupported callback. This test happens after execution |

Normal order is `init` when present, followed by `--trigger` entries. Frame `i` receives `time = fmod(start + i × dt, 86400)` and `gettime = initial_gettime + i × dt`. Scheduled triggers execute next, then `frame` or `frame_ai`. For an ordinary positive start, `time` wraps at midnight and `gettime` remains monotonic. The core probe does not change calendar fields at midnight. The driving host updates day, month, year and day of year.

With no `--get` request, the report includes the top number and string. `eval` always shows them. Known callbacks with a missing lookup and unknown callback names are different cases. An unknown name increments its own counter and execution continues without a synthesized value. The final list is sorted by callback name. Treat downstream results as suspect until a missing callback's stack contract is known.

| Core exit code | Interpretation |
|---|---|
| 0 | Completed, requested help or listed blocks. Without `--strict`, check the callback summary |
| 1 | Input, configuration, lookup, budget or runtime failure. Read stderr for file and block context |
| 2 | Unknown command or missing main command argument |
| 3 | Execution completed with at least one unsupported host callback under `--strict` |

The driving host uses a separate [exit code contract](native.md). In particular `--verify-trip` can return 2 for incomplete service.

### Program construction

[Program](../native/omsi.hpp) holds immutable-by-convention block, constant and curve tables. Each instruction carries source line, kind, operands and a successor. Each block keeps the original path and the index of its first executable instruction. [Machine](../native/omsi.hpp) owns all mutable script state. Several buses can share a read-only `Program` if their `Machine` objects and callbacks are independent.

1. Canonicalize the chosen vehicle. For a shared section, require the declared `[couple_back]` file to match before using the front section's program.
2. Read `[script]` and `[constfile]` lists in file order. Each count is limited to 2,048 and must fit in the remaining records. File references can use Windows slashes and case variations. Installed mode also resolves the stock relative path to the root `Scripts` library within that directory. Vehicle coupling does not use this exception.
3. Load `[const]` values and `[newcurve]` / `[pnt]` pairs. The public `add_constants` entry point is strict. Duplicate x coordinates can describe a step. Strict mode rejects descending coordinates. Installed mode records a note and evaluates the authored order.
4. Tokenize quoted strings, brace tags, parenthesized instructions, register operations, operators and numeric literals. An apostrophe outside a quoted literal ends the line's executable text. Use whitespace between ordinary tokens. An unterminated quote is an error.
5. Recognize block labels and `{end}` boundaries. Consecutive labels may share the following suffix. Later assignments to the same block key replace the earlier mapping. Resolve branch markers by scanning backwards and link the two possible successors directly. No conditional stack is needed at execution time.
6. Keep notes with file and line references. An extra unlinked `{endif}` can be reported even by the strict parser. Installed mode implements additional narrow compatibility rules documented in [the compatibility guide](compatibility.md). It never modifies the installed script.

`key()` lowercases ASCII letters in identifiers. Built-in tokens use the spellings in the operator table below. Quoted string contents preserve case. Numeric conversion accepts a leading plus sign, requires the whole token to parse and rejects non-finite input. It uses locale-independent decimal syntax.

A curve holds its first value below the lower endpoint and its last value at or above the last endpoint. Otherwise it scans for the first following x strictly greater than the query, then interpolates from the previous pair. At a duplicated breakpoint the final matching ordinate wins for an ascending curve. Empty curves raise an error. The order is significant for descending segments in compatible files.

## Stack machine reference

### Storage and control flow

Machine state persists across blocks. Initial numeric fields and registers are zero, strings are empty, and the default seed is one. A new `run` invocation starts a new instruction budget. It leaves the previous stack contents, cache, variables, seed, event count, instruction count and callback counts in place.

* The numeric stack is eight binary32 values. The string stack is eight UTF-16 strings. Index 0 is the top in both. A push shifts positions 0 through 6 to 1 through 7 and discards the old position 7. A pop moves positions 1 through 7 down by one and **leaves the last value in position 7**. Neither stack tracks an explicit depth.
* In the tables, `b t → r` describes the top two numbers in push order, with `t` on top. `u s → v` describes the corresponding string positions. `+n` denotes a push onto that stack, `−n` a pop, and `t → r` replacement in place. A blank effect in the other stack means it is unchanged.
* Ten numeric registers are available. `s0` copies the top number into register 0, `sp0` stores and pops it, and `l0` pushes the register. Substitute any single decimal digit for 0. The cache is shared across macros.
* `{if}` tests whether the current top number is zero. It leaves the condition on the stack. The linked false edge points to the alternative or continuation. An executed true arm skips its alternative. Neither `{else}` nor `{endif}` executes as an instruction.
* A macro shares both stacks, registers, variables, callbacks and the caller's remaining budget. Depth 0 is the outer entry. Depth 64 fails. The default limit is 1,000,000 dispatched instructions across the entry and all of its nested calls. The host may choose another budget when calling `run`.
* A missing block, unknown constant, empty curve, invalid conversion range or exhausted budget raises an exception. The interpreter annotates the error with the active source path, line and block as it returns through nested calls. A program can already have changed locals or issued events before the failure.

| Syntax | Meaning |
|---|---|
| `(L.L.x)` / `(S.L.x)` | Push a numeric local / copy the numeric top into that local |
| `(L.$.x)` / `(S.$.x)` | Push a string local / copy the string top into that local |
| `(L.S.x)` | Push a numeric system value. The embedding host writes the system map |
| `(C.L.x)` | Push a required named constant |
| `(F.L.x)` | Replace the numeric top with the interpolated ordinate of curve x |
| `(M.L.x)` | Execute `macro:x` with shared state |
| `(M.V.x)` | Invoke the host callback with the normalized name and this machine |
| `(T.L.x)` | Emit a `sound` event named x |
| `(T.F.x)` | Emit `soundfile` with the normalized name, a space and the current string top. The string remains on its stack |

Reading a missing local or system variable creates an entry initialized to zero or the empty string. A store leaves its source on the stack. A host callback has its own contract, so a callback name alone is insufficient to infer how many operands it consumes.

### All 48 built-in operators

The integer in the first column is the executable's operator ordinal. [program.cpp](../native/program.cpp) maps the case-sensitive token array to [Op](../native/omsi.hpp). [Machine::operate](../native/machine.cpp) snapshots `t` and `b`, applies the numeric movement masks, then assigns the result. The recovered routine starts at `005d4b00`. The movement masks are at `005d5c5c` and `005d5c64`. They are also checked by the [recovery procedure](recovery.md#trace-a-script-token).

| ID | Token | Numeric effect and definition |
|---|---|---|
| 0 | `d` | `t → t t`, duplicate |
| 1 | `+` | `b t → b + t` |
| 2 | `-` | `b t → b − t` |
| 3 | `/` | `b t → b / t`. Zero divisor returns zero |
| 4 | `%` | `b t → fmod(b,t)`. Zero divisor returns zero |
| 5 | `*` | `b t → b × t` |
| 6 | `sin` | Replace `t` with its sine in radians |
| 7 | `arcsin` | Replace `t` with its inverse sine in radians |
| 8 | `arctan` | Replace `t` with its inverse tangent in radians |
| 9 | `pi` | Push binary32 π |
| 10 | `random` | Replace `t` with a draw in `[0, abs(round(t)))` for a positive range. A zero range yields zero and advances the seed |
| 11 | `abs` | Replace `t` with its magnitude |
| 12–16 | `=`, `<`, `>`, `<=`, `>=` | Compare `b` with `t`, replace both by 1 or 0 |
| 17 | `&&` | Replace both by 1 if both are nonzero, else 0 |
| 18 | &#124;&#124; | Replace both by 1 if either is nonzero, else 0 |
| 19 | `!` | Replace `t` by 1 if exactly zero, else 0 |
| 20 | `/-/` | Replace `t` by its arithmetic negative |
| 21–22 | `min`, `max` | Replace both by their smaller or larger value |
| 23 | `exp` | Replace `t` by e raised to `t` |
| 24 | `sqr` | Replace `t` by `t × t` |
| 25 | `sqrt` | Replace `t` by its square root |
| 26 | `sgn` | Replace `t` by 1, 0 or −1 according to its sign |
| 27 | `trunc` | Discard the fractional part toward zero |

Logical OR consists of two vertical bar characters. The math library can return non-finite results for invalid domains or overflow. The core instruction evaluator preserves those results. The driving session separately checks finite pose, speed and engine state.

| ID | Token | Number stack | String stack and side effects |
|---|---|---|---|
| 28 | `$msg` | unchanged | Emit `message` from `s`, retain `s` |
| 29 | `$IntToStr` | Pop `t` | Push its integer decimal text, truncated toward zero. Out-of-range values give `ERROR` |
| 30 | `$StrToFloat` | Push converted number | Pop `s`. Trim spaces and tabs at both ends. Invalid or empty input yields zero |
| 31 | `$IntToStrEnh` | Pop `t` | Replace `s`, a format string, with a filled or clipped decimal value |
| 32 | `$+` | unchanged | `u s → u + s`, concatenate in push order |
| 33 | `$*` | Pop `t` | Repeat or shorten `s` to exactly `t` code units. An empty input stays empty for widths below 1,000. At or above 1,000 return `ERROR` |
| 34 | `$length` | Push UTF-16 unit count | Retain `s` |
| 35–36 | `$cutBegin`, `$cutEnd` | Pop `t` | Remove up to `t` units from the start or end of `s`. A nonpositive count has no effect |
| 37 | `$SetLengthR` | Retain `t` | Right align `s` at width `t`, padding or dropping characters on the left |
| 38 | `$SetLengthL` | Retain `t` | Left align `s` at width `t`, padding or dropping characters on the right |
| 39 | `$SetLengthC` | Retain `t` | Centre `s` at width `t`. For odd differences, apply the extra change on the right |
| 40 | `$=` | Push 1 or 0 | Compare `u` and `s` for exact equality and pop both |
| 41 | `$d` | unchanged | `s → s s` |
| 42–45 | `$<`, `$>`, `$<=`, `$>=` | Push 1 or 0 | Compare UTF-16 sequences in lexical order, then pop both |
| 46 | `$RemoveSpaces` | unchanged | Trim spaces, tabs, CR, LF and double quotes from both ends of `s` |
| 47 | `%stackdump%` | unchanged | Emit `stackdump` containing all eight numbers in top-first order |

The length operators preserve their numeric width. That distinction matters if the very next instruction reuses the top number. Widths use `nearbyint` in the process floating-point environment. Under the usual rounding mode halfway values round to even. The limit for a stack string, format width or concatenation is 65,536 UTF-16 units. These are code units, so cutting a supplementary Unicode character between its two units can leave text that cannot be encoded as UTF-8.

For `$IntToStrEnh` the first character is the fill, all following characters are decimal width digits. A short format yields `ERROR`, a nondigit in the width yields empty text, and width zero yields `#`. If the number is too long, the final kept character is replaced with `#`. The ordinary minus sign counts toward width.

### Two separate simulation random sources

`random` uses 32-bit wrapping arithmetic. The seed becomes `seed × 0x08088405 + 1`. The result comes from the upper 32 bits of the 64-bit product of that state and the absolute rounded range. The range must be below 2³¹. Use `--seed` when comparing traces.

`NrSpecRandom` is a vehicle variation callback. It rounds a nonnegative selector, folds the raw UTF-16 units of the identifier in base ten, falls back to a seed draw when the folded value is zero, combines the value and selector, and performs `2 + selector mod 15` iterations of the vehicle formula in [machine.cpp](../native/machine.cpp). The result is scaled to a fractional value. The identifier is not parsed as a decimal integer. Leading zeros and nonnumeric characters can change the result. Oversized folded identifiers fail explicitly. These generators are session state for reproducing vehicle behaviour.

## Vehicle host callbacks

[VehicleHost](../native/depot.hpp) contains optional timetable, ticket and depot objects, occupant maps, font identifiers and a callable for clearance. Set the `callback` member on a `Machine` to a function which returns true after handling the requested operation. It receives the same mutable stack objects as the caller. Use `take_number()` and `take_string()` to consume, `push` to add, or assign `stack[0]` to replace the current numeric top.

The callback dispatcher corresponds to the road-vehicle callback family at `007d2aec`. The table gives the native implementation's input and output order. Input `row field` means push row first, then field. The table lists values replaced or consumed. Other stack entries remain subject to the eight-slot shift rule.

### Depot queries

Read a `.hof` with `--hof FILE` or `Depot::load`. A depot stores a display name, service-trip identifier, global strings, termini, stops and routes. `stringcount_terminus` and `stringcount_busstop` specify the width of the field arrays. The reader accepts individual `[addterminus]` and `[addbusstop]` records and tab-separated `[addterminus_list]` and `[addbusstop_list]` tables. It retains blank cells, alignment spaces and the all-exit bit. A `[infosystem_trip]` can own a following `[infosystem_busstop_list]`. See [the native reader](../native/depot.cpp) and the recovered `THof.LoadFromFile` at `007e9700`.

A code identifies an entry in a particular depot. An index is a zero-based position in its arrays. The conversion from script number to an index rounds using `nearbyint` and rejects values outside the nonnegative signed 32-bit range. Name and stop-identifier comparisons use the retained UTF-16 values. Out-of-range indices produce −1 for numeric lookups and an empty string for text lookups. An absent depot behaves as an empty table in the script host, including consumption of the original arguments.

| Callback | Inputs | Result |
|---|---|---|
| `GetRouteIndex` | Route code | Route index |
| `GetTerminusIndex` | Terminus code | Terminus index |
| `GetTerminusCode` | Terminus index | Terminus code |
| `GetRouteTerminusIndex` | Route index | Terminus index found through the route's code |
| `GetBusstopCount` | Route index | Number of stop identifiers in the route |
| `GetBusstopIndex` | One string identifier | Consume text, push corresponding stop index |
| `GetDepotStringGlobal` | Global field index | Consume index, push global text |
| `GetBusstopString` | Stop index, field | Consume two numbers, push stop text |
| `GetTerminusString` | Terminus index, field | Consume two numbers, push destination text |
| `GetRouteBusstopIdent` | Route index, stop position | Consume two numbers, push identifier |

Use `./omsi-linux --list-destinations` to inspect the active depot's codes. A route and its display are separate values. A driver can set a different display code while preserving every scheduled stop.

### Timetable, fares, fonts and occupancy

| Callback | Stack action |
|---|---|
| `GetTTDelay` | Push signed seconds. In the probe, set with `--delay`. In a driving session it is the service clock minus the next selected stop's departure |
| `GetTTBusstopCount` | Push the selected trip's stop count, or zero |
| `GetTTBusstopIndex` | Push the current zero-based stop, or −1 with no timetable. The probe's `--next-stop` is a fixed index |
| `GetTTLineString` | Push line text, or an empty string |
| `GetTTTerminusIndex` | Push the index of the trip target in the depot's termini, or −1 |
| `GetTTBusstopName` | Consume one stop index, push the corresponding string, or empty text |
| `GetTTBusstopArr` / `GetTTBusstopDep` | Replace one stop index with arrival or departure seconds, or zero |
| `GetTicketName` | Consume a ticket index, push its display string, or empty text |
| `GetTicketValue` | Replace an index with its price in major units. An absent pack or invalid index yields zero |
| `GiveChangeCoin` | Consume one number and emit a `change` event carrying the integer index. In the driving host the [fare desk](ticketing.md) can process it |
| `GetFontIndex` | Consume a font name string and push a local handle, or −1. The reader enumerates `.oft` files in sorted order. Use `--fonts FOLDER` to choose the library |
| `GetHumanCountOnPathLink` / `GetHumanCountOnSeat` | Replace the index with the current count from the [passenger](passengers.md) occupancy map. An absent entry has count zero |
| `NrSpecRandom` | Replace the selector with a deterministic vehicle variation as described above |
| `GetHeightAbovePoint` | Push local x, z, y in that order. On success replace all three numbers by clearance in metres. For y greater than one, return the sentinel 1024. Otherwise a missing query leaves the operands in place and records an unsupported callback |

`--tickets PATH` loads a `[ticketpack]`. The script-facing reader extracts price and display name from `[ticket]` or `[ticket_2]` records. The [ticketing subsystem](ticketing.md) has a richer view including denominations, passenger demand, payment and printing. The default vehicle path can discover a sibling installation `Fonts` directory. Standalone scripts should pass a folder explicitly when font indices matter.

### Drawing operations and notifications

The driving host offers a separate script texture handler before it calls the base dispatcher. It owns the current draw target, colour and filter state, writable CPU images, a glyph lookup and an installed image lookup. Operations include `STNewTex`, `STLock`, `STUnlock`, `STFilter`, `STSetColor`, `STDrawPixel`, `STReadPixel`, `STDrawRect`, `STTextOut`, `STCopyColor`, `STLoadTex` and `STGetR` / `STGetG` / `STGetB` / `STGetA`. Inspect [the handler](../native/vehicle/script_texture.cpp) and [the vehicle manual](vehicle.md) for operand order, all source limits and out-of-range policy. The graphics backend receives ordinary CPU images and does not execute script instructions.

The independent `omsi-core` probe lacks those vehicle drawing surfaces. A drawing callback can appear in its `--strict` summary while the same vehicle succeeds inside the driving host. Compare the actual callback name and count. Do not infer that statements after an unsupported operation received correct inputs.

`Machine::notify` increments the event counter, then synchronously invokes the event sink if one is attached. Callback arguments are borrowed string views valid for the call. Copy any text retained in a queue. Keep audio and device handles outside the machine. The [audio guide](audio.md) explains which requests can be played by the application.

## Content and text rules

The driving host separates a read-only content root from writable captures, traces and journeys. [Content](../native/content.cpp) works with canonical files. Exact spelling is preferred. A fallback resolves each component against a cached case-folded directory index. The folding covers ASCII and a defined Western European subset including German umlauts. A folded name that would select two different files is ambiguous. A colon, embedded NUL, missing component or a result outside the root is refused. Windows path separators are translated for the lookup. This is a compatibility resolver for installed content, with no Windows drive emulation.

`read_text` in [text.cpp](../native/text.cpp) reads at most 16 MiB per text source. It recognizes little- and big-endian UTF-16 byte order marks and strips a UTF-8 mark. Without a mark it tries UTF-8, then Windows-1252. Undefined bytes 81, 8D, 8F, 90 and 9D in that code page become question marks. Conversion uses `iconv`. Human-facing paths and labels are UTF-8, while the VM's string values are `std::u16string`. This policy can misidentify an unmarked file written in a different legacy code page.

[The tagged data reader](../native/data_reader.hpp) reads records sequentially, keeping source and line for errors. Data readers that expect adjacent files use a single basename with no slash, backslash or drive separator and recheck canonical parentage. `omsi-core` also accepts direct file paths selected by the operator. Use a known local content tree. These readers are not a sandbox for hostile files.

### Terrain records and coordinates

[TerrainMap](../native/terrain.hpp) keeps a signed grid coordinate, filename, terrain path and width for each `[map]` record. An entry in `[entrypoints]` contains object index, object ID, instance, local x, y, z, quaternion x, y, z, w, zero-based tile index and display name. The order of tile declarations matters. A position expressed in an entry's vehicle coordinates is rotated by the stored quaternion and translated by the entry position. A zero quaternion is invalid. Normalization accounts for rounding in the source values.

**Repeated coordinates.** Ghidra MCP returned both coordinate searches at `0077b424` and `00783ac8`. The first scans `TMap.KachelInfos` at offset `0x11c` and the second scans loaded `Kacheln` at `0x118`. Both return on the first match in array order. The native reader retains every declared index, including duplicates, and resolves a coordinate to its first declaration. Streaming excludes the later declaration to avoid drawing and simulating two overlapping regions. An explicit index can still be inspected. In the local installation Yorkshire repeats one coordinate with the same filename. Express 91.06 repeats two coordinates, one with different filenames. The reader leaves that conflict visible in `--verbose` diagnostics and does not rewrite either map.

The standalone `omsi-core map` checker rejects duplicate coordinates by default. Add `--first-tile` for the same selection rule used by the application. `--check-terrain` validates each referenced grid that is present and counts missing files separately. Missing terrain is an error when explicitly sampling that tile.

```sh
./build/omsi-core map "$OPENBUS_DIR/maps/Yorkshire/global.cfg" --first-tile --check-terrain
./build/omsi-core map "$MAP/global.cfg" --tile 0 0 --point 100 100
```

A `.map.terrain` file occupies exactly 14,888 bytes. All multibyte fields use little-endian order.

| Offset in bytes | Field |
|---|---|
| 0 | 32-bit integer value 60, the number of cells along each dimension |
| 4 | 3,721 finite IEEE-754 binary32 elevations. Row z and column x are at byte `4 + 4 × (61 × z + x)` |

A conventional local tile spans 300 m. With `[worldcoordinates]` the southern edge width depends on the signed tile row. The native expression is `(40075016.69 / 65536) / cosh(2 × π × row / 65536)` metres. Grid spacing is width divided by 60. Inputs must be within the inclusive local extent. The high boundary uses the last cell with a fractional part of one.

Let `a`, `b`, `c` and `d` be the corners at offsets (0,0), (1,0), (0,1) and (1,1) of a selected cell. Let `dx` and `dz` be the fractions along x and z. For `dx ≥ dz` use slopes `sx = b − a` and `sz = d − b`. Otherwise use `sx = d − c` and `sz = c − a`. Height is `a + dx × sx + dz × sz`. Normalize the vector `(−sx, spacing, −sz)` to get the upward normal. This uses the same diagonal as the terrain mesh. The small rendering bias under roads is not part of a height query.

`omsi-core run --map FILE --spawn N` transforms the local query into the entry tile and subtracts the interpolated elevation from world height. It has no road, bridge or adjoining-tile context. The active session additionally queries streamed road and junction surfaces. See [world construction](world.md) for that distinction and [collision detection](collision.md) for solid-object contact.

### Timetable record chain

[Schedule::load](../native/service.cpp) resolves one departure. [Catalog](../native/navigation/catalog.cpp) enumerates all available departures. A timetable profile is a collection of times along a path, while the [route](navigation.md) needs the physical path, object IDs and directed lanes.

1. For a `.ttl` line, count `[newtour]` markers, then `[addtrip]` entries in the selected tour. Both indices start at zero. Read the trip basename, its selected profile index and its departure in minutes. `--start SECONDS` in the core probe can override the start. A line already determines the profile.
2. For a directly selected `.ttp`, use `--profile-index N` and `--start SECONDS`. The defaults are profile 0 and start 0. Nonzero tour or trip indices are rejected for this form.
3. The `[trip]` header names the track, target and line. `[station_typ2]` holds a stop object ID resolved against `Busstops.cfg`. Accumulate `StnLinks.cfg` distances in ordered pairs. A missing station or missing link between successive IDs is diagnosed. Older `[station]` blocks carry name and distance directly. A named `.ttr` track supplies overall length from `[track_entry]` records for that layout.
4. The selected `[profile]` names a timing profile and its duration. Manual arrival and departure records set individual anchors. `[profile_otherstopping]` retains the stopping classification. Invalid stop ordinals are rejected.
5. Convert minute fields to seconds. Interpolate unanchored stops by cumulative distance between the preceding and following timed points. If the enclosing points have the same distance, take the midpoint in time. A manual time wins over interpolation. Arrival and departure are stored separately and offsets are added to the selected start.

The core table prints index, metres, arrival and departure seconds, and stop name. Night journeys can extend beyond 86,400 seconds. The service sheet preserves 24-hour-plus times. Avoid silently applying a modulo operation to a duration or an arrival difference.

A date-aware `TimetableData` resolves active Chrono directories, disabled lines, replacement profiles and station lists. The driving host enables this through `--chrono` or an imported situation. A direct Chrono path without a date can only infer that layer and the base. See [Chrono rules](chrono.md), [situation loading](situation.md) and [scheduled traffic](scheduled-traffic.md).

## Debugging a discrepancy

1. Save the input paths, local file versions, date, depot, tour, trip, profile, seed and vehicle number. A different HOF or timetable can change the apparent symptom several callbacks later.
2. Use `--list` and inspect notes before running a block. Repeat with `--strict-scripts` to expose any parsing assumption.
3. Reproduce the suspect instructions with `eval`. Add `%stackdump%` and `--events` in a separate fixture. Check both numeric and string tops with attention to the two distinct stacks.
4. If a host operation is involved, supply the matching data flags and enable `--strict`. For a vehicle-only operation move the experiment to the driving host with a small [drive file](native.md#write-a-small-input-program).
5. Compare expected state immediately before and after the operation. A missed pop or duplicated top can move the error far from the offending call. Add the smallest self-contained case to [tests/script.cpp](../tests/script.cpp) or [the terrain tests](../tests/terrain_test.py).
6. For a difference in the binary reference, check the address, RTTI name and x86 operands in the [recovery workspace](recovery.md). The current implementation and the recovered listing are separate evidence. State explicitly which one supports a proposed correction.

Unit tests validate stack effects, branches, limits, events, callback defaults, empty tables, terrain interpolation and failure paths. Installed checks cover representative vehicles, profiles and data files. Neither test set establishes complete binary equivalence. The [validation record](validation.md) distinguishes executable checks from observations and known gaps.
