# Purpose

Session orchestration, command line, menus, saves and telemetry.

## Ownership

Owns native/app/ and its unlisted descendants.

## Local Contracts

Keep simulation ticks independent of render time. Document option defaults in help and preserve old journey readers.

- Save accepted settings and explicitly saved previews to the local preferences profile. Restore it automatically on interactive launches, respecting explicit CLI values and preference sources. Fixed workloads and resumed journeys retain their explicit settings.

- Mirror settings expose maximum resolution, projected-size adaptation, frame interval, absolute FPS cap and optional staggering. Ignore vehicle mirror visibility radii. Discover visible mirror glass before assembling scenery and traffic; include only its secondary frusta. Expose separate main/reflection minimum object ratios, mirror pixel culling and authored scenery complexity in live preferences. Stabilize smaller resolution requests before reallocating. Persist live display and mipmap settings in preferences.
- Default new journeys to a 1,000 m scenery range, 50 Hz civilian traffic, and alternating two-frame mirror updates capped at 60 Hz per mirror. Preserve explicitly selected settings and saved journey ranges.

- Interactive startup menus own content, selection and driver/preferences state before creating a Journey. Defer vehicle previews and service catalogues until selection pages require them. Keep menu controls usable without a Session. Explicit finite captures, benchmarks and resumed sessions preserve their scene diagnostics. Flush finite-run telemetry before graphics teardown so redirected quality logs retain workload counts. Decode quality CLI content and output paths as UTF-8.

- Prepare visible journeys and CPU-side presentation on a worker while the desktop thread pumps events and displays loading progress. Publish only completed journeys; initialize SDL input, graphics and audio on the desktop thread. The vehicle selector excludes AI-named families and definitions, requires an authored driver camera and caches paint previews without decoding geometry. Automatically resolve a unique local HOF whose compact filename matches the map name when the exact name is absent.
- Wait for SDL events in static menus, redraw after visible changes and release wheel feedback while frozen. Cache frozen scene backgrounds only while the drawable and scene state are valid. Skip spatial audio preparation while paused and restore normal updates on resume.

- Reuse previous frame draw counts as allocation hints. `Presentation::build` returns an independently owned frame; `build_reused` borrows a presentation-owned frame until the next reused build for live desktop rendering and the CPU benchmark. Retain its static draw prefix only while the landscape revision, camera-selected regions and complexity match. Publish a new prefix stamp after selection or allocation changes for planner bound reuse. Rebuild the prefix after layer filtering, preserve authored draw order, and republish generated images each frame. Consumers may append UI to the borrowed frame. Discover mirrors using temporary player draws, then append those draws after scenery and traffic without rotating the complete scene. Reuse scenery variable maps within a frame only for matching signal phases and optional clock/season channels; preserve missing variable semantics.

- Prepare distinct demanded tile models using up to four CPU workers. Publish model references and place geometry, collision and traffic in authored order on the session thread. Keep initial terrain loading synchronous. For installed maps, predict up to 96 m ahead after movement and prepare at most one upcoming region on an independent reader. Cancel speculative model work on early demand, direction changes or teardown. Publish the region only at the existing streaming boundary. Editor projects use the live synchronous reader.
- Reuse default model samples within a tile. Share immutable material arrays between repeated static placements and frames, applying supported placement-specific paint to independent copies. Reuse immutable rig and livery material arrays across posed human geometry, gait samples and riders.

- Interpolate civilian, scheduled bus, player section and attached camera presentation between completed ticks using the interactive accumulator. Match the player presentation delay to the selected civilian traffic interval. Finite captures, fixed-sample benchmarks and collision queries use authoritative poses. The live settings sweep uses the interactive accumulator. Persist the selected road traffic interval in version 9 journeys, with older saves using 50 Hz. Support up to 100 scheduled buses.
- Keep authored player route paths and stop markers cached independently of the visible scenery range. Supplement them from required map tiles, retaining only route-relevant or currently loaded tile data. Rebuild from live definitions for editor projects.

