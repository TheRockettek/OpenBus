# Purpose

Session orchestration, command line, menus, saves and telemetry.

## Ownership

Owns native/app/ and its unlisted descendants.

## Local Contracts

Keep simulation ticks independent of render time. Document option defaults in help and preserve old journey readers.

- AUTO disables the configured player-body collision query at the tick boundary and clears contact state. Restore the query immediately on manual takeover when collisions are enabled. Retain the collision index, road surfaces, traffic guidance and the recorded collision preference.

- Save accepted settings and explicitly saved previews to the local preferences profile. Restore it automatically on interactive launches, respecting explicit CLI values and preference sources. Fixed workloads and resumed journeys retain their explicit settings.

- Mirror settings expose maximum resolution, projected-size adaptation, frame interval, absolute FPS cap, optional staggering and live mirror distance (0 follows the main camera, 50–1500 m can only shorten it). Ignore vehicle mirror visibility radii. Discover visible mirror glass before assembling scenery and traffic; include only its secondary frusta. Expose separate main/reflection minimum object ratios, mirror pixel culling and authored scenery complexity in live preferences. Stabilize smaller resolution requests before reallocating. Persist live display and mipmap settings in preferences.
- Default new journeys to a 1,000 m scenery range, 50 Hz civilian traffic, and alternating two-frame mirror updates capped at 60 Hz per mirror. Preserve explicitly selected settings and saved journey ranges.
- Use the current clipped mirror glass for F8 route and clock placement, independently of reflection update cadence. Fit the panels together, leave lesson and follow badges clear and keep the automatic driver state under the clock. If glass fills the display, keep separate readable panels at the edges.
- Choose Vanilla or Adaptive civilian driving for the next journey before spawning traffic. Only Adaptive writes version 12 journals, storing the player script rate followed by the model flag. Earlier versions always restore Vanilla.

- Interactive startup menus own content, selection and driver/preferences state before creating a Journey. Defer vehicle previews and service catalogues until selection pages require them. Keep menu controls usable without a Session. Explicit finite captures, benchmarks and resumed sessions preserve their scene diagnostics. Flush finite-run telemetry before graphics teardown so redirected quality logs retain workload counts. Decode quality CLI content and output paths as UTF-8.

- Prepare visible journeys and CPU-side presentation on a worker while the desktop thread pumps events and displays loading progress. Publish only completed journeys; initialize SDL input, graphics and audio on the desktop thread. The vehicle selector excludes AI-named families and definitions, requires an authored driver camera and caches paint previews without decoding geometry. Automatically resolve a unique local HOF whose compact filename matches the map name when the exact name is absent.
- Wait for SDL events in static menus, redraw after visible changes and release wheel feedback while frozen. Cache frozen scene backgrounds only while the drawable and scene state are valid. Skip spatial audio preparation while paused and restore normal updates on resume.

- Reuse previous frame draw counts as allocation hints. `Presentation::build` returns an independently owned frame; `build_reused` borrows a presentation-owned frame until the next reused build for live desktop rendering and the CPU benchmark. Retain its static draw prefix only while the landscape revision, camera-selected regions and complexity match. Publish a new prefix stamp after selection or allocation changes for planner bound reuse. Rebuild the prefix after layer filtering, preserve authored draw order, and republish generated images each frame. Consumers may append UI to the borrowed frame. Discover mirrors using temporary player draws, then append those draws after scenery and traffic without rotating the complete scene. Reuse scenery variable maps within a frame only for matching signal phases and optional clock/season channels; preserve missing variable semantics.

