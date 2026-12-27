# OMSI on native Linux

This project runs a C++20 simulation against a local OMSI 2 content directory. The desktop program is a Linux executable with SDL3 input and audio, an OpenGL renderer, and a separate CPU simulation. The executable can also run the simulation without opening a window. The C++ port reads the vehicle, model, map, script and timetable files directly. It does not start `Omsi.exe`, Steam, Proton, Wine or a Windows DLL.

**[Open the offline manual](docs/index.html)** for full-text search, keyboard controls, service examples, a source browser and the Diligent porting guide.

The [visual parity plan](docs/visual-parity.md) lists the remaining work, acceptance checks and stopping point. See [London waiting passengers](docs/waiting.md), [road edges](docs/roads.md) and [lighting comparisons](docs/lighting.md) for the measurements and limits.

**Start here.** From this workspace with the existing build, launch a MAN D92 at Nordspitze Bauernhof in Grundorf.

```sh
./omsi-linux --camera cab
```

Press **1** for drive, **Space** to release the parking brake, then use **W / S** to accelerate and brake and **A / D** to steer. **Tab** switches between the cab and exterior. **F / G** operate the doors. Tap **Left Alt** for the [command grid](docs/actions.md) and type to search. **F8** shows the optional driving aids. **F1** shows the controls, **Ctrl F1** configures input devices, **Esc** opens the menu, and **O** toggles the route-following test driver.

Run `./omsi-linux` without arguments for the start screen. Choose **Choose bus and service** for a fresh run. **F10** opens the service chooser directly during a drive.

**Learn the controls.** Open [the four original courses](docs/tutorials.md) with `./omsi-linux --menu-page tutorials`. Use **Space** to practise a lesson, **Shift + F1** to return to the reader and **F7** to save your place. The Linux controls appear alongside the installed text.

