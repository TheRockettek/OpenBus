# Road joins and visual checks

A short row of dark rectangles used to appear across the road where a concrete spline met the asphalt junction near Einsteindorf Krankenhaus. The native mesh contained vertical triangles across the lane. A separate gap at Nervenklinik in Berlin exposed the ground between a bus bay and the adjacent lane. Both defects occurred between the usual wheel samples.

The checks below cover three distinct boundaries. A **mouth** is the cross-section where a spline meets a generated junction. A **direct join** is the end of one visible road spline meeting the start of the next. A **bay** can have a continuous paved surface between parallel traffic paths even when neither path runs along its centre.

## Run the checks

Run from the project root. The first command group needs the C++ toolchain and the [ordinary build dependencies](../README.md). The synthetic tests use temporary fixtures. Only the last command in this group reads installed map data. The verifier reads map and configuration files without starting the simulator, opening any model mesh or creating a save.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build-roads -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DOPENBUS_BUILD_DESKTOP=OFF
cmake --build build-roads -j 2 --target world-test world-verify
ctest --test-dir build-roads -R '^world$' --output-on-failure
build-roads/native/world/world-verify "$OPENBUS_DIR" Grundorf Berlin-Spandau
```

The optional picture checks need the desktop build, Python 3 with Pillow, the offscreen SDL driver and a software Vulkan driver. They also need both maps and the supplied `Linie 5.osn` situation. Use an output folder outside the game. Separate build directories keep a headless binary from being mistaken for a desktop host.

```sh
cmake -S . -B build-views -DCMAKE_BUILD_TYPE=Release -DOPENBUS_BUILD_DESKTOP=ON
cmake --build build-views -j 2 --target omsi-native
python3 tests/world/road_views.py --game-dir "$OPENBUS_DIR" --build build-views \
    --output build-views/road-checks
```

[The picture test](../tests/world/road_views.py) checks for an ELF host, requests the offscreen and dummy audio drivers, disables the Mesa shader cache, redirects state into a temporary working directory and renders one frame per view. It writes `grundorf-4176.png`, `berlin-linie5-road.png` and `road-checks.json`. The report maps filenames to measurements and a `pass` flag. Exit status 1 indicates a failed check or capture. A failed image check still leaves both images and the measurements available for review. This test does not need a reference PNG or a running copy of the original program.

## Results on the supplied base maps

The same geometry checks were run against the earlier and corrected junction builders. The picture figures compare renders of the Linux builds using llvmpipe. They measure these two defects. They do not establish a frame-by-frame match to the original simulator.

| Check | Earlier build | Corrected build |
| --- | ---: | ---: |
| Grundorf mouths with a wall well inside the carriageway | 36 of 36 | 0 of 36 |
| Grundorf transverse triangles at least 0.42 m inside each side | 2,309 | 0 |
| Berlin-Spandau mouths with a wall well inside the carriageway | 722 of 722 | 0 of 722 |
| Berlin-Spandau transverse triangles at least 0.42 m inside each side | 44,334 | 0 |
| Dark columns in the Grundorf close-up | 284 of 800 | 0 of 800 |
| Longest continuous run of dark columns | 73 px | 0 px |
| Sky-like pixels in the Berlin bay with terrain hidden | 11,816 of 60,800 | 0 of 60,800 |
| Longest continuous run of bright pixels in one row | 109 px | 0 px |
| Largest right kerb offset against seven original Berlin landmarks | 24 px | 2 px |

The stronger installed gate includes the full lane width. It found zero transverse triangles across either map's carriageways, including the two 0.42 m edge bands. The largest uncovered interval measured along a generated mouth was below 0.03 mm on both maps. The maximum separation across 22 directly linked Grundorf spline pairs was about 0.068 mm. All 4,184 Grundorf and 122,518 Berlin vehicle-path midpoint samples had road contact with no discrepancies above 20 cm. All 207 additional samples across the Nervenklinik bay were within 1 cm of the intended surface.

## The Grundorf junction

The relevant surface is object 4176, `Einm_See_Paewesiner.sco` on tile (0, −1). Its southern opening meets spline 4182 near X 249.591, Y 0.100, Z 92.177 in tile coordinates. The 8 m road extends 4 m either side of centre. Each footway continues another 3 m and sits at Y 0.250. The transition between dark asphalt and lighter concrete belongs there. A wall extending across that transition does not.

To inspect the close-up independently, use the same pose as the test. The spawn controls which tiles are loaded. The camera uses coordinates relative to the specified tile. Moving the camera alone while spawning far away can give a view of an unloaded region.

```sh
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
export OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true
build-views/omsi-native --game-dir "$OPENBUS_DIR" --map Grundorf --spawn 3 \
    --range 350 --frames 1 --no-ui --no-traffic --no-audio --hidden --size 1260x448 \
    --look-at tile 0 -1 248.3 2.4 97.2 249.59 0.1 91.8 34 \
    --capture build-views/grundorf-4176.png
