# Purpose

Synthetic and installed-content regression tests.

## Ownership

Owns tests/ and its unlisted descendants.

## Local Contracts

- Keep the multiplayer transport regression on an ephemeral loopback HTTP server. Verify timing negotiation, expired sessions reset and proxy errors identify the endpoint and status without private data.

- Exercise Network settings offline in the host fixture. Verify default mode and origin, UTF-8 alias editing, Apply and Cancel, saved offline choices, CLI precedence and noninteractive exclusions.

- Exercise the all-map export script through CTest with synthetic Unicode map names, decorative repeats, a protected installation and a failed output followed by a successful export. Keep catalog coverage for missing station-link indices and tile references.

- Cover timestamped and legacy multiplayer poses, jitter, sub-tick playback, heading wrap, bounded prediction, stale and teleport resets, origin conversion, driver details and minimap selection and removal in the host fixture. Check default 3D draws, marker-only mode and disconnect on reused frames. Run `host-test --remote-bus <OMSI-root>` for an installed Grundorf D92 check. Verify vector export against synthetic roads, stops, repeated departures and missing trips in the navigation catalog test. Keep native regressions independent of a running relay.

Keep default CTest offline with synthetic fixtures. Verify resolved symbolic links that leave and stay within a data directory when link creation is supported. Gate installation tests on explicit local content. Use temporary output directories. Construct Unicode filesystem test paths with UTF-8 literals or platform::path. Python test verdicts must remain active with optimization enabled, or the test must explicitly reject optimized execution.

- Host text display coverage includes the London E200MMC's wide scrolling texture and fallback to authored materials for invalid text dimensions.
- Check remote model selection with no scheduled traffic, legacy and modern depots, weighted groups, duplicate, expired and unusable entries, stable per-player choices, exact matches, disabled stand-ins and an empty list.
- In `catalog`, verify opposing scheduled tours wait behind the player, then on a fresh run recover from a ten-second mutual wait one bus at a time, retain both IDs and serve both stops even when the first bus stops mid-overlap.
- Exercise AUTO departure from Neutral with the parking brake initially set and released. Check the completed full brake input before Drive, zero throttle during selection and release only after engagement.

- Test paired wall profiles beside a sloped road in the world fixture. Check the wall top, lane support and standard interpretation on incomplete matches. Use `tests/world/porto108.drive` with the optional fixed camera check in `docs/world.md`.
- Verify accented CP1252 scenery, spline and root-relative texture references on native filesystems. Check legacy repeated open lanes, parallel object lane changes, unique stale-path and distant pedestrian outlier replacement, shared platform projection and rejection of ambiguous or vertically separated paths. Exercise installed unmatched conditional closure and shared trigger suffix execution.
- Asset opacity tests cover reflective body paint with an empty transparency map, distant paint with an environment mask, and explicit blend overrides.
- Asset tests verify meshoptimizer's exact vertex attributes, UV seams, unused vertices, material sections, ordered and reordered triangle lists, retained skin identities, shared cached variants, transparent exclusion and unavailable-package fallback.
- Verify generated LOD reduction, preserved material sections and valid compact indices, shared variant ownership, authored and transparent exclusion, independent mirror selection, hysteresis, preference round trips and exact restoration to Vanilla. Exercise selected geometry on both Vulkan submission paths, including frozen setting changes and retained original-section, resident and compute commands.
- Verify interior camera transition preference persistence, Vanilla snap, smooth midpoint, shortest angular interpolation, exact endpoints, interruption from the current pose and cab-to-passenger transitions using explicit monotonic sample times.
- Host contact regression exercises manual impact, AUTO passage through the same wall, and manual takeover with a second impact. Check surface sampling, contact counters, script triggers and retained collision preference.
- Check the route audit against known surface steps, grouped peaks, tile coordinates, guide failures and stop visits. Compare the observed drive with its unaudited counterpart. Keep installed route checks separate from the offline fixture.
- Exercise independent tyre, suspension and passenger responses at zero, intermediate and full strength. Check braking, spring settling, load conservation, section-local rider placement and journal compatibility through version 16.
- Check predictive AUTO steering on both sides, blocked alternatives, changing steering demand and low or overhead obstacles in the catalog fixture. Compare direct and resumed traces during a correction in the installed Berlin run.
- Test fitted junctions across tile boundaries in both load orders, including a dated road removal, a fixed adjoining junction, an ambiguous deck, an unreadable neighbour, unmarked content, transformed normals, contact and an already graded surface. The installed Berlin check verifies the entire fitted line 5 drive and compares each replayed tick across the Seegefelder junction.
- Verify rotary headlight toggling across both authored detents, buyer head and hand alignment with payment and change positions, and road vehicle gloss against the same scenery material in both Vulkan paths.
- Host checks cover speed unit preferences, explicit CLI overrides, authored metric and imperial limits, nearest-five speed-limit labels, and independent free backlight texture replacement.
- Check widened headlight coverage, twilight dipping and a fresh two-second wait after traffic returns. Verify London residential and junction facade classification, near-plane clipping and bus-only perspective markers. When London 200 buses are installed, check rear opening timing and completed service on Grundorf line 76.
- Host driving-assist coverage verifies default-off preferences and CLI overrides, steering cancellation and hazards, heating and window hysteresis, passenger lighting across day and night, scheduled passenger door opening and completed exchange closure, and version 14 journal replay.
- Check authored help-arrow visibility independently of F8 and overlay visibility, quick Aids action toggling, editor-helper exclusion, placement transforms, shadow exclusion and toggling on a reused frame without streaming again.

