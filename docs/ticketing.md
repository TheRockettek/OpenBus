# Native fares, ticket sales and change

The `omsi_ticketing` C++23 library connects a route's passenger count to the installed ticket pack, money system, vehicle scripts and cash controls. It owns one driver's counter and one pending customer per `Desk`. Building and testing it requires no display or sound hardware. All configuration paths go through [Content](../native/content.hpp). Local assets stay in the installation.

## Operating the counter

The desktop application selects the map's `[moneysystem]` and `[ticketpack]` by default. The session needs both files to construct a desk. `--tickets FILE` selects a ticket pack relative to the installation. `--tickets none` suppresses the desk. `--manual-sales` starts a desktop session in manual mode and requires a working desk. The default service uses Easy mode with automatic assistance.

At a route stop, brake to a standstill and open the front entrance. The first person in line may show a pass, stamp an existing ticket or buy a new fare. Passes and stamping require no driver action. For a buyer, watch the manual panel for fare, tendered amount and outstanding change. Select the requested fare and wait for the printer. Once it is issued, select a coin and repeat until the remaining balance reaches zero. Keep the entrance open to let the rider board. The queue then advances.

| Control | Effect |
| --- | --- |
| Insert | Switch between assisted and manual sales in Easy mode |
| T | Same control outside free camera mode |
| Comma and period | Previous and next fare or change coin while a manual sale is active |
| Enter or keypad Enter | Select the displayed fare or give one selected coin |
| End | In Easy mode, have the desk finish the current sale, preserving the manual setting for the next customer |
| 4, 5 and 6 | Driver greeting, thanks and request to repeat, where local voices are available |

The selectable fare order and denomination order come from the files. The first visible fare is internal index zero. Receipts are recorded only when the right ticket is issued and change is exact. An incorrect ticket or impossible change increments the error counter. The transaction remains open for correction. The overlay can also dispatch the same operations through the pointer. A vehicle's own changer and printer triggers use the same transaction state.

