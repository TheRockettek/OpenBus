# On-board computer and printer

[Player manual](native.md) · [Script runtime](runtime.md) · [Vehicle](vehicle.md) · [Tickets and change](ticketing.md) · [Audio](audio.md)

The vehicle console gives a keyboard, pointer and controller view of the installed bus scripts. It connects the route computer, passenger display and ticket controls to the native host. The labels and key positions belong to this Linux client. For model-specific controls you can also click the actual switches in cab view where a mesh has an associated trigger.

## Try the D92 on Grundorf

```sh
./omsi-linux --camera cab --terminal
./omsi-linux --list-routes
./omsi-linux --list-destinations
```

The default service starts at Nordspitze Bauernhof with the parking brake applied. The terminal is **live**. The bus clock, scripts, doors, other vehicles and passenger activity continue. Stop safely and apply the parking brake before using it. The header shows speed and either **PARK** or **LIVE**. A running automatic driver continues to drive. The timetable and destination panels opened with Backspace and Delete outside the console pause the simulation.

To open or close it while driving, press the key at the upper left of the number row, normally the grave accent on US keyboards, or **keypad divide**. The position on a German keyboard is usually labelled **^**. An SDL controller can use the **right stick button**. Escape closes the panel first. The two displays show the computer and printer output. The line, route and destination readouts below the keypad are the current numeric script values. A display can be blank while a script initializes or has no supply.

### Choose the return sign

For the D92 and Grundorf HOF combination in this installation, enter the following sequence. Let each key register, especially when changing modes. The outline shows which key the arrow keys and Space will operate.

1. Press **L** to enter line and course selection. Press **0 7 6 0 0**. The first zero matters in the entry field. The final two digits are part of this controller's input convention.
2. Press **Enter** to accept. The normalized line becomes 76.
3. Press **R** to enter the route, then **0 2** and **Enter**. The selected HOF destination is 107, Bauernhof. The ticket printer and cabin indicator may need a script update before they refresh.
4. Close the console and inspect the front sign in exterior view. Backspace shows the assigned duty. Its target remains Krankenhaus. Press Escape to resume.
5. To restore the outbound sign, repeat the line entry and choose route **0 1**. Its destination code is 105. Use the service chooser to start an actual return duty, or request a connected service with `--trip-count 2 --match-trip`.

| Grundorf HOF field | Outbound example | Return example |
|---|---|---|
| Full route identifier | 7601 | 7602 |
| Route keypad field | 01 | 02 |
| Sign code | 105 | 107 |
| Destination | Krankenhaus | Bauernhof |
| Stops in the HOF route | 7 | 6 |
| Calls in the associated timetable test | 8 | 7 |

These columns come from different data sources. The HOF file describes vehicle-facing routes and destination strings. The timetable profile controls station calls, dwell, dispatch and passenger exchange. A route file need not count the same markers as a timetable. The line field printed by `--list-routes` is the file's own text. It reads `TML` in the first row of this Grundorf HOF. Do not derive the keypad sequence by treating every text field as a decimal number.

### Discover codes for another depot

Run the following queries with the same map, bus and HOF selection used for driving. Both commands exit without opening a window. The list of routes is independent of `--list-lines`, which enumerates dispatch services.

```sh
./omsi-linux --map Berlin-Spandau --list-routes
./omsi-linux --map Berlin-Spandau --list-destinations
./omsi-linux --map Berlin-Spandau --list-lines
```

`--list-routes` emits tab-separated `code`, `line`, `sign`, `stops` and `route` columns. The sign column refers to a terminus code. `--list-destinations` gives `code`, `all_exit` and `destination`. Supplying both prints the destination table followed by the route table. Inside the console, **[** and **]** preview earlier and later HOF routes. The left footer shows the full code, sign, stop count and route name. Browsing this list sends no input to the bus. The next ordinary terminal action restores the live footer.

## Controls while the panel is open

Click a key to use it, move the pointer to change the selection or use an arrow and **Space**. This panel consumes the shortcuts in the table. The regular drive bindings return on closing it. Arrow navigation does not change steering or pedals. The regular W/A/S/D controls in driving views and the controller axes remain connected. A window focus loss closes the panel and requests pause.

