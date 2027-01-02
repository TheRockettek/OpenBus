# Purpose

Vue viewer for published passenger maps, driver details and timetable routes.

## Ownership

Own the frontend, Vite proxy, dependency lock and viewer tests. The parent owns the protocol and Go runtime.

## Local Contracts

- Show the online count on each map card in relay order. Preserve the selected map across count changes and allow route browsing with zero drivers. Joining an unlisted map does not create a directory card.
- Offer the missing-map GitHub issue template from the directory heading even when no maps are listed. Open it in a new tab.
- Keep the OpenBus GitHub repository and Discord invite accessible from the header on desktop and mobile.
- Sort the directory's route list in natural numeric line order. Preserve published order within a line and keep unnumbered routes last.
- On route selection show published IBIS codes, service days and per-departure stop times. Preserve service hours above 23 and show missing fields explicitly on older layers.
- Keep spectators read-only. Ignore late updates after switching maps and clear disconnected drivers.
- Project roads, route variants, stops and players in the same north-up viewport. Keep positions usable without vectors and list variants without drivers.
- Fit the selected route or full network to route paths and located stops. Use roads and live drivers only when no route coordinates exist.
- Match the in-game top-down bus markers with heading-aligned rectangles, line numbers and solid white nose arrows. Use teal for online drivers and amber while honking.
- Keep selection by player ID and refresh details on every snapshot. Show free drive separately from stop-based trip progress.

## Work Guidance

- Proxy HTTP and WebSocket API requests together during development.

## Verification

- Run `npm ci`, `npm run build` and `npm test` in that order. The regression loads the production bundle in jsdom.

## Child DOX Index

None.