- `trace.cpp` and `trace_test.py` verify the tracing build with synthetic multithreaded calls, recursion, repeated exception unwinding, duration filtering, focused or detailed leaf and utility instrumentation, project children inside excluded library frames, qualified local/lambda labels, deduced return types and templated operators, output naming, runtime capture suppression, frame sampling across threads, repeated-span limits, slow-span retention and unlimited capture. Exercise file-stream initialization before shutdown and validate full demangled signatures for both C++ ABIs.

- Check static index batching across gaps, blend and material changes, independent mirror and shadow visibility, and single-part road bounds. Compare instanced scenery against separate draws across a tint change and a full transform array.
- Check static occlusion against the depth buffer in both Vulkan submission paths. Cover winding, scaled and moving instances, eye movement, cutouts, depth flags, active mirror images and independent caster selection. Exercise every settings row at compact, standard and large drawable sizes.
- Renderer and host regressions cover per-view primitive culling, mirror cadence and cap, stagger scheduling, dynamic sizing and cache reuse, GPU vertex/index storage and live mipmap settings.
- Verify monotonic size fade as an object approaches or recedes, the original cutoff, independently selected mirror coverage, retained-plan updates, and exact restoration when the minimum is disabled. Compare half-coverage, stable consecutive frames and resident/compute and direct Vulkan submissions.
- `display-test` covers Diligent offscreen rendering, dense packet buffer growth and reuse, pitched readback, resizing, timer reuse and immutable sampler views. Use `display-test --window` on a Vulkan-capable display to exercise the swap chain. Linux CTest selects a software Vulkan adapter.
- Check temporal vectors in direct and indirect display tests for first-frame invalidity, stationary geometry, signed object and camera motion, replacement identities, topology-compatible deformed actors, resize invalidation and native UI pixels through temporal selection and fallback. Check exclusive temporal upscaler choice, independent frame generation and Vanilla defaults in host tests. Verify SDK-enabled modes and actual visible generated presentations separately on supported hardware; keep the default synthetic suite SDK-independent.
- Compare repeated indirect draws with independent captures after changes to early texture permutations, night switches at the start or inside a run, batching and clipping. Verify cuts through retained opaque and transparent passes as moving groups cross static distance ties. Compare retained and fresh plans when a camera turns across a section boundary at a fixed origin. The platform fixture checks asymmetric L3 selection, fallback on constrained processors and normal scheduling outside a desktop session.

