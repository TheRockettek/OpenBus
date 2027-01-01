# Building and running OpenBus

[Project overview](../README.md) · [Player manual](native.md) · [Validation](validation.md) · [Code map](architecture.md)

## What is required at each stage

The compiler consumes the files under `native/` and the CMake target definitions. A fresh build needs the target platform's development tools. CMake can register the Python integration tests if it finds a sufficiently recent interpreter. The executable needs a content tree only when a command actually selects a map, bus or external data file.

| Component | Build dependency | Runtime role |
|---|---|---|
| C++23 or newer and platform headers | Compiler with library support for floating `from_chars`, `span`, `filesystem`, `byteswap` and `ranges::contains` | Native host, simulation and loaders |
| CMake and a build tool | CMake 3.20+, Ninja or Make | Build only |
| iconv | CMake `FindIconv`, included with glibc on this machine | Text conversions |
| SDL3 | `sdl3` in pkg-config | Window, events, controllers and sound device |
| SDL3_ttf | `sdl3-ttf` | UTF-8 HUD text |
| Fontconfig | `fontconfig` and a usable system sans-serif font | Resolves the HUD font only |
| DiligentCore | C compiler, Git, Python 3 and pinned sources fetched by CMake | Statically linked Vulkan engine |
| Dear ImGui | Pinned 1.92.7 sources for built-in desktop diagnostics | F9 readings and Shift+F9 frame timings |
| glslang | Host `glslangValidator` or `glslang` with SPIR-V header and depfile support | Build only |
| Vulkan | Linux desktop builds need X11, XCB and Wayland headers. Vulkan headers come with DiligentCore | System Vulkan loader and a working graphics driver, including for hidden rendering |
| libpng | `libpng` for the desktop, CMake `PNG` for the optional texture decoder | Frame captures and optional PNG source textures |
| libjpeg-turbo | Optional CMake package or `libturbojpeg` via pkg-config | Some add-on JPEG textures |
| meshoptimizer | Optional CMake package `meshoptimizer::meshoptimizer` | Experimental imported rigid mesh preparation and generated scenery LODs, disabled by default |
| Python | Python 3.10+ for the test suite | Integration tests and recovery tools |
| Local content | A readable installation of the files selected at runtime | Maps, models, audio, timetables, scripts and fonts |

CMake selects C++26 mode when the compiler advertises support and otherwise selects C++23. CMake 3.20 or newer supports the C++23 configuration. The C++26 mode requires CMake support for that standard (3.25 or newer) and a compatible compiler. For a reproducible build, configure with `-DOPENBUS_CXX_STANDARD=23` or `-DOPENBUS_CXX_STANDARD=26`. Explicit requests fail configuration if the requested mode is unavailable. The shared source stays compatible with C++23 and uses no compiler-specific language extensions.

Project targets use the standard `-Wall`, `-Wextra`, `-Wpedantic` and `-Wconversion` diagnostic groups. Clang-cl receives these options through `/clang:` so its MSVC-compatible `/Wall` interpretation does not accidentally enable every Clang warning. The DiligentCore integration similarly preserves its upstream warning groups and exclusions on Clang-cl. The OpenBus provider treats DiligentCore interface headers as system includes, while the dependency's own compilation retains its diagnostics.

The simulation-only build omits SDL, DiligentCore, Vulkan, glslang, Fontconfig and screenshot dependencies. The core model and terrain readers still build. The image library can use PNG or turbojpeg if already installed. To diagnose missing modules, run these commands in the same environment used to configure CMake.

```sh
c++ --version
cmake --version
ninja --version
pkg-config --modversion sdl3 sdl3-ttf libpng fontconfig
glslangValidator --version
pkg-config --modversion libturbojpeg
fc-match sans-serif
```

The desktop packages used in the local build reported SDL 3.4.22, SDL3_ttf 3.2.2, libpng 1.6.59 and Fontconfig 2.18.4. These are tested versions. A distributor may package the headers and pkg-config files separately. SDL2 headers and `SDL2_ttf` cannot satisfy the SDL3 APIs. For private installations set `PKG_CONFIG_PATH` and `CMAKE_PREFIX_PATH` in the configuring shell.

