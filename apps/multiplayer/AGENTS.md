# Purpose

A shared directory of maps and player buses for lightweight OpenBus multiplayer.

## Ownership

Own the Go service, Vue viewer, contract and integration design here. The simulator owns its optional network adapter and in-game presentation.

## Local Contracts

- Use `https://minimap.openbus.gg` for the public viewer and driver connection examples. Keep local testing independent of that domain.
- Default the relay listener to loopback. Keep fictional data confined to read-only demo mode. Accept driver updates only through the native protocol. Load operator-approved vector exports separately.
- Keep timetable and IBIS metadata optional on vector layers. Filter older exports at startup without dropping unrelated fields and keep HOF files and local paths private.
- List only published maps with qualifying passenger routes. Exclude explicit AI-only variants and those with fewer than two mapped stops. Join driver counts by ID and order by descending count then name and ID. Keep zero-driver maps browsable and allow drivers to exchange poses on unlisted maps.
- Append relay receipt times only for drivers requesting timing. Preserve the legacy peer row.
- Keep the directory and WebSocket snapshots free of session tokens. Bound rooms, drivers, viewers, stale state and peer replies. Keep the wire format and coordinate frame in DESIGN.md aligned with the simulator.
- Preserve map revision isolation, stable player identity within a connection and presentation-only remote vehicles. Do not exchange installed content or filesystem paths.
- Keep Go tests independent of Node, CMake and installed game data.
- Keep the advertised vehicle identity on the web. Only the local simulator chooses a random AI bus for a missing remote model.

## Work Guidance

- Use Go for the server and Vue for the frontend. Keep generated dependencies and bundles out of Git.
- Build the relay and viewer together from this directory with Docker Compose. Keep the runtime unprivileged, bind the host port to loopback and mount operator exports read-only. Exclude local settings and maps from the build context.

## Verification

- Run `go test ./...` and `go vet ./...` from this directory. Use `go test -bench FullRoom -benchmem` for driver update cost.
- For container changes run `docker compose config --quiet` and check the viewer and map directory after `docker compose up --build -d --wait`.

## Child DOX Index

- [web/AGENTS.md](web/AGENTS.md) owns the Vue viewer and its built-bundle regression.