- Exercise service dropdown selection, cancellation, wheel and keyboard paging. Verify local HOF stars and family ordering across map changes without changing the selected vehicle.
- Exercise the journey setup map in the host fixture, including whole-map free drive, authored route overlay, nonzero line-entry time profiles, matching launch selection, live palette switching, exposed and buried water, dense and isolated trees, absent north indicator, endpoint labels, selection refitting, wheel zoom, drag, vector projection and timed route fades. Verify baked driving tiles refresh after theme changes.
- Cover paused clock advances, an in-place overnight trip change, tour exhaustion and journal replay. Check that the service chooser drops preselected AI-only lines and hides AI or KI variants even with driver cameras. Verify AI-only and short route exclusions, exported departures, day masks, profile offsets and direction-specific HOF matches.
- Verify a restarted preselected service uses its departure time while an explicitly selected standalone clock is preserved. Exercise manual closed-door departure from a directed stop with zero and positive demand, checking the next-stop cursor and completed call count independently. Bind a remote station whose owner tile is absent from the incoming path references and visible scenery.

- The host contact regression also verifies monotonic map-loading progress across tile, vehicle and traffic preparation. The host startup-menu regression uses a map fixture without vehicles or tiles, and exercises standalone preferences and driver selection. The Diligent display regression compares frozen background reuse with a fresh render, including changing overlay content after presentation.
- Parse the Windows build launch arguments in the host regression to verify the main menu and saved VSync preference. Exercise the VSync graphics row, preference persistence, CLI overrides and uncapped benchmarks; toggle the swap interval across the display resize regression.

- Verify accepted and explicitly saved preferences across interactive launches using an isolated configuration directory, including CLI precedence and fixed-workload defaults.

- The Diligent display regression checks depth ordering of surfaces separated by 0.2 mm as primary and mirror cameras translate and rotate far from the world origin.
- Installed cab regressions check projected mirror counts in normal and wide views with explicit every-frame uncapped mirror settings. Use a map view for complete rail formations. Exercise detached trailers with their local physical door numbers.

- Asset regressions verify keyed O3D vertex decoding and plain-file sentinels, shared texture identity and animation history across hidden parts. The Diligent display tests check linear and color variants independently alongside material and view state transitions.
- `assets-jpeg` exercises a synthetic JPEG decode when TurboJPEG is available, including dimensions and RGBA channels.
- Cover unused non-finite and extreme O3D positions, reported single-material substitution, TGA and numbered DDS aliases, and valid glyphs following an oversized OFT coordinate.

- Verify parked models keep four separate wheels when the distant layout reuses the body. Keep dedicated low-detail parking meshes independent of missing detailed geometry. Use `assets-installed GAME --audit-hertfordshire` for the optional Hertfordshire LHD wheel check.
- Asset regressions cover signature-identified JPEGs with arbitrary extensions and missing BMP palette entries. Host and catalog tests cover playable vehicle filtering, compact HOF names, accented timetable and map filenames, legacy track terminal transfers and the batched renderer preference. Vehicle tests verify scheduled matrix board refresh without changing electrical controls. Render tests verify large-stage distance ties, optional geometry grouping order, barriers and per-draw constants against separate draws.

- Render regressions cover shared immutable draw materials with isolated debug filtering and parallel cold image decoding, including generated images, duplicate paths, missing files, streamed scene revisions and color-space variants. Planner regressions cover large primary primitive culling with retained shadows, identical serial and busy parallel view packet order, and skipped mirror worker reuse. Compare shadow order and exact distances after movement, light changes and prefix replacement. Verify sub-pixel turns at a clip edge, narrow mirror changes, range gaps and cutouts against independent plans or rendered references. The host fixture exercises initial and prospective tile loading, animated image hints and publication at the normal demand boundary. Check late file hints against generated names, in-flight uploads and repeated appearances.
- The Diligent display regression checks bounded decoded file reuse across GPU eviction and color spaces, least-recently-used replacement, scene reset and cached batch publication. Check primary and mirror priority, demand fallback and both staging queues under pressure. Moving within the same prefix must keep a spent turn allowance while still admitting explicit hints.
- In `controls-verify`, compare joined and split roads in top-down and perspective maps, including both clipped strokes in order and an endpoint behind the near plane.
- Verify hidden full-sequence rendering in the host option tests and `tests/app/installed.py`. Assert the requested render count and identical simulation traces with final-frame-only rendering. Use the streaming suite for texture and mirror history.

- Traffic regressions compare serial, worker-prepared and session-worker solver outcomes at high population, including replenishment and articulated footprints at both update intervals. Check half-rate motion, interpolation across replenishment, reset behavior, continuous spline seams, closed branches and crossing clearance with separated segments and grazing opposing turns.
- For civilian deadlocks, verify both cars pass and retain their IDs after a ten-second mutual wait in both models at both rates. Check staggered passes for independent cycles and last-resort removal only after a passing car becomes trapped in a second sustained cycle.

