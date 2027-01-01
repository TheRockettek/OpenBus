# Native human pose inspector

`omsi-human` is a standalone Linux inspector for ordinary local `Humans/**/*.hum` definitions. It reads the same joint geometry, meshes, material bindings, skins and texture variants as the native asset loader. Use it to fit seated riders, examine a walk cycle, test a reach or compare shader output against CPU skinning. The desktop view adds an orbit camera, a left/right skeleton overlay and a five-tab editor. The same pose math, content audit and palette output work without SDL or a GPU.

The [passenger simulation](passengers.md) decides where a rider is and what the rider is doing. This tool previews the pose of **one** actor in local space. The driving session uses the same joint palette through a [live pose cache](#live-pose-cache). Editing or saving a posture here leaves that session and the installation unchanged.

## Start the inspector

Use the existing project build directory or configure a separate one. The desktop build uses the project's selected `omsi_graphics` backend. The CPU build needs the normal non-desktop project dependencies.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
cmake -S . -B build/actors -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_BUILD_DESKTOP=ON -DBUILD_TESTING=ON -DOPENBUS_TEST_GAME_DIR="$OPENBUS_DIR"
cmake --build build/actors --target omsi-human actors-test actors-installed actors-live -j2
build/actors/omsi-human --list
build/actors/omsi-human --human aXYZ/man01.hum --activity walk --play
```

For a CPU-only machine use `-DOPENBUS_BUILD_DESKTOP=OFF` at configure time. The executable is still called `omsi-human` and installs in the same binary directory. On a desktop build use `--headless` to evaluate one pose without opening a window.

```sh
build/actors/omsi-human --controls
build/actors/omsi-human --headless --activity sit --seat .46 --room 1.6 --palette
build/actors/omsi-human --headless --activity walk --phase .35 --play --frames 8 \
  --right --reach --look --target .17 1.27 .33 --palette
```

`--game-dir DIR` overrides `OPENBUS_DIR`. If neither is set the default Steam path above is used. `--controls` needs no installation. `--list` enumerates regular, non-symlink `.hum` files under `Humans` in path order. `--human` accepts a listed file, the corresponding path under `Humans` or its resolved path. The default actor is `aXYZ/man01.hum` if present, otherwise the first listed definition. Choosing an unavailable actor directly returns an error. The previous/next controls can skip unavailable actors and show the last skipped filename.

### Desktop controls

| Input | Effect |
|---|---|
| Left drag on the stage, mouse wheel | Orbit around the pose and zoom between 0.5× and 3.5×. Dragging a slider acts on its own axis. |
| Home | Return to 18° yaw, 6° pitch and 1× zoom. |
| Left and right arrows | Load the previous or next available actor with the current pose and detail ratio. Reset the livery to base. |
| D, L | Switch near/far detail, cycle the actor's liveries. Skin zero uses the original materials. |
| B, H | Toggle the skeleton or the entire interface. They are independent. |
| 1, 2, 3 | Select Stay, Walk or Sit and return the manual blend to zero. The 2 key also starts playback. |
| Space | Play or pause. Dragging Walk cycle pauses and sets the exact phase. |
| Tab | Cycle Motion, Body, Arms, Legs and Hands. The initial page is `--tab 0` through `--tab 4`. |
| C | Copy the visible pose into the manual controls, free all 11 pairs, pause and open Body. |
| R | Zero angles 1 through 29 and height offset, preserve 32, pause and show the manual pose. |
| Esc or close | Finish and report the final pose. `--save-pose` writes here. |

**To edit a walking arm**, start Walk, pause at the desired point and press C. Choose Arms. Change the left elbow, then enable Sync beside the right elbow to copy the left angle. Free separates this pair. At 100% manual, the result is the edited posture. Reduce Manual blend to mix in the current activity. The panel lists the stored manual angles even when they contribute only part of the displayed pose. Directly editing a slider at zero blend switches to full manual, so capture first to retain the rest of the current posture.

**To test reaching**, select Motion and an activity at zero manual blend. Choose a hand and enable Arm IK. Enabling Arm IK or Head IK in the panel with an untouched floor-level target starts near that shoulder. Set X, Y and Z in the panel. Look for the indicated fingertip error. Head IK follows the same point. Umbrella puts a procedural prop in the other hand. A target outside arm travel will leave a residual error. The hand can pass through the body or a prop because this diagnostic solver has no body collision model.

### Reproducible frames

```sh
SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1 \
  build/actors/omsi-human --hidden --activity sit --seat .45 --umbrella \
  --right --look --reach --target .2 1.08 .53 --size 1280 800 \
  --capture build/actors/seat.png
```

This example uses the SDL desktop build and a Mesa installation with offscreen rendering. `--headless` and the CPU-only build cannot capture images. `--hidden` normally advances one tick. Use `--frames N` to change the count and `--render-every-frame` to render the entire hidden sequence. The PNG shows the final frame. A PNG path must be outside the installation and have an existing parent directory. An existing regular PNG with a single link may be replaced. Symlinks are rejected.

| Option | Meaning |
|---|---|
| `--size W H` | Logical window dimensions, default 1280 × 800, minimum 800 × 540, maximum 4096 × 4096. Pixel output follows the display scale. |
| `--yaw DEG --pitch DEG` | Initial yaw −360…360°, pitch −65…70°. |
| `--clean --no-joints` | Remove the panel and skeleton. Each flag is optional. |
| `--ratio N` | Screen ratio supplied to the asset loader, 0.0001…10. D switches between 1 and 0.002. These values can select the same underlying mesh. |
| `--livery N` | 0 for base, 1 through the number of local variants for a specific livery. |
| `--phase N --speed N --play` | Phase in [0,1], speed in [0,3] cycles per second. Default phase 0, speed 0.5, playback paused. A cycle consists of two steps. Phase 1 wraps to 0 in the activity calculation. |
| `--frames N` | 1…18000. The first frame uses the specified phase. Playback advances by 0.02 seconds on each following frame, including on CPU. |
| `--room M --seat M` | Clearance and cushion height in metres above the stage floor, both 0…2.5. Defaults 2.5 and 0.46. |
| `--right --umbrella` | Use the right hand for tasks. Without `--right` the left hand is selected. The umbrella uses the opposite hand. |
| `--look --reach --target X Y Z` | Independently enable head and arm aiming. Local X right −1…1 m, Y up 0…2.5 m, Z forward 0…1.5 m. Command-line default target (0,0,0.2) m. The panel shows centimetres. |

The 8-frame example starts at 0.35 and ends at 0.42. The pose at the end has followed seven target updates. A single frame at 0.42 evaluates the target directly and can differ because it has no playback history.

## Manual posture interchange

```sh
build/actors/omsi-human --headless --set 11 45 --unlink 12 --set 12 10 \
  --set 15 88 --save-pose build/actors/arms.opose --palette
build/actors/omsi-human --load-pose build/actors/arms.opose \
  --blend .55 --activity walk --phase .2 --play --tab 2
```

`--set ID DEG`, `--sync ID`, `--unlink ID`, `--reset` and `--load-pose FILE` apply in command-line order. A paired right control is initially locked. Setting it directly fails until it is unlinked. Either partner can identify a pair. Enabling Sync first copies the left angle to the right, then propagates subsequent left edits. Left and right use matching numerical values. Their local axes provide the reflection. A manual value, load or reset selects full manual unless `--blend 0…1` is specified. The blend is linear on 30 angles and one height scalar, before matrix construction.

The text format implemented in [pose.cpp](../native/passengers/actors/pose.cpp) contains only numeric pose data. `--save-pose FILE.opose` requires a **new** file outside the installation, with an existing parent directory. On desktop the final displayed posture is saved when the window closes. On CPU the last evaluation is saved. Loading a pose also frees every pair to retain asymmetry. No asset name, joint dimensions, mesh, skin, livery, camera, activity phase, link flags or playback state is stored. Reusing the angles with another actor changes physical hand and foot positions.

* The first two tokens are `OMSI_POSE 1`.
* The next pair is `height_m` and the vertical offset in metres. The accepted range is −3…3 m.
* Exactly 30 further pairs contain the original control ID and a finite angle in degrees. Each ID occurs once. Order is immaterial. Extra tokens are invalid.
* The encoder uses the classic locale and enough decimal digits to round-trip each 32-bit float. The reader accepts at most 4096 bytes and absolute angles up to 360°. Computed activity angles can exceed manual slider limits, especially in a low cabin. Capture keeps them as computed until the corresponding slider changes.
* `--palette` writes a human-readable summary, a `links` row with the original IDs and height, then 13 tab-separated rows with a joint name and 16 column-major values. An SDL run also prints its backend and adapter. This diagnostic output is independent of the `.opose` format.

## Recovered control layout

The form resource at `008d7498`, the [change and reset handlers](../recovered/src/mc_form_human_ctrl/Tform_human_ctrl.c) at `00622b40` and `00623148`, and the [activity and matrix routine](../recovered/src/by_address/0062.c#L213) at `00626b98` establish three separate numbering schemes. The form's TrackBar number is the external ID, the angle array uses zero-based slots, and CheckBox numbers select the mirrored pairs. The [channel table](../native/passengers/actors/controls.cpp) is also available from `--controls`.

| TrackBar ID | Angle slot | Joint channel | Degrees | CheckBox |
|---|---|---|---|---|
| 1, 2 | 0, 1 | Thigh alpha L/R | −90…90 | 3 |
| 3, 4 | 2, 3 | Thigh beta L/R | −30…60 | 1 |
| 5, 6 | 4, 5 | Knee alpha L/R | 0…135 | 2 |
| 19, 20, 21 | 6, 7, 8 | Head alpha, beta, gamma | −90…90 | — |
| 7, 9 | 9, 10 | Hip alpha, gamma | −45…45 | — |
| 8 | 11 | Waist alpha | −45…45 | — |
| 10 | 12 | Torso alpha | −45…45 | — |
| 11, 12 | 13, 14 | Upper arm alpha L/R | −90…180 | 6 |
| 13, 14 | 15, 16 | Upper arm beta L/R | −90…90 | 4 |
| 17, 18 | 17, 18 | Upper arm gamma L/R | −90…90 | 7 |
| 22, 23 | 19, 20 | Upper arm delta L/R | −90…90 | 8 |
| 15, 16 | 21, 22 | Elbow alpha L/R | 0…135 | 5 |
| 24, 25 | 23, 24 | Hand alpha L/R | −120…120 | 10 |
| 26, 27 | 25, 26 | Hand beta L/R | −45…45 | 9 |
| 28, 29 | 27, 28 | Hand gamma L/R | −45…45 | 11 |
| 32 | 29 | Torso gamma | −45…45 | — |

TrackBars 30 and 31 set the room and seat heights on the activity page. They have no angle slots. The original form initializes both heights to 250 cm. This inspector initializes the cushion at 46 cm for a usable seat preview. The original button clears IDs 1 through 29, leaving torso gamma unchanged. Use `--reset --set 32 0` for a fully neutral manual pose.


## Activity and matrix evaluation

[Gait initialization at `006248d0`](../recovered/src/by_address/0062.c#L53) constructs two four-point curves. [The activity branch](../recovered/src/by_address/0062.c#L448) supplies phase, clearance, handedness, seat and target inputs. The [manual branch](../recovered/src/by_address/0062.c#L1242) transfers the editor's angles into the same array. The decoded `[links]` positions are in [the human reader](../recovered/src/mc_human/THumanBeing.c#L199). Positive X is the actor's right, Y up, Z forward. Coordinates authored X, forward, height are converted when loading. The left side mirrors the right side's X. The upper-arm twist axis comes from [elbow minus shoulder](../recovered/src/mc_human/THumanBeing.c#L363).

[activity.cpp](../native/passengers/actors/activity.cpp) evaluates the controls in this order.

1. Compute clearance above the waist. Below full body height, split the required forward lean evenly between waist and torso using a clamped inverse cosine.
2. Start with the available leg length from the right hip's height. The editor uses a half-metre stride. Its step angle in degrees is `(180 / π) × 0.5 / (4 × hip.y)`. Leg spread, hip yaw, waist swing and arm swing use the actor's `[humangeom]` and `[walk_param]` values.
3. At walking phase `t`, sample the thigh and knee curves by linear interpolation. The right leg uses `t mod 1`. The left uses `(t + 0.5) mod 1`. Multiply the thigh curve by the step angle and the knee curve by three times the step angle. The pelvis oscillates twice vertically per cycle.
4. For Sit, the authored cushion point moves to `seat` in stage space by translating the rig by `seat − actor.seat_height`. The thigh and knee bend together as the cushion lowers. Apply the arm defaults for the selected activity or the opposite-hand umbrella grip.
5. For Head IK, evaluate a point 13 cm above the neck in the torso frame. Look at the target only while it lies forward of this point. For Arm IK, solve the selected fingertip target within the five upper-arm and elbow channel ranges.
6. Blend activity and manual poses. On playback follow the blended target at `min(10 × seconds, 1)` per update with a per-angle limit of 18° per millisecond, following [the runtime response branch](../recovered/src/by_address/0062.c#L1324). Direct edits and the first frame snap to the requested pose.

| Phase | 0 | 0.2 | 0.8 | 1 |
|---|---|---|---|---|
| Thigh | 0.75 | 1.1 | −1.1 | 0.75 |
| Knee | 1 | 0 | 0 | 1 |

The inspector uses a native damped least-squares reach solver on both sides. The recovered arm branch supplies the interaction goal. This numerical solver is an independent implementation. It estimates a three-by-five fingertip Jacobian with 0.1° changes, solves the three-dimensional normal system with damping 0.0000018, limits a trial step to 20° per channel and tries up to five reducing step sizes. It retains only improvements, stopping after at most 28 iterations or at squared error below 10⁻⁷ m². A singular or unreachable target retains the best valid posture. This is a geometric fit, with no bone-length scaling.

### The 13-joint palette

[The recovered transforms](../recovered/src/by_address/0062.c#L1420) are row-vector products. [rig.cpp](../native/passengers/actors/rig.cpp) uses column vectors and reverses product order. Degree conversion uses the observed factor 0.01745 at `0062a2fc`. Each rotation about a pivot `p` already contains `T(p) R T(−p)`. The palette therefore maps a model-space **rest** vertex to a model-space **posed** vertex. Applying an additional inverse-bind matrix would displace the joints.

| `[setbone]` ID | Palette index | Joint | Parent |
|---|---|---|---|
| −2, −3 | 0, 1 | Left and right thigh | Pelvis |
| −4, −5 | 2, 3 | Left and right shin | Corresponding thigh |
| −6, −7 | 4, 5 | Left and right upper arm | Torso |
| −8, −9 | 6, 7 | Left and right forearm | Corresponding upper arm |
| −10 | 8 | Pelvis | Height translation and waist bend |
| −11 | 9 | Torso | Height translation and waist bend |
| −12 | 10 | Head | Torso |
| −13, −14 | 11, 12 | Left and right hand | Corresponding forearm |

The palette index is `−ID − 2`. Upper-arm alpha and delta rotate around local Y, beta around Z and gamma around the upper-arm vector. The head compensates for the torso's gamma angle. The shin group extends to the toes. This hierarchy has no independently weighted toe, ankle or finger joints. The fingertip is a transformed landmark on the hand.

## Diligent skinning handoff

The [public actor API](../native/passengers/actors/actor.hpp) links as `omsi_actors`. It has no SDL, Diligent, shader compiler or device dependency. The viewer additionally links `omsi_actor_view`. A minimal CPU evaluation using the [asset API](../native/assets/assets.hpp) is shown below.

```cpp
openbus::Content content(game_root);
openbus::assets::Library assets(content);
auto model = assets.model(content.require("Humans/aXYZ/man01.hum"));
auto source = model->human_rig(1.0f);
if (!source) throw std::runtime_error("missing human joint geometry");
openbus::actors::Rig rig(std::move(*source), model->info());

openbus::actors::Actions request;
request.activity = openbus::actors::Activity::Walk;
request.cycle = 0.35f;
auto pose = rig.activity(request);
auto bones = rig.palette(pose);
auto reference = rig.skin(bones);
```

1. Construct a rig once per actor and selected LOD. `Model::human_rig` returns AI-visible rest instances and their exact vertex order. The original index stream, materials, UVs and local part transforms are reused. A different detail level can select different vertices, so rebuild its weight stream.
2. Use `rig.parts()[i].rest.mesh` as the immutable vertex and index input. The per-vertex influences occupy `[offsets[v], offsets[v+1])` in `Part::influences`. There are `vertex_count + 1` unsigned offsets. The loader remaps source indices first. The rig then discards weights outside (0,1], unknown human joints and invalid indices, combines duplicate vertex/joint records and normalizes each surviving vertex.
3. A vertex whose surviving sum is no greater than 10⁻⁶ uses the pelvis at weight 1. An unweighted attachment can therefore follow an otherwise valid actor. A rig without any usable weighted vertex fails construction. `Counts::unmapped` counts records without a recognized bone binding. `Counts::rejected` includes unused records reported by the asset loader during remapping and invalid indices or weights seen here. These counters count records, not visible vertices.
4. For the four-lane path, upload `part.stream4()` as a second immutable vertex stream. `Skin4` has stride 32 bytes. `uint4 joints` begins at byte 0, `float4 weights` at byte 16. Use integer input for joint IDs. Unoccupied lanes are zero. A vertex with five or more effective influences raises an exception. Use the complete sparse stream or CPU path for that rig.
5. Bind the 13 matrices as one 832-byte data payload per pose, 64 bytes per matrix. `Palette::data()` matches `column_major float4x4 HumanJoints[13]` in [skinning.hlsli](../native/passengers/actors/skinning.hlsli). Device-specific dynamic buffer offsets can need additional alignment. Keep resource allocation and shader binding in the graphics layer.
6. For each vertex accumulate the weighted homogeneous position with `w = 1` and normal with `w = 0`. Normalize the resulting normal, using the rest normal below length 10⁻¹². Apply the instance transform after skinning, then the rider placement, camera and projection. For a seat transform already located at the cushion, subtract `request.seat` from the actor-local Y translation to convert the editor's ground-relative origin.
7. Compare the shader's local results with `Rig::skin` before introducing camera, projection, lighting or texture differences. A zero pose should reproduce every rest position. The [test vertex entry point](../tests/passengers/actors/skin.vert.hlsl) uses ATTRIB0/1 for position/normal and ATTRIB3/4 for joints/weights. It emits local values solely to verify HLSL compilation. A real graphics backend must supply world and clip transforms.

This package provides a CPU reference and checked shader inputs. The standalone inspector submits CPU-skinned meshes through `render::Frame`. The desktop provider draws those meshes with Diligent. The separate HLSL skinning fixture checks compilation only.

## Live pose cache

The driving session links the same `omsi_actors` target. [Presentation](../native/app/presentation.cpp) chooses the actor's model and livery deterministically, applies [the live cache](../native/passengers/actors/live.cpp) and submits immutable meshes to the normal CPU frame planner. The renderer can use the same pose samples in an accelerated backend. The human definition list comes from the selected map's `humans.txt`. Drivers use its separate `drivers.txt` when readable. On Grundorf this selects `aXYZ/man01.hum` for the driver. If no driver is available the regular people list is used. Roster selection does not consume the bus VM's random state.

| Situation | Inputs and attachment |
|---|---|
| Waiting on a platform | Standing at the rider's world transform. The sole is placed at ground height. |
| Walking, boarding or alighting | The cabin or platform supplies the rider's two-step phase. Indoors the active link's `[next_roomheight]` limits headroom. Section 0 attaches to the bus. Other sections use their own articulated transforms. |
| Walking traffic | Phase is distance travelled divided by the actor's stride. Speed at or below 0.08 m/s selects Standing. |
| Seated rider | Seat position and heading come from `[passpos]`. Cushion height in centimetres controls knee bend. The pose's ground-to-seat translation is removed once, since the attachment is already on the cushion. |
| Customer at the ticket desk | The buyer first walks to the ticket point and faces the counter. The head and an arm reach toward the money position, then the change position once the ticket is issued. A missing position uses the ticket point. The final reach compensates for the common floor adjustment. |
| Player driver | The first `[drivpos]` supplies the seat and heading. The driver is omitted in the cab view. The other views use a two-arm grip and small head rotation with the actual steering input. |
| Scheduled driver | [Fleet](../native/app/fleet.cpp) reads the selected vehicle's driver seat once per type. The timetable currently supplies a rigid transform and speed, so the pose uses centered steering. The player model's measured wheel can be reused when models match. Other scheduled models use the generic grip. |

[CreateDriverFor at `00709e3c`](../recovered/src/mc_progMan/TProgMan.c#L15576) selects a human from a map list and constructs the driver. [SetAsBusDriver at `006267ec`](../recovered/src/mc_human/THumanBeingInst.c#L604) searches for the first seat with the driver bit, records the vehicle identity and selects the seated state. The native implementation keeps this first-driver attachment and uses the session seed for deterministic roster selection. The steering fit and pose cache below are native additions.

### Steering fit

[wheel.cpp](../native/passengers/actors/wheel.cpp) asks the immutable cab model sampler for two states at the same detail level. The first exposes the steering wheel. The second changes the steering inputs by 0.015. No live VM variables or animation history are changed. For a mesh that rotates between the two states, sum the cross products of corresponding transformed local basis vectors to recover its rotation axis. Transform the axis into driver space. Project the mesh into the candidate rim plane and compare its horizontal and vertical radii.

A usable candidate has a radius from 0.14 to 0.31 m, horizontal/vertical radius difference below 0.045 m and a center near the seat. The center lies within 0.28 m laterally, between 0.05 and 0.82 m above the cushion and 0.15 to 0.96 m forward. The outer ring of vertices estimates depth so a horn boss or column does not move the hands inward. A 14 mm allowance places the grip near the tube center. The largest compatible candidate wins. A generated head section instead supplies the [native steering mount](../native/app/body.hpp) and 0.206 m radius directly. The default fallback has a center at (0, 0.385, 0.49) m in seat space and radius 0.202 m.

The driver uses 65 steering values from full left to full right. Grip angles vary over a bounded arc with input and wheel tilt. The arms therefore remain on their own sides at high lock. An eight-step search between 4° and 24° of waist bend estimates a reachable posture from actual link lengths. The head compensates for this lean. Each arm then solves its fingertip task independently. If the residual is large, the solver tries additional 4° bends up to the same maximum and keeps the better result. This approximation follows a rim with relaxed hands. Individual fingers, pedal articulation, hand-over-hand regripping and driver interaction with other controls are outside the current model.

On the installed D92 the rim center measured about (0, 0.292, 0.631) m above and ahead of the cushion. Its effective radius was 0.237 m. Across all 65 steering values the largest fingertip-to-grip error with `aXYZ/man01.hum` was 0.000764 m or less. The same probe on SD77 stayed below 0.000867 m. D92 customer targets were within 0.0006 m of the two measured points on the test actor. These are residuals against the sampled targets. They do not measure visual clearance between the palm, instrument panel, seated body or other passengers.

### Retention and graphics integration

`actors::Live` is scoped to one content library and presentation thread. [live.hpp](../native/passengers/actors/live.hpp) exposes two entry points.

```cpp
openbus::actors::Live poses;
openbus::actors::Movement motion{openbus::actors::Role::Walking};
motion.phase = rider.cycle;
motion.room = 1.78f;
auto sample = poses.sample(*model, screen_ratio, motion);
if (sample) {
    // Rest stream and Skin4 are static for this rig and LOD.
    const auto& rig = *sample->rig;
    const auto& palette = sample->palette;
    const auto& placed = sample->instances;
    // Apply rider_to_world * placed[i].transform after skinning.
}
```

`sample` returns a shared immutable `LivePose` or an empty pointer when there is no readable rig. `instances` returns a vector of lightweight instance copies suitable for per-rider material overrides. If no rig is available, it delegates to the asset library's ordinary walk, sit or stand methods. Texture selection stays outside the shared pose cache. The driving presenter shares immutable material arrays for each rig and selected livery across riders and gait phases. A renderer consuming `LivePose` directly must apply the same livery selection.

The rig key is source path and selected detail level. Pose keys include the role, relevant heights, walk phase, steering and millimetre-quantized hand targets. Identical requests share geometry across rider IDs. Poses with the same key evaluate identically regardless of insertion order. At screen ratios below 0.035, the cache uses 24 walking phases. Other actors use 48. The road pedestrian phase comes from interpolated ground travel, independent of the traffic solver update interval. The live gait uses the definition's stride, bounded between 0.2 and 1.8 m per complete cycle. Distinct actor definitions do not share rig weights.

There is one floor correction across all visible parts, applied only when the lowest transformed vertex lies within 20 cm of the floor. `LivePose::instances[i].transform` already contains that correction or the seated offset. Applying the offset a second time raises or sinks the actor. The CPU and four-lane paths share this rule.

Pose lookup uses a hash index over the rig and quantized movement. Eviction follows least-recently-used order with a default 128 MiB budget for posed vertex and index arrays and a ceiling of 4096 entries. Rig data, materials, allocator overhead, externally held frames and backend resources are separate. An oversized pose is returned uncached. `Live::info()` and `Presentation::actor_cache()` report loaded rigs, unavailable rig/detail pairs, retained poses and geometry bytes, hits, builds and evictions. Keep a shared sample while a graphics upload still references its data. Eviction does not invalidate a retained sample.

## Validation and installed coverage

```sh
ctest --test-dir build/actors -R '^(installed-)?actor' --output-on-failure
build/actors/omsi-human --audit >build/actors/humans.tsv
```

* [actors](../tests/passengers/actors/actor.cpp) covers all handle mappings and limits, the asymmetric reset, pose interchange, malformed records, bind pose, pivot composition, normalized normals, rejected weights and fallback vertices. It also exercises five simultaneous influences, gait symmetry, seating, low ceilings, head tracking and reach limits.
* `actor-controls` checks the CLI table. If `glslangValidator` is present, `actor-shader` compiles the HLSL vertex entry point to SPIR-V.
* [installed-actor-view](../tests/passengers/actors/installed.cpp) requires the local `aXYZ/man01.hum`. It drives the same hit boxes, drag logic and CPU frame producer as the desktop UI, including all five tabs, paired editing, IK, livery-independent actor switching and the alternate detail level.
* [installed-actor-live](../tests/passengers/actors/live.cpp) exercises 48 walking phases, floor contact, a low passage, two seat heights, cache limits, 65 steering samples and both purchase targets on a D92. It compares the packed inputs against committed CPU draw geometry after vertical corrections.
* `installed-actor-audit` opens both ratios 1 and 0.002 for every listed definition. It verifies geometry, a moving vertex displacement over 2 cm, an identity bind and four-lane versus complete CPU positions and normals to tolerance 0.00002 where supported. The last test solves a right-handed target at (0.28, shoulder height, 0.45) m and reports its residual. The pass condition on that residual is finiteness. The measured precision below is specific to this installation.

The audit writes tab-separated `ok` rows containing path, ratio, vertex count, weighted vertex count, maximum influences, unmapped records, rejected records and fingertip error in metres. `unavailable` and `failed` rows carry the path, ratio and reason. Unavailable definitions are skipped with diagnostics. A failed evaluation or no successful near actor gives a nonzero exit status. The summary goes to standard error.

| Supplied installation measurement | Value |
|---|---|
| Definitions enumerated | 26 |
| Near and far poses evaluated | 23 near, 23 far, 0 evaluation failures |
| Unavailable | 3 definitions at both ratios, 6 rows |
| Vertices sampled across both ratios | 98,546 |
| Weighted / fallback vertices | 98,543 / 3 |
| Maximum surviving influences per vertex | 4 |
| Unmapped / rejected source records | 0 / 48,172 |
| Largest measured error on the audit target | 0.000241492 m |

`MeCaT04B01.hum`, `MeCaT04G02.hum` and `MeCaT07W28.hum` had no readable rest geometry at either detail level through the ordinary asset loader. Both ratios count as separate evaluations even when a definition reuses a single mesh. The release and ASan/UBSan runs produced identical audit rows here. A separate saved walk-and-reach pose reloaded with identical 30-angle values and all 13 matrices. SDL offscreen checks covered the motion, seat and manual arm views. No protected payload was converted or included.
