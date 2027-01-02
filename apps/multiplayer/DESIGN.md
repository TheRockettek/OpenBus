# Live map protocol

The relay stores current simulated positions in memory. It trusts client reports and owns no gameplay state. Sessions disappear on restart. Browser spectators never register as drivers.

## Map identity and coordinates

The game computes a compatibility ID from the normalized folder name, revision label, world-coordinate flag and ordered tile layout. This identifies compatible coordinate systems, without checking every asset. Operators choose distinct revision labels for incompatible content. Tile zero anchors the shared frame. X increases right and Z increases up in the viewer. Distances are metres and clockwise headings are degrees from positive Z.

The operator exports one `openbus-vectors-1` JSON document per map. The server reads regular JSON files in the configured directory at startup. Each contains `mapId`, `name` (older files use the filename stem), `roads` as arrays of [x,z] polylines, and `routes` with line, name, from, to, paths and located stops (name, x, z). The exporter groups repeated departures by line and trip name. Disconnected sections stay separate. The Vue viewer projects these paths and live markers through the same viewport.

Each route can include `departures` sorted by service-day seconds (`time`), with the tour name, operating-day mask (`days`) and `profile` ID. Bits 0 through 6 represent Monday through Sunday, bit 7 represents public holidays, and bits 8 and 9 restrict school term and vacation service. The `profiles` object maps IDs to names and ordered passenger `calls` with stop names and arrival and departure offsets in seconds. Add each offset to the departure time without wrapping at midnight. Calls can include stops without coordinates.

Optional `ibis` entries contain numeric line, route and destination codes. Render them with minimum widths of five, two and three digits. The exporter prefers matching stop sequences over endpoints and destination names. Missing metadata does not prevent route display.

## Viewer

- GET `/api/v1/maps` returns a demo flag and published maps with qualifying routes, with ID, name and player count. Joining an unpublished or route-free map does not list it. The exporter requires a `[userallowed]` line with at least two mapped passenger stops. The relay removes routes with fewer than two markers, explicit `aiOnly: true` or `userAllowed: false`, or timing profiles without any two-call service. Legacy files may lack eligibility flags. Order by descending count, then name and ID. Empty published maps have an empty player snapshot and consume no driver room. The directory refreshes every four seconds.
- GET `/api/v1/maps/{id}/vectors` returns the static layer or 404. GET `/api/v1/maps/{id}/players` returns a snapshot.
- WebSocket `/api/v1/live?map={id}` streams snapshots containing mapId and players every 250 ms. The server shares encoded frames across spectators, drops slow writers and closes when an unpublished room disappears. Published maps keep streaming through zero drivers. The browser reconnects and ignores obsolete room updates.

## Simulator

A worker posts the latest sample up to ten times per second to `/api/v1/drive` with type `application/x-openbus`. Each request is one UTF-8 tab-separated row with no trailing newline, at most 2048 bytes. Fields in order are map ID, map name, alias, vehicle, line, next stop, x, y, z, heading, speed in m/s, pax, completed stops, total stops, horn (0 or 1) and opaque local vehicle identifier.

The first response line is a private session token. Send it in `X-OpenBus-Session` for updates and include `X-OpenBus-Leave: 1` to leave. A 410 clears the token. Never log or expose tokens to spectators. Subsequent lines contain public ID, alias, vehicle, line, next stop, x, y, z, heading, speed, pax, completed, total, horn (true or false) and vehicle identifier. Clients match identifiers only against their own catalog. With `X-OpenBus-Timing: 1` the relay appends one more field per peer, the Unix time in microseconds when the relay received that pose. Older clients retain 15 fields. Older servers omit the timestamp and clients use local arrival time.

Clients keep up to eight samples per peer, ignoring repeated timestamps. Each render frame uses cubic Hermite position interpolation, shortest-path heading and a jitter-dependent target delay of 150 to 350 ms. Extrapolation stops after 120 ms. Gaps over 750 ms or moves over 30 m reset the buffer. Peers disappear after three seconds without a fresh sample. A paused sender leaves after two seconds without a new sample. The relay sweeps once per second, clears stale horns after one second and removes drivers after 15 seconds of silence.

## Capacity

One process admits up to 128 map rooms, 256 drivers per room and 512 concurrent spectators. Each game receives up to 64 nearest peers and can render at most 24 remote models. Each token has a sustained interval of 75 ms with up to 35 ms of accumulated early arrival allowed for jitter. Sorting peers happens outside the registry lock. These are admission limits, not measured deployment capacity.

The full-room benchmark measures a single in-process driver update with 255 peers. It excludes TLS, real network traffic and spectator fan-out. Before wider deployment, test concurrent drivers and viewers under representative network conditions. A larger deployment could assign each map ID to one relay and aggregate directory counts across relays.