- The visible Kowloon benchmark starts the installed 8A circular service at 13:20 from entry point 6 (Whampoa Garden Bus Terminus), using zero-based tour 1 and trip 14, Replay livery, 20% passenger demand, fixed traffic targets and a 500 m baseline scenery range. Enable driving aids by default for settings sweeps and place live metrics between the speed gauge and minimap, above status hints. Its five wall-clock phases retain one automatic journey, restore baseline settings before each variant, discard driving input and hold an Avg/P90/P99 results screen until closure. Fixed-sample benchmark semantics remain unchanged.

- Mouse driving uses a system cursor alone. Release manual input on focus loss; automatic driving continues unless explicitly paused or a modal panel is open. Skip interactive presentation and suspend spatial audio for a minimized or hidden window while continuing simulation ticks. The driving-aids minimap uses clipped, speed-tiered roads, heading-aligned bus markers and cached material/livery paint colors with rotated route numbers. Show next-stop arrival earliness/lateness from the timetable service clock. Perspective minimap and classified building bounding blocks are optional display preferences. New interactive journeys default to cold starts; the General preference enables service-ready startup with the supported driver light control recorded at tick zero in journey history. Removing the player bus commits the report, releases the journey, and returns to the standalone start screen.
- Reject top-down minimap paths conservatively using their world-space bounds. Project and clip each selected road segment once, reuse it for both strokes, and preserve tier and source order. Keep perspective projection and route clipping independent of the top-down distance bound. Focused tracing aggregates individual path and projection work into the minimap scope.

- Cull dynamic scenery against cached world-space model bounds in the primary and active mirror frusta, with the range measured from the nearest point on the bound. Retain nearby shadow casters and defer unknown bounds to the renderer. Derive Road-hog123 signal variables from the authoritative traffic phase and simulation time.

- Use the cabin's authored exit availability to credit passenger departures. Resolve scheduled AI depot rosters, including indexed legacy lists, and their HOF destinations. Cache one isolated authored sign-script result per assigned vehicle and trip, including generated textures. Preserve the timetable driver as the authority for motion.

- Submit civilian traffic after player physics and terrain streaming, overlapping route service, ticketing and cabin updates. Capture the player footprint and guided road observation before passenger service changes them. Synchronize before the scheduled-service commit, road monitor, reporting and presentation. Scheduled services share the terrain reader and consume completed civilian positions.
- Default new player journeys to 60 Hz authored scripts; preserve the 50 Hz native physics and traffic clocks. `--player-script-hz` selects 25, 50 or 60 Hz for a journey. Version 11 journals store the rate; version 10 preserves the previous interval format and version 9 and older replay at 50 Hz. Default AI vehicle and scenery sound scripts to 10 Hz at every distance, with independent rate and optional near-distance preferences. Cull vehicle audio candidates outside the mixer admission radius before resolving profiles.

- Mark desktop frame work for optional tracing samples, including benchmark iterations and menu redraws.

- Join timetable trips across shared stands or distinct terminal stands with authored connecting station links. Preserve per-trip stop indices and update the onboard service at each boundary. Complete authored spline lane changes by the stop parameter and keep station offsets aligned with the blended guide.

- For distinct legacy terminal stands without a station link, use a matching authored incoming track continuation or outgoing track prefix and validate the physical connection before accepting it. Retain separate passenger calls for forward transfers. Merge overlapping same-lane terminal markers when the outgoing marker is slightly behind the arrival marker and both markers are physically adjacent, using the upcoming service's stand.
- Graphics preferences include Vanilla and optional Batched opaque scenery. Keep dialog and icon layout scaling continuous across window sizes and use the same drawable coordinates for painting and hit testing.

## Work Guidance

- Use native/platform/ for file locks, user folders, clocks and arguments. Preserve save formats and safe publication.

## Verification

- `ctest --preset desktop -R "host|benchmark|save-slots"`

## Child DOX Index

None.