- Keep initial terrain available synchronously. Prepare distinct demanded tile models on up to four workers. For installed maps refresh predictions after 8 m of horizontal travel and at normal stream boundaries. Look up to 96 m ahead, retaining imminent tiles until the 32 m publication check. Two independent readers can build region geometry, surfaces and parked placements in authored order. Snapshot the placement settings and rebuild on mismatch. Only the session publishes models, collision and traffic at the original streaming boundary. Editor projects keep the synchronous reader.
- Bound upcoming seasonal file pixels to 96 MiB per reader. Offer up to one ready file from each reader per displayed frame, including terrain masks and animated scenery. After ready pixels, offer paths from the active regions' default animated samples and seeded road liveries. Keep these hints independent of future traffic phases and poses. Observe actual color-file residency through an installation-scoped hint. Release large batches of retired pixels outside the simulation tick. Stop unused reads on a turn, early demand or teardown.
- In desktop drives scan for vehicle audio within 150 m every eight simulation ticks. Keep profile registration, voice selection and simulation effects at their original audible boundary.
- Query approaching rail models from the timetable without changing its active trips, crossing requests or vehicle bodies. In borrowed desktop frames, stage up to two coach or attachment models concurrently, hint their textures through normal image loading and publish only on demand. Preserve independent frame sampling. Invalidate retained train signs for a changed model, number or destination, and sample moving parts and lamp transforms every frame.
- In live drives and benchmarks start world preparation once the world is immutable. Append only UI and generated images while it runs. Keep the preparation guard within the frame lifetime, including on cancellation.
- In borrowed frames cache scenery per immutable placement, LOD, season, signal and lighting state. Refresh continuous animations, placement visibility, lights and generated images in each view. Keep road vehicle materials tied to the model, paint, visibility, LOD and script channels, and service signs tied to the active trip. Compare with independently built frames.
- Keep the previous animated draw range separate from the immutable prefix. Leave a sample in place only when its inputs, offset and preceding borrowed generation match. Republish displaced samples in source order, then remove stale slots before appending actors.
- Tag parked contact shadows and scenery lights and flares with the originating layer and placement even on a cached sample. Check distance or light eligibility before computing unused directions.
- Reuse default model samples within a tile. Share immutable material arrays between repeated static placements and frames, applying supported placement-specific paint to independent copies. Reuse immutable rig and livery material arrays across posed human geometry, gait samples and riders.
- Reuse authored player geometry and paint only when the livery, visible parts, material channels and body selection remain stable. Evaluate delayed animations, live signs, click transforms and mirror glass for the current frame. Recheck generated or hybrid fits using the animated geometry.

- Interpolate civilian, scheduled bus, player section and attached camera presentation between completed ticks using the interactive accumulator. Match the player presentation delay to the selected civilian traffic interval. Finite captures, fixed-step benchmarks and collision queries use authoritative poses. The live settings sweep uses the interactive accumulator. Persist the selected road traffic interval in version 9 journeys, with older saves using 50 Hz. Support up to 100 scheduled buses.
- Use `--benchmark-hz` for a deterministic presentation cadence with fractional interpolation through warmup and sampling. Keep it mutually exclusive with `--benchmark-step`. Use `--driving-aids` for reproducible F8 UI coverage.
- Keep authored player route paths and stop markers cached independently of the visible scenery range. Supplement them from required map tiles, retaining only route-relevant or currently loaded tile data. Rebuild from live definitions for editor projects.

- The visible Kowloon benchmark starts the installed 8A circular service at 13:20 from entry point 6 (Whampoa Garden Bus Terminus), using zero-based tour 1 and trip 14, Replay livery, 20% passenger demand, fixed traffic targets and a 500 m baseline scenery range. Enable driving aids by default for settings sweeps and place live metrics between the speed gauge and minimap, above status hints. Visible driving benchmarks retain the initial baseline settings for one wall-clock run, discard driving input and hold an Avg/P90/P99 results screen until closure. Kowloon defaults to 600 seconds. Benchmarks disable VSync and the main frame limiter.