```

### Why the rectangles appeared

[The junction builder](../native/world/junction.cpp) uses signed distances to approximate the road and pedestrian footprints. The road occupies samples at or above zero in the road field. The raised walk occupies the part of its own footprint left over after cutting away the road. At the side of the road, two vertical triangles close the 0.15 m difference in height.

Previously the builder limited both distances by the same inward distance at the spline end. A triangle crossing this end could produce two almost coincident zero crossings. A pavement sliver with negligible top area still had a long edge. Extruding that edge by 0.15 m created a visible vertical face. Adjacent slivers could face opposite ways, so a driver saw disconnected rectangles. Wheel tests could pass because nearly vertical triangles are excluded from the [surface index](world.md#query-contract).

### How clipping works now

1. Take a horizontal unit vector `d` pointing out of the junction. At a sample with horizontal offset `v` from the mouth, inward distance is `−dot(v,d)`. Lateral position is `v.x × d.z − v.z × d.x`. Road and pavement widths come from the referenced spline's vehicle paths and height profiles.
2. Continue the cross-section a short distance beyond the intended end so the grid brackets the boundary. The extension is three grid intervals capped at 4.5 m. It lies inside the six-metre trim region. Mark the end plane independently of both lateral fields. A cell can touch the boundary up to one diagonal away. Limit the interpolation border to that diagonal, capped at 4.5 m. Keep the side restriction local to avoid cutting a neighbouring carriageway.
3. Clip each grid triangle to the retained side of the mouth. Two perpendicular openings can meet at a corner. Clip them separately so interpolating a single minimum cannot cut a diagonal across both footways. Where opposing helpers cover the same cell, retain their combined local limit.
4. At a new point on the cut, evaluate the lateral road and walk limits directly. A shared corner retains the wider available coverage. A compatible supporting height can snap to the port within 0.18 m. Other decks keep their own elevation.
5. Split the trimmed polygon into road and remaining raised pavement. Each vertex records which opening edges contain it. A new interpolated vertex inherits only the edges shared by its parents. An edge lying on an opening remains open. The two side kerbs continue to meet the connecting spline.
6. Send the upper faces to the contact index and the complete triangle lists to the renderer. The solution applies before the graphics backend receives vertex and index buffers. It requires no depth bias or per-map rendering exception.

The clipper can receive up to three relevant opening planes from a triangle's three corners. Two further cuts split the road and walk. A cut of an n-vertex polygon retains the accepted vertices and adds two intersections per rejected run. The worst case, alternating signs, gives at most `floor(3n/2)` vertices. The fixed temporary capacity covers the successive bounds 3, 4, 6, 9, 13 and 19.

### What the tests measure

[The geometry helper](../tests/world/join_checks.hpp) examines only the indices added for the current junction. An existing road under the opening cannot hide a missing top edge. It projects surface edges onto the lateral axis when both endpoints lie within 1 mm of the plane. It groups them by expected height with a 25 mm vertical tolerance, merges the intervals and reports the largest uncovered stretch across the carriageway or either footway.

A wall candidate is nearly vertical, faces along the outward axis in either direction and has its centroid within 1 mm of the mouth plane, within 0.30 m vertically of the deck and within the declared carriageway. The interior count excludes 0.42 m at each side to distinguish the defect from a legitimate kerb near a corner. Both counts are reported. [The installed test](../tests/world/installed.cpp) fails the two base maps on any wall, a gap above 1 mm, a missing lane midpoint or a lane midpoint differing by over 20 cm.

[The synthetic cases](../tests/world/world.cpp) add oblique approaches, a sloping road, a coarser long-object grid, asymmetric widths, negative coordinates and three touching openings. They require the left and right kerbs to survive. Points just inside the opening must have the intended road or walk height and points beyond the isolated opening must be uncovered.

The close-up test follows the projected seam at `y = round(184 + 0.095x)` for 800 columns beginning at x 260. It compares green-channel medians on the lighter and darker surfaces, requiring a separation of at least 25 levels. A column counts as obstructed if at least eight of twelve samples just above the join fall more than ten levels below the asphalt median for that column. Six consecutive dark columns or twelve in total fail the check. The reference contrast check rejects a blank capture.

## Direct spline joins

The local Grundorf base layout contains 41 visible road splines and four additional invisible traffic guides. Of the visible stretches, 22 have a direct successor that is also a visible road. Others can meet a junction or end at the edge of the road network.

The installed test generates each visible road strip separately via [the spline builder](../native/world/splines.cpp). It collects the emitted vertices in each square end plane, transforms them to a shared map origin and compares each end against its linked successor in both directions. Both levels of a kerb count. The largest nearest-vertex separation must be at most 1 mm. This comparison assumes matching square cross-sections and applies to the supplied Grundorf roads. An intentionally skewed transition on a different map needs its own profile comparison.

Representative views include the asphalt to cobble transition between 25 and 26, the uphill link between 27 and 29 across a tile boundary, and the concrete bend from 4181 to 4182. These commands use the offscreen environment above.

```sh
build-views/omsi-native --game-dir "$OPENBUS_DIR" --map Grundorf --time 12:00 \
    --place 1 1 190.32324 254.00436 17.08844 --range 220 \
    --look-at tile 1 1 189.693 3.7 245.82862 190.99234 0.12 253.79867 42 \
    --hidden --frames 1 --no-ui --no-traffic --no-audio --hide player,contacts \
    --size 760x430 --capture build-views/curve-25-26.png