- Host option regressions verify the single-phase Kowloon scenario, uncapped benchmark presentation, duration override and incompatible execution modes. Installed desktop controls verify that settings sweeps start with the speed gauge and minimap visible.

- Check projected mirror visibility, independent primary and reflected size culling, passenger doorway completion, and automatic focus-loss behavior in the respective host, planner, passenger and desktop fixtures.
- Check skipped, failed and completed mirror publication. Compare changing reflected pixels during parallel preparation with independent serial captures on both submission paths.
- Check F8 layout against cropped and near-plane glass, compact and portrait windows, the lesson or follow badge and a fully zoomed mirror. Verify that looking away releases the cab mirror space.
- Cover moving service buses and rail consists at both civilian rates and with both driver models. Check long-range leaders, oblique rail bodies, service replacement and rear incursions independently of the timing samples.
- Installed desktop controls verify scenery-before-player draw order and retained player geometry across subsequent frame construction. Planner checks cover cached primitive radii under changing world scale.
- The host streaming fixture compares reused static draw prefixes against independent frames across unchanged frames, camera region selection, complexity changes, dynamic suffix removal and streaming revisions. The planner fixture checks retained world bounds across camera and dynamic motion, newly enabled mirror and shadow work, copied frames, replacement stamps, layer filtering and planner reset.

- Verify cold-start and minimap preference defaults and serialization, new and legacy dimensions, rotated top-down markers, solid white arrows in both views, upright perspective badges, roof and route ordering, active trip changes in both views, speed sign fallback, arrival timing labels, and removal requests in the host and desktop control fixtures.
- Verify top-down minimap rejection of distant paths and retention of both strokes for paths crossing the entire map viewport. Check route rebinding on the same landscape, crossings at stretch boundaries and removal without replacing the road tile.
- Cover baked road invalidation and live markers, overlay order and rotated tile sampling, direct and indirect Vulkan dispatch, texture table rollover, decoded image read-ahead and failures, and cached view order across prefix and mirror changes. Verify planning counters, merged index ranges, retained order and split distance ties against a fresh plan after a camera shift.
- Verify advanced graphics defaults and preference round trips. Compare HDR, bloom, cascades, weather, SMAA, TAA and screen-space captures with Vanilla, including native UI pixels, frozen settings invalidation and exact restoration after disabling. Check near-cascade caster coverage and wet material response. Run both submission paths.
- Cover automatic sizing on resize, 1440p Auto parity with manual 75% for menus and HUD, sub-75% manual scales, profile validation, CLI precedence and pointer and keyboard scale changes. Verify Advanced Graphics opens by keyboard and pointer, keeps draft values when collapsed and exposes each control once. Check dropdown cancellation and pointer and keyboard choices, slider capture and release, and settings row and action reachability at compact and large sizes, including the Interface tab, Controls editor request and retained preference draft. Check original Doppler and anisotropic filtering preset imports, unique editable row origins, and playback duration with Doppler disabled. With ImGui enabled, `debug-view` exercises font atlas lifetime, mirror order, high-DPI resizing, interval wraparound and asynchronous timer pairing. Check indexed UI geometry errors in `render-plan` and scissors, alpha and atlas replacement on both Vulkan paths.
- The installed visual and road checks accept `--situation-dir` for a relocated situations folder within the read-only installation. Use a native executable for the host platform.
- Compare borrowed and independent scene builds across interpolated and authoritative traffic poses, including replenishment with interleaved cars and pedestrians. Exercise road animation, material and visibility changes, scripted images, lights and streamed region replacement.
- Cover missing or shortened animated ranges, changes of complexity, layer suppression and restoration within the same tick. Check exact sources, ordering and live images against independent frames, including night flares, local lights and parked shadow ownership.
- Compare retained traffic queries against a freshly rebuilt population on every tick for both driving models. Check service clearance, bends, overpasses and long vehicles as neighbours move across the grid.
- Verify a late obstruction after a clear preview minimum, a parallel near miss, and different indicator decisions on level and graded approaches to the same turn. Compare full traffic trajectory signatures for both update intervals.

