# Visual parity plan and evidence

The target is the presentation of the installed Windows application, release 2.3.004. The Linux program must produce the view from its own scene, material and interface code. The review compares a particular view and state at a time. Passing a route, finding a mesh or opening a dialog by itself says little about what the driver sees.

## Scope and stopping point

This review ends after three checks. A failed check gets a reproducible example and a status in this document. It does not silently start another round of work.

1. Correct waiting positions on London. Verify the stop and pavement side against the map's passenger objects, including neighbouring tiles. Recheck a right-hand traffic map, the door transition and a stop without waiting markers.
2. Verify the reported Grundorf road edges and D92 rear panel, then record the existing startup, pause, lighting and cab comparisons. Keep each assessment tied to its camera, test or original client crop.
3. Run the native test suite and the read-only installation check. Rebuild the manual and source archive. Stop and report the results, the limits of the evidence and any unresolved defects.

## Remaining work after this review

Select **one** item for a subsequent pass. Close that item when its named views pass or a specific unavailable input is documented. The list is finite. It excludes new simulation features and engine migration.

| Order | Scope | Evidence needed to close |
|---|---|---|
| 1 | Street geometry | Compare the missing raised Grundorf shelter platform and the documented add-on road exceptions in [road checks](roads.md) against matched original views. Check the kerb and tyre contacts from both ends. Keep the base-map junction suite green. |
| 2 | Vehicle and cab | Repeat the five [Berlin cab regions](vehicle.md#saved-cab-verification) at the saved time. Check warning lamps, gauges and droplets separately. List any unavailable models with the exact surfaces they affect. Repeat the D92 body and mirror checks before accepting changes. |
| 3 | Lighting | Repeat the [lighting comparisons](lighting.md) with the same exposure and client crop. Compare near pavement, distant fog and cloud placement independently. Check night and wet daylight before changing shared constants. |
| 4 | Interface | Review the remaining service chooser, timetable and destination dialogs, the supported settings tabs and optional driving aids against the corresponding original forms. Check keyboard, pointer, resizing and text clipping at the minimum and reference sizes. Record functionality that is unavailable in the Linux host. |
| 5 | Final review | Run the fixed camera and interaction cases together from a clean build. Separate comparisons with a Windows reference, native regression checks and cases without usable source material. Overall visual parity remains unverified while any required view is missing. |

## Evidence by area

| Priority | Area | Evidence required for acceptance | Current finding |
|---|---|---|---|
| 1 | Grundorf road edges | Inspect each junction mouth and its approach, check the mesh at both boundaries, and render representative paved and concrete joins at several angles. | Reproduced vertical faces through the carriageway. The new clipping test covers 36 Grundorf and 722 Berlin approaches. See [road checks](roads.md). |
| 1 | London waiting passengers | Check foot and seat coordinates, curb side and uniqueness at both route 201 starts. | The [London check](waiting.md) matched all 31 visible people. One used a neighbouring tile. The reference is the map data. |
| 1 | D92 rear body | Check rear, quarter and side views at multiple distances. The road must stay behind solid bodywork. The lamps and type markings must be attached. Keep actual glazing transparent. | Reproduced holes in the back of vehicle 3899. Fixed the later terrain overlap and a second bleed from the far glass. |
| 2 | Draw order | Compare the order of terrain, overlay materials, kerbs, opaque bodywork, decals, glass and additive lights. Check the main and mirror passes. | The original priority slots and the per-instance ordering of materials have been traced. Additional checks cover depth writes and mirrors. |
| 2 | Startup interface | Match the original split layout, dimensions, data, control states, palette, portrait and selected map preview at the reference size. Check resizing, input and long labels. | The Linux chooser uses the original split arrangement and loads the selected map preview at runtime. The map-only mode still requires a drivable vehicle on Linux. |
| 2 | Driving view | Compare the default amount of information, placement of temporary messages and menus, cab framing, gauges and passenger views. | The default driving view includes the overlay. F8 hides it on the native keyboard. ESC presents the five original choices. Compare the cab separately. |
| 3 | Dialogs | Check the original form sizes, control grouping, focus, button feedback, contrast and text metrics. Prioritize the windows reached during a normal drive. | Use the recovered component metadata, event handlers and any corresponding captures. |
| 3 | Light and atmosphere | Compare the same date, time, weather and exposure. Check night pavement, lamp falloff, windscreen droplets, fog, vehicle lights and sky. | Original nighttime Grundorf and rainy Berlin references are available. |
| 4 | Regression coverage | Run CPU, graphics, interaction and read-only installation checks from a stable source build. Record differences, unresolved references and precise reproduction commands. | The verification sections below track evidence individually. |

New simulation features and a change of rendering engine are outside this pass. Diagnostic camera arguments exist to reproduce a view at a known position.

## Reference handling

The originals are local material from the existing installation. The images stay in the private test directory, outside the source package. No screenshot belongs in the running user interface. In particular, the selected map, its description, the driver and current selections must reflect the local files and current input.

| Local evidence | Purpose | Limitation |
|---|---|---|
| `build/lab/gl-grundorf/menu.png` | Start screen reference, 950 × 730 | Map and time reflect the Windows state when captured. |
| `build/lab/test.png` | Pause client, 420 × 496 | The original has no pointer highlight in this frame. Test hover and pressed states separately. |
| `build/lab/gl-grundorf/scene-14.png` | Night lighting and road surfaces | Includes the Windows window frame. Compare the client area only. |
| `build/lab/gl-cab/cab.png` | Rainy driver view, Berlin, Linie 5 | This bus is an SD84. Its dash cannot serve as a D92 reference. |
| User rear-view crop | Missing MAN panels and floating tail lights | Lens and eye position are approximate. Compare visible surfaces and silhouettes. |
| User road crop | Vertical grey fragments crossing an asphalt to concrete join | The exact object ID is unknown. Check the whole class of junctions. |
| [Form explorer](../recovered/forms.html) and [form review](forms.md) | Original layout, captions, runtime events and class mapping | Dynamic components require tracing the handler or initializer in addition to reading the form stream. |

Match the camera, content revision, weather, traffic seed, service time, draw distance and aspect ratio before attributing a difference to shading. Treat a missing model or generated junction as a separate finding. Report measurements on the reference region. A large match in the sky or a solid color must never hide a missing vehicle panel.

## Reproducing a view

The Linux executable accepts `--look-at SPACE X Y Z TX TY TZ FOV` for comparisons. The first triple is the eye, the second is the target. The last number is the vertical field of view in degrees. The two points must be distinct. The lens range is 5 through 130 degrees. The viewport supplies the aspect ratio. Choose one of `--camera` and `--look-at`.

| Space | Coordinate basis |
|---|---|
| `bus` | Vehicle-local metres, with positive X to the right, Y up and Z forward. The eye and target follow the vehicle transform. |
| `world` | Scene metres relative to the starting tile origin. |
| `tile TX TZ` | Map tile X and Z precede the six coordinates. The tile origin is added to both points. The camera does not change the set of streamed tiles. Place the bus near the target. |

For example, run from the project directory after building. Each destination is in a directory outside the installed content.

```sh
mkdir -p build/parity
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
export OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true

./omsi-linux --hidden --no-audio --no-ui --no-traffic --frames 25 \
  --size 1070x516 --look-at bus 0 1.25 -10 0 1 -5 22 \
  --capture build/parity/rear.png

./omsi-linux --hidden --no-audio --no-ui --no-traffic --frames 1 \
  --spawn 3 --range 350 --size 1260x448 \
  --look-at tile 0 -1 248.3 2.4 97.2 249.59 0.1 91.8 34 \
  --capture build/parity/kerb.png
```

Use **F6** for normal free movement after a fixed view. The diagnostic lens has no effect on the position of the bus or on the recorded controls. The [scene report](inspector.md) helps relate missing geometry to an object, tile or render pass.

## How to evaluate a change

1. Keep the original evidence and the failing native view separate. Write down the full native command and the binary revision or checksum.
2. Identify the failing geometry, state or control. Check the source values and the native interpretation. Use the corresponding Ghidra listing for behavior that depends on processing order.
3. Fix the general rule. Recheck a neighboring view where the original behavior was already correct. A per-object patch or a change to the camera can conceal the defect.
4. Test a minimal fixture without requiring installed game data. For an image defect, also test an actual rendered view when matching local content is available. Use diagnostic masks only for isolating the cause.
5. Keep limitations visible. Label a view as unverified if its original reference or content cannot be matched. Preserve the installation inventory before and after native tests.

## Interpreting the two screenshot reports

Both reported artifacts can show the material underneath a surface. They have different causes. These checks use the ordinary native build with a locked comparison camera. The user screenshots serve as visual evidence. They are not interchangeable with the two native measurements.

### Concrete road beside Einsteindorf Krankenhaus

The road in the second command above is next to the Krankenhaus approach on tile `0 -1`. The original report does not identify the junction by number. At this matching join, a set of vertical junction walls crossed the lane. In a 1260 × 448 frame their projected line runs from roughly (180, 201) to (1200, 298). The [road view test](../tests/world/road_views.py) compares the green channel of the concrete, the asphalt and the narrow strip in between. The outside kerbs are intentionally excluded. A dark block must be present for a substantial part of the column. A view with no concrete-to-asphalt change will fail even if the dark blocks disappear.

The pre-repair native binary gave 284 affected columns in 800. The repaired geometry gave zero in the same view. On the separate Berlin comparison the test hides the ground to expose holes between two lanes. The previous view showed 11,816 sky-like pixels out of 60,800. The first repaired view gave two. The [geometry audit](roads.md) is the broader check for approaches that a pair of frames cannot show.

### MAN D92, rear of fleet number 3899

The center and right sections of the rear were partly missing. The material for this panel skips writing to the depth buffer. The material still paints the panel and must still respect geometry in front of it. Hiding roads left the error intact. Hiding terrain filled the large holes. Altering the relative order of the terrain and vehicle passes filled the panel without removing the ground. A fainter mark remained under the rear window. The glass at the far end of the bus was still blended over the painted rear. The second check concerns the authored order of the vehicle materials, including glazing.

Recheck the number, type badge, vents, handles and all four lower lamp housings at the normal exposure. A single average channel value over the entire rear can pass even if the number or a lamp is missing. Zoom out and turn toward each rear corner. Recheck from the driver seat so a solution that obscures the windows is rejected as well.

## Running the visual report

Use the normal desktop build, Python 3 and Pillow. Set `OPENBUS_DIR` to the existing data root as in [validation](validation.md). The script starts the native executable with offscreen software Vulkan and isolated home and state directories. It reads local content and saves its comparisons outside the installation. The Grundorf and Berlin-Spandau views use the supplied base content. The London cases run when `maps/London/TTData/201.ttl` is present.

```sh
python3 tests/app/visual.py --game-dir "$OPENBUS_DIR" --build build \
  --output build/parity/review
```

The result is a local `index.html` and `visual.json` beside the PNGs. The report links to any supplied original images by relative path. Keep those directories in place. When the private captures described above and earlier Linux snapshots are present, include them in the same run.

```sh
python3 tests/app/visual.py --game-dir "$OPENBUS_DIR" --build build \
  --output build/parity/review --reference build/lab --before build/parity/previous
python3 tests/vehicle/cab_parity.py build/omsi-native "$OPENBUS_DIR" \
  --reference build/lab/gl-cab/cab.png
```

The [visual runner](../tests/app/visual.py) records the executable digest and command arguments. It rejects a binary replacement during a run. Earlier Linux snapshots use the same name and resolution as each new image. For the [London stops](waiting.md) include the corresponding `herne.json` and `streatham.json` scene reports beside the earlier PNGs for the old coordinate measurements. The separately installed [road test](../tests/world/road_views.py) runs as part of this review. Both road cases use a fixed camera. For the high D92 crop use `--look-at bus 0 2.35 -10 0 1.03 -5.8 19 --frames 25 --size 1070x516 --no-ui --no-traffic`.

## Results of this pass

The local report contains 20 views with London installed. Eleven have defect-specific pass criteria. The other nine remain marked for visual review. The two D92 center samples rose from 0.323 and 0.014 painted coverage to 1.000 at each angle. The test checks lamp color, markings and the surrounding panel separately. The default driving frame and its `--no-ui` counterpart were identical at tick 80. The five-button pause client was 98.334 percent identical to the reference.

| Original comparison | Client | Mean absolute RGB error per channel, out of 255 | Remaining differences |
|---|---|---|---|
| Start | 950 × 730 | 4.311 | Text rasterization, version label and state-dependent choices |
| Pause | 420 × 496 | 0.476 | Button text and small edge differences |
| Grundorf night | 946 × 672 | 2.194 | Distant fog, clouds, absent or approximate scenery |
| Berlin SD84 cab | 946 × 672 | 8.118 | Rain distribution, lighting, gauge readings and unreadable vehicle parts |

The original split start screen, pause form and clock are implemented in [start_screen.cpp](../native/app/start_screen.cpp), [interface.cpp](../native/app/interface.cpp) and [daytime.cpp](../native/app/daytime.cpp). The lower-right [command grid](actions.md) uses the installed icon list where available. The [settings form](preferences.md) groups the supported controls in four tabs. A fresh start still needs a vehicle and uses the native service chooser. The number of implemented actions, access to a referenced asset and a pixel measurement each answer a different question. These results do not certify full visual parity.
