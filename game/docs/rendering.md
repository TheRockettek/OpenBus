# Rendering with Diligent Engine

The desktop renderer uses Diligent Engine’s Vulkan backend on Linux and Windows. The simulator, content readers, camera, animation and draw planner remain independent of the device. The [built-in provider](#diligent-vulkan-provider) consumes completed frames. A [software normals example](#build-an-alternative-provider) implements the same interface for geometry diagnostics.

## Start with a repeatable scene

Run these from the project root after following [the build guide](build.md). The first two work with `OPENBUS_BUILD_DESKTOP=OFF`. The last command needs the default desktop backend. On a machine without a visible display, use the [offscreen environment](build.md#display-and-audio-checks).

```sh
./build/omsi-native --inspect-frame --camera cab --size 800x480
./build/omsi-native --inspect-frame --camera cab --size 800x480 --time 20:40
./build/omsi-native --hidden --camera cab --size 800x480 --no-audio \
  --capture build/reference-cab.png
```

Use the same installed content, start time, weather, date, tick count, simulation seed, camera, resolution and scene settings. To compare at a precise point on a journey, save once and use `--resume` for both clients. Omitting `--frames` on the resume avoids advancing the simulation. A capture test with a different aspect ratio has a different frustum.

```sh
./build/omsi-native --headless --autodrive --frames 3100 --save build/scene.omsi
./build/omsi-native --resume build/scene.omsi --inspect-frame --camera cab
./build/omsi-native --resume build/scene.omsi --hidden --camera cab \
  --no-audio --capture build/scene.png
```

### What the numbers measure

`--inspect-frame` runs the CPU presentation and draw planner, including geometric and resource checks. It does not open an SDL window or submit work to a GPU. Its `frame_check=passed` validates the scene representation. External texture decoding, shader compilation and the final image need separate tests.

| Output | Meaning |
|---|---|
| `viewport`, `draws` | Requested drawable dimensions and the number of submitted mesh instances |
| `visible`, `culled` | Instance bounding spheres inside and outside the main frustum, before primitive filtering |
| `opaque`, `transparent` | Main-view primitive packets after material selection. Alpha-tested cutouts are normally opaque |
| `draw_calls`, `triangles` | Sum of the two main queues, and the sum of their index counts divided by three. Excludes shadows, mirror passes, particles, UI and background |
| `shadow_calls`, `shadow_triangles` | Packets admitted to the shared directional depth pass. Offscreen objects can cast visible shadows |
| `mirrors`, `mirror_calls`, `mirror_triangles` | Number of secondary views updated this frame and total mesh submissions across them |
| `unique_meshes`, `primitives` | Distinct mesh objects and number of primitive sections across all instances, including culled instances |
| `vertices`, `indices`, `mesh_bytes` | Unique geometry counts. Byte estimate is `vertices * sizeof(Vertex) + indices * sizeof(uint32_t)`. Excludes CPU book-keeping, allocator capacity and GPU alignment |
| `generated_images`, `image_bytes` | Unique immutable images in `Frame::images` and their combined RGBA payload. Multiple names can share an image |
| `external_textures` | Unique ordinary texture names referenced by the frame, including inactive layers. Excludes generated and mirror targets. This is a dependency count |
| `lights`, `flares`, `particles`, `overlays` | Local light, radiance sprite, translucent particle and UI command counts |
| `night_surfaces` | Visible main packets with the night layer or an explicit night switch enabled |
| `interactions` | Clickable vehicle regions exposed to picking |
| `vehicle_substitute`, `service_models`, `service_substitutes` | Geometry provenance for the player and visible scheduled traffic |

The desktop report adds `meshes` and `textures` for resident backend resources. These need not equal the planner's unique resource counts. Geometry is uploaded on first use, a culled object may never be uploaded, a material can use one image in two color spaces and a cache can retain previous resources. `missing_textures` records load failures in the current cache lifetime. The backend logs the first few failed names.

## Public boundary

| File | Responsibility |
|---|---|
| `native/scene.hpp` | Scalar and vector math, matrices, vertex/index format, material, binding, image and mesh data |
| `native/render/frame.hpp` | View, environment, draw, mirror, light, overlay, frame and device definitions |
| `native/render/frame.cpp` | Camera math, bounds, environment evaluation and mesh/image checks |
| `native/render/plan.hpp` and `plan.cpp` | CPU pass selection, stable ordering, shadow transform and diagnostics |
| `native/render/backend.hpp` | SDL window requirements and device factory for the linked provider |
| `native/render/capture.cpp` | File output for top-left, straight-alpha RGBA8 |
| `native/app/presentation.cpp` | Builds the current frame from vehicle, world and camera state |
| [device.cpp](../native/render/diligent/device.cpp) | Diligent pass order, per-view and per-draw data, overlay layout |
| [context.cpp](../native/render/diligent/context.cpp) | Device, swap chain, offscreen attachments, GPU timing and readback |
| [diligent_desktop.cpp](../native/platform/diligent_desktop.cpp) | Borrow Win32, X11 or Wayland handles from SDL and select the UI font |
| [resources.cpp](../native/render/diligent/resources.cpp) | Geometry, textures, samplers, font rasterization and mirror targets |
| [pipelines.cpp](../native/render/diligent/pipelines.cpp) | Shader creation, input layouts, raster state and resource binding |
| [shaders](../native/render/diligent/shaders/) | Vulkan GLSL stages and shared uniform blocks |
| `examples/normals/` | Compiled example which consumes the same draw plan using the CPU |

### Build an alternative provider

The example renders on the CPU. It rasterizes opaque world-space face normals, including near/far clipping and reciprocal depth testing. XYZ components map from [−1, 1] to RGB [0, 255]. Upward ground is bright green, opposing walls have complementary colors and an inverted triangle usually appears as a hole. This mode is useful for checking winding, missing surfaces, clipping and view alignment. It deliberately leaves out maps, lighting, translucency, mirrors, text and controls overlays. Use a fixed camera and no interactive menus.

```sh
cmake -S . -B build/normals -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOPENBUS_BACKEND_DIR="$PWD/examples/normals"
cmake --build build/normals --parallel 4
ctest --test-dir build/normals --output-on-failure
env SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy \
  ./build/normals/omsi-native --hidden --no-audio --size 960x576 \
  --capture build/normals/geometry.png
readelf -d build/normals/omsi-native | grep NEEDED
```

The main project creates `omsi_render` and `PkgConfig::SDL3` before adding the external directory with `add_subdirectory`. Provide a target named `omsi_graphics`, using the sample as the starting point.

```cmake
add_library(omsi_graphics provider.cpp)
target_link_libraries(omsi_graphics PUBLIC omsi_render PkgConfig::SDL3)
```

The provider defines exactly one `openbus::render::desktop_backend()` returning a `Backend`. It is called after SDL video initialization, before the SDL window exists. Configure any mandatory platform attributes at that point. Return a persistent name, the additional required window flags and a factory accepting `SDL_Window*`, `ImageLoader` and the requested vertical sync flag. The host adds resizable, high-density, hidden or fullscreen flags where appropriate. It owns the window. Take exclusive ownership of the graphics context, device and swap chain in your provider. Destroy them before SDL closes the window.

With `OPENBUS_BACKEND_DIR` set, the host does not configure the built-in Diligent provider or its glslang, Fontconfig and SDL_ttf dependencies. PNG capture and the native SDL audio/input path remain available. Use distinct build directories for providers. Leaving the path cached while rebuilding the same directory will continue selecting that provider. Use `-DOPENBUS_BACKEND_DIR=` to return to the reference renderer.

Only select a directory you trust. Its CMake code runs as part of configuration. The installation and the contents of the asset tree have no role in selecting a graphics plugin.

### Device lifetime

| Operation | Contract |
|---|---|
| `adapter() const` | Human-readable backend and adapter information for the terminal |
| `prepare_world(const Frame&)` | Optional. Keep its guard alive through `render` on the calling thread. While a worker reads the immutable world, the host may finish audio, generated images and overlays. Destruction joins abandoned work, including after an exception. |
| `render_frozen(const Frame&, bool)` | Draw a fresh overlay on a stationary scene. The host retains the frame and signals changes. Providers may draw the complete frame. |
| `render(const Frame&)` | Draw a complete frame to the current back buffer and return counters. Several renders can occur before a present, including loading screens and diagnostics |
| `capture() const` | Read the last rendered color target **before** presentation. Return tightly packed top-to-bottom RGBA8. Report an error if there is no frame |
| `present()` | Make the last render visible or complete the hidden present. Honor synchronization settings where available |
| `enable_parallel_image_loading()` | Optional. The host guarantees the supplied image loader can be called concurrently during a render. The Diligent provider decodes cold visible textures in batches of up to four, reusing the same workers across each decode pass at first use and when the streamed scenery revision changes. Both GPU color spaces can reuse one CPU decode. Uploads run on the context thread. |
| `set_image_read_ahead(ImageLoader)`, `set_image_residency(ImageResidency)` | Optional. Capture the installation and season by value. Speculative reads can outlive the frame. Reset retires the work and callbacks. |
| `reset_cache()` | Invalidate world and texture state after a service change or season change. The device and window stay alive |
| `wait_idle()` | Optional. On success drain pending work for a measurement boundary and return true. The default returns false |
| `timer()` | Optional. Return a device-owned type implementing a reusable graphics interval, or an empty pointer if unavailable. See [frame measurements](profiling.md) |

`ImageLoader` maps one file path to a shared CPU image using the current ride and season. The provider can receive a loading screen while the ride is still being built. No content images are required for that screen. Do not invoke the loader in the provider constructor or retain a reference to a prior ride. Asset decoding failures must be reported or handled with a known fallback.

Frames own shared references to immutable meshes and images. Static tile draws also share their immutable material override and binding arrays. Read these through Draw::material_overrides() and Draw::material_bindings(), and call edit_materials() before changing a shared draw. Draw records, overlays and dynamic arrays retain value ownership. A `Plan` contains pointers into the original frame and is owned by its `Planner`. Keep the frame and its contained vectors stable through all passes. A subsequent `prepare` or `reset` invalidates the plan. Record commands synchronously or copy what an asynchronous path needs. An in-flight GPU upload must retain its source or use staging data with a sufficient lifetime. A logical cache reset can retire GPU resources through fences.

### Minimal render sequence

```cpp
openbus::render::Planner planner;      // member of the backend object
const auto& plan = planner.prepare(frame);
auto stats = plan.stats();
const auto lightVP = openbus::render::sun_matrix(frame, true);
for (const auto& pass : plan.main.passes) {
    for (const auto& packet : plan.main.packets(pass)) {
        const auto& section = *packet.part;
        const auto& material = packet.material();
        const auto& binding = packet.layers();
        const auto& matrix = packet.draw->world;
        const bool writeDepth = packet.depth_write(pass.blend);
        // Record this draw with pass.blend, binding.depth_test and writeDepth.
    }
}
```

This fragment illustrates access to the main pass. A complete provider also draws shadow and mirror passes, effects and overlays and supplies the other methods. See the two working implementations for lifetime and presentation examples. `inspect(frame, plan)` is a more expensive validation pass that counts resources and checks finite inputs. It is appropriate for test tools.

## Geometry conventions

### Coordinates and matrices

- The world is in metres. +X points right, +Y up and +Z forward at heading zero. The draw matrix already contains model transforms, instance orientation and placement in the streamed world. The host uses a left-handed viewing convention.
- `Mat4::m` is a column-major array. Multiply **column vectors** on the right. `A * B` applies B first. Translation lives at offsets 12, 13 and 14. `point` adds it, `vector` omits it. Quaternions are ordered X, Y, Z, W. Convert storage order at the shader boundary once.
- The camera uses vertical field of view in degrees. Build the forward unit vector from `forward`, right from `cross(up, forward)` and corrected up from `cross(forward, right)`. Project a world point with `projection * view * world * position`. Positive view Z is in front of the camera. The projection sets clip W to that positive Z.
- `Camera::projection(false)` maps the near and far planes to normalized depths −1 and +1. `Camera::projection(true)` maps them to 0 and +1. Diligent uses the latter. The surface shader uses fused multiply-adds in a consistent order for the world and view-projection transforms to limit rounding differences on thin decals and road seams. Neither projection flips the vertical axis. `sun_matrix` has the same flag. A zero-to-one shadow projection still needs XY conversion for texture coordinates. Do not remap its Z a second time.
- The Diligent surface pass subtracts each camera position from mesh placement translations before vertex transformation. Local lights, headlights, contact shadows, ground-map origins and the shadow projection use the same camera-relative coordinates. This preserves the depth separation of closely spaced dashboard and monitor geometry as vehicles move across large maps.
- The reference rasterizer considers clockwise screen-space faces front-facing in its default viewport. Check this with a known triangle after any coordinate or viewport inversion. A double-sided material disables culling and reverses a back-facing normal toward the viewer in the surface shader.
- Nonuniform scaling and articulated component transforms need inverse-transpose normal transformation. `render::transform` bounds the radius under shear using an absolute-row-sum bound for the squared scale. A single largest axis length is insufficient under composed rotations and scales.

### Camera and picking

`app::Cameras` owns the selected mode and orbit or view offsets. Resolution is obtained from `SDL_GetWindowSizeInPixels`. Pointer input uses the logical window size, converted to normalized X and Y in [−1, 1] with +Y up. The picker sends `Camera::ray` from the last rendered camera into the vehicle's current clickable mesh instances. Examining an unrelated projection or swapping left/right in the application layer will make cockpit input disagree with the visible controls.

A mirror is a named render target, an independent camera and pixel dimensions. Vanilla uses the engine camera range, ignoring the optional vehicle mirror visibility radius. The Mirrors settings or `--mirror-range` can cap that distance independently. Zero restores Vanilla. The host first discovers mirror glass intersecting the primary view, then includes only those mirror frusta in scene assembly. Invisible glass has no scheduled target. For busy frames with at least 1,500 draws on a host with at least three hardware threads, up to two due mirrors are prepared by persistent workers in parallel with the primary view. Each view has independent sorting storage. The planner also uses independent minimum diameter-to-distance ratios and a mirror pixel threshold derived from each attachment height. The planner uses precomputed frusta and indexed primitive bounds to reject geometry outside each mirror view. Primary draws with a transformed radius of at least 20 m also use conservative primitive bounds. This can reject a long, thin road outside the image even when its bounding sphere intersects the view. Their offscreen shadow casters remain eligible. Primary mirror materials use names beginning with `:mirror/`. The planner omits any listed mirror surface from secondary views, preventing recursive sampling of targets that are being written. The Diligent implementation negates camera up in the secondary pass, flipping both view axes. World and mirror textures store rows in increasing screen Y, so the panel can read those UVs directly. Negating camera up and sampling the resulting texture together reflect the view horizontally. Check a sign and a moving vehicle on each side of the bus.

### Minimum object size fading

**Minimum object size**, **Minimum mirror object size**, and **Mirror pixel culling** retain their existing cutoffs. Objects reach full visibility at 150% of their minimum projected diameter and gradually fade as they approach the cutoff. Geometry smaller than the cutoff is omitted as before. The main and reflected views derive coverage independently from their conservative draw and primitive bounds and the actual mirror resolution. Zero disables the corresponding filter.

The Vulkan surface and motion/depth passes use a stable 64-step ordered coverage pattern. This preserves authored transparency, material ordering and depth writes, while partial motion samples invalidate temporal history. Shadows retain their existing independent culling, ground and cab exemptions remain intact, and collision is unaffected. Static wall occlusion only uses fully visible coverage, so fading walls cannot conceal geometry behind their transition. Alternate renderer providers can consume the per-packet `size_fade` value.

### Mesh layout and draw ranges

A mesh contains vertices, 32-bit indices, materials and a list of triangle-list sections. `Vertex` holds three floats of local position, three of local normal and two of UV. Use `sizeof(Vertex)` and `offsetof` for actual layout. On the tested Linux ABI the stride is 32 bytes with offsets 0, 12 and 24. There is no tangent attribute. The reference bump shader reconstructs a tangent basis from per-pixel UV and position derivatives.

`Primitive::first_index` counts indices, not bytes. A renderer taking a byte offset must multiply it by `sizeof(std::uint32_t)`. `index_count` is the number of index elements, and `material` selects a slot in the same mesh. Indices are local to the mesh. Use base vertex zero for a dedicated buffer. The Vulkan geometry arena adds the mesh’s vertex base and index start at submission. A triangle count of 2 uses 6 indices. Base material slots are shared. A nonempty `Draw::overrides` replaces the entire material array for that instance. A nonempty `Draw::bindings` supplies per-slot layer parameters. Both must have exactly the mesh's material count. Use `Packet::material()` and `Packet::layers()` so default slots and overrides are handled identically.

The planner validates every newly encountered mesh, including culled ones. It checks that position, normal and UV components are finite, every vertex index fits, each section fits the index buffer, its index count is divisible by three and its material exists. It caches local bounding spheres and weak owners. Expired entries are erased before looking up raw pointers. A new mesh allocated at a recycled address must be validated and uploaded again. Never edit a published mesh in place. Create a new immutable mesh when geometry changes.

### Generated scenery levels of detail

The optional meshoptimizer package enables **Scenery level of detail** in the Graphics menu or `--scenery-lod 0..3`. Balanced (2) is the default. Vanilla (0) preserves existing geometry selection. Conservative (1), Balanced (2) and Aggressive (3) independently select from generated variants targeting 60%, 30% and 10% of the source triangle count. Actual reductions depend on the mesh topology and error limits. Material sections, normals and UV seams constrain simplification, and existing authored LOD configurations take precedence. Rigid opaque scenery with at least 128 triangles is eligible; surfaces, trees, dynamic material rules, animated and skinned geometry are excluded.

The planner uses the original transformed bounds to estimate projected size and simplification error for the main camera and each mirror. Balanced and Aggressive allow progressively larger projected error and earlier transitions. The 15% hysteresis band reduces switching near thresholds. Original geometry supplies collision, picking, visibility bounds and sun shadows. The generated variants share storage across placements and may be prepared at map load or on first distant demand after a live settings change. Both CPU and GPU geometry memory can increase as variants become resident. Unavailable meshoptimizer support retains the original meshes.

### Draw planning and transparency

1. Validate the main and secondary cameras and the dimensions and names of targets and generated images.
2. For each draw, obtain its local bounds, transform once and retain the resulting world-space centre, radius and borrowed cache entry for all views.
3. Test the sphere against near and far planes and both pairs of side planes. Each view produces a visible and culled count. Rejected secondary draws skip distance calculation and mesh-cache lookup. Offscreen opaque geometry can still enter the common shadow list when shadows are enabled, `casts_shadow` is true and centre distance is within 118 metres plus the radius. Cull its cached primitive bounds against the directional shadow projection, allowing a texel of margin. This excludes geometry that cannot contribute to the shadow map while preserving casters outside the main camera.
4. For each visible primitive choose its current material. `blend` forces transparency. Diffuse alpha below 0.999 also selects transparency unless `alpha_test` is set. The planner builds ordered ranges using the stage, model placement, source sequence and blend state described below.
5. Secondary views omit all mirror materials. Each view independently culls and sorts the visible particle centres back to front along its viewing direction. Particle depth writes are disabled. Flares and precipitation have separate passes.

After visibility and ordering, adjacent opaque road and scenery sections within a draw can share one packet when their index ranges touch and their resolved materials and bindings match. The original mesh and shadow list retain separate sections. A packet’s primitive can belong to the planner, so read its range directly and keep the planner alive until recording finishes.

On capable Vulkan adapters, the [indirect path](../native/render/diligent/indirect.cpp) submits ordered runs of indexed draws with a common pipeline, geometry buffers and texture table. Each run respects raster state, device limits and descriptor capacity. The low 18 bits of `firstInstance` select a packet record. The upper bits can select the albedo for a retained single-texture placement. Other texture indices come from the packet. Compatible adjacent instances can share a draw. The provider checks indirect drawing, nonuniform sampled-image indexing and descriptor limits before enabling this path. Set `OPENBUS_VULKAN_INDIRECT=0` to exercise the direct fallback.

`draw_calls` and benchmark `calls` count planned packets on both paths. `OPENBUS_VULKAN_STATS=1` logs packets, indexed draws, submissions, retained records, repeated commands, pipeline changes and occlusion counts per view. The planning counters report the immutable draws tested during recollection (`candidates`), distance groups and collection partitions. `visibility_reused`, `order_reused` and `packets_copied` flag successively more reuse of static work. `repeated` counts packets in matching Vulkan argument blocks, with up to 1,024 retained runs of 8–128 packets each. The extra diagnostic walks affect CPU measurements.

### Map performance controls

Open **Graphics → Advanced Graphics** to adjust these settings. Each accepts a matching `--no-` flag. All eight switches below default to On. Scenery renderer defaults to Batched opaque. Scenery occlusion stays on Vanilla. Saved settings keep their values and missing keys inherit the current defaults. See the [timing comparison](performance-investigations.md#advanced-graphics-defaults).

| Setting | Command line | Work affected |
| --- | --- | --- |
| Persistent draws | `--persistent-commands` | Retain Vulkan draw arguments between views. Update the changed range on CPU or reuse an identical compute result for the same projection and eye. |
| Map hierarchy | `--spatial-culling` | Test groups of static draws before individual bounds in the primary view. Combined shadow collection keeps its full scan. |
| Mirror hierarchy | `--mirror-hierarchy` | Share immutable group bounds across mirrors, testing each camera independently. |
| Ordered instances | `--ordered-instances` | Draw adjacent compatible opaque road and scenery sections together in their existing order. Batched opaque also enables instancing and can reorder sections. |
| GPU draw assembly | `--gpu-commands` | On capable indirect Vulkan devices, expand compact arguments and reject retained single-instance scenery boxes wholly outside a side plane. CPU planning still determines order and coarse visibility. |
| Extended streaming | `--tile-lookahead` | Extend prediction from 96 to 192 metres and refresh ground lighting around arrivals and departures. Tile publication stays on the normal simulation boundary. |
| Terrain cache | `--terrain-cache` | Store compiled ground vertices under `terrain-v1` in the user state directory. Each unique grid and width costs about 131 KiB. Entries persist until removed. Layers and textures resolve live. Editor projects bypass the cache. |
| Traffic bounds | `--traffic-bounds` | Use a tighter spatial search for scheduled vehicles checking civilian traffic. Keep exact footprint tests. |

For hardware comparisons, set `OPENBUS_VULKAN_INTEGRATED=1` before launch and verify the reported adapter. A missing integrated Vulkan device fails explicitly. Leave the variable unset for normal selection. The explicit software override takes precedence. Vulkan statistics include `gpu_draws` for compute-expanded arguments and `resident_draws` for complete argument buffer hits.

For authored drawing order, use Vanilla (`--no-batch-opaque-scenery`). `--batch-opaque-scenery` groups compatible opaque depth-writing scenery within a pass, which can change the winner on coplanar faces. `--static-occlusion` uses a low-resolution depth grid of nearby opaque walls to reject hidden static geometry. Check sightlines, mirrors and thin surfaces when comparing these settings.

### Map passes and authored materials

`ViewPlan::passes` is the execution order for the main camera and for **each** secondary camera. A pass is a range in either `opaque` or `transparent` selected by `pass.blend`. `view.packets(pass)` returns that range. Those two vectors are convenient for statistics and for geometry-only diagnostics such as the normals example. Submitting the whole opaque vector followed by the entire transparent vector can let a road appear across a bus.

The input `Draw::stage` comes from the scene producer. The [configuration reader](../native/assets/config.cpp) stores an SCO's `[rendertype]` in `ModelInfo::render_stage`. Both the [static tile builder](../native/app/landscape.cpp) and [live model producer](../native/app/presentation.cpp) copy it. The [editor](../native/editor/view.cpp) applies the same ordering to placed scenery. The separate `[surface]` tag supplies contact geometry. A solid object can use the default priority and a non-driveable marking can use `on_surface`. Layer visibility filters remain independent.

| Order | Stage | Producer or `[rendertype]` |
|---|---|---|
| 1 | `PreSurface` | `presurface` |
| 2 | `Terrain` | Tile height mesh base colour, then every painted mask in source order |
| 3 | `Water` | Tile water mesh |
| 4 | `Splines` | Spline ribbons and fallback junctions baked into the tile road mesh |
| 5 | `Surface` | `surface` |
| 6 | `OnSurface` | `on_surface` |
| 7–9 | `Scenery1`, `Scenery2`, `Scenery3` | `1`, `2`, `3`. Missing and unrecognised values select `Scenery2` |
| 10 | `People` | Occupants and pedestrians, so people behind glass can be seen through it |
| 11 | `Vehicles` | Traffic and exterior vehicle models. This is also the default for a bare draw |
| 12 | `Scenery4` | `4`, including the shelters at Bauernhof and Nervenklinik |
| 13 | `Cab` | The controlled vehicle and its trailers in cab and passenger views. The shelter is already in the colour target when the windscreen is drawn |

The stage numbers above describe native submission. The seven original map enum values are recorded at `00568494`. `TComplMapObj.Create` at `007b1f7c` sets priority 2 and `LoadFromFile` at `007b432c` parses the named and numbered records. The scene dispatcher at `006f15fc` invokes `TMap.Render` at `0078ee90` for each priority. The surface invocation includes the ground layers, water and spline segments before its placed objects. The dispatcher schedules priority 4 on opposite sides of the controlled-vehicle work at `006f0b08` depending on camera mode. The native people and vehicle stages group several legacy calls. Exact ordering of every person, lamp sprite, shadow and rain pass remains approximate.

A read-only survey counted case-insensitive `Sceneryobjects` SCO references in the local base `tile*.map` files. It includes repeated records irrespective of the active date, tile residency, visibility and mesh availability. It excludes `Chrono` subfolders and references under `Vehicles`. Of 1,132 Grundorf records, 14 request `surface`, 75 request `3` and seven request `4`. Berlin-Spandau has 31,968 such references, including nine `presurface`, 235 `surface`, 120 `on_surface`, 1,810 `3` and 75 `4`. Two further Grundorf records mark physical surfaces while leaving the draw priority at its default. Inferring priority from collision flags would change their order.

#### Sorting and depth

An authored `assets::Instance` carries its model placement into `Draw::model_origin` before any mesh animation. Within a stage, the planner sorts those origins far to near for each camera. Parts with the same origin retain source order, including every transition between opaque, cutout and blended materials. Consecutive packets with the same stage and sort distance share a sortable range, with source sequence as the tie-breaker. For a stationary dense view, the planner can keep final static packet arrays and copy the spans on either side of each moving group. Each cut preserves the pass sequence and combined index ranges. For small camera changes the planner checks potential visibility changes near the frustum boundary. Moving the eye always refreshes distances. The previous order can survive a small displacement if each old tie remains intact and the new keys are still in stable order. Otherwise the planner groups and sorts the submissions again. In sparse views the planner uses an enlarged frustum to choose candidates and retests them in source order. The mesh's transformed bounds still determine culling, shadow eligibility and `Packet::distance`. This matters when an animated window moves relative to its parent. The recovered `TComplObjInst.Render` loop at `005fe57c` increments the submesh index outside the material loop. The distance policy for independent models is a native approximation. Intersecting panes and identical origins have no per-pixel transparency sort.

Generated opaque geometry within a stage is submitted first in producer order. Generated blended geometry uses decreasing bounds-centre distance alongside the model origins, except that terrain paint stays in source order. Successive packets with the same stage and blend state form a contiguous pass. An authored model can produce multiple passes in the same stage. The depth buffer persists across them.

Use `packet.depth_write(pass.blend)` and `packet.layers().depth_test` independently. Author-specified `[matl_noZwrite]` suppresses a depth update while retaining depth testing. An authored alpha-2 label can still write depth. `TMaterialMan.LoadMaterial` at `007fd9b0` selects render state 14 from `TMaterialProp.noZwrite` at offset `+0x5d`, separately from the alpha mode at `+0x5c`. The native shader discards essentially transparent fragments and keeps generated overlays non-writing. Keep the same depth attachment between material changes and use less-or-equal comparisons for coincident layers.

#### D92 rear-panel regression

For the installed D92, `model_D92.cfg` sets `[matl_noZwrite]` on occurrence 1 of `D92_01.tga` in the body mesh. The number and registration occupy separate textured geometry there. In the previous global blend pass a masked ground layer could repaint these panels. Hiding only terrain restored the panels, while hiding only roads reproduced the problem. Moving ground paint earlier uncovered a second issue. The tinted inner windscreen was then visible as a dark patch on the rear. At client pixel (546, 151) a local ray cast intersected the backing about 4.26 m away and the inner glass 15.62 m away. Preserving the model's glass, backing and label sequence removes both effects without changing its depth flags or editing the mesh.

Run against the installed content with an ordinary external capture directory. The camera is in bus-local metres. The final two values after the target X and Y are target Z and vertical field of view.

```sh
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
export OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true
./build/omsi-native --hidden --no-ui --no-traffic --no-audio --frames 30 \
  --look-at bus 0 1.2 -10 0 1 -5 22 --size 1069x516 --capture build/d92-rear.png
```

Repeat with `--hide terrain` and a different capture filename. The backing at (502, 311), (534, 351) and (881, 313) should keep the paint colour while the visible surroundings change. Check the fleet number on the right and the registration between the lower lamps. A single flat-colour threshold would miss a forced depth write that hides lettering. [The offscreen test](../tests/render/display.cpp) uses a red non-writing panel, a yellow label slightly behind it, distant glass, a green road and a blue terrain mask. It checks each region and verifies that later geometry respects the label's depth. [The CPU test](../tests/render/contract.cpp) reverses the mirror direction to exercise independent ordering, clears a reused plan and checks for stale ranges. [The asset fixtures](../tests/assets/assets.cpp) exercise every named priority, numbered priorities, unknown fallback and independent physical surfaces.

#### Shelter advertising textures

The installed shelter at both comparison stops supplies a `[CTC]` group called `Werbung`. Its controller selects one texture at initialization. [The native catalogue reader](../native/assets/livery.cpp) resolves the advertised material slots and valid local CTI images, with a stable choice from the placement ID and simulation seed. Rebuilding a tile or moving the camera preserves the same image. It applies to the per-instance material overrides, leaving the shared mesh intact. Empty catalogues and unrelated groups retain their base textures. This handles an initialization-time selection. The precise legacy random stream and time-varying script-controlled texture changes remain outside this approximation. An advertisement can therefore differ between two otherwise matching captures.

## Material and image contract

The texture key type is `std::filesystem::path`. Keys can be file names, names of procedural images, script display slots or mirror targets. Never assume every key can be opened by the operating system.

| Key or source | Handling |
|---|---|
| Empty texture name | Sample solid white so material color remains visible |
| `:mirror/…` | Allocate an offscreen color target and render it before the primary view |
| A key present in `Frame::images` | Use that shared image. A new shared image at the same key signals a changed payload |
| `:text/…` | CPU-generated bitmap font display. The producer uses the model's text slot, variable and current UTF-16 value. Preserve [straight-alpha lettering](assets.md#avoid-clipping-the-destination-display) through upload and mip generation. Tinted text keeps its ink RGB even under transparent texels |
| `:script/…` | Vehicle script texture. Can be bound as albedo or transparency. The producer checks the script texture revision |
| `:standin/…` | A closed list of procedurally generated [building finishes](assets.md#building-finishes-and-seasonal-roofs) and [parked vehicle details](assets.md#generated-parked-vehicles). The normal `ImageLoader` supplies their sRGB images. Projected roofs change when covered in snow |
| `:fitted/instruments` | One immutable sRGB [dial and key atlas](assets.md#fitted-instrument-panel) in `Frame::images` for generated or fitted player controls |
| Ordinary file | Resolve through the supplied `ImageLoader`. The current season can change the selected file |

`Image` is tightly packed RGBA8 with a top-left origin and straight alpha. The byte count must equal `width * height * 4`. `validate(Image)` enforces positive dimensions up to 32,768 and checks the payload. Individual decoders may have tighter limits. Upload one linear-sampled version for masks and normals and a separately keyed color version where a file has both uses. In the reference implementation ordinary albedo, night maps, environment maps and detail maps use sRGB decoding. Material light maps, masks, bump maps and rasterized UI text use unorm channels. The primary surface and sky shaders perform an explicit approximate gamma conversion using a power of 1/2.2. Check the swap-chain format before enabling another output conversion.

### Switched material light maps

The [model loader](../recovered/src/mc_complobj/TComplObj.c#L4951) appends each `[matl_lightmap]` to the material. A separate variable can control each one. The [fixed-function material pass](../recovered/src/mc_MatlMan/TMaterialMan.c#L1166) enables an entry at a signal of 0.5 or higher. Entries without a switch are always enabled. At `007fe81d`, operation 11 (`D3DTOP_ADDSMOOTH`) combines the map with diffuse illumination for the first stage, or the preceding result for later stages. The [original shader path](../recovered/src/mc_MatlMan/TMaterialMan.c#L2235) tests up to four switches using a strict greater-than comparison. Native rendering follows the inclusive fixed-function threshold and bounds the material to four layers.

For each RGB channel of an active map, start with the clamped illumination in display space and evaluate `light = light + map * (1 - light)`. Apply the result to the base texture. A black map leaves the lighting intact. A white map brings the painted surface to full brightness and black ink stays black. A slider above the threshold cannot brighten the same map twice. The [sensor and livery fixture](../tests/assets/assets.cpp) separates the two decks from the driver's panel. The [offscreen test](../tests/render/display.cpp) checks the switching threshold, all four stages, independent activation and the black-ink case.

Read `MaterialBinding::light_map` when `light >= 0.5` and then read `extra_light_maps` in order. The latter holds only the active additional maps. The surface shader reads these as normalized data through `lightMap`, `lightMap1`, `lightMap2` and `lightMap3`. Use the base material's UVs and sampler addressing. The packed stage flags are 2, 4096, 8192 and 16384 respectively. This operation is independent of the additive night texture and the world-space tile illumination map.

Generated image identity matters even if the path never changes. Reuse unchanged texture objects to avoid a transfer every frame. Script and text displays can update more often than a material binding. A negative lookup can be cached while the current service remains active. `reset_cache` clears negative lookups, successful uploads and recently decoded file pixels. The reference image cache checks GPU entries idle for over 300 render calls every 60 calls. A separate 128 MiB least-recently-used CPU pixel cache avoids repeated file decoding after GPU eviction or when the same file is used in both color spaces. It retains only successfully uploaded installed file images and is cleared with the scene or season. Separate color and linear maps preserve the two GPU identities without modifying the file path. The renderer uploads shared illumination once per view. Within a pass it reuses the current pipeline and resource binding when consecutive packets have compatible state.

### Sampler identity and texture borders

`Packet::sampler()` exposes a [SamplerKey](../native/render/sampling.hpp) for ordinary material stages. In a backend that groups draws, include this key alongside the texture view, material and pipeline state. Two draws using the same geometry and image can require different border colours. Keep the pixel allocation shared. The identity includes the mode and, for a constant border, all four straight RGBA8 bytes. In particular a transparent black border differs from both repeat and edge clamp.

| Binding | Sampler key | U and V behaviour |
|---|---|---|
| No border and `clamp == false` | `Repeat` | Tile outside [0,1] |
| No border and `clamp == true` | `Edge` | Extend the nearest edge texel at every mip level |
| `border` has a value | `Border` | Supply its colour beyond the image. This takes priority over `clamp` |

Apply address selection after adding the script UV offsets and multiplying by the layer scale. The supplied colour and shadow shaders use the same ordering. An explicit transparency map replaces albedo alpha, so its boundary mode must agree even when it has different dimensions. The original [material manager](../recovered/src/mc_MatlMan/TMaterialMan.c#L2507) bound border mode, U and V and one colour across texture stages. See [the import rules](assets.md#textures-extending-past-the-mesh) for the byte order.

[Texture views](../native/render/diligent/resources.cpp) retain distinct repeat, edge and mask samplers. A second draw can select a different sampler without changing a previously submitted draw. Coverage and ground irradiation use dedicated clamped linear sampling. Detail maps repeat independently. The shadow view owns a comparison sampler. Mirror targets and rasterized glyphs use a single mip level. Disabling mipmaps selects base-level sampling. Enabling them on a resident base-only texture copies the original level into a full chain and generates the remaining levels without another CPU decode.

With mipmaps enabled the built-in renderer requests up to 8× anisotropy for material textures by default. The Graphics preference or `--anisotropy N` selects 1 through 16, subject to the adapter limit. Changing the preference rebuilds immutable sampler views and invalidates retained material bindings. Coverage and ground light maps use separate clamped sampling. Disabling mipmaps restricts samples to level zero.

The [shared sampling code](../native/render/diligent/shaders/addressing.glsl) blends arbitrary RGBA borders with clamped texels according to the footprint at adjacent mip levels. This preserves partial coverage at edges. Anisotropic footprints at extreme angles can differ from a hardware border sampler. [The CPU helper](../native/render/sampling.hpp) uses nearest samples for editor hits and exterior camera framing. It resolves the half-open interval [0,1), returns constant alpha outside a bordered image and does no mip filtering. Small differences from GPU filtering near edges are expected.

The [plan test](../tests/render/contract.cpp) verifies address identity across primary views, mirrors and casters. The [hidden-window display test](../tests/render/display.cpp) uses a single shared texture with red, blue, repeat and edge modes. It checks a transition back to overlay drawing, alpha 128 versus 129 and the shadow of an overhead cutout whose border changes from transparent to opaque.

### Layer routing in the reference shader

The first column names the texture slot in [device.cpp](../native/render/diligent/device.cpp). Diligent resolves the corresponding [surface shader](../native/render/diligent/shaders/surface.frag) inputs by name. `layers` is the per-packet bit mask.

| Slot | Shader input | Bit | Effect |
|---|---|---|---|
| `Albedo` | `albedo` | Always | Base RGBA at offset and scaled UVs with the packet's repeat, edge or border sampler |
| `ShadowMap` | `shadowMap` | Global | Depth comparison with bias, PCF and border fade |
| `Night` | `nightMap` | 1 | Adds the lit version of the material when its night schedule is active |
| `Light` | `lightMap` | 2 | At `light >= 0.5`, combines illumination and map RGB as `lit + map * (1 − lit)` in display space before multiplying by albedo |
| `Reflection` | `reflectMap` | 4 | Samples a two-dimensional environment using the reflected eye vector |
| `ReflectionMask` | `reflectMask` | 8 | Red channel controls the amount of environment reflection |
| `Alpha` | `alphaMap` | 16 | Alpha replaces albedo alpha while retaining diffuse alpha |
| `Bump` | `bumpMap` | 32 | XY of the signed tangent-space sample perturbs the surface normal |
| `Coverage` | `coverage` | 64 | Alpha **replaces** image opacity at unrepeated tile UVs. Clamp U and V to the tile edge at every mip level, in colour and depth passes |
| `Detail` | `detailMap` | 128 | Modulates terrain color at a separate repeat scale |
| — | Mirror material | 256 | Uses the already rendered target with a brightness adjustment |
| — | Text display | 512 | Sets a lower bound on text brightness |
| `Ground` | `groundMap` | 1024 | Terrain and road irradiance projected in world space with linear edge sampling |
| — | `MaterialBinding::reverse_u` | 2048 | Replace source U by `1 − U` before scrolling, scaling and addressing |
| `Light1` to `Light3` | `lightMap1` to `lightMap3` | 4096, 8192, 16384 | Additional switched light maps in source order |

`Material::diffuse` is multiplied by the draw tint for RGB. `emissive` contributes independently of direct illumination. `power` controls the specular exponent. The per-layer reflection weight can use albedo alpha as a gloss mask. This is why applying a single alpha interpretation to every imported texture can make a vehicle disappear. Mode 1 cutouts accept only alpha **strictly greater than 128/255**. The shared constant is `render::cutout_reference`. Both colour and shadow passes shift and scale the diffuse UVs, optionally clamp to half-texel centres, use an explicit opacity map in place of albedo alpha when bound and multiply the selected image alpha by diffuse opacity. For a terrain overlay, the coverage image has final precedence over both the albedo alpha and any opacity map. A constant mask of byte 128 fails while 129 passes. The offscreen display test checks both boundaries. Blended geometry rejects alpha below 0.003. The reference uses straight-alpha source-over blending. See [sorting and depth](#sorting-and-depth) for the depth rules on authored materials and generated overlays.

### Terrain paint and detail

[TMap.LoadGlobalFile](../recovered/src/mc_mapclass/TMap.c#L4885) reads the two colour references, mask resolution exponent, base repetitions and detail repetitions. [TMap's texture matrix](../recovered/src/mc_mapclass/TMap.c#L3323) scales X and negative Z by the reciprocal tile width and offsets V by one. [The layer transforms](../recovered/src/mc_mapclass/TMap.c#L3589) scale the diagonal values independently. The native input is `uv = (local_x/width, 1 − local_z/width)`. Multiplying the whole UV pair by each integer repeat adds an integral V offset, equivalent under repeat sampling.

The [recovered surface pass](../recovered/src/mc_mapclass/TMap.c#L7411) sets texture stages 1 and 2 to operation 4 (`D3DTOP_MODULATE`). The first combines the current colour and the main texture. The second multiplies by the detail image. Stage 3 retains the current RGB and selects the coverage image's alpha. [Subsequent layers](../recovered/src/mc_mapclass/TMap.c#L7614) use source alpha and inverse source alpha. Keep layers in declaration order for a shared terrain mesh.

```text
albedo = sRGBsample(base, uv * texture_scale)
detail = sRGBsample(detail_map, uv * detail_scale)    // white when absent
base_colour = albedo.rgb × detail.rgb × material.diffuse.rgb
paint_alpha = linear_sample(coverage_mask, uv).a × material.diffuse.a
```

The base layer is opaque. A painted layer can be fully visible even when either source colour texture stores zero in its alpha channel. Do not introduce a bias or floor in the detail term. White retains the underlying channel and black removes it before lighting. The [display regression](../tests/render/display.cpp) chooses different texels from each stage at U 0.1875, tests opaque, fractional and absent coverage, and separately verifies that the mask extends at the tile edge. This reproduces the recovered stage operations within the native linear-light pipeline. Exact Direct3D texture decoding and legacy framebuffer gamma can differ.

## Reference pass order

### Sun and depth

`Session::sky` loads the map site, local time-zone intervals, environment curves, sky images and star catalogue. `Sky::sample` computes the view-independent environment for the current date, wall clock and precipitation. `Environment::outdoor` uses the same code with a default site and date for isolated graphics tests. See [sky and lighting](sky.md) for the numeric conventions and the original routines. `Presentation::build` incorporates the imported visibility, weather brightness, wind, wetness, snow, current vehicle, active lights, camera and rendering switches. A map camera disables the directional shadow pass.

For sampled environments, `light_curves` holds the unweighted scene colours. `Environment::haze` samples cloud alpha in the solar direction from the primary eye. This single weather calculation supplies the directional, overhead and ambient light for the whole frame. Each mirror still sees the cloud plane from its own perspective. The presence of `light_curves` tells the shader to treat the weighted colours as multipliers of display RGB. Synthetic frames without curves continue to supply linear light. See [exterior lighting](lighting.md) for the transfer function, depth and weather controls, plus night and daylight comparisons.

`sun_matrix` orients a light camera against the sun and tracks a focus point 18 metres ahead of the main camera. The orthographic region spans 132 metres across, with a 160 metre half extent in depth. Its XY origin is snapped to shadow map texels. The default target is 2,048 × 2,048 with D24/S8 depth. D32 float is used when the adapter cannot both render to and sample D24/S8. The reference disables face culling, enables depth writes and applies polygon offset during the depth pass. Ordinary transparent surfaces are absent. Alpha cutouts use the same mask inputs and reference as the colour pass. The lighting shader uses nine comparison samples, a slope-dependent bias and a fade near the border. All views sample this single shadow region.

### Mirrors and main view

[Camera orientation and panel calibration](assets.md#reflection-cameras-and-mirror-glass) are in the host. Use the supplied camera's aspect, even for a square mirror attachment. A camera facing the rear of the vehicle puts the driver's physical right on its image left. Reflect the result horizontally once. With a top-left texture convention a marker to the driver's right should then appear upright on the right of a panel with ordinary UVs. See [camera and picking](#camera-and-picking) for the two orientation steps.

The panel itself may also have reversed U. Honor `reverse_u` on that material, independently of the backend's target orientation. Set `uv = (1 − u, v)` at the start of material UV processing when requested. The colour shader, shadow shader and [CPU visibility check](../native/render/sampling.hpp) all apply this transform before any offset, scale, wrap, clamp or border operation. Do not alter the mesh in place. The [offscreen regression](../tests/render/display.cpp) checks upright asymmetric red and green markers through ordinary glass and through glass whose source UVs already reverse the image.

For each scheduled cab mirror, attach the target and its depth buffer, draw sky, every range in the mirror’s own `passes` sequence, then effects. The default maximum target is 512 × 512. Dynamic resolution estimates the required pixel density from projected glass bounds and UV crop, selecting a power-of-two size between 64 and the configured maximum. A stable lower request must persist for eight frames before resizing. Diligent keeps one color texture per mirror and reuses a depth attachment per resolution. The mirror scheduler uses drawn frame counts and a monotonic wall-clock cap independently of the simulation tick. At high frame rates it can stagger eligible mirrors. Unscheduled mirrors keep their previous color texture and skip CPU planning and GPU submission. Make completed mirror images available for texture reads before the primary view. Then draw the main sky, scene and effects at the current drawable size. Draw the HUD and any menu once in the main view. The interactive start screen and loading screens disable sky and shadows and submit overlay-only frames. Static in-game menus can retain the assembled scene and cache the rendered world color buffer before applying the overlay. For a hover or expose redraw, Diligent restores that buffer and draws the current UI. Camera, scene, options or drawable changes invalidate reuse. Other graphics providers may render the retained scene through the default Device method.

When the sky is dark, render catalogue stars first with the rotational part of the camera view. Composite the full-screen sky using the ray, the two current panoramas, sun, lunar surface and procedural cloud opacity. Attenuate the star contribution using the sky's transmission. The full [night pass, equations and fixtures](sky.md) cover this contract.

Direct, overhead and ambient light, specular highlights, vehicle headlights and up to 20 nearby local sources illuminate surfaces. `receives_headlights` and `receives_map_light` let a draw opt out of those light classes. The scene producer keeps the nearest local sources. Scaling that count requires coordinated changes to selection and shader storage. Wetness raises the glancing-angle horizon contribution. Distance haze uses a transmission of `exp(−(distance × fog_density)²)`.

`Frame::contacts` contains up to 32 oriented contact shadows. Only `Draw::ground` receivers use these, before fog and gamma. This ambient term remains useful on a cloudy day and at night, when `Environment::shadows` suppresses the sun depth pass. The host's shadow switch and map camera disable both. The Diligent backend uploads each term as three float4 constants, using centre XYZ and half length, unit forward XYZ and half width, strength and the squared culling radius with two padding floats. The rounded rectangle and slope rejection are in `contactTransmission` in [the shader source](../native/render/diligent/shaders/surface.frag).

### Display lighting

Generated text textures limit diffuse illumination to their source colour when local lamps overlap. The existing backlight keeps text visible in darkness. Material emission and night maps remain independent. See [FareGo screen materials](assets.md#images-and-display-fonts) for terminals with pre-rendered pages.

### Building occupancy and night maps

The calendar is loaded from the map's `Holidays.txt` even when all scheduled buses are disabled. Workdays exclude Saturdays, Sundays and public holidays. School days additionally exclude recorded vacations. Instance IDs supply deterministic variation. Evaluating another camera leaves the vehicle's and traffic's random sequences unchanged.

| Mode | Application | Active interval before the brightness check |
|---|---|---|
| 0 | Street and general lighting | Whole day |
| 1 | Other unrestricted night lighting | Whole day |
| 2 | Homes | Start between 05:30 and 09:30, end between 22:00 and 24:00 |
| 3 | Commercial property | Workdays, start 06:00–08:00, end 17:00–19:00 |
| 4 | Schools | School days, start 06:00–08:00, end 14:00–16:00 |

The recovered constructor at `00611444` supplies the schedule ranges and a 0.60 brightness threshold for mode 0. The constants at `00611740` and `0061174c` give `0.30 + 0.45 × u` for the other modes. `00611a88` checks time, calendar and brightness on update. The weather routine at `00753224` uses the mean RGB value of a separate twilight sample for named clouds. Scattered skies use half solar transmission and overcast skies use zero. A sky without a named cloud layer follows the actual brightness. The per-placement sampling scheme is a native choice, so the exact sequence of individual illuminated windows can differ.

`Packet::night_enabled` honors an explicit switched binding first. Otherwise a night texture or nonzero additional night emission follows the evaluated gate. Static and generated surfaces both have access to the placement ID. The scenery producer supplies visual variables such as `inuse` and `nightlighta` to model animations. For object configuration see [the asset reader](assets.md).

### Ground lightmaps

A `Draw` can reference a `GroundLight` when `ground` and `receives_map_light` are both true. This image represents additive linear lamp irradiance in world space. It is independent of both the material UVs and the similarly named material `light_map`, which modulates the surface by a script variable. The image path can be a normal BMP or an entry in `Frame::images`. Validate a positive width in metres and a finite origin, then use the same region for all receiving surfaces on that tile. The planner reports this image among the frame's texture dependencies.

The renderer binds `groundMap` with a linear data view and a clamp-to-edge sampler. Let `q = (worldXZ - originXZ) / width`. Compute `uv = (q.x + 1, 2 - q.y) / 3` and test both components against the inclusive interval [0,1]. The centre third covers the owning tile. The extra margins let a road or intersection cross a tile boundary while retaining the same image. Integer pixel indices were the original sampling points. Add `0.5 / dimensions` before sampling on APIs with half-integer texel centres. Terrain masks have a separate coverage convention. Do not apply this offset to those masks.

When the region is valid, add `sample.rgb × twilight × (0.35 + 0.65 × max(0, normal.y)) × contactTransmission` to diffuse fill before albedo, fog and output transfer. Here `twilight = clamp(0.38 - 5 × sun.y, 0, 1)`. The twilight curve and diffuse response are native choices. The [original grid and bake](assets.md#ground-lightmap-reconstruction) were recovered separately. The draw skips the binding in daylight. During a valid sample, skip the analytic map emitters already represented by the image. Other point lights, headlamps and spotlights remain independent. Outside the region, or without a usable image, fall back to the local emitters. A surface marked `[nomaplighting]` receives neither form of streetlight.

Include image identity and the per-draw origin and width when grouping draws. Replacing an entry under the same `Frame::images` key must invalidate any cached upload when the shared image changes. The editor can rebuild a light field after moving a lamp without changing the owner tile. The [display test](../tests/render/display.cpp) exercises the orientation, dynamic-light fallback and suppression of duplicate map lights on an isolated surface.

### Smoke, light sources and weather

The scene producer can supply `Particle` records in world space. Each carries a position, already lit linear RGB, vertical radius in metres, straight opacity, rotation in radians and width/height ratio. The planner sorts the same population separately for each view. The renderer updates a dynamic instance buffer, generates four corners per billboard from the vertex ID and blends with the existing image. It applies an analytic radial alpha falloff, fog and a fade close to the eye. Geometry tests against existing depth. It has no soft intersection calculation against a sampled scene-depth texture.

Flares use a separate additive pass. Directional sources fade by the dot product between the source direction and the observer vector, using the inner and outer cone cosines. The source may request a small depth offset, a star shape or exemption from fog. Flare radiance and local surface lighting are independent. Rendering just the billboard leaves the nearby road dark.

The precipitation pass uses the installed `Texture/raindrop.tga` and `Texture/snowflake.tga`. The producer supplies a path under `Environment::precipitation_texture`. A missing path selects a radial fallback. The [weather source](../recovered/src/mc_weather/TWeather.c#L1513) specifies projected sizes of 0.01 for rain and 0.05 for snow. [Particle projection](../recovered/src/mc_partikel/TPartikel.c#L187) divides by view depth and corrects X for aspect ratio. The [precipitation vertex shader](../native/render/diligent/shaders/weather.vert) applies those offsets to clip-space XY, so the normal perspective division supplies the inverse depth. The source texture uses straight alpha. The shader converts the decoded linear RGB back to display RGB for this blend.

The mean vertical speeds match the [windshield calculation](vehicle.md#rain-and-snow-reaching-the-front-glass). Each instance receives a deterministic variation of up to ten percent. Horizontal motion follows wind. The native pass retains its wrapping volume, vehicle exclusion box, distance fade and intensity budget of 17,000 instances at full intensity. Rain is capped at 10,000. The volume and sampling differ from the original emitter, so individual particles will differ between captures. The [display test](../tests/render/display.cpp) checks transparent and colored sprites, relative rain and snow size and the interior exclusion. The bus model supplies the separate rain film on the windows. Its material layers use the installed vehicle scripts and the [saved moisture inputs](situation.md#saved-instrument-inputs).

### Overlay and capture

Overlay coordinates are drawable pixels with the origin at top left. `app::Canvas` performs UI scaling in the producer. Respect array order. A `Box` uses `x,y,w,h` and a corner radius in `weight`. A `Line` repurposes `w,h` for the absolute endpoint and uses `weight` for thickness. A `Text` stores UTF-8, size in `h` and an optional maximum width in `w`. A `Picture` refers to a texture name and tinted rectangle. `Overlay::tile` supplies a UV centre and horizontal step for rotated map tiles. Rotate the horizontal step by a quarter turn and multiply it by the display height divided by the display width for the vertical step. `Triangle` fills three points. After these items, draw any `OverlayMesh` batches in order with drawable-pixel scissor rectangles, 32-bit indices and the batch’s atlas or named image. The debug viewer uses raw RGBA font pixels. Restore the scissor after the last batch. The reference provider rasterizes UI strings with SDL_ttf and a Fontconfig-selected font. `OPENBUS_UI_FONT` can name a local font explicitly. With HarfBuzz, SDL_ttf applies the font's pair kerning. With the basic SDL_ttf shaper, OpenBus uses normal glyph advances because a pair adjustment can leave a visible gap before the next letter, as in `Top right`. This applies to menus and HUD labels at every interface scale. In-world OFT text is already an image by the time it reaches the renderer.

Disable depth testing for the overlay and use straight-alpha blending. Capture copies the active color attachment to a CPU-readable staging texture and waits for completion. The rows already run top to bottom. Readback respects the mapped stride and swaps red and blue for BGRA swap chains. The output is tightly packed RGBA8. `render::write_png` validates the image and writes it through libpng after the application checks the destination.

## World resolution and temporal reconstruction

The main world color target can use a different resolution from the output drawable. `--render-scale` selects the percentage and `--supersampling` doubles it up to 200%. The provider allocates matching depth for the scaled world, resolves the upward rows with a linear filter, and paints ordinary and indexed UI at output resolution. A native-sized target retains the integer texel resolve when edge smoothing is disabled. Optional `--edge-aa` estimates a local luminance gradient and filters contrasting edges along its tangent with no temporal history. Mirror and sun-shadow targets remain independent.

The optional **Panini projection** in Interface compresses the edges of wide primary views. It inverse-samples the resolved perspective image with an edge-fitted Panini lens, keeping the horizontal field of view and straight vertical lines. Vertical squeeze blends the vertical coordinate towards the original framing to retain the dashboard. Try `--panini 0.7 --panini-squeeze 0.5`; both settings can be adjusted during a drive. It operates after spatial or temporal reconstruction and before native UI composition. Cab picking inverts the same mapping, and the driving aids use the displayed mirror glass bounds. Shadow and mirror cameras retain their original projections. Motion-vector diagnostics bypass the lens.

The **Effects** and **Post FX** settings tabs expose independently adjustable, opt-in graphics enhancements. Every enhancement is disabled in a new profile. The native UI stays in display space and preserves its output resolution.

- HDR renders extended-range display-encoded radiance in a floating-point primary world attachment and maps linear light through a filmic curve for SDR output. Exposure compensation is adjustable in stops. Bloom has independent strength, linear highlight threshold and pixel radius.
- Automatic exposure meters log luminance from an 8 ? 8 sample grid into a 1 ? 1 GPU history and adapts over presentation time, with adjustable strength and speed.
- Cascaded shadows keep the existing far directional shadow projection and render a nested, adjustable near cascade in a second atlas tile. The receiver blends across the coverage boundary. The normal Shadows setting controls both.
- SMAA 1x uses the pinned MIT-licensed [reference implementation](https://github.com/iryoku/smaa/tree/71c806a838bdd7d517df19192a20f0c61b3ca29d), including its edge detection, search/area lookup and neighbourhood blending stages. Set the edge threshold and maximum search steps.
- TAA uses jittered primary samples and motion reprojection with depth and reactive rejection and neighbourhood colour clipping. The history weight controls accumulation. Ambient occlusion and diffuse global illumination use visible scene depth, normals and colour at adjustable metre radii. These screen-space approximations cannot recover hidden or off-screen geometry. Screen-space wetness traces reflected rays on eligible weather-wet ground and fades misses and screen edges.

HDR, bloom, automatic exposure, native screen-space effects and SMAA select the native world resolve while active, taking precedence over FSR 1, vendor upscalers, vendor frame generation and spatial edge smoothing. SMAA may follow native TAA. Screen-space effects and exposure operate on the primary view. Mirror attachments retain Vanilla range.

Surface wetness adds ground darkening and angle-dependent water sheen according to rain and authored road wetness. Atmospheric scattering adds directional molecular and aerosol scattering to sky and surface radiance. Volumetric height fog analytically integrates exponential density along the sight line, with an adjustable density and height scale referenced to local vehicle ground elevation. It models unshadowed density integration. Enhanced snowfall varies flake size, spin and turbulence; size and effect strength are adjustable. Zero strength disables each enhancement. These options apply to the main and reflected views.

The optional AMD FSR 1 mode uses the official MIT-licensed v1.0.2 EASU and RCAS routines, with a native-sized intermediate and sharpening before UI. Select `--fsr1 --render-scale 75` to try it. [FSR 1 is a spatial upscaler](https://gpuopen.com/fidelityfx-superresolution/).

The **Temporal upscaler** setting selects NVIDIA DLSS, AMD FSR 3 or Intel XeSS, with Vanilla as the default. These modes use the optional native Vulkan SDKs. Render scale chooses SDK quality or input dimensions and temporal resolve takes precedence over spatial supersampling, FSR 1 and edge smoothing while active. The driver and SDK must support the selected mode. An unavailable mode records a warning and uses the selected spatial resolve.

The primary color projection uses subpixel Halton jitter. A matching depth-tested motion pass tracks the last rendered camera and draw transforms, including previous vertex positions for topology-compatible deformed actors with unique source identities. It records current-to-previous displacement in render-resolution pixels, zero-to-one depth and validity in top-left image coordinates. New or ambiguous geometry, mirror surfaces and blended materials invalidate history. Pixels changed by post-world effects become reactive. Camera cuts, teleports, resolution changes, scene resets and frozen redraws reset or suspend history. `--motion-vectors` visualizes signed motion and invalid pixels.

**Frame generation** independently selects AMD FSR 3 or NVIDIA DLSS. FSR 3's real Vulkan interpolation dispatch consumes optical flow, the current real frame, depth, motion and camera data. The renderer creates a HUD-less world image and applies ordinary and indexed UI at native resolution on each displayed image. Visible presentation submits an intermediate frame followed by the real frame, paced by VSync or a bounded inter-present delay. Screenshots, benchmark simulation steps and gameplay state use real frames. Reset frames are presented normally without interpolation. NGX's Vulkan DLSS-G path is capability-gated and has not been validated on a DLSS-G-capable GPU. A device requiring a separate Vulkan optical-flow queue is currently unsupported by the built-in provider. Intel's XeSS frame generation SDK requires a D3D12/DXGI presentation path; XeSS super resolution can be combined with FSR 3 frame generation on Vulkan.

See [optional SDK builds](build.md#optional-temporal-graphics-sdks), [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS), [AMD FSR integration](https://gpuopen.com/manuals/fidelityfx_sdk/techniques/super-resolution-interpolation/) and [Intel XeSS developer guides](https://github.com/intel/xess/tree/main/doc).

## Diligent Vulkan provider

[Build configuration](build.md#diligentcore-and-shader-builds) selects a pinned DiligentCore revision and embeds SPIR-V in `omsi_graphics`. The direct, indirect and UI programs share the shader build pipeline. A normal launch reports the Vulkan API and adapter. The [window bridge](../native/platform/diligent_desktop.cpp) supplies handles owned by SDL. Visible windows use a Diligent swap chain sized in drawable pixels. Hidden runs use ordinary render-target and depth textures and need no presentation surface. Both paths execute the same passes.

### Device and frame lifetime

1. The [context](../native/render/diligent/context.cpp) creates a render device and immediate context. The selected color target uses RGBA8 or BGRA8 UNORM because the fragment programs already produce display RGB.
2. The [renderer](../native/render/diligent/device.cpp) selects mirrors, prepares one CPU plan and decodes newly needed images. It uploads immutable geometry at first use. Repeated material texture views are resolved through a per-world-pass path identity cache that is cleared before the next view. It renders the sun depth map, selected mirrors, main scene and overlay in order. The planner’s draw counts and the application’s simulation ticks stay independent of graphics submission. On warm frames the device can draw completed shadows and reflections while the main view finishes sorting. A cold texture batch needs the full plan first.
3. [Techniques](../native/render/diligent/pipelines.hpp) select a graphics pipeline by program, blend, depth-write, depth-test and cull state. Each program has a compatible resource layout across its variants. The cache keys bindings by sampled views, which the binding retains. A changed image or sampler gets a new view. Diligent handles transitions and retires outstanding GPU work when the application releases cached resources.
4. The [constant layouts](../native/render/diligent/constants.hpp) match their shader blocks. The indirect path uses aligned storage records with immutable scenery at the front and frame-specific records after it. The direct and shadow paths use aligned dynamic uniform offsets. Growing a buffer invalidates bindings to the old allocation. Lighting, instance data and overlays use discard maps in the dynamic heap.
5. World-space passes use upward row coordinates to retain the reference interpolation and texture derivatives at distant edges. The first overlay quad reads the world image with vertically reversed integer texel coordinates, without blending or filtering. A frozen redraw uses the retained image and draws fresh UI. Overlay-only frames clear the output directly.
6. Capture reads the completed color target before presentation. The swap chain presents with the selected synchronization interval. Offscreen presentation submits commands, finishes the frame and waits on a fence to bound pending work to two frames before releasing stale resources. The [benchmark interface](profiling.md#provider-implementation) uses optional duration queries.

[Image streaming](../native/render/diligent/resources.cpp) keeps 128 MiB of recent decoded pixels, rising to 256 MiB with at least 12 GiB of system RAM. After checking the main view and mirrors, the reader can look ahead to either side of a junction. It checks nearby scenery in the forward half of the view up to 180 m beyond the far plane, capped at 900 m. It stops starting these extra batches once successful reads for the current static scenery reach three quarters of the decode budget. The visible scene always has priority.

The queues for upcoming uploads and recently retired files share a limit of 768 textures. Upcoming uploads have priority. A newly retired texture can replace an older retired one, and a turn can bring it back without another upload. The shared budget uses 1/64 of shared memory or 1/32 of discrete memory, bounded to 16–256 MiB. Discrete adapters with at least 8 GiB use 1/16 up to 512 MiB. The context thread uploads ready pixels in order. Missing or late read-ahead results follow the normal visible loading path.

Set `OPENBUS_VULKAN_STATS=1` to log peak dynamic heap use at shutdown. The 32 MiB heap is shared by in-flight frames. Per-part mesh and shadow constants use separate buffers so a dense view can grow without waiting for its own allocations to retire.

The [engine configuration](../native/render/diligent/engine.cmake) adjusts swap-chain handling in a generated copy of the pinned engine source. The first wait on each image covers the initial layout transition before Diligent clears the image. Later acquisitions use the normal color-output and transfer wait stages. When a queue cannot present to a display, the constructor releases the surface before reporting the error. Verify both paths when upgrading DiligentCore.

### Comparing providers

Use the [quality suite](../tests/quality/README.md) to capture separate `visual`, `extended`, `maps` and `views` directories with the same content and settings. Retain the original executable, source revision, adapter and driver versions. Review the full images, amplified differences, subject masks and draw counts. Differences near coplanar surfaces, along alpha-tested edges or in particle positions can vary by driver. Use the synthetic tests for depth ties, alpha thresholds, mirror handedness, mipmap changes and resize behavior.

### Reference checks and failure diagnosis

```sh
ctest --test-dir build -R 'render-plan|display|host' --output-on-failure
ctest --test-dir build/normals -R 'render-plan|normals' --output-on-failure
./build/omsi-native --inspect-frame --camera cab --no-mirrors --no-shadows
./build/omsi-native --inspect-frame --camera map --time 02:30
./build/omsi-native --inspect-frame --menu-page conditions
```

| Symptom | First place to look |
|---|---|
| All geometry behind the viewer | View-space Z sign and matrix storage. Project a known point directly in front of the camera |
| Sky visible through the road | Winding, selected cull mode, coverage alpha and the actual loaded road meshes |
| Missing or white sign | Whether the binding names a generated text slot, script slot or disk path. Compare image identity across updates |
| Illuminated windows during the day | Explicitly switched layer state, placement ID, local clock, workday and sky brightness |
| Apparent double gamma or dark mirrors | Color format of the render target, output shader transfer and sampling view |
| Mirror scene repeats itself | Secondary packet filtering and target identity before the offscreen pass |
| Rain correctly placed only in the main view | Use the camera basis of the view currently being encoded |
| Huge counts of resident buffers | Check weak owners, retirement on scene changes and first-use upload. A mesh shared by 100 instances usually needs one pair of buffers |
| Changed vehicle position after switching renderer | Compare tick counts, live events and script callbacks first. The visual pass must be read-only with respect to the simulation |
