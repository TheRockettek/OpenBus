# OpenBus

OpenBus is a native bus simulator for Linux and Windows with support for existing OMSI 2 maps, vehicles, scripts and timetables. Drive scheduled services, manage passenger stops and fares, explore in free drive or run display-free tests.

| Project | What you can run | Toolchain |
| --- | --- | --- |
| [Simulator](game/README.md) | Driving, content tools, editor and regression tests | C++23 or newer and CMake |
| [Multiplayer](apps/multiplayer/README.md) | Live driver directory, vector route maps and optional in-game peers | Go and Vue |

## Run the simulator

Follow the [build guide](game/docs/build.md) for dependencies and the [player manual](game/docs/native.md) for content setup. From the repository root, use `build.bat` on Windows or `./build.sh` on Linux. Run CMake presets, tests and developer tools from **`game/`**.

```sh
cd game
cmake --preset headless
cmake --build --preset headless --parallel 4
ctest --preset headless --output-on-failure
```

Use the [Windows presets](game/README.md) on Windows. Existing checkouts need a fresh configuration in `game/build/`. Previous root build directories and local captures can stay in place. The simulator works offline and has no Go or Node dependency.

## Try multiplayer

Fresh interactive drives default to **Online Mode** on [minimap.openbus.gg](https://minimap.openbus.gg). Open **Settings → Network** to change your public display name from `Driver` or choose **Offline Mode**. Launch with `--offline` to stay offline for that run.

To run your own local server, use the following commands.

```sh
cd apps/multiplayer/web
npm ci
npm run build
cd ..
go run .
```

Open [the local directory](http://127.0.0.1:8080). Start a fresh desktop drive with `--multiplayer http://127.0.0.1:8080 --player-name Maya`. See the [multiplayer guide](apps/multiplayer/README.md) to publish route vectors or configure 3D peers. For a fictional sample network, run `go run . -demo` instead.

## Resources

- [Simulator documentation](game/docs/index.html) and [content author reference](game/wiki/index.html)
- [Developer overview](game/docs/architecture.md) and [validation workflow](game/tests/quality/README.md)
- [MIT license](LICENSE). Players supply their own installation and third-party content.