build-views/omsi-native --game-dir "$OPENBUS_DIR" --map Grundorf --time 12:00 \
    --place 1 2 194.68536 13.56409 359.89972 --range 220 \
    --look-at tile 1 2 196.49936 5.2 5.56725 195.38536 1.62 13.56531 42 \
    --hidden --frames 1 --no-ui --no-traffic --no-audio --hide player,contacts \
    --size 760x430 --capture build-views/grade-27-29.png
```

## The Nervenklinik stop bay

The saved Berlin situation `Linie 5.osn` places an SD84 facing a long bus bay. Hiding terrain made the irregular grass strip turn into visible sky. The hole was in the asphalt mesh. The corresponding rainy reference view has a continuous paved surface there.

Object 3211118, `Extra_Loop_Nerv.sco` on tile (2394, 11288), contains parallel paths near local Z −6.906 m and −1.5 m. Each 2.5 m lane has a swept radius of 2.05 m. Their centres are about 5.406 m apart, leaving roughly 1.306 m uncovered. Sampling an oblique strip at the grid interval of this long object produced a zigzag.

`Field::join_strips` tracks the nearest one-way lane passing on each side of an uncovered sample. It accounts for the direction flag and accepts projections onto the actual segment. Round caps beyond a segment cannot supply evidence. It joins only matching traffic directions with a unit tangent dot product above 0.96, an elevation difference below 0.12 m and a positive uncovered width below 1.5 m. The height interpolates between the swept edges. Existing pedestrian coverage, opposing traffic, two-way guides and wider separations do not produce this asphalt connection. These geometric limits are estimates for the fallback. An unmarked narrow separator can still be ambiguous.

The stop-side pedestrian path runs near Z −10.58 m. The nominal road sweep put the kerb near Z −8.956 m, leaving too little pavement. In the rainy reference view the kerb instead tracks the midpoint of the two path centres, near Z −8.745 m. For compatible parallel paths with a gap, the builder can move the edge inward by up to 0.30 m of the extra lane allowance. It never widens the road towards a distant walk. At each sample the signed distance to the midpoint is half the pedestrian distance minus half the vehicle distance. Evaluating this limit on both sides of the crossing gives one straight interpolated kerb on an oblique grid.

The installed test samples three lines at object-local Z −4.65, −4.20 and −3.75, every metre from X 42 through 110 inclusive. The transformed height must match the 0.10 m road level within 1 cm. Another 64 pairs at Z −8.66 and −8.83 test both sides of the kerb. Each pair must report the lane and the 0.15 m higher pavement respectively. Synthetic cases also cover a reversed path declaration, different lane heights, an existing pedestrian refuge, wider gaps and the end of the shorter path.

```sh
build-views/omsi-native --game-dir "$OPENBUS_DIR" --situation 'Linie 5.osn' \
    --camera cab --range 350 --frames 1 --hidden --size 946x672 \
    --no-audio --no-traffic --no-ui --hide terrain,player \
    --capture build-views/berlin-linie5-road.png