| Key | Effect |
|---|---|
| Grave accent, keypad divide, Escape | Close |
| Tab | Switch keypad focus between route computer and ticket printer |
| Number row or keypad digits | Input a digit on the left side. On the printer side, 1–5 select a row of the current page |
| L, R, Z | Request line/course, route or destination mode |
| Enter, keypad Enter | Accept input on the left. On the right, print the selection or return the chosen coin when an issued manual sale is in progress |
| Backspace, Delete | Send the computer's erase action |
| PgUp, PgDn | Previous and next stop on the computer side. On the printer side, previous and next product page |
| V | Advance silently where the bus supports this operation |
| [ and ] | Preview HOF entries without applying a change |
| Arrow keys, mouse wheel | Move focus. Horizontal focus wraps between the two control groups |
| Space | Press the outlined key. The parking brake shortcut is inactive inside the console |
| T, Insert | Open the terminal from the driving view |
| P, K, C | Print, take or cancel through installed printer actions |
| Comma, period | Select a smaller-index or larger-index currency entry in the loaded coin list |
| End | Complete the current sale in Easy mode |
| F7, F12, F10 | Save, load or change service through the desktop host |

Use Escape to close the console before using **P** for pause. When the console is open, that key is assigned to the printer. The close button at the upper right is another way to return to the cab. Blue-gray inactive keys indicate an unavailable device or operation. An amber flash means the active controller declined that key. The ability to call a trigger does not guarantee that the vehicle accepted the number. Inspect the mode and display after confirming.

### Controller operation

Press the right stick to open. The directional pad selects a key. South presses it, North sends Enter, West erases, East or Start closes. Back changes sides. The shoulder buttons change pages on the printer until an issued sale needs change. During coin selection they move between denominations. On the computer side they retain the coin-selection bindings. The two-digit HOF code selector is also accessible through the **Code ‹** and **Next code** keys. These descriptions refer to button position on a standard SDL gamepad. Use the text aliases for a scripted sequence or click the live overlay to test without a controller.

### Make a sale

1. Choose Easy or Advanced in General settings before the drive. Wait until a passenger requests a product at the front. The lower right shows the requested fare, amount paid and change due. A sale is associated with a boarding. A script demonstration without a passenger does not create the same transaction.
2. Move to the printer with Tab or click a fare row. With focus on the right, change product pages with **PgUp / PgDn** or the small arrow controls above the printer. Use **1–5** to select a row on the current page. The display and any selected-fare highlight come from the running script.
3. Press **P** or click **Print**. Wait for printing to finish. Press **K** or **Take** to hand over the ticket where the vehicle requires a separate action. Controllers differ in the delay, ticket availability and cancel behavior.
4. If change is due, the coin selector appears. Use comma or period and press Enter per coin, or click the arrows and the return amount. The desk uses integer currency units. The coin list follows the file's order, which need not be increasing.
5. **End** invokes assisted completion for a pending transaction. Easy returns change automatically. AUTO handles the full purchase. If the script has a different machine or no compatible printer, close the console and use the direct [fare controls](ticketing.md).

The left and right displays are separate. A box labelled **Connected** indicates the presence of a supported script interface. A device may still be unpowered, busy or waiting for a driver login. Some configurations provide only ticket actions. Others combine ticketing and route entry, so changing one mode can affect the other. The terminal never rewrites vehicle or HOF files.

### Printer capacity and masks

The route computer may expose an IBIS, ATRON, EFAD, AFR4 or Ticketer interface. A separate printer can expose Wayfarer controls. Detection of a display does not imply that every product can be sold through that panel. Use the same vehicle, HOF and ticket pack to reproduce a key sequence.

The panel draws five physical rows per page and addresses up to twelve product slots. The first row of page two is product number 6, with logical event `terminal_fare_5`. The last page can contain only two valid rows. An installed ticket pack supplies the local label, price and count. Without a fare desk the highest available bit of the button mask determines the last slot. A response of zero for a given bit disables the corresponding product even if the ticket pack has a price.

