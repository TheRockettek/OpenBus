# Purpose

Vue viewer for published and active maps, driver details and timetable routes.

## Ownership

Own the frontend, Vite proxy, dependency lock and viewer tests. The parent owns the protocol and Go runtime.

## Local Contracts

- Show the online count on each map card in relay order. Preserve the selected map across count changes and allow route browsing with zero drivers.
- Keep spectators read-only. Ignore late updates after switching maps and clear disconnected drivers.
- Project roads, route variants, stops and players in the same north-up viewport. Keep positions usable without vectors and list variants without drivers.
- Keep selection by player ID and refresh details on every snapshot. Show free drive separately from stop-based trip progress.

## Work Guidance

- Proxy HTTP and WebSocket API requests together during development.

## Verification

- Run `npm ci`, `npm run build` and `npm test` in that order. The regression loads the production bundle in jsdom.

## Child DOX Index

None.