Press **Y** for the live heater and wipers, **Shift + G** for doors and body controls, and **/** for the driver's report. Use **Shift + F4** to create or choose a [native driver card](docs/drivers.md#native-driver-cards). Each card has its own logbook. Guest driving is also available. For a scheduled drive with a persistent history, try `./omsi-linux --match-trip --hold-for-time --driver "Sample driver" --logbook build/duties.logbook --camera cab`.

Press **Shift + F2** for [preferences](docs/preferences.md). View an installed profile without starting the simulator with `./omsi-linux --preset current --inspect-settings`. Original settings load only on request.

Press **Shift + F6** to [edit time and weather](docs/conditions.md) or **Shift + I** to [check the fuel level, wash or repair the bus](docs/workshop.md). Start at a pump with `./omsi-linux --workshop 3193 --fuel .25 --sheet maintenance`. To make a separate copy of your terrain or scenery changes, use the [native map editor](docs/editor.md) and open its project with `--project FILE`.

To watch the native vehicle follow the line 76 timetable paths, or check the same run with the graphics subsystem disabled, use either command.

```sh
./omsi-linux --autodrive --camera exterior
./omsi-linux --headless --autodrive --trace build/outbound.csv
./omsi-linux --verify-trip --trip-count 3 --match-trip
./omsi-linux --inspect-frame --camera cab
```

The test driver steers, selects gears, operates the pedals and opens the doors through the regular vehicle interface. In the installed Grundorf test it served eight stops outbound and seven inbound. Read [the validation guide](docs/validation.md) for the exact checks and their limits.

**Scope.** The implemented workflows run natively. Original application parity is incomplete. This is an independently implemented runtime informed by local Ghidra analysis. The generated C is a reference. The program requires legally available game content, skips protected meshes and can use explicitly identified substitutes. Original saves, add-ons and Windows plugins are separate compatibility questions. See [the coverage table](docs/coverage.md) before relying on a particular feature.

## Build

Install a C++20 compiler, CMake 3.20+, Ninja or Make, iconv, and the development packages for SDL3, SDL3_ttf, libepoxy, Fontconfig and libpng. PNG and turbojpeg texture support are detected separately. Use a system font such as Noto Sans. The [build and troubleshooting guide](docs/build.md) includes dependency checks, a display-free configuration and a clean-room test.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/omsi-native --help
```

Set `OMSI_DIR` or pass `--game-dir` if the library cannot be discovered automatically. The directory must contain `maps` and `Vehicles`. No copy of the executable or the asset tree belongs in this repository.

```sh
export OMSI_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
./omsi-linux --list
./omsi-linux --map Berlin-Spandau --list
./omsi-linux --trip 1 --spawn 3 --autodrive --camera cab
./build/omsi-core eval '6 7 *'
```

## Documentation

| I want to… | Guide |
|---|---|
| Save a named journey or inspect it before restoring | [Save browser](docs/saves.md) |
| Drive, change the weather, choose a bus, replay an input file | [Player and operator manual](docs/native.md) |
| Operate individual doors, body controls, wipers or heating | [Cab equipment and climate](docs/cab.md) |
| Create a driver card, import a profile, record duties and check punctuality | [Drivers, reports and logbooks](docs/drivers.md) |
| Change date and weather, inspect clouds or save a local OWT | [Time and weather](docs/conditions.md) |
| Refuel a vehicle or test faults and repair times | [Service and repairs](docs/workshop.md) |
| Author a timetable and test a new duty | [Timetable workbench](docs/timetable.md) |
| Edit terrain or scenery in a separate project | [Native map editor](docs/editor.md) |
| Choose graphics, sound and simulation preferences | [Preferences and presets](docs/preferences.md) |
| Search actions, steer with the mouse or find map labels | [Actions and mouse driving](docs/actions.md) |
| Configure a wheel, pedals, shifter or keyboard | [Input devices](docs/controls.md) |
| Build, run offline or diagnose a platform failure | [Build and deployment](docs/build.md) |
| Check exactly what is implemented | [Coverage and limitations](docs/coverage.md) |
| Reproduce functional, rendering and read-only checks | [Validation](docs/validation.md) |
| Follow startup and one frame through the code | [Architecture and data flow](docs/architecture.md) |
| Check time zones, sun, moon, stars and illumination | [Sky and lighting](docs/sky.md) |
| Inspect people, joint motion and skinning data | [Human pose inspector](docs/actors.md) |
| Measure and compare frames, export charts | [Performance measurements](docs/profiling.md) |
| Change or replace the renderer | [Rendering contract and Diligent Engine migration](docs/rendering.md) |
| Understand the script VM, file formats and host callbacks | [Script runtime and data readers](docs/runtime.md) |
| Inspect live layers, script values, frame resources and traffic | [Scene inspector and JSON](docs/inspector.md) |
| Inspect vehicle dynamics, driver actions and scripts | [Vehicle](docs/vehicle.md) |
| Inspect model, material, texture and font import | [Assets](docs/assets.md) |
| Compare supported vehicle scripts and unresolved files | [Vehicle compatibility](docs/compatibility.md) |
| Import an original save or a weather preset | [Situation and weather import](docs/situation.md) |
| Load map changes and timetables for a historical date | [Chrono](docs/chrono.md) |
| Understand terrain, splines, junctions and traffic | [World](docs/world.md) |
| Follow a route or test the automatic driver | [Navigation](docs/navigation.md) |
| Find, follow or take over a scheduled bus | [Driver changes and rolling starts](docs/duties.md) |
| Inspect surrounding timetable-driven buses | [Scheduled traffic](docs/scheduled-traffic.md) |
| Inspect passenger trains, freight traffic and level crossings | [Rail traffic](docs/rail.md) |
| Understand contact detection and vehicle response | [Collision model](docs/collision.md) |
| Set up the route computer and printer | [On-board controls](docs/terminal.md) |
| Operate or extend ticket sales, fares and change | [Ticketing](docs/ticketing.md) |
| Follow boarding, seats and door paths | [Passengers](docs/passengers.md) |
| Understand the WAV mixer and the sound graph | [Audio](docs/audio.md) |
| Match each original Windows form to Linux controls and code | [Form and event guide](docs/forms.md) |
| Find recovered routines, repeat analysis and check provenance | [Recovery procedure](docs/recovery.md) |

Press **Shift + F5** to follow a nearby bus or take over a scheduled service. Press **F10** to choose a service, adjust conditions, load a local situation or select a course. **Backspace** opens the timetable, **Delete** opens the destination panel, **keypad divide** opens the live [on-board console](docs/terminal.md), **F7** saves and **F12** restores a native drive. Try `./omsi-linux --menu-page situations` or `./omsi-linux --situation 'Linie 5.osn' --camera cab` with the matching content installed.

For a different renderer, use `-DOMSI_BACKEND_DIR=` with a provider source directory. [The alternate provider example](examples/normals/) builds a software geometry viewer using the public frame interface. The default build uses OpenGL. Diligent Engine is a future integration.

## Local analysis

Open [the offline source browser](recovered/index.html) or the [Ghidra project](recovered/ghidra/OMSI-Linux.gpr) on this machine. The project needs the adjacent `OMSI-Linux.rep` directory. The source browser supports method, form, import, string and interior instruction searches. Try `005d4b00`, `form_menu2.Panel1.OnClick`, `d3d9.dll!Direct3DCreate9` or `options.cfg`. Select **Show x86** to inspect the instructions behind a listing.

The verified export has 14,474 ordinary function entries and 686 separate exception fragments. Its [local guide](recovered/README.md) and [verification report](recovered/metadata/verification.json) describe the database. The recovered code, project, local test captures and binary content remain private under ignored output directories.

## Earlier compatibility testing

The optional [Windows-build comparison procedure](docs/linux.md) is preserved separately as `./omsi-proton`. The native launcher never invokes it.

An early compatibility experiment linked asset folders back to the installed copy. That run wrote [60 cache and texture files](docs/early-test-writes.tsv) there, including 47 pre-existing files and 13 new ones. The earlier bytes were unavailable, so those files were left in place. Later compatibility tests used a private clone. The native path treats game content as read-only. The inventory comparison uses a baseline taken **after** the early writes, with 245,949 file and directory metadata records and 99 selected content hashes.