## Optional temporal graphics SDKs

Windows x64 Vulkan builds can use locally supplied official SDKs. The CMake paths default empty, so ordinary desktop and headless builds retain their existing dependencies. Use the following pinned SDK layouts.

- `OPENBUS_DLSS_SDK`: [NVIDIA DLSS v310.9.16](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689), containing `include` and `lib/Windows_x86_64`.
- `OPENBUS_FSR3_SDK`: [AMD FidelityFX SDK v1.1.4](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/v1.1.4), containing `ffx-api/include` and `PrebuiltSignedDLL`.
- `OPENBUS_XESS_SDK`: [Intel XeSS v3.0.2](https://github.com/intel/xess/tree/8fe81bdbbaf00b3c1b733fd0d830c333dc84e6f0), containing `inc` and `bin`.

Configure an isolated desktop build from the Clang-cl environment.

```powershell
cmake --preset windows-clang-desktop -B build/temporal-desktop -DOPENBUS_DLSS_SDK=C:/path/to/DLSS -DOPENBUS_FSR3_SDK=C:/path/to/FidelityFX-SDK -DOPENBUS_XESS_SDK=C:/path/to/XeSS
cmake --build build/temporal-desktop --parallel
```

Pass only the SDK paths you wish to enable. The build stages the corresponding DLLs and notices beside the local output. Keep SDK files and generated output outside source control and follow vendor redistribution terms for any distribution. Select the desired features in the Graphics menu once the device is running. Missing SDKs or unsupported devices fall back to ordinary rendering and log a warning. See [rendering compatibility](rendering.md#world-resolution-and-temporal-reconstruction).

## DiligentCore and shader builds

The built-in desktop provider uses [DiligentCore API256021](https://github.com/DiligentGraphics/DiligentCore/tree/3a8e287ec364f6899b1b4210319cb81040d32def). The [dependency configuration](../native/render/diligent/engine.cmake) pins the commit and selects the Vulkan engine and SPIR-V reflection components. On the first configure, CMake downloads those sources, five submodules and the upstream Abseil dependency into the build tree. Neither the headless preset nor an alternate provider fetches them.

On Arch Linux the following packages cover the desktop build and software graphics tests. Install the hardware Vulkan driver for your GPU separately.

```sh
pacman -S --needed git gcc cmake ninja pkgconf python python-pillow sdl3 sdl3_ttf \
  glslang vulkan-icd-loader vulkan-swrast libx11 libxcb wayland fontconfig \
  noto-fonts libpng libjpeg-turbo
```

For an offline configure, reuse the dependency sources from a completed desktop configure. Keep the five submodules at their pinned revisions. The following example assumes the previous build is in `build/dev-desktop`. Omit the ImGui directory and pass `-DOPENBUS_ENABLE_IMGUI=OFF` to use the fallback diagnostics.

```sh
deps="$PWD/build/dev-desktop/_deps"
cmake -S . -B build/offline -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_DILIGENTCORE="$deps/diligentcore-src" \
  -DFETCHCONTENT_SOURCE_DIR_IMGUI="$deps/imgui-src" \
  -DFETCHCONTENT_SOURCE_DIR_ABSEIL-CPP="$deps/abseil-cpp-src"
cmake --build build/offline --parallel 4
```

Cross builds must run the shader compiler on the build machine. Supply its full path with `-DOPENBUS_GLSLANG_VALIDATOR=/path/to/glslangValidator` if it is outside the search path. CMake rebuilds the affected stages when a shared GLSL include changes. The executable contains the resulting SPIR-V. Runtime installations need neither the shader sources nor a compiler. Keep the staged `diligent-licenses/` and `imgui-licenses/` notices with distributed binaries.

## Windows

Target 64-bit Windows 10 or 11 with the MSYS2 UCRT64 GCC toolchain. Install MSYS2, open its UCRT64 shell, bring packages up to date, and install the following dependencies.

```sh
pacman -Syu
pacman -S --needed git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-sdl3 mingw-w64-ucrt-x86_64-sdl3-ttf \
  mingw-w64-ucrt-x86_64-glslang mingw-w64-ucrt-x86_64-fontconfig \
  mingw-w64-ucrt-x86_64-libpng mingw-w64-ucrt-x86_64-libjpeg-turbo \
  mingw-w64-ucrt-x86_64-python
cmake --preset windows-desktop
cmake --build --preset windows-desktop --parallel 4
ctest --preset windows-desktop
```

The Windows script decoder uses native Unicode conversion APIs. SDL3 creates the Windows window, input and audio devices, and Diligent creates the Vulkan swap chain for the Win32 window. Windows fonts are selected from the system font directory, with Fontconfig fallback. The portable platform layer uses wide Windows file APIs for content paths, user directories, locking, staged writes and file publication.

Launch from the UCRT64 shell with `./build/windows-desktop/omsi-native.exe --menu`. From PowerShell in a packaged installation, use:

```powershell
.\OpenBus.exe --game-dir "C:\Program Files (x86)\Steam\steamapps\common\OMSI 2" --camera cab
```

The engine also discovers Steam through Windows installation locations and the Steam registry, and reads additional library locations from its library manifest. `OPENBUS_DIR` and `--game-dir` take precedence. Config and state use the current user's Local AppData under `OpenBus`, with supported XDG overrides for isolated tests.

A `windows-headless` preset omits the graphics and audio backends. Windows graphics tests need a Vulkan driver. CI runners without a compatible graphics driver can configure with `-DOPENBUS_TEST_GRAPHICS=OFF` and run the remaining tests. Tests exercise symbolic links when the filesystem and account support their creation. The Linux-specific Proton profile test runs only on Linux.

Create a ZIP containing the five Windows tools and the DLLs they import. Run the packaging utility from the UCRT64 shell with the build directory and the dependency directories:

```sh
python tools/package_windows.py --build build/windows-desktop \
  --dll-dir /ucrt64/bin --licenses /ucrt64/share/licenses \
  --output build/OpenBus-windows-x64.zip
```

Extract the ZIP to a new folder and run OpenBus.exe. Keep the supplied dependency DLLs and notices alongside it. The archive contains the project's executables and dependencies, with game content supplied from the user's installation. For visual comparisons use a Windows-specific baseline and a consistent renderer, font and driver.

## Profile-guided Release builds

Clang can optimize the simulator using a representative set of local journeys. Use a fresh build directory with static project libraries, matching LLVM tools and LLD. Keep tracing off during training and comparison. The following Windows example runs in Command Prompt with the Clang-cl and vcpkg prerequisites from the [README](../README.md). Set `OPENBUS_DIR` to the installed game first.

```bat
call windows_clang_env.bat
set "OUT=build/windows-clang-tune"
cmake --preset windows-clang-desktop -B "%OUT%" -DOPENBUS_PGO=GENERATE
cmake --build "%OUT%" --parallel 8 --target omsi-native
python tests/quality/run.py benchmark --suite driving --binary "%OUT%/omsi-native.exe" --game-dir "%OPENBUS_DIR%" --renderer hardware --size 1366x768 --warmup 48 --samples 600 --timeout 265 --output "%OUT%/training"
llvm-profdata merge -o "%OUT%/profiles/openbus.profdata" "%OUT%/profiles/raw"
cmake --preset windows-clang-desktop -B "%OUT%" -DOPENBUS_PGO=USE
cmake --build "%OUT%" --parallel 8 --target omsi-native
```

Use `--case` to select only installed journeys. Training collects counters and changes speed. Evaluate the final executable using fresh output directories and the [same workload](../tests/quality/README.md#L179) as an ordinary Release build. Recreate the profile after source or compiler changes. Choose a new `OPENBUS_PROFILE_DIR` for another corpus. The USE phase enables ThinLTO. Linux Clang builds use the same two phases with the desktop preset, Clang as the selected compiler and `ld.lld` available.

## Recommended release build

Run `./build.sh` for the regular Release desktop build in `build/dev-desktop`, `./build-trace.sh` for its instrumented counterpart in `build/trace-desktop`, or `./build-benchmark.sh` for the traced Kowloon drive. The launchers default to four parallel jobs and accept extra CMake build arguments. Set `CMAKE_BUILD_PARALLEL_LEVEL` to override the job count.

To build without launching, start in the simulator root (`game/`) and use the desktop preset.

```sh
cmake --preset desktop -DCMAKE_BUILD_TYPE=Release
cmake --build --preset desktop --parallel 4
ctest --preset desktop --output-on-failure
./omsi-linux --help
./build/dev-desktop/omsi-core eval '6 7 *'
```

The last command should print `number=42`. The native entry point `./omsi-linux` forwards arguments to `build/dev-desktop/omsi-native`. If the preset executable is missing, it uses `build/omsi-native` from a manual build. It leaves the working directory alone so relative output paths are interpreted where the program was invoked. The binary runs directly as well.

For an optimized build with symbols, configure `-DCMAKE_BUILD_TYPE=RelWithDebInfo`. Lower the parallelism if debug compilation consumes too much memory. Run `cmake --build --preset desktop --target help` to see the configured targets. Run `ctest --preset desktop -N` to list registered tests.

## Simulation-only build

```sh
cmake -S . -B build/cpu -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_BUILD_DESKTOP=OFF
cmake --build build/cpu --parallel 4
ctest --test-dir build/cpu --output-on-failure
./build/cpu/omsi-native --headless --autodrive
```

`--headless` bypasses the desktop loop at runtime. `OPENBUS_BUILD_DESKTOP=OFF` excludes it at link time. Both execute the same vehicle and route code. A simulation-only executable rejects requests to create a window. `--hidden` needs the desktop build since it renders to offscreen Vulkan color and depth textures.

A minimal build of just the script inspection program can be requested with `cmake --build build/cpu --target omsi-core`. To configure without any test targets use `-DBUILD_TESTING=OFF`. Recovery products in `recovered/` do not enter any link line.

## Pointing the program at the content

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
test -d "$OPENBUS_DIR/maps"
test -d "$OPENBUS_DIR/Vehicles"
./build/dev-desktop/omsi-native --game-dir "$OPENBUS_DIR" --map Grundorf --list
./build/dev-desktop/omsi-native --headless --frames 700 --demo
```

The explicit argument takes precedence over `OPENBUS_DIR`. Without either, the resolver checks the home directory's `.local/share/Steam`, `.steam/steam` and Flatpak Steam folder, then the library paths found in their `steamapps/libraryfolders.vdf` text files. It looks for `steamapps/common/OMSI 2` with `maps` and `Vehicles` present. The client can be closed. A manually maintained content directory is equally usable if it has the same relative tree.

For a D92 drive in Grundorf the runtime resolves the selected `.bus`, its script and constants lists, model and cabin files, mesh and texture directories, sound pack and WAVs, `Fonts`, `Grundorf.hof`, `maps/Grundorf/global.cfg`, tile and elevation files, scenery definitions, splines and timetable data. Missing or protected visual files can lead to incomplete scenes even when the simulation starts. Check `--verbose` for the exact failed reference.

The shared resolver normalizes backslashes, tries exact names first, and builds a case-folded directory index for absent spellings. Ambiguous folded names, paths with drive specifiers and links that resolve outside the selected root fail resolution. File format readers apply their own additional checks. This is a compatibility aid for trusted local content. Do not use arbitrary untrusted add-ons as a security boundary.

## Display and audio checks

A desktop session normally needs no SDL overrides. For reproducible testing on a Linux host with Mesa's offscreen support, the following makes all outputs explicit.

```sh
mkdir -p build/validation
env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
  OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true \
  ./build/dev-desktop/omsi-native --hidden --camera cab --size 1152x675 \
  --capture build/validation/cab-native.png
```

The command selects a Vulkan software adapter, runs the usual drawing passes and saves a top-down RGBA PNG. Mesa’s lavapipe typically reports `llvmpipe`. If there is no Vulkan software adapter the command fails. Unset `OPENBUS_VULKAN_SOFTWARE` to let Diligent choose the default GPU. Check the adapter line, counters and PNG. Record the GPU and driver version before comparing benchmark timings.

Run `ctest --preset desktop -R '^display$'` for the synthetic offscreen regression. On a live X11, Wayland or Windows desktop, `build/dev-desktop/display-test --window` also exercises presentation, resize and back-buffer capture. Use the corresponding Windows executable in `build/windows-desktop`.

For a visible window omit `--hidden`, `--frames`, `--capture` and the test-only environment overrides. `--no-audio` avoids opening an audio device altogether. `--no-mirrors`, `--no-shadows` and a shorter `--range` help isolate graphics costs. The private font override `OPENBUS_UI_FONT` accepts an absolute TTF file path. It changes the HUD, while the destination sign and instrument fonts still come from the installed content.

## Confirming the native boundary

```sh
file build/dev-desktop/omsi-native build/dev-desktop/omsi-core
readelf -h build/dev-desktop/omsi-native
readelf -d build/dev-desktop/omsi-native | grep NEEDED
readelf -d build/cpu/omsi-native | grep NEEDED
```

On this machine the executables are x86-64 Linux ELF files. Check the dynamic dependency list for native libraries. The CPU build has no windowing or graphics linkage. The ordinary executable takes no runtime dependency on Ghidra, the Python recovery utilities or the compatibility launcher. To audit files accessed at runtime, the validation guide describes the separate content inventory check. The runtime outputs only explicit captures, traces and native state files. Font, display and shader libraries can manage their own normal per-user caches.

## Troubleshooting by symptom

| Symptom | What to check |
|---|---|
| `Could NOT find Iconv` | Install C library development headers or an iconv development package and check the toolchain file. |
| A missing pkg-config module | Compare package names with the exact identifiers in the table. Use the desktop-free build on machines without a display stack. |
| A target links against a library built with old headers | Configure a new directory and build all targets there. Avoid mixing a CMake cache and manually compiled objects. |
| No video device available | Test from the graphical login, check `DISPLAY` or `WAYLAND_DISPLAY`, and remove inherited test driver overrides. For automated captures use a working offscreen provider. |
| Shader build fails | Check the host glslang version and the failed stage or shared include in `native/render/diligent/shaders/` |
| Vulkan device or swap chain unavailable | Check the loader and the driver for the selected GPU. Try the software test above. A successful hidden run isolates presentation problems from device creation |
| Missing text or unsupported characters | Run `fc-match sans-serif`. Select a local font covering the needed symbols. Destination font availability is reported separately by the asset reader. |
| No audio | Check the selected SDL device and master volume. Review reported graph nodes, active voices, clip counts and missing files. Remove `SDL_AUDIO_DRIVER=dummy` before listening. |
| No content installation | Set the root that directly contains `maps` and `Vehicles`. Quote spaces in both commands and environment assignments. |
| Missing spawn or timetable entry | Use `--list` and inspect the exact timetable with `omsi-core timetable`. All numeric selectors are zero based. |
| A scene seems blank or parts are absent | Read `--verbose`, try the D92 reference case, compare `--no-standins` and review [coverage](coverage.md). |
| A capture or trace path is refused | Create the output directory first. Choose a regular file outside the content tree. Symlinks, multiply linked files and collisions between input and output are rejected. |
| The program exits after one frame | A capture path or hidden rendering implies a bounded run. Leave those options out to drive interactively. |

## CMake switches, installation and offline distribution

Use a separate directory per build type or provider. The generated build system records the compiler and package paths. A desktop build, a simulation-only build and an alternate-provider experiment can coexist next to one another. Avoid using the same binary directory with multiple independent build processes.

| Cache variable | Default | Effect |
|---|---|---|
| `CMAKE_BUILD_TYPE` | Generator specific | For a single-configuration generator choose `Release`, `Debug` or `RelWithDebInfo`. With a multi-configuration generator also pass `--config` to the build and install commands |
| `BUILD_TESTING` | `ON` | Enable the unit and component tests. The opt-in installed checks below depend on this switch |
| `OPENBUS_ENABLE_TRACING` | `OFF` | Instrument native functions and emit Perfetto JSON for qualifying calls lasting at least 1 µs. Requires GCC or Clang, the toolchain `nm` utility and static project libraries. See [function tracing](profiling.md#capture-native-function-timings) |
| `OPENBUS_TRACE_DETAILED` | `OFF` | In a tracing build, include high-frequency leaves and outlined library utilities that focused traces aggregate into their callers |
| `OPENBUS_PGO` | `OFF` | Select `GENERATE` or `USE` for a separate Clang profile-guided Release build |
| `OPENBUS_PROFILE_DIR` | `profiles` in the build directory | Holds `raw/` training data and the merged `openbus.profdata` |
| `OPENBUS_ENABLE_IMGUI` | `ON` | Build Dear ImGui diagnostics for the built-in desktop provider. Headless and alternate providers omit the dependency |
| `OPENBUS_CXX_STANDARD` | `AUTO` | Select the highest supported mode (26 or 23), or explicitly require 23 or 26 |
| `OPENBUS_BUILD_DESKTOP` | `ON` | Build the SDL3 device host, real-time input and audio, PNG capture and desktop graphics. Turning it off retains CPU presentation, inspection and journal support |
| `OPENBUS_BACKEND_DIR` | Empty | Use the built-in Diligent Vulkan provider when empty. An absolute directory containing a `CMakeLists.txt` can supply a replacement `omsi_graphics` target in a desktop build |
| `OPENBUS_TEST_GRAPHICS` | `ON` | Build and register the built-in desktop provider’s GPU test when testing is enabled |
| `OPENBUS_TEST_GAME_DIR` | Empty | Register `installed-host` with an explicit content directory and the current build directory. Needs Python 3.10+. Enabling it can exercise a large content tree |
| `OPENBUS_TEST_BERLIN` | `OFF` | Add the Berlin service to that installed-content test. Select it when the relevant map and roster are available |
| `CMAKE_INSTALL_PREFIX` | System dependent | Destination used for installation. An explicit `--prefix` on the install command is convenient for staging in the project |

### Register an installed-content check

Use the full path to a game directory containing the map folders. Quote the value as one argument to preserve spaces. The registered test has the `installed` label and a 1,800 second limit. The desktop version builds the SDL controls harness as part of the default target when using the reference graphics provider. The simulation-only and alternate provider configurations run the applicable display-free checks.

```sh
cmake -S . -B build/check-install -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_TEST_GAME_DIR="$OPENBUS_DIR" -DOPENBUS_TEST_BERLIN=ON
cmake --build build/check-install --parallel 4
ctest --test-dir build/check-install --output-on-failure -L installed
ctest --test-dir build/check-install --output-on-failure -LE installed
```

The first invocation of CTest selects the installed checks. The second selects everything else. To remove this opt-in, reconfigure with `-DOPENBUS_TEST_GAME_DIR=` or use a fresh directory. A nonempty CMake cache variable persists across invocations. The normal game executable still locates data at runtime. CMake does not compile the test path into the player.

### Stage the native binaries

```sh
cmake --install build --prefix "$PWD/build/stage"
build/stage/bin/omsi-core eval '6 7 *'
build/stage/bin/omsi-native --headless --game-dir "$OPENBUS_DIR" --frames 50
find build/stage -type f -print
```

A default GNUInstallDirs layout places the two ELF programs in `bin`. The project overview and `docs` directory go under `share/doc/omsi_linux`. Open `docs/index.html` there for source references that stay available without the source checkout. The original Markdown remains useful for editing. Direct relative links from Markdown to C++ files require the checkout. CMake also writes an `install_manifest.txt` inside the build directory. It lists install destinations for this configuration.

The staged executables share the system's C++ runtime and selected Linux libraries. The stage does not copy the content, private Ghidra database, journals, generated captures, test programs or Windows comparison launcher. Keep the content path separate, with read access for the player. A staged installation is specific to its architecture and shared-library ABI. For another distribution, build from source on that distribution or in its target environment.

### Compile a different provider

The smallest migration exercise uses the self-contained CPU normals provider in [examples/normals](../examples/normals/). It draws triangle orientations into a software image. This makes dropped draw packets, mirrored winding and divergent camera projections easier to isolate. It has its own short diagnostic test. The integration takes place at CMake configuration and link time.

```sh
cmake -S . -B build/normals -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_BACKEND_DIR="$PWD/examples/normals"
cmake --build build/normals --parallel 4
ctest --test-dir build/normals --output-on-failure
SDL_VIDEO_DRIVER=dummy build/normals/omsi-native --hidden --frames 1 \
  --camera cab --no-audio --capture build/normals/cab.png
```

See [the renderer contract](rendering.md) for the frame lifetime, clip space, depth and resource rules and the Diligent pass sequence. An alternate provider still needs a desktop build. The normals example uses SDL3 and PNG capture without Diligent or Vulkan.

## Offline reference and rebuildable source package

Open [the manual](index.html) directly as a local file. All chapter text, navigation, styling, scripts and source files are embedded. The book makes no remote requests when it opens or searches. Links to external project references open only when selected. Links marked with a small arrow refer to local outputs. The file details dialog shows the expected workspace-relative destination before opening it. A standalone copy of the book cannot manufacture those outputs.

- Press **/** or **Ctrl K** to search. **Manual** searches a heading and its following text. **Source** searches file names and individual code lines. Search is case-insensitive. All words must match. A matching source path can supply part of a query such as `route.cpp served_count`. Try `Journey::restore` or `desktop_backend`.
- **Up** and **Down** change the selected result. **Enter** follows it. **Escape** closes the search. Clicking a heading's number sign or a source line sets a shareable fragment. For example, `#src/native/app/session.cpp:L1` opens the first line of the native session. A filename survives edits more reliably than a number.
- Use the menu at the top on a narrow screen. A separate table of contents on wide screens follows the current heading. The theme button switches light and dark. The browser can retain that choice if it supports storage for local pages.
- Print the selected chapter from a browser. Disabling JavaScript exposes all chapters in one long document. Code search and the bundled source viewer require JavaScript.

The Markdown files, the overview and the explicit inventory in [project_files.py](../tools/project_files.py) are the inputs. [manual.py](../tools/manual.py) requires Python, Python-Markdown and Beautiful Soup 4 for regeneration. The checked-in HTML has no Python dependency when viewed. The generator validates chapter coverage, cross-references, section identifiers, explicitly linked paths and line numbers. It also rejects symbolic links in the file inventory. Add each new chapter to `GROUPS` and each new non-code synthetic fixture to `FIXTURES`. A stale generated file fails `--check`, including after a change to the embedded C++.

```sh
python3 -c 'import markdown, bs4; print(markdown.__version__, bs4.__version__)'
python3 tools/manual.py
python3 tools/manual.py --check
python3 tests/manual_test.py --screenshots build/validation
python3 tools/package.py
```

The optional browser test uses matching Chromium and ChromeDriver executables with a disposable profile and one loopback socket. It exercises the file URL, navigation, search results, local output warnings, line highlighting, source folders and narrow layout. It checks each chapter at a 390-pixel viewport and confirms no remote resource loaded. The code and documentation build does not need a browser.

[package.py](../tools/package.py) creates a gzip-compressed tar archive and prints its exact path and SHA-256 hash. The inventory consists of the entry scripts, CMake sources, project code, tests, synthetic fixtures, analysis tools, documentation and HTML manual. It excludes the installed content, decompiled listings, Ghidra database, build tree and captures. The early-write inventory contains path and metadata evidence. Review project-specific information before sharing any source archive. File order, time stamps, archive ownership and executable permissions are normalized. Within the same packaging environment unchanged inputs produce identical bytes. An existing output is accepted only when it already has the expected bytes.

To check and unpack a bundle use its printed absolute path for `BUNDLE` and an empty destination. The example creates a fresh directory on each run. The checksum list covers every source entry and omits its own digest. This verifies internal consistency. To establish provenance compare the archive itself with a trusted copy of its printed digest.

```sh
python3 tools/package.py --check "$BUNDLE"
unpack=$(mktemp -d)
tar -xzf "$BUNDLE" -C "$unpack"
cd "$unpack/omsi-linux-source"
sha256sum --check --quiet SHA256SUMS
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```
