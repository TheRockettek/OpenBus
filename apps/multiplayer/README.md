# OpenBus multiplayer

Run a shared map directory and follow live buses in a browser. Fresh interactive drives default to Online Mode. The game still owns its own vehicles, traffic, passengers and collisions.

## Start with Docker Compose

From `apps/multiplayer/` run

```sh
docker compose up --build -d --wait
```

Open [the directory](http://127.0.0.1:8080). One container serves the Vue viewer, API and WebSocket stream. The directory lists published maps with at least one player route serving two or more mapped passenger stops. Cards show the online count and sort busiest first. You can browse routes with zero drivers. Older exports use the filename without `.json` as the map name. Compose creates a local `maps/` directory for approved vector JSON files and mounts it read-only. After adding or replacing exports, run `docker compose restart multiplayer`.

Optional settings go in `apps/multiplayer/.env`. For example, to use the export directory from the instructions below, set `OPENBUS_MAPS_DIR=../../game/build/vectors`. Set `OPENBUS_PORT=8081` to change the host port, or `OPENBUS_DEMO=true` to show fictional drivers and disable live registration. Run `docker compose up -d --wait` after changing settings. The host port stays on loopback for local use or an HTTPS reverse proxy.

Use `docker compose logs -f multiplayer` to follow startup and `docker compose down` to stop the service. Restarting clears live sessions and leaves exported files on the host.

## Start without Docker

Use Go 1.21 or later and Node.js 20 or 22 with npm. From `apps/multiplayer/` run

```sh
cd web
npm ci
npm run build
cd ..
go run .
```

Open [the directory](http://127.0.0.1:8080). Drivers can still connect to unlisted maps. To explore without the game, run `go run . -demo` instead. This read-only mode includes fictional drivers, stops and routes.

## Publish vector maps

To generate every installed map, build OpenBus and run the following from `game/` with Python 3.10 or later.

```sh
python tools/export_vectors.py
```

The script uses OpenBus installation discovery and writes one JSON file per map in `game/build/vectors/`. Use `--game-dir "PATH TO OMSI 2"` to select an installation or `--binary PATH` to select a build. Review any partial exports and publish only approved files. For Compose, set `OPENBUS_MAPS_DIR=../../game/build/vectors` if the entire directory is suitable for sharing. Otherwise copy selected exports to `apps/multiplayer/maps/`. Restart the service after updating the files.

Regenerate existing exports to exclude AI-only lines using the OMSI `[userallowed]` flag and to add timetables and IBIS codes. Older files may lack line eligibility, so the relay can only filter them using the available flags and stop counts. The exporter looks for HOF files matching the map and AI depots under Vehicles. For a single map, add `--hof "Vehicles/MAN_SD202/Grundorf.hof"` to select a particular installed file, or `--hof none` to omit codes. The web server only needs the JSON.

To publish roads and routes, create a dedicated directory outside the content installation. For example, from `game/` with a Windows desktop build and local installation available, run

```powershell
New-Item -ItemType Directory -Force build/vectors
./build/windows-clang-desktop/omsi-native.exe --map Grundorf --export-map build/vectors/Grundorf.json
```

Repeat with a separate file for each map. Review skipped entries and publish only layers you have permission to share. The game never uploads these files. From `apps/multiplayer/` restart the server with

```sh
go run . -maps ../../game/build/vectors
```

Use the same `--map-revision NAME` for export and driving if two map versions have the same name and tile layout but different roads or timetables. Each export contains qualifying passenger variants, including trips with no online driver. Unavailable geometry can leave gaps.

## Join a drive

The [OpenBus minimap](https://minimap.openbus.gg) and game clients share the same HTTPS origin. The game sends updates over HTTPS and the viewer receives live positions over WSS. Use **Settings → Network** to select **Online Mode** or **Offline Mode** and edit your **Display name**. Apply saves these choices locally. The defaults are Online Mode and `Driver`.

For a command-line override, launch from `game/` with your own public alias.

```powershell
./build/windows-clang-desktop/omsi-native.exe --map Grundorf --multiplayer https://minimap.openbus.gg --player-name Maya
```

For local testing, replace the HTTPS origin with `http://127.0.0.1:8080`. Use a different alias in a second client. Linux builds need libcurl for this feature. Everyone with viewer access can see the alias, map, simulated position, heading, bus name, speed, horn, passenger count, line, next stop and progress. Use `--offline` to start offline.

- **Report a missing map** opens the GitHub issue template in a new tab for you to complete.
- Click a marker or driver in the browser to follow their details. Progress counts passenger stops on the current trip. Free driving has no percentage.
- Drag the map and zoom with the wheel or buttons. Select **Routes** to search by line, trip or destination. Select a variant to see its IBIS line, route and destination codes when available. Choose a departure to inspect service days and stop arrival and departure times. Hours above 23 refer to the following day. **Show all** restores the network.
- Click a teal in-game minimap marker to read a driver's latest details. Amber indicates the horn. Nearby buses appear in 3D by default. The game exchanges positions up to ten times a second and smooths movement between replies on every frame. Turn off **Settings → Network → Show online buses in 3D** for markers only. The game uses an installed match or a stable random bus from the map's AI list. With no usable model, only the marker appears. The web always shows the advertised bus.

## Hosting and development

The default listener is loopback. For a trusted group, use a reverse proxy with HTTPS and WebSocket upgrades, preserve the original Host and forward the viewer and API together. Point drivers at the HTTPS origin without a trailing slash. The relay has no user accounts, moderation or identity verification. Restrict access and rate-limit registrations at the proxy. See [protocol and limits](DESIGN.md).

Run `go test ./...`, `go vet ./...` and optionally `go test -bench FullRoom -benchmem` here. In `web/`, run `npm run build` before `npm test`. For live frontend editing run `npm run dev` alongside the default Go server.
