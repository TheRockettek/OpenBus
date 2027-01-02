# OpenBus

OpenBus is an open-source bus simulation engine written in modern C++ (C++23 or newer) for Linux and Windows. Its goal is to provide a native platform for driving buses, operating scheduled transport services and creating simulation content, with support for existing OMSI 2 maps, vehicles, scripts and timetables.

The engine runs natively on Linux and 64-bit Windows with SDL3 and Diligent Engine’s Vulkan renderer. A display-free simulation mode supports automated testing, vehicle script development and route validation.

## Features

- **Optional multiplayer** — [share a drive](docs/navigation.md#multiplayer-maps), inspect nearby players on the minimap and export route vectors for the web directory.

- **Bus driving** — automatic and manual transmissions, articulated vehicles, steering, suspension, braking, collision detection and vehicle maintenance.
- **Optional driving realism** — adjust [tyre grip, suspension, passenger balance, junction slopes and AUTO clearance](docs/preferences.md#driving-realism) independently for the next journey. All five default to Vanilla.
- **Interactive cabins** — doors, dashboard instruments, mirrors, heating, ventilation, wipers, destination displays and route computers.
- **Transport operations** — timetables, scheduled AI buses, rail traffic, passenger boarding, ticket sales, driver duties and journey saves.
- **World simulation** — terrain, road splines, junctions, traffic signals, pedestrians, seasonal scenery, weather, daylight and night lighting.
- **Traffic behavior** — choose Vanilla or Adaptive car following, with speed-dependent gaps, individual braking behavior, queue control and optional distant cruising-speed car spawning.
- **Graphics options** — anisotropic filtering, world render scaling, optional 2× supersampling, spatial edge smoothing, AMD FSR 1 spatial upscaling, optional Windows Vulkan [DLSS, FSR 3 and XeSS temporal upscaling and FSR 3 frame generation](docs/rendering.md#world-resolution-and-temporal-reconstruction), and adjustable interface size.
- **Navigation** — live route and vehicle markers on a top-down or perspective minimap, with optional cached road tiles.
- **Driving overlay editor** — start from a preset, arrange instruments, add live text and [preview the layout](docs/preferences.md#driving-overlay) during a paused journey.
- **Content compatibility** — native readers for OMSI 2 map, vehicle, model, sound, script, timetable and depot files.
- **Map asset checker** — select a map and choose **Check map assets** on the start screen to inspect missing objects, splines, vehicles, humans, model, texture, sound and script files, including Chrono variants and strict script diagnostics.
- **Authoring tools** — a map editor, timetable workbench, human pose inspector and script interpreter.
- **Developer tools** — [route audits and wheel contact inspection](docs/inspector.md#audit-a-route), deterministic input replay, screenshots, performance profiling and automated regression testing.

OpenBus is under active development. Many installed OMSI 2 assets and workflows are supported, with compatibility varying across vehicles, maps and add-ons. The [coverage guide](docs/coverage.md) describes implemented behavior and known limitations.

## Getting started

### Requirements

- Linux or 64-bit Windows 10/11 and a compiler with C++23 standard-library support. The build selects C++26 mode automatically where supported.
- CMake 3.20 or newer and Ninja.
- A Vulkan graphics driver for desktop use. Linux supports X11, Wayland and offscreen rendering.
- A C compiler, Git, Python 3 and `glslangValidator` or `glslang` for the desktop build. CMake fetches pinned versions of DiligentCore and Dear ImGui on first configuration. See the [offline build instructions](docs/build.md#diligentcore-and-shader-builds) to reuse local sources.
- Development packages for SDL3, SDL3_ttf, Fontconfig and libpng. Linux also uses iconv, X11, XCB and Wayland headers.
- Optional meshoptimizer CMake package for experimental model preparation (`vcpkg install meshoptimizer:x64-windows` for the Clang-cl preset).
- A locally installed OMSI 2 content directory for driving and installed-content tests.

See the [build guide](docs/build.md) for dependency installation and troubleshooting.

### Build

From the simulator root (`game/`), build the optimized desktop application with CMake.

```sh
cmake --preset desktop -DCMAKE_BUILD_TYPE=Release
cmake --build --preset desktop --parallel 4
```

On Linux, `./build.sh` builds and launches the application. Use `./build-trace.sh` for tracing or `./build-benchmark.sh` for the traced Kowloon drive. The scripts default to four parallel jobs. Override this with `CMAKE_BUILD_PARALLEL_LEVEL=8 ./build.sh`.

The launchers request the MangoHud Vulkan layer on X11 if installed. It is opt-in on Wayland because MangoHud 0.8.4 can crash during shutdown. Set `MANGOHUD=1` or `MANGOHUD=0` to choose explicitly.

On Linux, the desktop executable is created at `build/dev-desktop/omsi-native`. Set the content location if your installation is outside the default Steam library.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
./build/dev-desktop/omsi-native --menu
```

`OPENBUS_DIR` selects the content directory. `OPENBUS_UI_FONT` optionally selects the UI font. Project CMake settings use the `OPENBUS_` prefix.

When built with meshoptimizer, set `OPENBUS_MESHOPT=vertex` before launch to opt into exact vertex deduplication and fetch ordering of larger rigid installed meshes. Set `OPENBUS_MESHOPT=cache` to additionally reorder triangles within the material ranges of eligible fixed opaque scenery. The default is `vanilla`. These modes preserve mesh detail and skin indices, and installed files remain read-only.

The Graphics menu also offers **Scenery level of detail**, with Vanilla (default), Conservative, Balanced and Aggressive. With meshoptimizer installed, the three experimental modes generate simplified variants for eligible distant static scenery, retaining authored LODs and original collision geometry. The command-line equivalent is `--scenery-lod 0..3`.

Desktop sessions attempt to connect to Steam as OMSI 2 (App ID 252530), so Steam can track play time when the client is running and the account owns OMSI 2. On Linux, OpenBus looks for the Steamworks redistributable in the system library path or `~/OpenBusTest/third_party/steamworks/redistributable_bin`. On Windows, it checks for `steam_api64.dll` beside the executable, in `third_party/steamworks/redistributable_bin/win64` in the development checkout or adjacent `OpenBusTest` checkout, and through the Windows loader search. Set `OPENBUS_STEAM_API_PATH` to select a specific 64-bit library. OpenBus continues normally if Steam is unavailable. Steam controls whether time is credited.

The content directory should contain the `maps` and `Vehicles` folders. You can also specify it with `--game-dir`. OpenBus uses local game content as input.

### Windows

Use the MSYS2 UCRT64 toolchain and the Windows preset. Install the dependencies listed in the build guide first.

The Windows batch launchers have experimental Clang-cl and vcpkg support. Install LLVM, Visual Studio C++ build tools, the Windows SDK, Ninja and vcpkg, then install `sdl3[vulkan]`, `sdl3-ttf`, `fontconfig`, `libpng`, `libjpeg-turbo` and `glslang[tools]` for `x64-windows`. `windows_clang_env.bat` discovers the tools and defaults to `C:\vcpkg`; set `OPENBUS_VCPKG_ROOT` for another installation. Run `build.bat` to build and launch, `build-trace.bat` for tracing, or `build-benchmark.bat` for the traced Kowloon drive. Clang-cl tracing builds retain the linked symbol table to generate named trace events. The launchers default to 75% of logical processors, rounded down to at least one job, or 12 jobs if the processor count is unavailable. Set `CMAKE_BUILD_PARALLEL_LEVEL` to override this. Arguments passed to these scripts go to `cmake --build`.

```sh
cmake --preset windows-desktop
cmake --build --preset windows-desktop --parallel 4
ctest --preset windows-desktop
./build/windows-desktop/omsi-native.exe --menu
```

The [Windows build and packaging instructions](docs/build.md#windows) cover dependency installation, content discovery and creating a portable ZIP. The Windows build has been exercised through Wine on Linux. Native Windows driver and hardware validation remains a separate release check.

### Driving

Start a reference vehicle in Grundorf:

```sh
./build/dev-desktop/omsi-native --camera cab
```

| Control | Action |
| --- | --- |
| W / S | Accelerate / brake |
| A / D | Steer |
| 1 | Select drive |
| Space | Parking brake |
| F / G | Operate doors |
| Tab | Switch camera |
| F1 | Show controls |
| F8 | Toggle the default [driving overlay](docs/preferences.md#driving-overlay) and minimap |
| F9 | Show performance counters and live mirror previews |
| Shift + F9 | Show frame timing and vehicle diagnostics |
| Ctrl + F9 | Pause and inspect the scene |
| Esc | Open menu |

In [Options](docs/preferences.md), choose **Graphics → Top-down roads → Baked** to reuse map tiles or **Traffic → Car following → Adaptive (IDM)** for the next journey. Both start on Vanilla. The **Mirrors** tab lets you shorten the reflected view independently of the main scene.

The [player manual](docs/native.md) covers full controls, vehicle selection, service operation and journey saving.

### Other ways to run

```sh
# List installed maps
./build/dev-desktop/omsi-native --list-maps

# Watch a scheduled route with the automatic driver
./build/dev-desktop/omsi-native --autodrive --camera exterior

# Drive with the navigation overlay, cached roads and Adaptive traffic
./build/dev-desktop/omsi-native --camera cab --driving-aids --baked-minimap --traffic-model adaptive

# Evaluate a script expression
./build/dev-desktop/omsi-core eval '6 7 *'

# Run a route without a desktop window
./build/dev-desktop/omsi-native --headless --autodrive --trace build/drive.csv

# Check wheel support, collisions and service completion
./build/dev-desktop/omsi-native --route-audit build/route.json --collisions --verify-trip
```

## Documentation

| Guide | Description |
| --- | --- |
| [Offline manual](docs/index.html) | Searchable operator and technical documentation |
| [Project review](docs/project-review.md) | Security, maintainability and performance findings |
| [Content developer wiki](wiki/index.html) | Map, vehicle and script authoring, plus a searchable keyword reference |
| [Map editor](docs/editor.md) | Terrain, scenery and map project workflows |
| [Timetable workbench](docs/timetable.md) | Services, routes and timetable authoring |
| [Architecture](docs/architecture.md) | Engine components and data flow |
| [Script runtime](docs/runtime.md) | Script execution and content formats |
| [Rendering](docs/rendering.md) | Rendering architecture and backend integration |
| [Quality testing](tests/quality/README.md) | Visual baselines, data-driven tests, mutation testing and stress benchmarks |

## Development

OpenBus has a separate simulation and presentation architecture, with public C++ APIs under the `openbus` namespace. The repository is organised into the following areas.

| Directory | Purpose |
| --- | --- |
| `native/` | Simulator, content readers, rendering and authoring tools |
| `native/platform/` | OS-specific filesystem, environment and command line services |
| `tests/` | Unit, integration and installed-content tests |
| `tests/quality/` | Visual regression tests, mutation tests and benchmark scenarios |
| `examples/` | Example scripts, control recordings and backend integration |
| `docs/` | Operator and engine documentation |
| `wiki/` | Content creation reference |
| `tools/` | Supporting development and documentation utilities |

Run the desktop test suite with:

```sh
ctest --preset desktop
```

For work on simulation logic, use the headless configuration:

```sh
cmake --preset headless
cmake --build --preset headless --parallel 4
ctest --preset headless
```

To capture native function timings for Perfetto, configure a separate tracing build:

```sh
./build-trace.sh
OPENBUS_TRACE_FILE=build/session-trace.json ./build/trace-desktop/omsi-native --menu
```

Close the program normally, then open `build/session-trace.json` in [Perfetto](https://ui.perfetto.dev/). Tracing builds record native functions lasting at least 1 µs. Focused traces aggregate library utilities and high-frequency leaves into project timings and limit repeated short spans per frame. Set `OPENBUS_TRACE_SPANS_PER_FRAME=0` to retain every qualifying call within the selected detail level. Every ordinary build has tracing disabled by default. The default capture is `openbus-trace-<pid>.json` in the working directory. Set `OPENBUS_TRACE_FILE=off` to suppress capture in a tracing build. Set `OPENBUS_TRACE_EVERY_N_FRAMES=60` to capture every 60th desktop frame instead of a continuous trace. Keep the generated `.symbols` file alongside each executable for named events and focused utility filtering. See the [function tracing guide](docs/profiling.md#capture-native-function-timings) for coverage and overhead details.

A `sanitize` preset provides AddressSanitizer and UndefinedBehaviorSanitizer coverage. The quality suite also captures reference screenshots, measures CPU and graphics workload, and checks deterministic behavior against the preserved baseline. See the [quality testing guide](tests/quality/README.md) for commands and requirements.

## Project status

The long-term goal is a maintainable native bus simulation platform with broad compatibility, extensible rendering and tools for content developers. Current priorities are improving compatibility, validating simulation behavior, expanding authoring tools and preserving performance and visual quality through regression tests.

## License

OpenBus source code is available under the [MIT License](LICENSE). OMSI 2 and third-party content have their own licensing terms. Game executables, proprietary assets and local installation data are supplied separately by the user.