The [on-board computer](terminal.md#make-a-sale) is a second input surface. Open it with the grave key or keypad divide. Press Tab to focus the printer, use 1–5 to select a fare and P to print. The button grid calls the actual script controls. When a passenger is waiting the desk collects the completed ticket automatically on a subsequent update. During a demonstration with no passenger, K can take an available ticket. Selecting and printing by themselves create no passenger, revenue or boarding. Return change using the displayed coin selector. In Easy mode, End can finish the current sale. The clock and scripts keep running with this panel open.

### Ticket selling levels

The executable stores `[ticketselling]` as a byte. The [options loader](../recovered/src/mc_Form_Main/TForm_main.c#L3756) reads the value, and the [save path](../recovered/src/mc_Form_Main/TForm_main.c#L2582) writes it. The [options control](../recovered/metadata/controls.tsv#L773) connects `ComboBox22` at form offset `0x6ac` to this setting. The [form applies the selected index](../recovered/src/by_address/0065.c#L2032) directly to the same byte. The three choices are None, Easy and Advanced. The original [initial value](../recovered/src/mc_Form_Main/TForm_main.c#L3493) is zero. The native host defaults to Easy with continuous assistance so that a headless service can carry buyers.

| CLI value | C++ mode | Boarding and controls |
| --- | --- | --- |
| `--ticket-mode 0` | `Mode::None` | Keeps existing passes and the validator. A rider who might have bought a ticket can board without a purchase. There is no pending fare, printer request or sale revenue |
| `--ticket-mode 1` | `Mode::Easy` | Supports normal printer and coin input plus individual shortcuts, a one-customer completion operation and continuous assistance. Use `--manual-sales` on the desktop to start with assistance off |
| `--ticket-mode 2` | `Mode::Advanced` | Requires a fare selection and the correct change. The automatic setting and Easy shortcuts stay disabled. Closing the doors does not finish a pending purchase |

The desk is still present at level zero. `--tickets none` removes the pack and desk entirely, so no sales, validation or pass counts are produced by it. The passenger volume is a separate [station demand setting](passengers.md#station-demand-and-time-of-day).

For an embedded host, call `desk.mode(openbus::ticketing::Mode::Advanced)` before the first boarding. The setter returns false for unknown values or a switch to a different mode during an open transaction. `desk.mode()` returns the current selection. Moving away from Easy disables automation. Moving back permits explicit reactivation with `desk.automatic(true)`. `reset()` clears receipts, pending state and random streams while keeping the selected level, station flags and assistance preference.

The [original ticket choice](../recovered/src/mc_passcabin/TPassengerCabin.c#L42) checks validator existence before trying to stamp, then the sales point and nonzero level before requesting a purchase. `Desk::stations(validator, sale)` exposes the same independent physical gates for hosts using a [cabin layout](passengers.md#layout-reader). Both default to available to support a host without explicit cabin metadata. Changing them affects future customers. A customer already at the counter keeps the same purchase. The session can use `layout.validator.has_value()` and `layout.ticket_sale.has_value()` when the cabin metadata is authoritative.

The [original shortcut branches](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L14330) accept `ticket_give` and `change_give` only at level one with a customer. The native methods `desk.give_ticket(bus)` and `desk.give_change(bus)` are separate actions. The first hands the requested ticket directly to the rider without requiring a powered printer. The second returns exactly the outstanding amount using the till's eligible denominations. They can run in either order. Changing a ticket already issued, interrupting an active print or giving change when none is due returns false. The existing `complete(bus)` follows the printer when available, then supplies change. It remains an Easy-only operation. In Advanced use `issue(bus, ticket_index)` and `coin(bus, coin_index)` or the equivalent installed panel controls.

An unattended `--verify-trip` run rejects level two because the verification driver cannot make manual fare decisions. A bounded `--headless --autodrive --frames N --ticket-mode 2` run can inspect a pending sale. `fare_pending=1` indicates that the customer is still waiting. It does not count that customer in `boarded`. Use level zero or one to check a complete unattended route.

### Installed mode comparisons

The [cash counter test](../tests/ticketing/installed.cpp) uses the Berlin 1 pack, DM currency, D92 and seed 1. Each mode starts fresh and processes 64 admissions. The Easy case explicitly uses both shortcuts as needed. Advanced selects the requested ticket, actuates the printer and supplies individual coins.

| Mode | Purchases | Stamps | Passes | Printer starts | Receipts |
| --- | ---: | ---: | ---: | ---: | ---: |
| None | 0 | 18 | 46 | 0 | 0.00 DM |
| Easy, direct handover | 13 | 23 | 28 | 0 | 42.70 DM |
| Advanced, manual change | 13 | 23 | 28 | 13 | 42.70 DM |

None skips the extra random draws for product and payment. Later validator outcomes can consequently differ from the other two runs despite the same seed. Easy and Advanced choose the same products and payments in this test. Printer controls change how each purchase is fulfilled.

For the integrated comparison, run these commands with `OPENBUS_DIR` pointing at the installation. They use the default Grundorf line 76, first trip, starting vehicle and clock.

```sh
build/native/omsi-native --verify-trip --ticket-mode 0
build/native/omsi-native --verify-trip --ticket-mode 1
build/native/omsi-native --headless --autodrive --frames 10000 --ticket-mode 2
```

The two unattended runs served all eight stops and parked. Each carried 17 boarders and 17 alighters with no pending fares or accounting mistakes at the end. None recorded six stamps and 11 passes. Easy recorded seven sales, five stamps and five passes with 1,690 minor currency units in receipts. Easy uses the automatic workflow here, including the active installed printer. At tick 10,000 the finite Advanced observation showed an open front entrance, one customer at the counter, two still outside and zero accepted boardings. The vehicle was waiting for the first purchase. Running `--verify-trip --ticket-mode 2` instead exited with status 1 and identified the required automated fare setting. These checks include the [map demand curve](passengers.md#station-demand-and-time-of-day).

## File readers and units

See [ticketing.hpp](../native/ticketing/ticketing.hpp) for the value types and [data.cpp](../native/ticketing/data.cpp) for parsing and payment planning.

| Record | Following values in order | Validation and use |
| --- | --- | --- |
| `[currency]` | Name and decimal count | One named header, precision from zero to four |
| `[coin]` or `[bill]` | Mesh reference and amount | Up to 64 combined, positive amount. Retain the absolute local mesh path when found and the record's original zero-based slot |
| `[ticketpack]` | Stamping, purchase, chatter and complaint probabilities | Each in the closed interval from zero to one |
| `[ticket]` | Name, English name, maximum stops, minimum and maximum age, price and display text | At most 255 fares, nonnegative stop count, ordered nonnegative age bounds, default weight one |
| `[ticket_2]` | Same fields followed by day-ticket flag and weight | Nonzero flag selects time weighting. Weight ranges from zero through one million |

All `Piece::value`, `Fare::price` and `Sale` amounts are integers in minor currency units. `Stats::revenue` uses a signed 64-bit accumulator. Given precision two, `2.70`, `2,7` and `2.700` each give 270. Excess nonzero fractional digits fail loading, as do negative values and values above 200,000 minor units. Zero-price fares have an empty tender. A zero-decimal currency requires no decimal rounding. `Desk::format` inserts a period, pads the fractional portion and appends the currency name. Its negative-value handling also covers the smallest signed 64-bit value.

`Currency::coins` and `Currency::bills` are separate vectors. Their `Piece::slot` values count all denomination records in source order, including interleaved bills. This distinction matters for `GiveChangeCoin`. The coin index passed to `Desk::coin` selects a vector element, while the script callback carries its original slot. Missing cash meshes leave an empty path and do not change prices. The renderer can position available meshes using the sale's ordered tender and change vectors. The counter itself creates no GPU objects.

## Customer choice

`Desk::admit(bus, boarded)` receives the cumulative count before increment. The count is a transaction key. Repeated checks at a stop reuse the same sale and leave completed transactions completed. A different ordinal cannot overtake a pending buyer. A decrease resets the transaction state, random streams and counters. Call `reset()` explicitly when beginning a new service with a reused count.

When a validator is present, a single uniform draw first covers the stamping interval. The purchase test subtracts the stamping probability from that draw. Without a validator the purchase interval starts at zero. A missing sales point or mode 0 disables purchases. This matches the control flow of `TPassengerCabin.GetNewTicketType`. For example, probabilities 0.30 and 0.20 reserve the intervals from zero to 0.30 and from 0.30 to 0.50. Each value is checked individually. If their sum exceeds one, the available part of the purchase interval ends at one.

For purchases, the service currently provides counts. The native desk draws an age from six through eighty inclusive and filters ticket age ranges. A day ticket has its base weight multiplied by a triangular function of service time. The multiplier increases from zero at midnight to one at 09:00 and returns to zero at the next midnight. A weighted draw selects among eligible fares. If no weight remains the rider uses a pass. The age distribution and day-ticket curve are simulation choices. `max_stops` is retained for a future route model with individual destinations. The desk does not enforce journey length today.

Each desk owns three `std::mt19937` streams. The transaction stream starts at the supplied seed. The speech stream uses that seed XOR `0x46e96b13`. The comfort and punctuality stream uses the supplied seed XOR `0x29a1d7b3`. Greetings and complaints cannot change future ticket prices or the script machine's vehicle RNG. `reset()` reproduces the same decisions when the sequence of boarding attempts and service times repeats.

## Exact payments

`detail::Combinations` constructs an unbounded-use dynamic programming table once per desk. For every integer total `n` and available positive denomination `v` no greater than `n`, it considers the best known count for `n − v` plus one. It retains the first strictly better count and the source piece that reached it. Amount zero takes zero pieces. Unreachable totals retain a sentinel. Walking backwards by the chosen pieces reconstructs a minimum-count exact combination.

For coins valued 1, 3 and 4, returning 6 takes two coins of value 3. Beginning with the largest coin would leave two separate units. The native planner resolves such cases directly. It needs linear storage in the largest planned sum and work proportional to that bound times the number of denominations.

* The change table uses only coins up to the largest available coin or bill value.
* The customer's table uses coins and bills up to the highest fare plus the largest denomination. The temporary table can therefore have up to 400,001 entries. It is discarded after the offers are generated.
* A purchase offer may be exact using at most 16 pieces, a single higher denomination, or the first small overpayment using two through 16 pieces. Every overpayment has a coin-only solution using at most 32 pieces.
* A positive-weight fare with purchases enabled must have at least one valid offer. Otherwise construction fails with the fare's name. A uniform draw selects one of the retained offers.
* The driver may return coins in any order that leaves an exact solution within 64 total returned pieces. Each accepted piece increases `returned` once. Excess or unsolvable choices leave the amount unchanged.

The balance invariant is `sale.due() == sale.paid - sale.price - sale.returned`. A transaction settles only at zero and after issue. `Stats::revenue` increases by the fare, independent of the payment size. The planner models an unlimited stock of each denomination. It has no vehicle-specific opening float or end-of-shift reconciliation.

## Script and session ordering

[desk.cpp](../native/ticketing/desk.cpp) implements the counter. [session.cpp](../native/app/session.cpp) connects it to vehicle events. [route.cpp](../native/app/route.cpp) supplies service timing. A host integrating another renderer can retain all three CPU-side contracts.

1. Construct the same ticket pack in `vehicle::Config::tickets` and `ticketing::Desk`. This keeps `GetTicketName` and `GetTicketValue` aligned with the requested ticket.
2. Install one synchronous `Bus::set_event_sink` dispatcher. Forward each event to `desk.event(kind, name)` and, when available, to audio. A changer script may call back during `coin()`. Deliver the event exactly once on the simulation thread.
3. Advance `bus.step(dt, input)` so printer and changer scripts progress. Then call `desk.update(dt, bus)` to collect emitted tickets and finish assisted work. The update accepts finite intervals from zero through 3,600 seconds. The vehicle scripts own printer time.
4. At the next eligible crossing call `desk.admit(bus, boarded)`. Increment `boarded` and `onboard` only on success. The application checks at 0.72-second service intervals with front opening above 0.65. Alighting can proceed independently.
5. Call [`cabin.buyer(desk.sale() != nullptr)`](passengers.md) before updating the cabin. A waiting buyer can walk to the counter without consuming a seat or contributing payload until admitted.
6. Read the current `Sale` and `Stats` to construct the UI. The `Sale*` is borrowed. Any action, event collection, reset or update can finish a sale and invalidate the pointer. Retain copied values across calls.

`Desk::automatic(true)` enables assisted service by default. `complete(bus)` asks the desk to start issuance if necessary and to return outstanding change. A successful call can leave a physical printer running. The authoritative completion check is `sale() == nullptr`, followed by a successful admission for the same ordinal.

### Issuing the ticket

The bus initializes `giventicket` to −1. A nonnegative value is a zero-based fare pack index ready to collect. The [terminal adapter](../native/vehicle/terminal.cpp) resolves logical keys against the compiled program and [the desk](../native/ticketing/desk.cpp) uses the same keys as the live panel. Selection and confirmation are separate operations. During a sale the desk checks that the requested product agrees with the passenger's request and, on a readable selector, that the selected index is correct. A wrong visible product cannot silently become the sale's accepted fare.

1. A pending job blocks additional issue attempts. A submitted fare can remain pending across many 20 ms ticks. `Desk::issue` can return true while `Sale::issued` is still false.
2. The adapter holds a logical button until the next complete script frame when a matching release exists. This matters for panels that inspect the physical key during their frame program. Selecting a fare and printing can occur in one update when the script accepts both.
3. The desk examines `giventicket` on admission and on each update with an active customer. A wrong raw cockpit result records a mistake, retracts the ticket and keeps the transaction open. A correct result marks the ticket issued. The desk requests `terminal_take` and always restores the handover slot to −1. It emits the generic handover event when the installed program has no usable take control.
4. Exact change can precede or follow the physical print. When both conditions are met, the desk records revenue once, emits collection sounds, clears the pending sale and allows the next admission attempt for that rider to succeed.

The driver's normal controls and the passenger counter share the following protocols.

| Controller | Selection and confirmation | Completion and collection |
| --- | --- | --- |
| MAN-style button printer | `ticketprinter_button_ticket_i` then `ticketprinter_button_enter`. A display can expose the pending preselection and the submitted selection separately | `ticketprinter_druckt` indicates busy. `ticketprinter_getticket` retracts the finished ticket |
| IVECO VIX | The same buttons depend on the active VIX screen. The printer reads one ticket label per frame after entering the sales page | As above. A visible label and powered page are required for the physical selection |
| MAN ALMEX | `almex_ticketselected` becomes `almex_ticketdisplayed` when the script changes to page 1. `almex_taste_enter` remains latched through the confirmation frame | `almex_ticketprinting` is a fare index. Zero is a live print, −1 is idle. The normal take button sets a paper tear latch processed on the next frame |
| SP Ticketer | Standard ticket button aliases and submitted selection | Where `ticketprinter_getticket` is missing, `ticketer_taketicket` retracts the paper. Once both the position and selection have reset, the host clears its handover slot |
| SP Wayfarer 150 or ALMEX A90 | Button printer with a separately animated feed | A narrowly matched [installed-script adaptation](compatibility.md#interacting-printer-and-paper-feed-timers) restores progress on the affected definitions. A working generic timer retains control |
| Hamburg EFAD | The adapter finds literal assignments to `efad_tickettyp` in sale-key handlers. It uses the matching key, then `efad_kok` on page 9. The physical button names depend on the installed layout | A latched confirmation or `efad_printer` marks the job busy. `efad_toggleticket` removes the printed ticket |
| Gen 3 and YCV Ticketer | `t_ticketNtapped` with zero-based `N` and `t_issuetickettapped`. Tapping the selected product again cancels the selection. Some definitions also contain Wayfarer keys. The active Ticketer printer takes precedence | `ticketprinter_druckt` controls busy and `t_getticket` removes the completed ticket |
| London WF150 | `wf150_t_2` through `wf150_t_5` select the four visible rows. `wf150_num_up` and `wf150_num_down` scroll one product at a time. If the offset stops changing, the adapter abandons that request. `wf150_num_ent` confirms | `wf150_isprintingticket` controls busy and `wf150_getticket` collects the ticket |
| Hamburg ATRON | On screen 2 the driver enters the sales menu with R2. Product indices 0 through 5 use R3, R4, R5, L2, L5 and R2. Product 6 has no matching key. Products 7 and 8 use L3 and L4 | A latched `atron_t_ok` on screen 3 or `atron_printer` marks the job busy. `atron_toggleticket` collects the ticket |
| AFR4 | Category 0 uses physical slots 0, 2, 4, 1, 3 for fare indices 0, 1, 2, 3, 4. `afr4_bt_ok_klein` confirms on panel 12 | `afr4_ticket_druckt` controls busy and `afr4_bt_ticket` takes an available ticket |

Simple tear-off blocks hand over a fare directly. When an identified printer cannot accept a job, explicit assisted completion can use the same handover. A manual issue request to an inactive printer returns false. Check electrical power and printer readiness, or complete that passenger's sale with End. A printer already reporting busy keeps control of its own timing. There is no generic deadline forcing a sale through after a fixed number of frames.

### VIX start sequence

The warm-start host recognizes the printer power switch, simulated agent card trigger and screen-sensitive ticket key by their compiled operands. When the main vehicle busbar is live, it switches on the printer if needed and waits up to 150 stationary ticks for screen 1. It then operates `ticketprinter_ident`, waits up to 100 ticks for the simulated card cycle and uses `ticketprinter_button_ticket_4` on screen 2 to open the fare list. Up to 13 subsequent ticks allow twelve labels and a terminating empty entry. These are initialization ticks. Vehicle position and the user's service clock remain fixed. Scripts can still update their own internal timers.

A cold-start driver must supply power and perform this sequence using the installed controls. Observe `ticketprinter_screen_index` in a diagnostic build. Page 3 is the fare menu and page 4 is a preselected ticket. Pressing the physical button for fare five on page 2 performs the menu action instead of selling a fare. Wait for labels before selecting. A panel can remain on a different page after a configuration or electrical fault.

### Other service-ready panels

[Terminal initialization](../native/vehicle/terminal_start.cpp) runs once on a service-ready start with a loaded ticket pack. It uses the same stationary ticks as the VIX sequence. The driver fields come from the installed simulation's own fictional operator data. No external accounts, network lookups or real driver credentials are involved. Every wait has a bound. An unexpected screen leaves the panel in the state reached by its script, so the player can operate the remaining controls. Cold starts skip these sequences.

* **Hamburg ATRON** requires a powered unit in mode 0. The adapter inserts `atron_modul` if needed and allows 130 ticks for `atron_verkaufsbereit`. It requires a scheduled stop within two hours of the service clock. Use `--match-trip` to start at the assigned departure. A press of `atron_t_ok` must lead to mode 7 on the next tick. The course number is the zero-based selected tour plus one, entered on the numeric pad and sent with `atron_t_r5`. A short progress display may pass through the sales page. The adapter waits up to 350 ticks for mode 10 with `atron_kurs_aktiviert` before pressing R5 again to enter selling mode 1.
* **YCV Ticketer** waits up to 1,200 ticks for the login page and presents the model's logon card via `clickedlogoncard`. Within another 200 ticks the script must present the totals scan prompt. `clickedscanpromptskip` moves to the keypad, where `t_Npressed` keys enter the model-supplied value and `t_okpressed` submits it.
* **London WF150** allows 650 ticks for the main menu. The adapter checks the model's six-digit operator identifier and four-digit keypad field, then uses `wf150_num_N` and `wf150_num_ent` to step through operator data, garage and bus confirmation, operator 0, the selected tour plus one, numeric IBIS line and the selected trip plus one. It waits up to 280 further ticks for `wf150_issellingtickets`. The `wf150_isaol` variant does not offer this cash workflow. The separate SP Wayfarer paper-feed correction does not apply to this model.

### Returning change

The changer lookup scans compiled `trigger:cashdesk_changer_*` blocks for a single `GiveChangeCoin` call immediately preceded by the requested literal slot. This avoids guessing a denomination from a button label. It chooses the lexically earliest match, ignores release triggers and skips multi-coin buttons. The callback is synchronous. Programmatic issuance applies the coin directly only if the button left the balance unchanged. A raw cockpit event may contain a different valid slot, in which case that slot is credited.

The event consumer accepts only a complete nonnegative decimal slot associated with a coin. It ignores unrelated event kinds, out-of-range slots, bills and events with no pending sale. A caller using a deferred event bus must adapt the callback at the point of execution to avoid applying the same coin after the direct fallback.

### Sounds and speech

The desk emits `ev_stamper` and the `ev_ticketsale_*` sound events for giving and taking money, change and tickets. Printer and changer scripts may produce their own effects. A voice event identifies the passenger with the one-based boarding ordinal. A requested fare uses `ticket_1` for the first ticket. Optional greetings vary by time of day. Incorrect ticket and change feedback use the complaint probability, and closing a sale may trigger thanks. See [native audio](audio.md) for lookup, positional playback, queue limits and missing voices.

#### Complaints at boarding

The greeting branch evaluates available cabin light, temperature, humidity and delay when a rider boards. A purchased fare still gets its named ticket request. For an ordinary greeting the time bands are morning before 10:00, general until 18:00 and evening afterwards. The chatter draw is made before checking comfort so a complaint cannot change a later customer's speech choices. The first applicable complaint that passes the pack's complaint probability takes the greeting slot.

Write `U` for a fresh uniform draw in [0, 1) and `I(n)` for an independent integer from 0 through `n−1`. Temperatures `C` and `A` are cabin and ambient degrees Celsius. The desk checks conditions in this order.

| Condition | Test | Cue |
| --- | --- | --- |
| Darkness | The script exposes `ai_interiorlight` below 0.5 and brightness is below `0.2 + 0.3U` | `toodark` |
| Excessive heat | `C > 25 + I(10)` and `C > A + 3 + I(5)`, or `C < 25` and `C > A / 2 + 20 + I(10)` | `toohot` |
| Humid heat | A heat complaint was selected and the available relative humidity exceeds `0.9 + 0.1U` | `toowet` in place of `toohot` |
| Cold | `C < 8 + I(10)` and `C < A + 5 + I(5)`, or `C < A − 10 − I(10)` | `toocold` |
| Late service | A timetable and current stop exist and the reported delay exceeds 300 s | `toolate` |

The native light estimate uses `(sunalt + 6) / 18` for a supplied solar elevation in degrees. With no solar angle the time-of-day estimate is `0.5 × min(hour − 5, 19 − hour)`. The light estimate and separate random streams are native choices. A missing measurement suppresses the corresponding test. A missing spoken variant is tracked by [the audio graph](audio.md). The [comfort test pack](../tests/ticketing/comfort.otp) forces the complaint probability to one, then exercises all five outcomes with deterministic input values.

## Evidence and boundaries

| Recovered source | Verified role |
| --- | --- |
| [TCurrency](../recovered/src/mc_money/TCurrency.c) at `005ccab0` | Currency and denomination loading |
| [TPassengerCabin](../recovered/src/mc_passcabin/TPassengerCabin.c) at `005ce590` | Stamping and purchase decision order |
| Ghidra function `005ce38c` | Age bounds, day flag and weight fields in the fare choice loop |
| [TRoadVehicleInst](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c) at `007d00e4`, `007d2214`, `007d22cc` and `007e80f4` | Empty printer sentinel, ticket preparation and handover operations |
| Same class at `007e8540`, `007e896c`, `007e8bec` and `007e9200` | Tender, change and ticket validation, including the ticket index conversion |
| [THumanBeingInst](../recovered/src/mc_human/THumanBeingInst.c) at `00625d20` and `0062a750` | Installed voice lookup and passenger event categories |
| Same method at `0062c0a0` through `0062c274`, floating point constants near `0062e1dc` | Boarding light, temperature, humidity, delay and speech choice order |

The native transaction state machine, exact payment planning, boarding retries, service time curve, age sampling, assisted fallback and keyboard UI are independent implementations. The tests exercise these contracts directly. They do not establish identical random sequences or timings to an execution of the Windows program.

## Running the checks

Use a build directory configured with `BUILD_TESTING=ON`. Set `GAME` to the installation directory for the opt-in check.

```sh
cmake --build build/native --target ticketing-test ticketing-installed
ctest --test-dir build/native -R '^ticketing$' --output-on-failure
build/native/native/ticketing/ticketing-installed "$GAME"
```

[The independent fixture](../tests/ticketing/ticketing.cpp) exercises the 1, 3, 4 and 11 denomination system, wrong fare selection, excess change, printer delay, raw changer actions, repeated ordinals and reset. [The installed-content check](../tests/ticketing/installed.cpp) validates six DM coins, two notes, local mesh references, the five Berlin fares and agreement with vehicle host callbacks. It runs D92, GN92 and SD77, then additional printers when the corresponding local definitions are installed. No add-on files are required for the independent fixture.

| Vehicle | Boarding attempts | Sold | Stamped | Passes | Revenue for the tested seed |
| --- | ---: | ---: | ---: | ---: | ---: |
| D92 | 192 | 35 | 61 | 96 | 96.90 DM |
| SD77 | 64 | 13 | 23 | 28 | 42.70 DM |
| GN92 | 64 | 13 | 23 | 28 | 42.70 DM |

The following optional definitions also completed 64 admission attempts each with 13 sales, 23 stamps, 28 passes and 42.70 DM. The raw coin count includes `GiveChangeCoin` events, independently of the exact currency balance.

| Optional definition | Printer under test | Raw coin callbacks |
| --- | --- | ---: |
| `HHStadtbus_HHA.bus` | EFAD | 37 |
| `C2_2T.bus` and `FL_Urbino_18_Electric_A.bus` | AFR4 | 37 each |
| `G2-B5LH-LWB.bus` | Gen 3 Ticketer | 0 |
| `G2-B5LH_DD.bus` | London WF150 | 0 |
| `YCV_Streetdeck.bus` | YCV Ticketer | 0 |
| `MAN_DL05.bus` | ALMEX | 37 |
| `0_00_0_busId4.bus` | VIX | 37 |
| `E400MMC_ADL_10.3m_Voith.bus` | SP Ticketer | 37 |
| `E400MMC_ADL_10.3m_Voith_London.bus` | Wayfarer 150 with clock-only generic frame | 37 |
| `E400MMC_ADL_11.5m_LHD_Voith_DualDoor.bus` | ALMEX A90 with clock-only generic frame | 37 |
| `EuropeanLite_11.5m_C.bus` | ALMEX A90 with active generic timer | 0 |
| `LondonLite_10.2m_C.bus` | Wayfarer 150 with inactive generic timer | 0 |

The separate `HHStadtbus_PVG.bus` ATRON run matched the scheduled first departure at 04:07. It produced 13 sales, 23 stamps, 28 passes, 35.40 DM and 37 raw changer callbacks. The earlier time changes the day-ticket weight compared with the noon samples.

A zero raw count here means the host returned coins directly and emitted the change event. It does not imply zero change. The installed harness alternates manual and automatic starts and verifies one print event per completed sale on fitted vehicles. At this seed the 64-person sample exercises four distinct products. The separate [console probe](compatibility.md#console-and-printer-probe) tests every one of the five available Berlin 1 products against each detected printer.

The recorded counts describe the local Berlin 1 pack, DM configuration and default test seed. Fares, price formatting, chatter and purchase rates can differ across maps and years. Local configuration edits may change the expected checks.