```

The picture test samples 320 × 190 pixels beginning at (110, 300). The brightness cutoff is midway between the median green levels of the overcast sky and a solid part of the road. Those controls must differ by at least 25 levels. The run fails if 0.5% or more of the road region is bright or if twelve successive pixels in a row are bright. Occasional rain streaks are expected. Remove `--hide terrain,player` to inspect the ordinary driver view.

The final measurement follows the top of the right kerb at seven rows. The reference uses the 946 × 672 client area, with the title bar and frame excluded. In each row, a diagonal median follows the edge for eleven pixels to suppress rain. The first three consecutive pixels at least 80% of the way from lane brightness to pavement brightness identify the walk. A measurement needs at least five levels of contrast. All seven measurements must lie within six pixels of the reference. This allows a small variation in filtering while rejecting the earlier widening towards the driver.

| Image row Y | 260 | 285 | 310 | 335 | 360 | 385 | 410 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Original client X | 519 | 543 | 567 | 591 | 615 | 639 | 662 |
| Earlier Linux X | 525 | 552 | 579 | 606 | 633 | 659 | 686 |
| Corrected Linux X | 519 | 543 | 567 | 592 | 616 | 640 | 664 |

## Grundorf night reference

The overview is useful for checking the curved approach and terrain boundaries at a greater distance. This view uses the supplied Grundorf weather file and the default entry. Keep the same client area as the rainy driver view.

```sh
build-views/omsi-native --game-dir "$OPENBUS_DIR" --map Grundorf \
    --date 1992-03-16 --time 21:33 --user-weather "$OPENBUS_DIR/maps/Grundorf/laststn.osn.owt" \
    --range 350 --hidden --frames 1 --size 946x672 --no-ui --no-traffic --no-audio \
    --hide player,contacts --look-at tile 1 2 174.792030 21.851536 195.536571 \
    192.624335 9.000002 149.425743 45 --capture build-views/grundorf-night.png
```

In the local comparison, the left and right edges of the grassy island at image rows 315, 320, 325, 330 and 335 stayed within about five pixels of the reference. This was a visual alignment check using local blue-minus-red contrast across the grass and cobbles. The tree trunk, lamp poles and changing illumination make the boundary less distinct elsewhere. The night comparison is advisory and is separate from the two automated picture gates.

## Scope of the measurements

The window, camera, visibility switches, weather and content versions matter for pixel comparisons. The test tolerates small differences in sampling. Different scenery or vehicle modifications can move the targets. The geometry test does not need the rendering stack and is the most useful first diagnostic when a new backend changes the image.

The verifier deliberately generates fallback surfaces even where a live scene could use an authored mesh. Add-on maps can use overlapping helpers, unusual cross-sections or unrelated paths. The optional survey on the local X10 Berlin and BRT Berlin layouts found no transverse wall triangles in 1,207 and 1,225 mouths respectively. Two X10 and five BRT approaches still had road intervals exceeding the 1 mm threshold. London had two transverse triangles near the lane edge and numerous unmatched profiles. A map with no eligible helper openings gives no evidence about this check. The stricter base-map assertions do not apply to those add-on layouts.

Generated pavement edges can still differ in material, exact outline and markings from an authored intersection. In the Grundorf night view, the painted cobbled yard and grassy island are terrain. The raised platform by the shelter is a separate object, 8784 on tile (1, 2). Its configuration supplies a mesh reference and no lane or profile dimensions. The native view used for this comparison lacked that platform. The junction algorithm has no measured outline from which to derive it. These differences remain outside the two corrected road defects.