- Asset and host regressions cover scenery bounds across hidden meshes, offset origins, unknown animation envelopes, reflected visibility, retained shadows and UK LED signal phase channels, map light influence, ICU400 script opacity and blind selection. Navigation regressions cover the lateral berth target for a long vehicle on a late lane change, short station links, and distinct terminal transfer geometry.

- Check Hanover full-to-legacy destination atlas conversion, front and rear panel coverage, alpha, shared cached images and native full-atlas passthrough. The optional host-test --kowloon-signs GAME_ROOT probe verifies actual installed 8P and 6 AI boards.
- Verify rear-only exit availability, accepted-transfer exit selection, Kowloon fare-point approach and middle-door alighting, legacy and modern AI depot/HOF roster parsing, and free-texture retention across sign material light states. The optional installed Kowloon journey verifies all five 8P calls with a 250 m scenery range.
- Verify rear-only handbrake interlock detection and authored rear-door opening and closure with a synthetic controller. Exercise the E400 KMB and E500 MMC Facelift rear-door parking interlocks through the optional installed 8P AUTO journey.
- Verify direct stop-brake gating, frame-derived parking permissions, rear-door release switches, timed opening and closing buttons at 25/50/60 Hz, and warning-bell closure. Build `vehicle-doors` and run `vehicle-doors GAME_ROOT --service-audit [filter]` for a read-only installed fleet sweep of stationary front opening, available exits and closure, with parking and neutral retries. Keep results in ignored build output.
- Verify Panini strength and squeeze preference round trips, forward/inverse mapping at 16:9, 21:9 and 32:9, frozen and FSR world resolve, native UI placement and exact Vanilla restoration.

- Verify independent 10 Hz audio script defaults, elapsed time integration, same-tick redraw suppression, optional near and signal transition promotion, player 25/60 Hz execution with 50 Hz native time and retained passenger requests, cadence preference serialization.
- Check both civilian models for worker determinism and saved journey continuity. Verify distant cruising-speed car spawns with longitudinal clearance, journal previews through version 17, installed manual/demo and AUTO seamless replay, and diagnostic severity and file filtering. Check scaled world captures, spatial edge smoothing, FSR 1 EASU and RCAS output, native UI placement, immutable anisotropic views, UI layout fit and anchored HUD growth. Cover adaptive following around bends, moving brake lights, reaction delays, signal queues and blocked exits at crossings. Exercise long waits behind external player bodies and at red signals in both models without retiring waiting cars.

- `steam_test.py` checks the optional Steam session app ID, shutdown lifecycle, flat initialization diagnostics and failure fallback with a synthetic library. On Windows, verify local and adjacent SDK discovery, explicit override precedence and Unicode library paths. Keep the synthetic library uninstrumented in tracing builds.

- Compare approaching audio profiles with direct registration, including exact PCM output, aliases, missing scripts, policy separation, shared files and early demand. Check seeded train variation, repeatability, 4–16 car bounds and matching collision counts alongside exact legacy formations. Verify rail read-ahead before train publication and compare retained rolling stock against fresh poses, materials, signs and live controls.

- Map asset audit regression covers monotonic phase and unique-reference progress, deduplicated paths, legacy and modern AI lists, human and driver lists, missing mesh, texture and terrain files, Chrono replacements, invalid OSC keywords and the standalone button layout. The host startup-menu fixture checks full-width wrapping and preservation of long missing paths. Run the isolated case with `ctest -R map-asset-audit`. Use `host-test --map-audit GAME_ROOT MAP_NAME` for read-only installed-map reports.

- Control-profile and devices fixtures verify OMSI DirectInput key conversion, modifier chords, duplicate reporting, native persistence, malformed entries and held-action release after modifier changes.

- Verify all nine enabled map performance defaults, explicit CLI opt-outs and restoration of saved opt-outs. Exercise terrain cache invalidation and truncation, extended tile preparation, exact scheduled clearance, moving hierarchy visibility and direct/indirect pixel equality across ordered, resident and compute submissions.

## Work Guidance

- Verify driving prompts with remapped, suppressed and modifier keys. Check the default overlay, all nine anchors, free dragging, ultrawide padding, mirror avoidance, templates, bars, draft cancellation and saved layout restoration. Compare installed native and remapped departure captures.