Inspect `terminal_fare_mask` in the final summary. Its bit at zero-based position `i` records a usable vehicle button for product `i`. For example, 31 exposes the first five positions. `terminal_products` counts entries in the loaded pack. `terminal_printer`, `terminal_wayfarer` and the controller name in `terminal` report the other parts of the connection. Use the direct fare controls to issue products for which the bus script has no recognized button. The installed SDL check loads a ten-product pack when present and verifies page changes with both keys and a pointer.

## Record and reproduce a sequence

[examples/terminal.drive](../examples/terminal.drive) contains a D92 line and route change with pauses between keystrokes. A simulation tick is 20 milliseconds. Events use the zero-based tick at which they should run. For example, an event at tick 40 first runs after 40 completed updates. A run of 40 updates therefore stops just before processing it.

```sh
./omsi-linux --headless --drive examples/terminal.drive --frames 200
./omsi-linux --inspect-frame --terminal --camera cab \
  --drive examples/terminal.drive --frames 200
./omsi-linux --hidden --no-audio --size 1152x675 --terminal \
  --camera cab --drive examples/terminal.drive --frames 76 \
  --capture build/entry.png
./omsi-linux --hidden --no-audio --size 1152x675 --terminal \
  --camera cab --drive examples/terminal.drive --frames 200 \
  --capture build/confirmed.png
```

At tick 76 the line input should still contain the five-digit entry. By tick 200 the tested vehicle reports `terminal=IBIS terminal_line=76 terminal_route=2 terminal_destination=107`. The mode value is script-specific. `terminal_printer=1` records the presence of a printer and `terminal_fare=-1` normally means that no product is selected. The host reports these fields even when the console is closed. A capture can also be taken after resuming a saved journey. Use `--terminal` on that command to reopen the overlay.

### Event names

Use `tick trigger terminal_NAME` in an input program. A physical cab click can call the script's native event name directly. The logical aliases let several vehicles expose similar controls under one set of host inputs. The underlying scripts define availability and behavior.

| Suffix in place of `NAME` | Requested action |
|---|---|
| `0` through `9` | Numeric keys |
| `line`, `route`, `destination` | Choose input field |
| `clear`, `enter` | Erase or accept |
| `previous`, `next`, `silent` | Stop controls |
| `fare_0` through `fare_11` | Absolute zero-based product slot, independent of displayed page. Requires the corresponding script action |
| `print`, `take`, `cancel` | Printer actions |

The overlay's HOF preview, panel focus, mouse position and selected coin are local UI state. An accepted keypad action travels through `Session::trigger` and is recorded for replay. A printed ticket, change payment and forced completion involve the fare desk as well. Native saves restore the executed inputs and original drive program. They leave the panel opening choice to the new desktop session. The test suite splits a drive at tick 125 in the middle of the route input and compares the saved continuation at tick 200 with an uninterrupted run.

## Implementation and verification

- [TerminalPanel](../native/app/terminal_panel.cpp) draws two text surfaces and a fixed five-row input grid. The same cell table drives keyboard focus, mouse hit regions and visual placement. The panel reads `Bus::terminal()` every frame and keeps no mutable copy of a script screen.
- [Input](../native/app/input.cpp) consumes panel shortcuts before the ordinary gear, lamp and camera bindings. [Interface](../native/app/interface.cpp) distinguishes the live panel from paused service sheets. [Desktop](../native/app/desktop.cpp) continues stepping the script and audio graph while it is open.
- [TerminalController](../native/vehicle/terminal.cpp) maps logical actions to the available script triggers. It handles optional release actions across script frames and reads the controller's numeric fields and UTF-8 display strings. The [vehicle chapter](vehicle.md) documents the specific compatibility behavior.
- [The SDL test](../tests/app/controls.cpp) operates the line with keyboard and keypad events, chooses a route by pointer, verifies the signed target and the independent duty, then saves and reloads the host. [The installed check](../tests/app/installed.py) covers headless commands, windowless capture and split replay.
- Use `--verbose` to see declined drive events. Use the source browser to search for `TerminalController::button`, `TerminalPanel::press`, `Session::trigger`, `Desk::admit` and `Journey::restore`. These steps isolate a missing binding, a rejected script state, an unsettled sale and a replay mismatch respectively.