- Mouse driving uses a system cursor alone. Release manual input on focus loss; automatic driving continues unless explicitly paused or a modal panel is open. Skip interactive presentation and suspend spatial audio for a minimized or hidden window while continuing simulation ticks. The driving-aids minimap uses clipped, speed-tiered roads, heading-aligned bus markers and cached material/livery paint colors with rotated route numbers. Show next-stop arrival earliness/lateness from the timetable service clock. Perspective minimap and classified building bounding blocks are optional display preferences. New interactive journeys default to cold starts; the General preference enables service-ready startup with the supported driver light control recorded at tick zero in journey history. Removing the player bus commits the report, releases the journey, and returns to the standalone start screen.
- Reject top-down roads and route stretches conservatively using their world-space bounds. Project and clip each selected road segment once, reuse it for both strokes, and preserve tier and source order. Advance `Route::line_revision` on reset, preparation and rebinding independently of scenery. Adjacent stretches share one endpoint. Perspective projection bypasses these top-down bounds. Focused tracing aggregates individual path and projection work into the minimap scope.
- Vanilla top-down roads remain the default. The Baked option retains a raster tile of nearby road strokes and prepares an adjacent tile asynchronously. Invalidate on local road changes. Draw routes, traffic, labels and vehicle markers live in both modes.
- For larger populations, prepare road actors concurrently with scenery from completed simulation state. When both civilian groups are large, cars can run separately from pedestrians and services. Share only immutable interpolated poses, keep independent paint and display caches and join on success or failure. Publish after rail, with services and drivers first and civilians merged by increasing spawn ID for every drawing and lighting stream.
- Sample all road model inputs for each visible actor, keeping pedestrian fallback channels distinct. Reuse player lamp samples only with matching model, view, LOD and switch and attachment inputs. Always apply the current world transform.

- Cull dynamic scenery against cached world-space model bounds in the primary and active mirror frusta, with the range measured from the nearest point on the bound. Retain nearby shadow casters and defer unknown bounds to the renderer. Derive Road-hog123 signal variables from the authoritative traffic phase and simulation time.

- Use the cabin's authored exit availability to credit passenger departures. Resolve scheduled AI depot rosters, including indexed legacy lists, and their HOF destinations. Cache one isolated authored sign-script result per assigned vehicle and trip, including generated textures. Preserve the timetable driver as the authority for motion.

- Submit civilian traffic after player physics and terrain streaming, overlapping route service, ticketing and cabin updates. Capture the player footprint and guided road observation before passenger service changes them. Synchronize before the scheduled-service commit, road monitor, reporting and presentation. Scheduled services share the terrain reader and consume completed civilian positions.
- Default new player journeys to 60 Hz authored scripts; preserve the 50 Hz native physics and traffic clocks. `--player-script-hz` selects 25, 50 or 60 Hz for a journey. Version 11 journals store the rate; version 10 preserves the previous interval format and version 9 and older replay at 50 Hz. Default AI vehicle and scenery sound scripts to 10 Hz at every distance, with independent rate and optional near-distance preferences.

- Mark desktop frame work for optional tracing samples, including benchmark iterations and menu redraws.

- Join timetable trips across shared stands or distinct terminal stands with authored connecting station links. Preserve per-trip stop indices and update the onboard service at each boundary. Complete authored spline lane changes by the stop parameter and keep station offsets aligned with the blended guide.

- For distinct legacy terminal stands without a station link, use a matching authored incoming track continuation or outgoing track prefix and validate the physical connection before accepting it. Retain separate passenger calls for forward transfers. Merge overlapping same-lane terminal markers when the outgoing marker is slightly behind the arrival marker and both markers are physically adjacent, using the upcoming service's stand.
- Graphics preferences include Vanilla and optional Batched opaque scenery, plus a separate Opaque walls occlusion setting that defaults to Vanilla. Use the shared render theme, plain action labels, visible keyboard hints and matching drawable layout for painting and hit testing. Keep General, Graphics, Mirrors, Sound and Traffic usable at 480 × 270 and above. Each preference owns one editable row, with current and default values or contextual help in the footer.
- F9 and Shift+F9 use a lazy, passive Dear ImGui view on built-in desktops. Preserve SDL input ownership, the fallback overlay and the separate Ctrl+F9 inspector. Release per-ride timers before the device. Never wait for a chart read or nest it inside benchmark queries. Pair host through present and GPU through submission for the same frame.
- Stage the pinned Dear ImGui license in `imgui-licenses` for CMake installation and portable Windows packaging.
- Keep 120 actual start-to-start intervals in the live chart. A hidden finite capture with `--frame-chart` renders the preceding frames to populate the chart. Other hidden finite captures normally render only the final frame.

## Work Guidance

- Use native/platform/ for file locks, user folders, clocks and arguments. Preserve save formats and safe publication.

## Verification

- `ctest --preset desktop -R "host|benchmark|save-slots|debug-view"`

## Child DOX Index

None.