- Check FareGo page and status backlighting, paper and non-FareGo materials, and generated text under bright local lamps on both Vulkan paths.

- Keep METAR decoding, station choice, settings layout, cab motion, light and signal checks offline. Use `host-test --metar CODE` only for explicit live checks. Exercise the new-driver, METAR and General sheets in installed captures.

- Compare cached scripts, light layouts and published civilian clearance with independent evaluations. Exercise colliding variable names, callback erasure, changing lamp attachments, signal phases and population replacement.
- Compare linked numeric operands against explicit push and operate calls, including signed zero, full stack tails, linked branches and an instruction budget expiring between operations.
- Check caster publication, ordering, cancellation and error recovery against a synchronous plan. Exercise uneven visible intervals and a partial final chunk in main and mirror plans. Check GPU geometry retirement and compaction with a surviving prefix, including on the direct path.

- Run native Linux and Windows presets. Include the Linux headless sanitizer preset in CI, with sanitizer errors treated as test failures. Skip only unavailable platform-specific fixtures and record the missing capability.

## Verification

- Check lane picking and turn toggles on generated crossings, report navigation, per-direction closures, speed and priority, undo, automatic reset, replay, seam repair, graph rebuilds and the bake guard. Exercise drawing a turn over a deck, unsupported and duplicate rejection, single-step undo and connectivity in the baked copy.
- Exercise endpoint elevation and curvature previews, cancellation, generated T and four-way traffic connectivity, shared-edge levelling, duplicate preview and reversible scenery hides. Verify project reload, export and source preservation.
- Check road placement and reshape, lane snapping, explicit join rejection, undo, OBMap reload, source preservation and the traffic graph after baking into a disposable map folder.
- Exercise Unicode scenery search, preview, selection, journal reload and texture search. Check recursive folders, both scrollbars, usage counts after project edits and road prop replay without paths or collision. Verify adjacent geometry is translated and only becomes selectable on its own tile. Cover Ctrl-click previews, negative and diagonal tile selection, brush suppression, single-step creation, reselection, undo and redo.
- Exercise the startup Map editor action by pointer at multiple sizes and by keyboard after changing maps in the host fixture.

- Check first-use photo directory creation and reuse, camera mode exposure, shifted frusta, focus, collision, fractional wheel input, drag capture and release, scene zoom and view restoration. Exercise depth and velocity blur in both display paths. An optional third path on `controls-verify GAME TEMPORARY-SAVE CAMERA-PREVIEW.png` captures the installed camera panel and checks 1080p, 1440p and 4K readback plus preview restoration under a hidden desktop window. Check player driver detail at near and far distances, persistent visibility and the local camera override.

- On Windows, `platform` exercises brief and persistent reader locks, revalidation failures, temporary file cleanup and preservation of the previous file.

- Exercise width and height in the overlay editor, saved layouts and legacy profiles. Compare rectangular map samples with the corresponding crop of a rotated square in both display paths. Check live road fallback beyond the baked tile in installed controls.
- Cover overlay dragging, snapping, resizing, paging, undo and redo, UTF-8 template editing, optional style fields and draft cancellation in `hud-editor`. Exercise native pointer and keyboard dispatch in installed controls.

- On basic SDL_ttf compare right-aligned `Top right` and `op right` suffix pixels across font sizes in both display paths. Pass a second PNG path after the normal display-test capture path to review the UI type samples.

- Test free camera speed persistence, normalized travel, boost and view restoration. Installed controls cover remapped toggles, conflicting shortcuts and the paused overlay. Check that excluded keyboard controls leave physical pedals available.

- Keep the host placement check for ground paint, elevated copies, non-flat props and lighting opt-outs. Both display paths compare white scenery paint against asphalt under a baked lamp.

- `ctest --preset desktop --output-on-failure`
- `ctest --preset windows-clang-desktop --output-on-failure` and `ctest --preset windows-clang-headless --output-on-failure`
- `ctest --test-dir build/trace-desktop -R function-trace --output-on-failure` when configured with `OPENBUS_ENABLE_TRACING=ON`

## Child DOX Index

- [quality/AGENTS.md](quality/AGENTS.md) covers Scenario data, visual comparisons, stress runs and mutation checks.
