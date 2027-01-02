# Native assets, animation and texture import

The C++23 target **omsi_assets** reads the user's local content into immutable scene geometry, material records, transforms, font atlases and RGBA images. Its public interfaces are [assets.hpp](../native/assets/assets.hpp), [standins.hpp](../native/assets/standins.hpp), [depot_sites.hpp](../native/assets/depot_sites.hpp) and [particles.hpp](../native/assets/particles.hpp). [scene.hpp](../native/scene.hpp) defines the data a graphics backend consumes. All file access goes through the installation-scoped [Content](../native/content.hpp) resolver.

The library runs in a Linux process. It uses the C++ standard library, the shared native text reader, and optional image decoding libraries. It requires no graphics context, D3DX runtime, Windows process, DLL loading, Wine, or running simulator. No game files are installed, rewritten, unpacked into the repository or embedded in the tests. Protected O3D files stop at a fixed-header eligibility check. Their payload is never parsed. A protected entry remains unavailable unless the caller supplies independently created geometry.

## Reproduce the checks

Configure a headless build from the simulator root (`game/`) with a C++23 compiler, CMake 3.20 or newer and Iconv. The optional image libraries are libpng with the simplified read API and libjpeg-turbo with the TurboJPEG API. The latter is discovered through the `libturbojpeg` pkg-config module. A build without either library retains the native DDS, BMP and TGA decoders. A request for a missing codec raises a descriptive exception.

```sh
cmake -S . -B build/assets-local -DOPENBUS_BUILD_DESKTOP=OFF -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/assets-local --target assets-test assets-rail-test assets-installed --parallel
ctest --test-dir build/assets-local -R '^assets(-rail)?$' --output-on-failure
```

[The synthetic test](../tests/assets/assets.cpp) writes a private temporary directory containing tiny generated meshes, materials, pixels, font definitions and configuration files. It removes only its own directory. No installation is needed. Among other checks it verifies reflected X frames, 16-bit and 32-bit O3D indices, animation parent chains, delay and speed limits, alpha coverage, text slots, repaint grouping, script-selected material changes, lamp transforms, monthly visibility, clock hands, rail switch geometry, bounded smoke emission, wind integration and read failures.

[The optional installation probe](../tests/assets/installed.cpp) is excluded from the default build and CTest. It expects the stock Grundorf map, the SD202 D92 and the corresponding human and font files. Adjust the path to the local Steam library.

```sh
GAME="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
PROBE=build/assets-local/native/assets/assets-installed
"$PROBE" "$GAME"
"$PROBE" "$GAME" --audit-berlin
"$PROBE" "$GAME" --audit-hertfordshire
"$PROBE" "$GAME" --audit-chrono
"$PROBE" "$GAME" --audit-streets
"$PROBE" "$GAME" --audit-fonts
"$PROBE" "$GAME" --audit-humans
"$PROBE" "$GAME" --audit-config
"$PROBE" "$GAME" --audit-opacity
"$PROBE" "$GAME" --audit-x
"$PROBE" "$GAME" --audit-o3d
build/assets-local/native/assets/assets-rail-test "$GAME"
```

The ordinary probe checks mesh and material index ranges, view masks, two LODs, script visibility, door transforms, switched lamps, font metrics, model metadata, human poses, seasonal variants, parking selection and image decoding. The optional Hertfordshire check requires Hertfordshire LHD and verifies all four separate wheel meshes on each model in its parking list. The Berlin mode runs the scenery, parking and season checks separately on Berlin-Spandau. A failed invariant gives a nonzero exit code. `--audit-config` counts successful metadata imports for BUS, OVH, SCO and HUM files under Vehicles, Sceneryobjects and Humans. It creates a fresh library per file and leaves geometry lazy. The two extension audit modes are inventories. They scan just the matching extension in the installation's Sceneryobjects directory. They log each rejected non-protected mesh, count protected skips separately and continue to the end. Their exit status reports whether the inventory completed. The final `errors` field describes the number of rejected files.

Five further modes make the coverage checks repeatable.

- `--audit-chrono` reads the MAP records in the Chrono directories of both stock maps, including mutually exclusive dates. It checks referenced configurations, verifies red and yellow roadwork flares with the relevant variable enabled and disabled, and decodes any resolved textures. For active-day geometry and deletion semantics see [Chrono](chrono.md).
- `--audit-streets` checks optional street and skyline substitutes against DBC_Map, Hamburg109 and Hamburg109_2. It runs every one of those maps present locally, failing if none is available. It verifies winding, normals, text slot ranges, light bindings and a 3,000-triangle budget per model. See [street equipment](#urban-street-equipment-and-backgrounds) for the counting rules and observations.
- `--audit-opacity` checks material occurrences on the Berlin 300 parking deck, the X bridge at Chatham Road South and the DN95 dashboard, glass and rain layers. Each test runs only when the corresponding optional model is installed. An inventory with `opacity models=0` means none of these examples were present. The synthetic opacity checks require no game files.
- `--audit-fonts` enumerates literal character declarations from the OFT files independently of the font loader. Each distinct face name uses its first declaration in sorted file order. The probe requests each distinct UTF-16 code unit, verifies every returned rectangle and reports incomplete and missing faces. It releases the library every twenty faces to bound atlas memory.
- `--audit-humans` visits the entire Humans directory. For each visible HUM it samples standing, seated and quarter-stride poses at ratios 1 and 0.01, compares topology, checks finite coordinates and normals, and confirms each near-detail skin change actually replaces at least one texture. It decodes the referenced images and reports unavailable models. The ordinary Grundorf probe separately exercises the full walking cycle.

### Results on the supplied installation

These measurements describe the files present during this implementation. User edits and installed add-ons can change them. In particular a successful mesh read establishes geometry and material availability. It cannot establish pixel parity with the Windows application.

| Check | Observed result |
| --- | --- |
| D92 model declarations | 180 component records, 2 LOD thresholds, 12 text texture slots |
| D92 exterior, ratio 1, empty script state | 145 instances, 59,106 vertices, 56,470 triangles |
| D92 cab, ratio 1, empty script state | 162 instances, 58,970 vertices, 56,292 triangles |
| D92 all viewpoints, ratio 1, empty script state | 169 instances, 74,031 vertices, 71,245 triangles |
| D92 ratio 0.01 | 1 instance, 1,104 vertices, 2,276 triangles |
| D92 light attachments, all viewpoints | 36 flare records, 17 interior lights and 2 spotlights |
| D92 particle inputs | Six emitter records. A controlled 0.5 s sample yielded five exhaust particles and 40 spray particles from four wheels. |
| D91 repaint catalogue | 5 named entries. The local D92 repaint directory was empty. |
| Grundorf | 114 distinct scenery configurations and 1,132 map references, no configuration errors |
| Grundorf model output before optional substitutes | 665 visible placements including 428 crossed tree cards, 167 editor-only placements and 300 placements without readable geometry |
| Optional substitutes on the 300 unavailable placements | 274 receive original geometry. The remaining 26 include navigation helpers, road surfaces and other deliberately excluded categories. |
| Human sample | 12 configurations from the map's humans.txt, both near and far detail, 576 walking mesh samples plus standing and seated poses |
| All installed HUM files | 23 of 26 have standing, animated and seated geometry at both sampled ratios. Three protected models were skipped. All 27 variations on visible models changed the diffuse image. All 57 images decoded, covering 13,811,712 pixels. |
| Font survey | 487 OFT files, 541 declared face names and 40,549 distinct face/character pairs. 535 faces returned glyphs, 532 returned every declared glyph and 40,309 pairs were usable. |
| Textures in the combined probe | 215 unique resolved paths, including 99 seasonal variants. 120,008,093 top-level pixels and zero decode failures. Font atlases are checked separately. |
| Berlin-Spandau | 914 distinct scenery configurations, 31,970 map references and no configuration errors. The ordinary model pass returned geometry for 16,461 placements including 8,397 tree cards. 5,995 placements were empty or editor-only. 9,514 placements had unavailable geometry. Optional substitutes covered 8,967 of those. |
| Berlin-Spandau textures | 298 resolved images, including 168 seasonal variants. 162,545,037 top-level pixels and zero decode failures. |
| Chrono scenery, Grundorf | 19 configurations and 135 references across all dates. One visible, two empty or editor-only and 132 with unavailable geometry. The substitute pass covered 130. |
| Chrono scenery, Berlin-Spandau | 56 configurations and 625 references across all dates. 463 visible, 25 empty or editor-only and 137 with unavailable geometry. The substitute pass covered 110. |
| Occupancy-controlled night lighting | Grundorf had 86 residential, one commercial and one school reference. All 88 acquired a night mask or generated window emission. Berlin had 3,239 residential, 294 commercial and 41 school references, of which 3,573 acquired a night channel. |
| Time-dependent scenery | Six references on Grundorf, including one clock, and 201 references in Berlin, including seven clocks and 119 seasonal placements. |
| Constant-frequency scenery | Grounded outlets for 82 of 82 eligible references on Grundorf and 1,407 of 1,408 on Berlin. The Zeppelinstrasse car park has no usable structure to support its chimney. |
| Rolling stock | 151 accepted OVH references, 88 with readable models, 57 with optional substitutes and six explicit empty connector configurations. 159 unique textures decoded. |
| EW190 railway turnouts | All 130 Berlin references, ten model variants. The test checks the lateral position, height and longitudinal end of each branch. |
| Metadata survey | Accepted 385 of 387 BUS files, 371 of 372 OVH, 26 of 26 HUM and 18,818 of 18,820 SCO files. Four excluded configurations refer to missing model CFG files and one OVH lacks a model reference. |
| Particle metadata survey | Accepted BUS and OVH configurations expose 1,034 and 526 emitter records respectively. Of 223 SCO records, 147 have independent supported parameters. Counts include repeated references to a shared model CFG. |
| Parking fixture | With marker ID 1, seed 1 and repetitions 0 through 511, both maps realized 307 occupied positions at 65% nominal occupancy. Two readable vehicle types on each map. With the original fallback shapes enabled, seven choices on Grundorf and six on the primary Berlin list. |
| Scenery X audit | 2,612 meshes read and 4 rejected. Two files contained only frames, one ended inside a mesh, and one had duplicate nested normal headings. |
| Scenery O3D audit | 15,527 meshes read, 4,113 protected files skipped and 19 malformed or unsupported files rejected. |

The ordinary probe counts scenery by references in the MAP text with July visibility. It also checks December suppression and the evening light channels separately. It does not apply world-streaming radius, camera clipping or time-dependent traffic filtering. The desktop view can show fewer placements. The standin count is a subset of the unavailable count. Direct audits also report unresolved texture references. Some names intentionally refer to dynamic displays, vehicle paint or materials supplied by an outer model configuration.

## Integration contract

### Read a vehicle and produce draw calls

```cpp
#include "assets/assets.hpp"

openbus::Content content(game_directory);
openbus::assets::Library library(content);
auto bus = library.model("Vehicles/MAN_SD202/MAN_D92.bus");
openbus::assets::Pose pose; // one per simulated bus
openbus::Numbers values{{"door_0", .5f}, {"cp_lenkrad_visible", 1.f}};
auto pieces = bus->animate(pose, 1.f / 60.f, values, 1.f, openbus::assets::View::Cab);

for (const auto& piece : pieces) {
    const auto world = vehicle_transform * piece.transform;
    for (const auto& part : piece.mesh->parts) {
        const auto& material = piece.material(part.material);
        if (!material.texture.empty()) {
            auto rgba = library.image(material.texture);
            // Upload or reuse the texture in the graphics backend.
        }
        // Draw part.index_count indices starting at part.first_index.
        // Use the caller's scene matrix and the optional binding channels.
    }
}
```

The caller supplies the vehicle world matrix, script state, clock and renderer. The same library can serve every vehicle and scenery object from a single installation. Use lowercase script keys, as produced by `openbus::key` and the script machine's local variables. Missing numeric input generally reads as zero. The environment brightness opacity multiplier defaults to one if absent.

| Entry point | Lifetime and behavior |
| --- | --- |
| `Library::mesh(path)` | Imports a single X or O3D. Returns shared immutable geometry. A missing, protected or malformed top-level mesh throws. |
| `Library::model(path)` | Accepts BUS, OVH, HUM, CFG, SCO, X or O3D. Reads configuration records immediately. Mesh references are resolved on demand. A bare mesh wrapped as a model also follows this lazy policy. |
| `Library::image(path)` | Decodes by file signature, with an extension hint for TGA. Returns a shared immutable image. The cache holds a weak reference so unused decoded pixels can be reclaimed. |
| `Library::image(path, season)`, `seasonal_texture(path, season)` | Select the best available variant of an existing base image. The latter returns only its resolved path. Seasonal and night variants, including missing candidates and their directory lookups, are cached for the lifetime of the library. |
| `Library::season_for_day(map, day)` | Reads the calendar in a map directory's global.cfg. Use once when creating or changing a service date. |
| `Library::texture(source, name)` | Resolves an authored name beside a known source, including the model owner's Texture directory and game-wide Texture fallback. Returns an empty path on a miss. |
| `Library::glyph(font, character)` | Uses the declared OFT font name and one UTF-16 code unit. Returns a glyph rectangle with a shared atlas or an empty optional. |
| `Model::info()` | Metadata for the source, groups, declared bounds, fixed, tree, surface and helper flags, LOD levels, text slots, light positions, emitter declarations, rail turnout segments, time-dependent flags and human metrics. |
| `Model::instances(values, ratio, view)` | Stateless target transforms, script-selected visibility and materials for one view. Streamed scenery reuses default model samples within each tile. |
| `Model::animate(pose, dt, values, ratio, view)` | Stateful sampling with per-animation delay and rate limits. The time step is in seconds. |
| `Model::lights(values, ratio, view)` | Model-space point, spot and effect descriptors. Includes entries with intensity zero. |
| `Model::standing(ratio)`, `walk(cycle, ratio)`, `seated(ratio)` | Shared CPU-skinned human poses. |
| `Model::liveries()` | Lazily catalogued CTI replacements and variable assignments. |
| `scenery_time(vars, info, seconds, month)` | Supply the known clock and seasonal script inputs. A false result suppresses the placement. |
| `ParticleSystem::begin(dt, eye, wind)` | Advance detached particles and retire stale source cursors. |
| `ParticleSystem::emit(records, vars, world, source, velocity, steady)` | Sample a model's emitter records for one uniquely identified placement or vehicle. |
| `tree_transform(info, seed)` | Stable local size and yaw for tree cards. Identity for other models. |
| `ParkingLot::instances(id, repetition, seed, label, occupancy)` | Deterministic selection of parked geometry and paint. Returns an empty list for a vacant marker. |
| `Model::failed_mesh_count()` | Number of failed component load attempts across every sampled view and LOD. Hidden geometry that has never been requested does not increment this count. |
| `Library::warnings()` | Deduplicated warnings for optional or missing content. Returns a snapshot under the cache lock, including while a prospective tile is preparing. |

The library stores shared geometry and configurations for its lifetime. Models retain their underlying geometry cache and remain usable when a temporary library handle goes out of scope. The cache has separate synchronization for path lookup, library objects, font indexing and per-model evaluation. Model sampling reuses temporary animation and visibility arrays under the per-model mutex, and reserves returned instances for the selected LOD and view. Each simulation object owns a separate `Pose`, including animation history for temporarily hidden parts. Concurrent mutation of a single pose, instance or material vector is the caller's responsibility. Reusing a pose with a different model clears its history. Recreate the library after changing files on disk. There is no background file watcher.

### Renderer handoff

The native data types contain no window, device, shader or buffer handles. The Diligent provider shares one vertex buffer and one index buffer per immutable `Mesh` and caches image uploads by path, color space and generated image identity. A draw record needs the mesh, the world transform, the material selected for the primitive and the relevant extra binding channels.

- Positions are metres in a left-handed basis with right along +X, up along +Y and forward along +Z. Local model coordinates and world transforms use this same convention. The configuration tuple `(x, y, z)` becomes scene `(x, z, y)`.
- `Mat4` is column-major with column vectors. `A * B` applies B first. Local-to-world composition is `owner * instance.transform`. Adapt the camera's handedness, depth range and front-face convention once in the graphics backend.
- Each vertex has position, normal and two floating-point texture coordinates. Texture coordinates are preserved, including negative repeat values. Rows in an `Image` run from top to bottom. The default sampling origin is top-left. No extra vertical flip is required.
- A `Mesh` uses unsigned 32-bit indices. Every `Primitive` indexes a contiguous triangle-list range. `first_index` is an element offset. Multiply it by four only for APIs that require a byte offset.
- An instance keeps a pointer to the shared mesh and optionally a parallel vector of material overrides. Always call `instance.material(i)` or select its override array when populated. The additional `bindings` vector is empty or indexed by the same material number.
- Choose wrapped addressing unless a binding requests clamp. The material carries independent test, blending and double-sided flags. A renderer can select opaque, cutout and transparent pipelines without reparsing the source data.
- A frame using GPU skinning in the future can replace the CPU pose generator while preserving the external model and draw interfaces. Today the authored bones are private to the importer and the renderer receives completed vertex positions and normals.

### Files, names and failure behavior

The shared resolver canonicalizes relative paths against one installation root, accepts Windows separators, and handles case differences including Western European filenames. Exact spelling wins. An ambiguous fallback, path escape or unresolved symlink fails the lookup. The importer uses the common text decoder for BOM-marked UTF-8 and UTF-16, plain UTF-8 and older Windows-1252 data. Binary texture names also accept UTF-8 and Windows-1252. Embedded NUL bytes inside names are rejected.

For an object material, the resolver first locates its owning Model directory, even when the geometry resides in a model subdirectory. It tries the owner's Texture directory, the geometry directory, its local Texture directory and finally the installation's Texture directory. At each location a same-stem DDS is preferred over the authored extension. An absolute exporter path embedded in the mesh contributes only its filename to that search. An empty texture path means the renderer may use the diffuse color, a procedural display, or a caller-provided replacement. Unresolved `null.bmp` surfaces are transparent picking planes. This keeps button hit areas available without a white rectangle over the console.

A malformed top-level configuration throws with its source and line number. A missing or unsupported submesh records a warning and permits the other pieces to render. Failed submesh attempts are memoized. A deliberate visibility mask or editor exclusion can also yield zero instances. Consumers should check the failure count and model metadata before opting into substitutes.

## Mesh formats

### O3D

[mesh.cpp](../native/assets/mesh.cpp) validates the little-endian header before loading a mesh payload. Header versions 1 through 7 use the supported layouts below. The local sample exercised versions 1, 3, 4, 5 and 7. Version 2 follows the short-count layout, version 6 follows the extended layout, and both are unverified on this installation. Extended files with a key decode their vertex data using the header key and options. The importer also rejects unknown flags and duplicate or unknown sections.

| Structure | Supported representation |
| --- | --- |
| Prefix | LE signature 0x1984, one version byte, flags from version 3 and a key or plain-file marker from version 4 |
| 0x17 vertices | Count followed by eight 32-bit floats per vertex in position XYZ, normal XYZ, UV order |
| 0x49 triangles | Count followed by three vertex indices and one unsigned 16-bit material number per triangle |
| 0x26 materials | Unsigned 16-bit count followed by diffuse RGBA, specular RGB, emissive RGB, power and a one-byte-length texture string |
| 0x79 origin | Sixteen floats. D3D row-vector storage maps directly into the native column-vector array. This describes the animation frame. Vertices are already in their authored model coordinates. |
| 0x54 weights | Unsigned 16-bit group count, then each group name with a one-byte length and an unsigned 16-bit influence count. Each influence is a vertex index followed by a 32-bit float. Duplicate references from adjacent faces collapse to one weight per group and vertex. |

Vertex and face counts are 16-bit in the short layout and 32-bit from version 3. Flag bit zero selects 32-bit vertex indices, including those inside a weight record. The influence count remains 16-bit even on version 4 human rigs and version 7 vehicle components. Treating it like the geometry count misaligns the rest of the record. The synthetic files exercise both ordinary and wide vertex IDs. Material indices remain 16-bit. Indices are validated before use. Missing material sections receive a neutral default if all triangles refer to material zero. Vertex normals are normalized. Triangle order is stable within each material batch. Grouping surfaces by material can change the order between overlapping translucent parts. A backend may sort these draws further.

After material batching, the O3D reader checks each object-local position component against an absolute limit of 10,000,000 m. A larger finite value can overflow squared distances in culling. The loader removes only outlying vertices and triangles referencing them, compacts the remaining indices and draw ranges, and remaps bone weights through the same old-to-new vertex table. It drops empty draw ranges and weights that belonged to removed vertices. If no face survives, the mesh is rejected. A successful partial import reports the numbers of omitted vertices and faces through `Library::warnings()`. This check runs only after ordinary file eligibility and index validation.

On the supplied Munich demo, `Str-Schillerstr_1.o3d` at placement 154567 contained eight finite but implausible vertices affecting four triangles. Their magnitudes exceeded 10²² m. The original native bounding radius became infinite. Removing those four triangles restored a finite radius and both Munich entry-point frame checks passed. This repair cannot restore the lost triangles.

The common reader checks byte bounds and finite floats, limits asset files to 256 MiB, limits geometry to four million vertices and four million triangles per imported file, and caps material tables at 65,535 entries. These are implementation limits. Very large add-on meshes can exceed them.

### DirectX X

[x.cpp](../native/assets/x.cpp) implements text and uncompressed binary X readers for 0302 and 0303 with 0032 or 0064 precision. The token reader streams binary scalar lists and skips balanced template or unsupported child sections. It resolves nested frame transforms after parsing, so child frames can appear before the transform that affects them.

The importer merges meshes, triangulates polygons with a fan, loads the first UV set convention used by installed assets, and handles inline and referenced named materials. Face corner normals can split a position into multiple render vertices. The normal transform is the normalized inverse transpose. Reflections are accounted for in triangle orientation. If file normals are absent, area-weighted face normals generate smooth vertex normals. Highly concave polygons can require better tessellation than a fan supplies. Legacy compressed X streams, animation tracks, X skin-weight templates, custom shaders and extra UV channels are outside the current importer.

## Model configuration and transforms

[config.cpp](../native/assets/config.cpp) reads active tags at column zero and ignores indented examples. A vehicle, parked scenery vehicle or human file supplies the relative model CFG through `[model]`. Scenery mesh filenames are relative to the object's Model folder. A CFG inside a subfolder of Model retains Model as the root for mesh paths. Matching is case-insensitive for command names and script keys. Display text and mouse event spelling remain available to the consumer.

Malformed required records report the path and line, including a nested model CFG where relevant. A separate metadata audit of this installation parsed 18,818 of 18,820 SCO files across the three roots, 26 of 26 human definitions, 385 of 387 BUS files and 371 of 372 OVH files. Two parked-vehicle SCO files and two BUS files referenced absent CFG files. One OVH had no model reference. These totals are configuration coverage only. Optional incomplete lights, animation factors, single-argument environment maps and missing visibility values can be skipped with a warning. A missing material selector keeps its ordinary settings. A light map without a variable uses full intensity.

| Command | Native interpretation |
| --- | --- |
| `[groups]`, `[friendlyname]`, `[fixed]`, `[surface]` | Descriptive metadata and classification. |
| `[boundingbox]` | Full dimensions followed by centre. Convert to minimum and maximum points after swapping the authored vertical and longitudinal axes. |
| `[new_attachment]` then `attach_trans` | The first usable horizontal translation along a single axis gives `module_spacing` for repeated rows and garages. The full attachment transforms are evaluated by the world loader. |
| `[LOD]` | First threshold less than or equal to the projected size ratio wins. The last declared level is the fallback. Components outside a level stay eligible. |
| `[mesh]` | Starts a component. Loading remains deferred until a matching view and animation state needs it. |
| `[viewpoint]` | Bit mask 1 for exterior, 2 for cab, 4 for AI. Zero accepts every view. All requests the union of these masks and still obeys visibility and LOD. |
| `[visible]` | Compares the rounded script value with the configured integer. In the default floating-point environment ties round to even. |
| `[mesh_ident]`, `[animparent]` | Links a child to a previously declared component. Hidden parents can still drive an attached child. An unknown parent produces a warning. |
| `[mouseevent]` | Names the interaction area carried by an instance. Picking and script trigger delivery belong to the application. |
| `[onlyeditor]`, `[isshadow]` | Suppress editor helpers and dedicated shadow-only geometry from ordinary draw calls. |
| `[NightMapMode]` | Sets the object-wide lighting schedule. Defaults to 0. A malformed or unsupported optional value reports a warning without dropping subsequent mesh records. |
| `[tree]` | Generates three intersecting cutout cards from the referenced tree texture, midpoint height and midpoint width-to-height ratio. The editor mesh is suppressed. Retains the original dimensions for seeded planting. |

Each `[newanim]` opens an independent motion. The `origin_trans` and `origin_rot_x/y/z` lines compose an origin frame in declaration order. In scene coordinates these rotations act around X, Z and Y respectively. `origin_from_mesh` resets the frame to the O3D origin or first X mesh frame. Later origin adjustments multiply that frame. Origin instructions may follow the motion declaration.

Rotation and translation act along local X. A rotation uses degrees and a translation uses metres. With frame F and motion M, the model-space motion is `F * M * inverse(F)`. Translation uses the equivalent transformed direction vector. The evaluator applies motions in file order, then the animation parent's matrix. A singular rotation frame emits a warning and leaves that motion unapplied.

The ordinary target is `variable * factor + offset`. A zero factor disables the motion. Stateless `instances()` uses targets directly. Stateful `animate()` reuses the caller's pose history, starting from zero. A positive `delay` multiplies the distance to the target by `min(1, dt * delay)`. A positive `maxspeed` then caps the absolute change to `maxspeed * dt`. Invisible animated parts still advance their stored values so an interior/exterior camera change does not restart them. Time must be finite and nonnegative. Angles measured by a vehicle script in radians commonly use an authored multiplier of approximately 57.29578.

### Materials and light attachments

[model.cpp](../native/assets/model.cpp) matches `[matl]` by the authored texture name and its zero-based occurrence within the mesh. Separate records can affect distinct channels on one surface. `[matl_change]` introduces a selector variable. The rounded value 1 chooses the first `[matl_item]`, 2 chooses the next, and zero or an out-of-range value uses the ordinary material. The selected item inherits the base settings present at its declaration. Later base edits do not overwrite that selected state.

| Channel | Behavior |
| --- | --- |
| `[matl_alpha]` | 1 retains samples strictly above 128/255 after opacity evaluation. 2 requests source-alpha blending. Other explicit values clear both flags. |
| `[alphascale]` | Multiplies diffuse opacity by a clamped script variable. This drives rain, dirt and several window layers. |
| `[matl_allcolor]` | Reads all 14 fields. Exposes diffuse RGBA, specular RGB, emissive RGB and power. The shared material has no independent ambient-color slot. |
| `[matl_noZwrite]`, `[matl_noZcheck]` | Suppress depth writes or recognize the legacy check flag. Depth testing remains enabled on ordinary imported geometry. |
| `[matl_texadress_clamp]`, `[matl_texadress_border]` | Clamp to edge or sample a constant four-byte colour outside the UV extent. The last explicit command wins. |
| `[matl_lightmap]`, `[matl_nightmap]` | Up to four [independently switched light maps](rendering.md#switched-material-light-maps) preserve separate deck and instrument lighting. A selected script-controlled night-map item raises `night_active` so a dashboard indicator can illuminate during daylight. The scenery selector `NightlightA` retains the environmental schedule. |
| `[matl_envmap]`, `[matl_envmap_mask]`, `[matl_bumpmap]` | Image paths and scalar reflection or bump strength. |
| `[matl_transmap]` | Separate transparency texture. A script reference such as `\S:1` supplies a script alpha index. The D92 transparency TGA files carry useful data in the alpha byte even when their TGA descriptor reports zero attribute bits. |
| `[matl_freetex]`, `[useTextTexture]`, `[useScriptTexture]` | String variable or dynamic texture slot. The owner supplies changing pixels. |
| `[texcoordtransX]`, `[texcoordtransY]` | Current script values as UV offsets. |

#### Textures extending past the mesh

The [recovered reader](../recovered/src/mc_complobj/TComplObj.c#L4492) sets address mode 2 for `[matl_texadress_clamp]`. The native reader also accepts `[matl_texaddress_clamp]`, an extra-d spelling found in some scenery. `[matl_texadress_border]` selects mode 3 and consumes four integer rows. Each row is clipped to [0,255]. The reader packs them from the low byte up, giving D3D blue, green, red and alpha. The native `MaterialBinding::border` field stores **red, green, blue, alpha**. An absent value preserves ordinary repeat or edge clamp. A transparent black value is a real border. A later `[matl_item]` can supersede the parent sampler. The unobserved mirror and mirror-once modes remain unsupported.

This difference is visible on `Sceneryobjects/YorkshireCounties/Road-hog123/Addon_British-Style_Roadside_Clutter/BusStopFlag.sco`. Its second `BusStopFlag.bmp` material uses text slot zero. Vertical coordinates span roughly −3.799 to 2.201. Repeating this texture stamped a test label six times across the logo, lettering and footer. With its zero-alpha border only one copy remains, in the yellow strip. The same convention occurs on rollbands, number plates and ticket displays. A scan found 1,009 border directives in the supplied vehicle configuration files and 12 in scenery. These are declarations, including variants that may be inactive or unavailable.

`--audit-opacity` checks the optional Yorkshire example's border at the twelve outlying indices and the visible centre. [The rendering contract](rendering.md#sampler-identity-and-texture-borders) explains the GPU and CPU sampling paths. The renderer keeps all four bytes in the per-draw sampler identity.

#### Depth checking on parked shadows and glass

A ground shadow can appear as a black stripe across the player bus if the background decal bypasses depth testing. This was visible in a Spandau depot view with stationary D86, SD77 and SD80 vehicles. Their `Shadow.tga` material combines `[matl_alpha] 2`, `[matl_noZwrite]` and `[matl_noZcheck]`. The native material leaves depth testing enabled and disables writes. The blended shadow is then visible on the yard under the bus. Nearer buses occlude it normally. The rule also applies to other materials using these tags, including shelter glass and sign layers.

The two original fields are distinct. In the [188-byte material record](../recovered/metadata/records.tsv), `Alpha` is at `+0x5c`, `noZwrite` at `+0x5d` and `noZCheck` at `+0x5e`. The [command reader](../recovered/src/mc_MatlMan/TMaterialMan.c#L710) recognizes both flags. Ghidra MCP disassembly confirms the writes at `007fbf9c` and `007fbfbc`. `LoadMaterial` copies the record at `007fd9d5`, then reads `+0x5d` at `007fe2d4` to set [render state 14, depth writes](../recovered/src/mc_MatlMan/TMaterialMan.c#L1083). There is no corresponding read of the copied `+0x5e` byte in that routine. The importer therefore accepts the second command without forcing a depth-test change. A custom backend must still honour explicit `MaterialBinding::depth_test` values supplied by other scene producers.

#### Texture opacity and invisible geometry

A textured surface can have a zero diffuse alpha in O3D or X even when it represents solid pavement. The [recovered texture-stage setup](../recovered/src/mc_MatlMan/TMaterialMan.c#L1358) selects texture alpha as the first argument (states 5 and 4 both set to 2). A separate branch modulates it by a constant for a scale factor. The [shader parameter path](../recovered/src/mc_MatlMan/TMaterialMan.c#L2161) also supplies a separate scale. The [render-state branch](../recovered/src/mc_MatlMan/TMaterialMan.c#L2424) enables alpha testing in mode 1, sets the reference byte to `0x80` and comparison 5 (strictly greater). Mode 2 selects factors 5 and 6, source alpha and one minus source alpha. An alpha byte of 128 fails mode 1 and 129 passes. [Initial exterior framing](#initial-exterior-view) uses the same comparison for visibility of foliage.

The native loader uses a narrow compatibility rule. [After resolving the texture](../native/assets/library.cpp) it changes an exactly zero imported diffuse alpha to 1 and clears automatic blending for that material. This lets the model records choose between a solid draw, cutout and blending. Positive partial opacity is retained. Untextured surfaces, missing textures, `null.bmp` control targets and programmatic mesh overrides keep their own opacity. This is an inference for exporters that left the field at zero. A standalone mesh using an intentional zero with a real texture will need an explicit model rule to stay hidden. Model-specific `[matl_allcolor]` values, including zero, and `[alphascale]` are applied afterwards to the instance. They do not mutate a mesh shared with another placement.

A read-only comparison of the installed SCO, BUS, OVH and HUM definitions used the default near LOD, all viewpoints and empty script inputs. It counted a changed batch only when the formerly zero-alpha textured material became fully opaque in the diffuse channel. Batches still gated by an inactive variable stayed out of the counts. Each model filename was evaluated once and a shared component can occur in multiple definitions. These counts measure submitted geometry, before visibility culling, texture cutouts or blending.

| Source | Changed model files | Batches | Triangles |
| --- | ---: | ---: | ---: |
| SCO with `[surface]` | 346 | 959 | 103,089 |
| Other SCO | 743 | 2,538 | 314,699 |
| BUS | 82 | 905 | 218,402 |
| OVH | 33 | 183 | 51,544 |
| Total | 1,204 | 4,585 | 687,734 |

On the installation used here the optional `--audit-opacity` cases gave the following results.

* `Streets_Obhf_Muehlenstr_1.sco` at the Berlin 300 start drew 508 cutout and 3,556 solid triangles using `Ostbahnhof_Parkplatz.dds`. The repair affected the cutout batch and 3,516 of those solid triangles. A vertical check at the start found the road at 2.70 m and the bare terrain at −0.173 m. The exterior capture now shows the asphalt and traffic islands below the bus. The vehicle's position did not need a height adjustment.
* `chatham_bridge_2.sco` in HK West Kowloon supplied 1,510 cutout triangles from an ordinary X file.
* `MAN_DN95.bus` supplied 11,279 opaque panel triangles and 854 blended inside-window triangles. The cab capture showed the terminal and its controls. All 1,536 `regen.tga` triangles had zero diffuse opacity in the dry state. Setting `Rain_Window_Norm_Wetness`, `Rain_Window_Wiped_Wetness` and `Rain_Window_Front_Wetness` to 0.65, 0.32 and 0.81 yielded those respective opacities on 1,256, 96 and 184 triangles. Each region retained its own control.

To reproduce the two camera checks from a desktop build, run the following with `GAME` set as above. The capture directory is local to the build.

```sh
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy OPENBUS_VULKAN_SOFTWARE=1 \
  build/omsi-native --game-dir "$GAME" --map "Berlin 300" --schedule none \
  --camera exterior --no-traffic --range 380 --size 992x558 --frames 1 \
  --hidden --no-audio --no-ui --capture build/ostbahnhof.png
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy OPENBUS_VULKAN_SOFTWARE=1 \
  build/omsi-native --game-dir "$GAME" --bus MAN_DN95/MAN_DN95.bus \
  --camera cab --no-traffic --range 300 --size 1024x600 --frames 2 \
  --hidden --no-audio --no-ui --capture build/dn95.png
```

#### Lamp attachments

`Model::lights()` returns model-local lamp positions, normalized directions, nominal color normalized to 0 through 1, and intensity. Transform positions by the owner's world matrix as points and directions as vectors. `[light_enh]` and `[light_enh_2]` produce flare descriptors. The extended form adds direction, up, rotation mode, inner and outer cone angles in degrees, an omnidirectional flag and cone visibility. The effect flags select star effects with bit 1, fog exclusion with bit 2 and effects-only behavior with bit 4. Size and depth offset use metres. The optional bitmap is resolved as a texture.

`[interiorlight]` produces an omnidirectional local point source with a radius and script variable. For these lights and flares, intensity already includes the nonnegative script input and any authored factor. Missing names default to dark, with the literal 1 treated as constant illumination. `[spotlight]` supplies position, direction, range, color and cone angles. The D92 declares two spots in order, main beam at index 0 and dipped beam at index 1. The owner selects the beam based on its electrical state. Time constants are exposed for presentation smoothing. Light sampling currently uses instantaneous animation targets rather than replaying the pose's delay and speed history.

Typical D92 variables are `lights_fern`, `lights_abbl_bulb_1`, `lights_abbl_bulb_2`, `lights_stand`, `lights_brems`, `lights_rueck`, `lights_rueckfahr`, `lights_nebelschluss`, `lights_fahrerlicht`, `lights_beleuchtung_unterdeck` and `lights_beleuchtung_oberdeck`. The left and right indicator bulb channels use the `lights_blinker_l_bulb_` and `lights_blinker_r_bulb_` prefixes with numbered suffixes.

`[maplight]` contributes a static omnidirectional emitter of kind `LightKind::Map`. It reads three position components, three normalized color factors and a full-intensity radius in metres. This record stays in the object coordinate system across mesh visibility changes and LOD switches. The caller controls environmental brightness and distance attenuation. `[nomaplighting]` sets `ModelInfo::receives_map_light` to false on the receiving object. `ModelInfo::has_lights` includes every light kind, while `light_positions` retains the visible flare positions used when estimating streetlight shape.

A scenery or OVH material without an explicit night map, script canvas, text slot or variable texture also checks for a same-stem file in the `Night` subdirectory beside the diffuse image. The lookup runs when the mesh is first needed. It uses the ordinary texture search and never mutates the shared base material. Three more night images resolved for 15 placements on the supplied Berlin map. Explicit bindings retain priority.

### Ground lightmap reconstruction

The original map loader binds the per-tile lightmap on [terrain](../recovered/src/mc_mapclass/TMap.c#L7535) and [road surfaces](../recovered/src/mc_mapclass/TMap.c#L8331). [TMap.CreateLightMap](../recovered/src/mc_mapclass/TMap.c#L8351), entry `007904f8`, constructs a 256 × 256 RGB field. The [native implementation](../native/assets/ground_light.cpp) accepts plain `[maplight]` declarations through `Model::lights`. A `GroundLamp` contains scene X and Z in metres, the original emitter height, normalized RGB and the full-intensity radius. Apply the object's transform to the lamp position before restoring its untransformed Y. This matches [the original emitter collection](../recovered/src/mc_mapclass/TMap.c#L8522). It keeps a lamp on a hill from fading as its absolute elevation increases.

For a southwest tile origin `(ox,oz)`, tile width `W` and integer column and row `i,j` from 0 through 255, [the sampling loop](../recovered/src/mc_mapclass/TMap.c#L8677) evaluates

```text
x = ox + W × (3i / 256 - 1)
z = oz + W × (2 - 3j / 256)
dx = x - lamp.x
dz = z - lamp.z
```

The square cutoff is `abs(dx) <= 15.96 r` and `abs(dz) <= 15.96 r`. The extended-precision constant at `00790f30` contains little-endian bytes `29 5c 8f c2 f5 28 5c ff 02 40`. Inside that square, the contribution is `color × r² / max(r², dx² + lamp.y² + dz²)`. Clamp each accumulated component to [0,1] after every lamp. Truncate `255 × component` to an integer, as in [the byte conversion](../recovered/src/mc_mapclass/TMap.c#L8813). The native in-memory image adds an opaque alpha channel. A lamp-free or fully black result needs no image. The safety budget is 65,536 input lamps and 33,554,432 candidate pixel visits per bake. Exceeding either bound returns an empty result and permits analytic fallback.

[Landscape](../native/app/landscape.cpp) uses an existing square `<tile>.map.LM.bmp` when available. A missing or unreadable image, active Chrono changes or an edited lamp can trigger a new image from the streamed 3 × 3 neighbourhood. Only the current frame and resident tiles reference the generated result. A distant unloaded neighbour cannot contribute until streamed in. No file is written. See the [renderer contract](rendering.md#ground-lightmaps) for the half-texel offset, sunlight response and interaction with dynamic lights.

On the local unedited Grundorf installation the 19 reconstructed centre regions matched all 411,825 RGB bytes exactly, including 59,868 nonzero components. These regions use indices 86 through 170 inclusive in each axis, which lie inside the owning tile. On the first 32 Berlin-Spandau tiles, 686,646 of 693,600 components matched, with mean absolute error 0.20 byte levels among components nonzero in either image. Differences on other maps may reflect stored rasters made before later placement changes, different neighbour populations or transforms. A perfect match is useful evidence for the coordinate convention. It is not required to render a map.

### Scenery lighting schedules

`ModelInfo::night_mode` carries the value from the SCO. The [material evaluator](../native/assets/model.cpp) copies it to resolved night bindings. For generated scenery pass the mode to `standin_bindings`. Set the renderer's draw placement ID to the map object ID. The [environment implementation](../native/render/frame.cpp) chooses stable, independent start, end and brightness samples by placement. Tile streaming, camera movement and revisiting an object preserve its schedule.

| Mode | Start hour | End hour | Calendar |
| --- | --- | --- | --- |
| 0 Streetlights | 0 | 24 | Every day |
| 1 Continuous | 0 | 24 | Every day |
| 2 Residential | 5.5 + 4u | 22 + 2v | Every day |
| 3 Commercial | 6 + 2u | 17 + 2v | Weekdays excluding public holidays |
| 4 School | 6 + 2u | 14 + 2v | Commercial calendar excluding school breaks |

Here `u` and `v` are independent unit samples. Clock seconds wrap at 86,400. The occupancy window includes both endpoints. `Environment::in_use` checks occupancy. `Environment::night_factor` also tests whether the estimated outdoor brightness falls below 0.60 for streetlights or `0.30 + 0.45w` for the other modes, with an independent unit sample `w`. Thus a school room can light on a dark morning yet be unlit late at night. The native estimate averages the three channels of horizontal sky and direct irradiance. The brightness model and deterministic sample sequence are native approximations. Individual windows will not switch at exactly the same instant as the Windows simulation.

A static tile loaded in daylight still needs to illuminate after sunset. When the first `[matl_item]` of a scenery `[matl_change]` selects `NightlightA` and the caller supplied no such variable, the evaluator defers just its night map to the renderer. The ordinary material retains its daytime alpha, depth and color settings. Providing zero explicitly leaves the ordinary material, while one selects the full item and keeps its mask on the environmental schedule. This recovered authored night channels for 277 additional residential and office references on Berlin-Spandau. The indoor/open-air pool has a commercial schedule and no declared or resolved night image.

The [object constructor](../recovered/src/mc_complMapScenObj/TComplMapScenObjInst.c#L40) and [frame update](../recovered/src/mc_complMapScenObj/TComplMapScenObjInst.c#L286) supply the ranges, thresholds and schedule tests. Read-only Ghidra inspection of the two 80-bit floating constants at `00611740` and `0061174c` gives the 0.45 multiplier and 0.30 offset. [Calendar setup](../recovered/src/mc_progMan/TProgMan.c#L14451) distinguishes a single public holiday from a school vacation. These measurements refine the rough hours in SCO comments.

### Time inputs for scenery

The SCO reader records `ModelInfo::scenery_updates` when an animation uses either clock-hand variable, a material moves with `rolltreppe`, a part tests `sommerhalbjahr`, or a light map depends on `nightlighta`. [Landscape::place](../native/app/landscape.cpp) keeps these objects in the animated list. [Presentation::scenery](../native/app/presentation.cpp) calls [scenery_time](../native/assets/model.cpp) once per nearby placement after setting the local illumination variables. A caller using the library can do the same.

```cpp
openbus::Numbers values;
values["nightlighta"] = glow;
const auto& info = model->info();
if (openbus::assets::scenery_time(values, info, seconds_since_midnight, month)) {
    auto visible = model->instances(values, ratio);
    // Apply optional geometry only inside this visibility gate.
}
```

The supported inputs follow ordinary controller scripts stored under the installation's Sceneryobjects directory.

| Input | Native rule and reference |
| --- | --- |
| `sommerhalbjahr` | One from April through October, zero otherwise. Both `Agriculture/script/visibleflag_sommerhalbjahr.osc` and `Animals/script/visibleflag_sommerhalbjahr.osc` test month > 3 and month < 11. |
| `clock_hand_hour` | Local seconds modulo a day divided by 120, in degrees. One turn per 12 hours. See `Streetobjects_RUE/script/clock.osc`. |
| `clock_hand_minute` | Local seconds modulo a day divided by 10, in degrees. One turn per hour. At 00:15 the minute hand points right and the hour hand has advanced 7.5°. |
| `rolltreppe` | The fractional part of local seconds × 0.05. The direction reverses on U-Bhf Ruhleben. Positive night lighting stops the texture at phase zero. See `Buildings_MC/Script/rolltreppe.osc` and `Railroad_MC/Script/u_ruhleben.osc`. |
| `nightlighta` | The placement's calendar and brightness result, supplied before the call. It can switch a light map when a shelter originally loaded during daylight. |

If every mesh is conditional on `sommerhalbjahr = 1`, `summer_only` is true. Initial loading primes its visible geometry even in winter. Outside the active months, `scenery_time` then returns false and the application skips the entire placement, including substitute geometry and smoke. Mixed models retain their ordinary per-part filters. The gate uses the calendar month even if a different texture season was manually selected. A month outside 1–12 or a nonfinite clock is an error for models needing updates.

This is a small set of native controllers. Add-ons may reuse these variable names with different OSC formulas. For example, some custom summer scenery uses a shorter season. Escalator phase comes from the clock, which permits deterministic seeking and streaming. OSC files that integrate elapsed time since startup can have different phases. The loader does not execute external scenery scripts.

### Smoke, steam, wheel spray and flames

[particles.hpp](../native/assets/particles.hpp) separates immutable emitter metadata from [simulation state](../native/assets/particles.cpp). A loaded `Model` can be shared by hundreds of placements. Each presentation owns one `ParticleSystem`. No particle can modify a script variable. The player bus and trailers use their current numeric script inputs and forward velocity. A separate list of constant-frequency scenery sources allows a static building to keep its cached geometry while a chimney emits. Sources on unavailable scenery require an aligned port in the optional substitute. Unresolved geometry alone never causes a plume to appear.

#### Legacy records

The reader consumes exactly 19 arguments after `[smoke]`. Indices below start at one. The first six are real numbers. Later values can be constants or names of read-only numeric inputs, except for the reserved slot. Variable names use the same folded keys as `Machine::locals`. An absent or nonfinite input evaluates to zero. A truncated record emits a warning and resumes scanning so the following mesh header remains available.

| Positions | Meaning |
| --- | --- |
| 1–3 | Local X, longitudinal coordinate and vertical coordinate in metres. Stored as X, Y-up, Z-forward. |
| 4–6 | Direction in the same file order, normalized before use. |
| 7–8 | Directed speed and random per-axis velocity spread, metres per second. |
| 9–10 | Emission frequency per second and particle lifetime in seconds. |
| 11–12 | Speed retention factor and signed gravity multiplier. A negative gravity multiplier raises smoke. |
| 13–14 | Starting diameter in metres and diameter growth in metres per second. |
| 15 | Starting opacity. Legacy particles fade to zero. |
| 16 | Reserved line. The original [record reader](../recovered/src/mc_complobj/TComplObj.c#L5719) advances two lines after reading opacity. Reading this slot as red would shift every color channel. |
| 17–19 | Red, green and blue components. |

On the D92, the first source reads `auspuff_vel`, `auspuff_freq`, `auspuff_leben` and `auspuff_alpha`. The second reads `engine_kuehlwasser_freq`. Four sources use `tire_wet_freq` and `tire_wet_live`. The installed test provides 10 exhaust particles per second, 20 per wheel, no coolant steam and lifetimes longer than the half-second sample. The expected count is `0.5 × (10 + 4 × 20) = 45`. This check isolates the materialized sources from the engine and weather control logic.

#### Extended records

`[particle_emitter]` supplies six position and direction values, followed by named options. For a two-value option, the first parameter is the mean and the second is an absolute variation. Both may be script variables. A scalar sample adds a uniform offset between minus and plus the variation. The flame sources on the supplied DDR memorial use these records together with two independent legacy smoke sources.

| Option group | Interpretation |
| --- | --- |
| `--PS_veloc--`, `--PS_veloc_constvar--` | Directed speed and three-axis random spread. The latter normalizes the random vector to constant magnitude. |
| `--PS_freq--`, `--PS_livetime--`, `--PS_emitter_livetime--` | Birth rate, particle lifetime and duration of emission. The last is sampled once at source creation. Negative duration permits continuous emission. |
| `--PS_brakefactor--`, `--PS_g--` | Retention factor and gravity multiplier. |
| `--PS_size_start--`, `--PS_size_grow--` | Starting diameter and signed growth. A shrinking particle disappears at zero size. |
| `--PS_alpha_initial--`, `--PS_alpha_final--` | Opacity endpoints, interpolated linearly over the lifetime. |
| `--PS_RGB--` | Three consecutive mean and variation pairs. |
| `--PS_calcdist--` | Maximum source distance in metres, default 100, limited to 1,000. |
| `--PS_emissive--` | Keep the supplied color independent of ambient illumination. |
| `--PS_bitmap--` | Consume the authored file name and alpha setting. The current renderer uses its own soft-edged particle shape. |

The parser marks `[PS_attachTo]`, `--PS_waitForParentDeath--`, `--PS_instExplosion_partcount--` and `--PS_HSV--` records as unsupported for simulation. It also ignores emitters in detail levels after the first to avoid duplicate sources. Secondary firework chains, animated submesh parenting, custom particle atlases and per-AI-vehicle script effects remain outside this implementation.

#### Tick, wind and renderer contract

```cpp
// Keep this object alive for the lifetime of one active scene.
openbus::assets::ParticleSystem field;

// Once per presentation update, including a paused update with dt = 0.
field.begin(dt, camera_position, world_wind);
field.emit(bus->info().emitters, machine.locals, vehicle_world,
           vehicle_id, vehicle_world.vector({0, 0, speed_metres_per_second}));
field.emit(house->info().emitters, {}, house_world, placement_id, {}, true);
for (const auto& p : field.particles()) {
    // Copy position, radius, opacity, color, rotation and aspect into the frame.
}
```

Give every source a stable unique 64-bit ID. The application combines the map object ID and repetition and uses the highest two bits to distinguish the player and trailer family from scheduled rail vehicles. A cursor is keyed by source ID and emitter ordinal. A second call with the same key in one tick cannot spawn twice. If a source is absent for a complete tick its cursor is discarded. Previously emitted particles continue moving in world space. `particles()` is a borrowed span whose lifetime ends on mutation. `clear()` resets particles, cursors and deterministic random sequences on a scene reset.

Each cursor has an independent phase in [0, 1). Add `frequency × dt`, emit the integer part and retain the fraction. Birth times within the step interpolate between the previous and current outlet position. The initial velocity includes source travel so exhaust can trail a moving vehicle. A fresh stationary source with `steady=true` receives up to five seconds of history, limited by mean lifetime. This avoids waiting for every chimney to fill after terrain streaming. A regular zero-duration tick neither advances nor duplicates particles. A jump longer than five seconds clears transient history.

For a particle with retention `b`, use `k = -20 ln(clamp(b, 0.1, 1))`. Let `W` be horizontal wind and `A = (0, -9.81 × gravity, 0)`. The native integrator solves `dv/dt = -k(v-W) + A` over a constant step. Define `T = (1-exp(-k dt))/k` and `U = (dt-T)/k`. The position increment is `W dt + (v-W)T + A U` and the velocity increment is `A T - (v-W)(1-exp(-k dt))`. For `k dt < 0.001` the solver uses a short series with limits `T = dt` and `U = dt²/2`. This keeps weak drag stable and makes motion largely independent of time subdivision. The original frame code uses discrete velocity updates followed by position updates, so individual trajectories differ.

The native safety limits are 1,024 emitter records per model, 4,096 cursor entries, 2,048 live particles, 500 births per second per emitter, 100 births per emitter per update, 30 seconds of lifetime and 12 m radius. Horizontal wind is limited to ±100 m/s per component. Nonfinite input to `begin` and negative time steps throw. Invalid source positions or velocities produce no births. Random sequences are deterministic for identical calls. Changing step sizes for variable-rate emitters can change the samples.

[Presentation](../native/app/presentation.cpp) multiplies nonemissive RGB by ambient plus 32% of direct light. The output [frame](../native/render/frame.hpp) uses linear color, world metres, vertical radius, width-to-height aspect, radians and clamped opacity. [Planner::view](../native/render/plan.cpp) clips and sorts each camera's particles back to front. [The Diligent provider](../native/render/diligent/device.cpp) draws depth-tested, alpha-blended, camera-facing quads with depth writes disabled, including in mirrors. A future backend can consume the same frame without reading the emitter records.

To reproduce a CPU frame check after building `omsi-native`, run the following from the simulator root (`game/`).

```sh
build/assets-local/omsi-native --game-dir "$GAME" --spawn 3 --frames 30 --no-traffic --inspect-frame
```

On the supplied Grundorf map the midday check produced 210 frame particles at Einsteindorf Krankenhaus, 174 at spawn 6 and six at spawn 0. These are frame entries before camera clipping. The same source can be outside one camera but visible in a mirror. A fresh two-frame farm inspection can report zero because the first exhaust birth has not yet occurred.

## Images and display fonts

The Caetano FareGo terminal uses JPEGs for complete screen pages. OpenBus gives `IBIS*.jpg` and `rgb.jpg` in FareGo O3D meshes a steady backlight at 0.59 linear intensity. Cab lights still illuminate the casing and printed ticket. The importer retains opacity and applies later model overrides as usual.

[image.cpp](../native/assets/image.cpp) and [dds.cpp](../native/assets/dds.cpp) produce tightly packed, straight-alpha RGBA8. The decoded memory required is exactly `4 * width * height` bytes. The maximum width or height is 16,384 pixels. The maximum area is 64 million binary pixels (67,108,864). The reader rejects invalid dimensions, out-of-range palette lookups, packet overruns, impossible pitches and truncated input.

| Family | Coverage and conventions |
| --- | --- |
| DDS block compression | DXT1 through DXT5 including BC1 cutout, BC2 explicit alpha and BC3 interpolated alpha. DXT2 and DXT4 are converted from premultiplied color. ATI1/BC4U is shown as grayscale. ATI2/BC5U populates red and green. The final 4×4 block is cropped at non-multiple-of-four edges. |
| DDS packed color | Raw 8-, 16-, 24- or 32-bit surfaces with masks, luminance, alpha-only A8 and a subset of DX10 2D formats. The top level of the first surface is read. Mip-chain storage and additional array or cube faces are outside the current Image type. |
| OS/2 core BMP | Legacy 12-byte `BITMAPCOREHEADER` with 16-bit dimensions. Packed 1-, 4- and 8-bit palettes use three-byte BGR entries. Also handles ordinary 24-bit BGR. One local font bitmap uses this header. |
| Windows BMP | Packed 1-, 4- and 8-bit palette entries, 16-bit 5:5:5, 24-bit BGR, 32-bit BGRA, explicit bitfields, top-down and bottom-up rows with DWORD padding. An all-zero reserved byte in ordinary 32-bit BI_RGB files becomes opaque. An explicit all-zero alpha mask remains transparent. |
| TGA | Indexed, grayscale and true-color images with raw or RLE packets. Honors both origin flags. Preserves 32-bit alpha, including files with descriptor zero. A valid TGA 2 footer also identifies a mislabeled image within the allowed texture extensions. Its 26 bytes are excluded from the pixel reader. |
| PNG and JPEG | Optional libpng simplified API and libturbojpeg. No network fetch or external conversion program is involved. |

The caller selects linear or sRGB treatment when it creates a GPU view. DDS block data is decompressed to pixels, so a renderer that wants native GPU BC uploads or precomputed mip chains should add a companion compressed-surface API. Signed BC4 or BC5, BC6H, BC7, BMP RLE, interleaved TGA and compressed X streams currently produce unsupported-format errors or are outside the tested layouts.

[font.cpp](../native/assets/font.cpp) scans the installation's Fonts directory once, on the first glyph request. It sorts OFT paths for deterministic discovery and matches the declared `[newfont]` name case-insensitively. If a name occurs in multiple files the first declaration wins. Multiple font declarations within one file are supported.

Each `[char]` keeps its literal first UTF-16 character, including a space, the left and right horizontal coordinates and the top row. Width is `max(right - left, 0)`. Height is shared by the face. Character advance is the signed difference `right - left` plus the declared separation. A reversed span of one or two pixels is a zero-ink spacing control and may move the pen backwards. Larger reversed spans are rejected. No pair-kerning table is inferred.

The atlas uses the authored color bitmap's RGB and the monochrome mask's red channel for coverage. Some IBIS and LCD faces use a smaller constant-color bitmap. The nearest edge color fills the remainder of the mask. A valid mask with an absent color file produces a warning and a white RGB atlas with the supplied coverage, so the display can still tint the text. A missing mask leaves the face unavailable. With an empty mask filename the single image supplies its own color and alpha.

Some files put their final row just beyond the mask. When an otherwise valid glyph begins inside the image, up to 64 transparent rows may extend the bottom edge. A space may similarly extend the right edge by up to 64 transparent columns. Both adjustments obey the global image limits. Other off-atlas rectangles are rejected. Six local faces lacked required images and three further faces had one unusable character each. The font inventory reports them individually.

`[texttexture]` describes the source variable or numeric string slot, declared face, dimensions, original-color flag and tint. `[texttexture_enh]` adds orientation and grid. `[scripttexture]` declares a pair of dimensions for a mutable software canvas. The asset importer exposes these declarations without mutating the script machine. A caller draws glyphs into its text texture, or supplies a script canvas, then binds the result to the selected material slot. The D92 probe checks the digit zero for every declared text slot, and checks Annax Large's A glyph for width 28, height 64 and advance 38.

### Avoid clipping the destination display

The D92 exterior uses two blended surfaces bound to text slot 5, one on the front and one on the side. `Matrix_Terminus` can carry three padded rows separated by `@`. Keep the spaces and all three rows. Annax Small uses 20 × 30 pixels with a 25-pixel advance. Centring three 30-pixel rows in a 128-pixel texture leaves 19 pixels above and below. The two exterior pieces sample approximately rows 19 through 79 after wrapping negative V coordinates. Clamping them, trimming stored padding or drawing only two rows can leave a sign blank or offset. The installation probe checks these UV intervals and verifies that digit, destination and umlaut glyph masks contain illuminated pixels.

[text_image](../native/app/displays.cpp) lays out UTF-16 code units in rows, using either `@` or line feed as the separator. It ignores carriage returns, uses the space glyph for an absent character when possible, removes only the final inter-character gap from a row's visible width and preserves all empty lines. Each row is centred by default. Orientation 1 places the row against the left edge and 2 against the right. Higher orientation values use the full advance to centre the row, rounding an odd remainder up for 5. The starting column is snapped to the nearest grid multiple before clipping. A texture is limited to an 8192-pixel side, 16,777,216 pixels total and the first 16,384 UTF-16 code units.

For tinted lettering the texture stores the declared RGB tint even where the mask is transparent. Each tint channel is clamped to 0 through 255. Alpha alone represents the glyph coverage. For example a bilinear sample halfway between an opaque yellow dot and a blank texel keeps its yellow RGB at alpha 0.5. Blacking out the transparent texel would halve the sampled RGB as well and make the dot almost disappear after blending. Preserve this convention in lower mip levels. Full-colour glyphs use the supplied colour atlas for covered pixels. A zero-coverage glyph sample cannot erase a previous mark when spacing overlaps. Empty or unresolvable text produces a transparent image. Script canvases supply their own RGBA data. When `[matl_transmap]` replaces the glyph coverage with an image or a script mask, that other alpha can reveal the RGB stored inside a gap. A separate `-mask` cache entry therefore keeps black under zero-coverage pixels for such materials. A second material using the same text slot with normal coverage does not share that entry.

[The host test](../tests/app/core.cpp) constructs a three-pixel glyph with opaque, empty and half-covered samples. It checks the full output including transparent borders, colour mode, clamped tint and an empty middle row. For a visual test, compare the D92 from the Grundorf spawn 0 exterior camera at noon and 22:00 with the same route selection. At 1152 × 675, the 125 × 42 region starting at (705, 278) covers the front sign. In matched software OpenGL captures the maximum green value in this region rose from 127 to 145 by day and from 112 to 136 at 22:00 with the corrected transparent texels. The brightness depends on lighting and service. Other GPUs may produce different numerical results.

See [saved display fields](situation.md#identity-and-signs) for the input allowlist and the priority of an active service. A procedural sign or alternate script display may supply its own atlas dimensions.

## Seasons and vegetation

[season.cpp](../native/assets/season.cpp) maps the service day to a season and chooses an image at load time. Its calendar input is the installation-relative or canonical map directory. Each `[addseason]` entry contains an ordinal, inclusive start day and exclusive end day. Later overlapping records take priority. Uncovered days default to Summer. Use the service date's ordinary ordinal day, with 1 January at 1. The lookup also accepts 0 to match the starts used in some maps. Values outside 0 through 366 raise an error. The file itself may specify a later end sentinel such as 370. A missing global.cfg or malformed record raises an exception.

| Declared map range | Winter with snow | Winter | Spring | Autumn | Winter again |
| --- | --- | --- | --- | --- | --- |
| Grundorf, 1988–2000 | [0, 38) | [38, 75) | [76, 134) | [260, 323) | [324, 370) |
| Berlin-Spandau, 1986–1994 | [0, 38) | [38, 92) | [92, 136) | [275, 320) | [320, 370) |

The year ranges are metadata from `[years]`. They do not clamp texture selection. The apparent one-day gaps on Grundorf are retained. The session's `--date YYYY-MM-DD` and `--season auto` use the map calendar. The explicit names are `summer`, `spring`, `autumn`, `winter`, `snow`, `dry` and `snowfall`. Falling precipitation at freezing temperatures selects the additional snowfall road treatment in automatic mode. The texture loader itself takes the already chosen enum.

| Ordinal | Enum | Sibling directories tried, then the original image |
| --- | --- | --- |
| 0 | Summer | Base image directly |
| 1 | Spring | Spring |
| 2 | Autumn | Fall |
| 3 | Winter | Winter, Fall |
| 4 | WinterSnow | WinterSnow, Winter, Fall |
| 5 | SummerDry | SummerDry |
| 6 | WinterSnowfall | WinterSnowfall, WinterSnow, Winter, Fall |

The final enum is a native convenience for snowfall. It combines the winter texture state with a weather flag and is never interpreted as a seventh calendar season. The search starts beside the base image and considers DDS first, then the base extension, TGA, BMP, PNG, JPG and JPEG. A common case is a summer tree stored as DDS and a winter variant stored as TGA. The search stays under the installation root. Missing variants fall back silently. An explicitly present malformed variant still reports a decode error.

```cpp
const auto season = library.season_for_day("maps/Grundorf", 300);
const auto selected = library.seasonal_texture("Texture/gras.bmp", season);
const auto pixels = library.image("Texture/gras.bmp", season);
```

Cache GPU images by `selected` or invalidate the old texture cache on a season change. A renderer keyed only by the base file can otherwise retain last season's image. The ordinary one-argument `image` is appropriate for font atlases and script input.

For planted vegetation, postmultiply the placement matrix by `assets::tree_transform(info, seed)` once per instance. Incorporate a stable object ID, any spline repetition index and a scene seed. The function derives height and width-to-height ratio independently within their declared limits. It scales the shared midpoint geometry horizontally by the ratio of chosen width to midpoint width, vertically by the ratio of heights, then rotates around the vertical axis. The ground contact point stays at the local origin. A fixed seed always produces the same shape. The three vertical planes intersect at 60° intervals. Across horizontal viewing directions their unmasked projected width never falls below `cos(30°)`, about 86.6% of the nominal width. The corresponding bound for two perpendicular planes is 70.7%. The entire original image spans each plane with clamped UVs and cutout testing. The sampled tree images already contain a trunk in the alpha mask. A separate opaque trunk would double it and could remain visible through a seasonal mask.

Both sides carry their own winding and normals. The outward component follows the plane, the lateral component curves toward the outer edges, and the upward component increases from ground to canopy. A renderer should use ordinary back-face culling with inverse-transpose normals. Flipping an entire two-sided normal would turn the upward component downward on the reverse side. One immutable midpoint mesh has 36 vertices, 24 triangles and one material range. The synthetic test checks winding, projected width every five degrees, UV continuity, upward canopy normals and ground contact. The cards remain static in the world. No wind deformation, branch skeleton or view-dependent billboard turn is synthesized.

## Parked vehicles

[parking.cpp](../native/assets/parking.cpp) resolves a map's `parklist_p.txt` on demand. A numeric first label selects `parklist_p_N.txt`. An empty, zero, out-of-range or nonnumeric label uses the main list. A missing or entirely unavailable numbered list falls back to the main list. The main list defaults to the stock Golf parked SCO only when it is missing or empty. A row is a game-root-relative SCO path. Repetitions of that row are weights. Every candidate is sampled at projected ratio zero, exterior view. In the supplied maps these SCO files select vehicle-specific parked geometry and contain no running vehicle scripts.

```cpp
openbus::assets::ParkingLot lot(library, map_directory, enable_standins);
if (marker.carpark_p) {
    std::string_view label;
    if (!marker.labels.empty()) label = marker.labels.front();
    auto parked = lot.instances(marker.id, marker.repetition, seed, label, .65f);
    for (const auto& part : parked) {
        const auto world = tile_transform * marker.transform * part.transform;
        // Queue this mesh and its material overrides with the tile's static draws.
    }
}
```

Process `carpark_p` before skipping editor-only entries. The helper SCO is normally hidden. The default target fraction is 0.65 and the application exposes `--parking` in [0, 1]. A seeded random sequence decides occupancy, weighted model and repaint independently of camera movement or tile loading order. Marker IDs can repeat for spline placements, so include the repetition index. The lot owns an installation-scoped library handle and one cached layout per parking model. Dedicated reduced meshes remain in use. When the distant layout is a strict subset of the detailed mesh list, OpenBus uses the detailed exterior to retain separate parts such as the wheels on Hertfordshire LHD. Multiple positions share geometry. The placement returns a copy of the small instance records, allowing material overrides without mutating the cached source.

With standins disabled, unavailable choices drop out of the weighted list. Two installed parked models supplied readable meshes with 597 and 712 triangles respectively. Their paint slots produced twelve distinct texture paths. Successful selections retain their meshes and can receive the declared repaint.

### Generated parked vehicles

[The curbside builder](../native/assets/curbside.cpp) runs only when geometry failed, standins are enabled and a public bounding box describes a vehicle between 1.2 and 2.6 m wide and between 2.5 and 6.0 m long. Both intervals are open. Length below 4.1 m selects the short roof. The `van` and `kasten` name hints and a vertical span over 1.95 m select a taller cargo body. A `taxi` hint or `_cab` suffix adds a yellow roof lamp and a fixed pale finish. These shapes are original approximations, independent of the unavailable components.

The body uses a four-level tapered hull, wheel arches, a crowned roof, pillars, mouldings and mirrors. Each twelve-sided wheel touches local Y zero. The visible model extends 0.06 m beyond each side and end of the supplied width and length, preserving the parked collision and shadow envelope. The non-taxi finish comes from a reproducible ten-colour palette converted to linear RGB. There are three mesh parts for paint, dark trim and an atlas, including the taxi variant. The regular passenger car uses 338 triangles and the taxi 350. The cargo version omits its rear door handles.

One 512 × 512, 1 MiB sRGB image, keyed by `:standin/vehicle`, supplies the wheel faces, window reflections, grille, headlamps, tail bands, plain registration panels and taxi light. It is shared across vehicle types, paints, tiles and seasons. The skyline and glazing are procedural. Reflections on parked substitutes are fixed. The helper itself supplies no AI or moving wheels. The [host](../native/app/landscape.cpp) derives parked shadow and collision boxes from the resulting vertices when those systems are enabled.

An installed check using 3,395 trial IDs, repetition zero, seed one and occupancy 0.65 returned 2,204 parts across seven model choices in Grundorf. For a close side view with the ordinary installed map, use `--map Grundorf --place 0 -1 240 132 -96 --camera cab --parking 1`. The [fixture](../tests/assets/assets.cpp) checks weighting, stable choices, dedicated reduced meshes, separate wheels, fitted cargo and taxi variants, the geometry envelope, wheel contact, shared atlas and the material limit.

## Garage and petrol station service areas

The native service trigger is a geometric volume attached to scenery. It is independent of collision response, scripted depot names, HOF destination data and the presence of a graphics context. These commands exercise it without opening a display.

```sh
cmake --build build/assets-local --target omsi-native asset-depot-test chrono-test --parallel
ctest --test-dir build/assets-local -R '^(asset-depot|chrono)$' --output-on-failure
build/assets-local/native/assets/asset-depot-test "$GAME" Grundorf Berlin-Spandau
build/assets-local/omsi-native --game-dir "$GAME" --map Grundorf --list-workshops
build/assets-local/omsi-native --game-dir "$GAME" --map Grundorf --workshop 3193 --headless --frames 2
build/assets-local/omsi-native --game-dir "$GAME" --map Berlin-Spandau --workshop 656570 --headless --frames 2
```

A successful start prints `on_depot=1` in the maintenance diagnostics. The numeric workshop selector is the **map object ID**. `--spawn` uses a different index into the map's entry list. A garage can have several such entry points and a petrol station can have none. The [workshop selector](../native/app/inspect.cpp) prefers the nearest entry within the service volume on the same tile. For an unmarked bay it uses the projected centre and underlying terrain. A wide petrol station takes the local X direction for the through lane. Always inspect an estimated bay before moving, particularly where a custom map places several buildings or different road levels in one volume.

### Measured start positions

These measurements use the supplied maps without a Chrono date override, the D92 bounding box and the native world axes. The three coordinates are tile-local X, elevation Y and forward Z, in metres. Positive heading turns from +Z toward +X.

| Map | Service ID | Tile X, Z | Verified bay X, Y, Z | Heading | Covered default entries |
| --- | ---: | --- | --- | ---: | --- |
| Grundorf | 3193 | 1, 1 | 117.009, 0, 247.527 | 130.94° | None of 7 |
| Berlin-Spandau | 656570 | 2399, 11274 | 337.292, 33.5, 105.183 | 63.1847° | 18 through 22 of 51 |

Grundorf's `tank_2_bp.sco` has a pair of readable map lights over the otherwise unavailable pump. Its suggested approach follows the carriageway beside spline 21. The centre of Spandau's `Omnibushof_S_1.sco` envelope is at 321.415, 40.4813, 117.569. That point lies within a large yard containing buildings and parked buses. Entry 20 places the driver in a marked parking bay. Both envelopes are reported as estimates. A separate survey of London found nine qualifying entries out of 35, at 7–10, 15–16 and 21–23. The same search found no starting entries inside a service area on the local X10 Berlin, BRT Berlin and DBC_Map versions. Use `--list-workshops` to distinguish a map with no flagged sites from one where none contains a spawn.

### How discovery and intersection work

1. The [SCO reader](../native/world/parse.cpp) records `[depot]` and `[petrolstation]` separately on each resolved instance. The [recovered loader](../recovered/src/mc_complMapObj/TComplMapObj.c#L2063) sets a common service flag for either tag. We keep both names to display the kind. A building name alone cannot grant service. A `[nocollision]` station still works. The installation contains a few unexpected markers on unrelated-looking buildings, so inspect the listed filename.
2. A [Landscape](../native/app/landscape.hpp) reads the map's `[repair_time_min]` in minutes. The native controller accepts finite values in the interval [0, 100000). An invalid value generates a warning. The default is 10. It skips description blocks. See the [map property reader](../recovered/src/mc_mapclass/TMap.c#L4743). The local X10 Berlin and BRT Berlin files specify 5 minutes. The vehicle side owns fuel consumption, refill actions and repair progress.
3. `Landscape::service_sites(index)` returns `app::DepotSite` records in the same coordinates as `Region::depots`. It reuses a loaded region when available. Otherwise [Loader::service_tile](../native/world/loader.cpp) applies date-dependent replacements and deletions to the layout first. It checks cached SCO definitions and skips mesh extrusion, water and lane construction on unmarked tiles. Marked tiles use the full placement logic for attached objects, terrain heights and project guards. The current project is applied before measuring the volumes. This operation never streams a scene, spawns traffic or changes the observer. The result carries the object ID, resolved path, world matrix, full local dimensions, local centre, flags and approximation status.
4. [Service box selection](../native/assets/depot_sites.cpp) gives priority to a valid explicit `[boundingbox]`. Its six fields store full dimensions and centre in X, Z, Y order. Without this override the importer measures the vertices of available model components after their local transforms. The default visible LOD and script state are used. Partial meshes mark the envelope approximate. A readable collision mesh can supply a fallback estimate. Compare the [default min/max box](../recovered/src/mc_complMapObj/TComplMapObj.c#L2594) and [explicit override](../recovered/src/mc_complMapObj/TComplMapObj.c#L2783).
5. When geometry is unavailable, a finite `[maplight]` 3–10 m high suggests a 24 m wide, 22 m deep area centred under the lamp, from ground to one metre above it. Without that cue an estimated 14 × 8 × 14 m volume starts at ground level around the local origin. These dimensions are native approximations. In a survey of 51 marked definitions, 40 yielded readable visible geometry. Six of the remaining eleven offered a suitable light cue. A partial import can shrink the original bounds, while a generous fallback can permit service outside a small forecourt.
6. `Landscape::on_depot(body, size, centre)` checks the loaded tile containing the vehicle origin. It transforms each box centre and compares the vehicle and service volumes on all separating axes. Six face directions and up to nine nonparallel edge cross products account for yaw, pitch and roll. A shared edge counts as contact. A neighbouring tile's service object cannot trigger a vehicle on the current tile. This follows the [vehicle's per-tile loop](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L4216), [box transform](../recovered/src/by_address/0056.c#L3640) and [oriented intersection routine](../recovered/src/by_address/0056.c#L3723). Use full dimensions in the native call. Each projection halves them once.

The stock Grundorf station illustrates the difference between a visual estimate and a gameplay trigger. If all visible parts fail to load, `service_canopy` can build an original 864-triangle two-island forecourt at a tagged, lamp-equipped petrol station. Its roof, four pillars, pump displays, hoses and illuminated strips leave the central lane clear. The editor and simulator share this shape. It adds no drivable roof, collision obstacle or duplicate light source. `--no-standins` hides it in the simulator and leaves the service trigger active.

[The display-free test](../tests/assets/depot_sites.cpp) exercises rotated and tilted boxes, a neighbouring tile, touch versus separation, explicit and measured bounds, unavailable geometry, disabled substitutes and list/stream agreement. With a game path and map names the probe also drives the native D92 tank script from real terrain and depot callbacks. In half a second at each bay it measured a 1.49956 L net increase. On the nearest Grundorf through lane, 14.95 m from the pump, the bus correctly refused fuelling and consumed approximately 0.00044 L. [The chronological fixture](../tests/world/chrono.cpp) checks a service marker attached to a parent, the parent being removed, a new marker and its subsequent replacement with a stop.

## Player geometry, fragments and fitted cabins

The player configuration can reference hundreds of parts, each loaded independently for the selected LOD, view and script state. One failed removable sign says little about a bus, and a successful speedometer mesh says little about whether there is a bus around it. [VehicleBody](../native/app/body.cpp) and [Presentation::player](../native/app/presentation.cpp) therefore use both the failure count and the dimensions of the currently visible set.

| `vehicle_body` | Meaning on the current frame | `vehicle_substitute` |
| --- | --- | ---: |
| `complete` | All attempted player and trailer mesh imports succeeded. This does not validate unvisited views or attachments. | 0 |
| `partial` | At least one attempted part failed. The visible pieces are all from the source files. | 0 |
| `generated` | The native builder supplied at least one whole vehicle section. Its cabin and exterior geometry are original approximations. | 1 |
| `hybrid` | A supported readable outer shell was retained and augmented with native fittings. This takes priority over other section states. | 1 |

Read these fields on `--inspect-frame` or at desktop shutdown. The HUD calls a hybrid a **Supplemented interior**. Before entering these paths the host still resolves the selected bus, its scripts, timetable, driver eye, articulation, passenger layout and event bindings. Substitute geometry does not select another vehicle or change its physics. All dimensions in this section are metres.

### Selection and fallbacks

1. Sample the model with the live animation pose. The normal player selection uses Cab inside the bus and Exterior elsewhere, both at ratio 1. An empty trailer selection also tries All.
2. `--no-standins` leaves readable components untouched. It reports a missing section if the selected view has no geometry.
3. With substitutes enabled an empty selection takes the full generated path. For nonempty sets the stricter structural test requires at least six failed mesh attempts per currently visible part and bus dimensions within 2–3 m wide, 2–5 m high and 6–15 m long. Any surviving mouse event protects that view from replacement.
4. [`assets::body_extent`](../native/assets/model.cpp) applies each part's local matrix before computing the union of mesh bounds. A span smaller than 55% of the supplied width, 30% of the height **and** 45% of the length qualifies as fragments. Full-scale coverage requires 72–160% along every axis. Ambiguous cases keep the supplied parts. This test alone cannot identify windows, running gear or interiors.
5. Fragment-only sets meeting all previous conditions take the generated path. Only the two full-size shell families below qualify for fitted interiors. Profiles come from the immediate parent folder of the bus file and the declared length, with 0.15 m tolerance. Unrecognized shells stay as supplied.
6. On a hybrid the original mesh list is retained as the first group. The second group consists of the newly built pieces. Repaints, material logic and script texture indices still address only the original group. Display text and mirror identifiers for generated pieces have their own bindings. Both groups use the section's local transform. Each camera switch resamples the model and rechecks eligibility so controls which appear only inside the bus survive.

Failure counts are cumulative per cached model across attempted views. This is a deliberately narrow visual heuristic. Add-ons with unusual dimensions, names, invisible controls or nonstandard LOD partitions can require a separate profile. A small readable noninteractive panel can be hidden when a qualifying full substitute is active. `--no-standins` remains useful for inspecting those original pieces alone.

### Shell measurements

The corrected fit uses the local dimensions in plain BUS and passenger declarations together with opening limits measured on readable exterior panels. No missing mesh data is reconstructed. The geometry is built from flat panels, rails, posts, wheel cylinders, glazing and moving leaves. It can have visible seams, approximate pillar positions, flat roofs and differences from a custom interior. The installer directory receives no files.

| Profile | Low floor | High floor |
| --- | ---: | ---: |
| Family and declared length | `HH109_Stadtbus_*`, 11.95 | `MB_O305`, 11.46 |
| Interior half width | 1.216 | 1.185 |
| Rear and front Z | −5.84, 5.74 | −5.39, 5.49 |
| Main floor Y | 0.475 | 0.885 |
| Windshield lower and upper Y | 1.18, 2.46 | 1.53, 2.64 |
| Door centres Z | −0.215, 5.02 | −1.15, 4.55 |
| Door clear spans | 1.29, 1.26 | 1.30, 1.30 |
| Side display centre Y, Z | 2.795, 2.976 | 3.017, 1.70 |

The high-floor version includes two step treads starting at 0.45 m and a sloping front pane. The low-floor version has a vertical pane and separate side-window framing. The roof and floor inserts end inside the existing panels. Front and right-side signs display the selected service and destination. A next-stop display faces passengers. These fittings do not replace the timetable, stop request or actual door state.

Fitted and generated boards use DIN glyphs with an opaque backing and a blended, depth-tested layer. The backing writes depth. The lettering keeps partial coverage and writes no depth. A procedural `TextTexture` may opt into natural width by setting `minimum_width`. The active texture width is the largest row advance plus half a glyph height, clamped between this lower bound and its declared maximum. The front and side titles use 420–1024 × 68 and the next-stop panel 504–1024 × 72. The vehicle number remains fixed at 172 × 68. Imported model slots leave the lower bound zero and always use their authored dimensions, including the padding sampled by wrapped UVs. Recheck oblique strokes of a short service title with the HH109 or O305 exterior camera at day and night.

A complete generated section derives the outer length and width from the simulation box. It uses axle locations, tracks and rolling diameters, two opening leaves per declaration group, roof fixtures, bellows at supported coupling points, and cushions and backrests oriented by passenger seats. Foot posts extend to the nearest selected floor. Limitations include fixed right-side doors, a simple upper-floor threshold at 3.45 m, a common seat design and an approximate joint cover. It does not reproduce any branded bodywork.

### Instruments and moving parts

The generated dashboard is anchored to the selected driver's eye. Needles cover 0–100 km/h and 0–3,200 rpm, with original five-by-seven markings built as mesh strips. Adjacent bars follow throttle and brake. The wheel follows steering, the indicators and stop request light the central panel and the parking indicator follows the actual brake state. Switches carry the native command tags below.

| Mark | Action | Event |
| --- | --- | --- |
| D, N, R | Drive, neutral, reverse | `@drive`, `@neutral`, `@reverse` |
| P, E | Parking brake and engine | `@parking`, `@engine` |
| 1, 2 | Front and rear doors | `@front`, `@rear` |
| Lamp, windshield | Headlights and wiper mode | `@lights`, `@wiper` |

A lit stripe shows the selected gear or active state. The wiper stripe follows blade travel. Position comes from the live `wiperpos` variable, with per-side `wiperpos_1` and `wiperpos_2` overrides where present. Values are clamped to 0–1. A missing or invalid common variable parks both blades. Full sweeps are 75° on the Chicago configuration, 84° by default, 86° on the high-floor shell and 90° on the low-floor shell. The latter uses the two independent variables. The high-floor blades also follow the pane's rake. Each mirror uses a valid declared reflection-camera position when it lies within a plausible distance of the cabin. Up to two external housings and a third interior mirror have live reflection panels where the backend supports them.

### Fitted instrument panel

The fitted cabs share one [original instrument image](../native/assets/instruments.cpp). It is generated on first use without a font, file, graphics context or vehicle data. The 1024 × 1024 top-left RGBA8 image occupies 4 MiB before mipmaps. The two 512-pixel dials sit on the top row. Nine labelled switches use 160-pixel squares below the speedometer. A grey grain field below the tachometer modulates the plastic backing. Each region has an eight-pixel margin within its square. Local surface UVs are mapped to these inner rectangles by `assets::instrument_uv`.

The frame exposes the shared immutable image as `:fitted/instruments`. Upload it as sRGB with mip filtering and retain it across frames while the owner is unchanged. The plotter integrates fractional edge coverage into narrow strokes before upload. Gear, door, engine, lighting and wiper controls use independent opaque mesh faces. Their coloured edges and indicator strips remain separate from the printed legends. A straight ray to each cap's centre selects its registered control. The stock mesh selection makes no use of this image.

| Element | Native behaviour |
|---|---|
| Speed | Absolute road speed, bounded to 0–100 km/h, 2 km/h ticks and a 4.5-radian needle sweep |
| Engine | Shaft speed bounded to 0–3,200 rpm with 80 rpm ticks. The ranges are generic markings |
| Pedal strips | Left throttle and right braking, both scaled vertically about their lower end |
| Indicators | Parking brake, left and right arrows and stop request use the live state |
| Backlight | The gauge and key emit with relative green levels 0.075 at rest, 0.22 when traction is ready and 0.50 under headlights. A hybrid can be ready at zero shaft speed |
| Steering | Rim radius 0.206 m. `VehicleBody::steering_pose()` is the unturned head-section mounting matrix. Local X and Y span the rim. The animated wheel additionally turns by `−8.2 × steer` radians about local Z |

The switch bank, wheel rim, tapered needles, bezels, steering column and fasteners are independent geometry. The fitted panel uses display RGB swatches converted to linear diffuse colours. Window glass remains blended. These dimensions and backlight levels are design choices for the replacement. They are independent of the original model's controls, material assignments and scripted texture outputs.

### Reflection cameras and mirror glass

[Vehicle settings](../native/vehicle/spec.cpp) preserve the position, lens and two angles from each `[add_camera_reflexion]` and `[add_camera_reflexion_2]` record. The original [camera reader](../recovered/src/mc_complMapObj/TComplMapObj.c#L2636) and [camera creation](../recovered/src/mc_complMapObj/TComplMapObjInst.c#L999) associate these records with a particular vehicle. The native player matches case-insensitive `reflexion0.bmp` through `reflexion5.bmp` to the same zero-based slots in cab views. Multiple materials can sample one target. `--no-mirrors` disables target creation. `--mirror-size` sets the maximum square target resolution independently of the lens. Dynamic scaling selects a smaller target when the projected glass and UV crop permit it.

The [normal calculation](../recovered/src/mc_camera/TCamera.c#L586) and [frame loop](../recovered/src/mc_progMan/TProgMan.c#L8525) explain why a fixed rear-facing camera can show mostly bodywork. The angles give a mirror normal. A second input, the current eye position, determines which part of the scene is reflected. [SetReflexionAngle](../recovered/src/mc_camera/TCamera.c#L49) uses [inverse vector transforms](../recovered/src/by_address/007f.c#L2266) to perform the reflection locally. The [native implementation](../native/app/camera.cpp) uses the equivalent rigid world-space calculation.

```text
P = vehicle.point(camera.position)
N = unit(vehicle.vector((sin(yaw) cos(pitch), sin(pitch), cos(yaw) cos(pitch))))
I = unit(P - eye)
R = unit(I - 2 dot(I,N) N)
camera.position = P - camera.near_offset R
camera.forward  = R
```

The parser converts degrees to radians and maps the file's X, Z, Y order to the native Y-up coordinates. `near_offset` carries the original camera displacement. The extended field stored as `Camera::distance` is a [visibility radius](../recovered/src/mc_progMan/TProgMan.c#L7779). Ghidra's call arguments at `006f6984`, following `SetReflexionAngle` at `006f697f`, give a projection aspect of 1.6, near 0.1 m and far 100,000 m. The [perspective setup](../recovered/src/mc_camera/TCamera.c#L394) uses the record's vertical field of view. Native code bounds the angle to 1–175° and derives camera up from the vehicle pose. The native scene sets the far plane from the engine view range and culls against each mirror’s actual frustum and mesh primitive bounds. The vehicle radius is ignored. The [mirror preferences](preferences.md#display-and-sound) control refresh cadence and resolution.

**Source UV convention.** In a local sample of 114 readable panels from 38 bus configurations the length ratio of the U and V surface tangents was 1.000 to three decimals. On D92, the left glass uses U 0.283–0.717 and V −0.989 to −0.011. Its interior glass uses U 0.008–0.986 and V −0.718 to −0.284. This leaves a centred crop inside a square UV field. Negative V wraps. The [fitted panels](../native/app/body.cpp) use the same crop principle, dividing each physical span by the larger of width and height.

On authored panels the U axis can point toward the driver's left. [Presentation](../native/app/presentation.cpp) checks up to 128 triangles in each section, skipping zero UV areas. It accumulates the dot product of the normalized increasing-U tangent with the driver's right direction, weighted by world triangle area. A negative sum requests `MaterialBinding::reverse_u` so that the [backend's reflection](rendering.md#mirrors-and-main-view) occurs exactly once. Degenerate sections default to ordinary UVs. This is a per-material decision, so glass sharing a material should use a consistent orientation across all of its triangles.

**Generated side glass.** A centred crop can exclude the lane when the source mesh used different framing. For a fitted side mirror only, [fit_side_mirror](../native/app/camera.cpp) checks the initial eye ray at the declared neutral driver seat. With crop fraction `c = panel width / panel height`, the horizontal half-angle is `a = atan(1.6 c tan(vertical_fov / 2))`. A ray between zero and `0.8 a` outboard of the rear axis is retained. Otherwise the replacement aims halfway out, preserving vertical elevation. The fixed normal that produces this neutral reflection is the unit difference of desired and incident directions. Every frame still reflects the current eye around that normal. The O305 sample's neutral left ray originally aimed 28° inboard and showed a close-up of its side. The generated panel now includes adjacent pavement, the rear horizon and the vehicle edge. The procedure skips interior glass, steep downward cameras and authored panels.

### Local verification

```sh
build/assets-local/omsi-native --game-dir "$GAME" --camera cab --no-traffic \
    --bus HH109_Stadtbus_HHA/HHStadtbus_HHA.bus --inspect-frame
build/assets-local/omsi-native --game-dir "$GAME" --camera exterior --no-traffic \
    --bus DBC_Chicago_Citybus/DBC_Citybus_40LF.bus --inspect-frame
```

The optional [installed host test](../tests/app/installed.py) exercises the two shell classes and one instrument-only selection when present. [Synthetic host checks](../tests/app/core.cpp) cover both fitted cabins, geometry bounds and normal lengths, the original-control exemption, animated switches, shared and independent wipers and the lower failure threshold. In the measured installation, D92 retained its complete cab and SD84 its partial cab with 94 working interaction meshes. Each of the tested Chicago, HH109, O305 and EN92 cabins produced nine native button events and three live mirrors in offscreen GL. The Chicago 40- and 60-foot heads originally yielded only 12 small dial pieces spanning 0.97 × 0.17 × 1.02 m or 0.97 × 0.17 × 2.74 m. The 60-foot rear section had no readable parts and uses its own articulated substitute.

Scheduled rigid buses have a different selection policy in [Fleet::load](../native/app/fleet.cpp). A bus with a few unavailable optional placards can keep its supplied AI geometry when its ratio-0.5 selection spans the full vehicle and the failed count is no more than one tenth of the visible count. The existing 7–14.5 m rigid-body constraint remains. Cab fittings are player-only.

### Initial exterior view

The host starts `--camera exterior` at a three-quarter view. [Cameras::prepare_exterior](../native/app/camera.cpp) checks obstructions once on entry and again after a reset if the player has left the orbit alone. A nonzero rotation or zoom locks in the manual setting until the next view selection. Ordinary driving does not continuously move the camera out of the way of objects. Cab, passenger, free and map cameras retain their own positions.

The search keeps the selected distance, initially 14 m plus 5.7 m per trailer. Each candidate uses the existing terrain clearance of 0.45 m, 43° vertical field of view and a focus shifted 1.42 m toward the front with a 38 percent correction toward the rear section for an articulated vehicle. Fourteen yaw and pitch pairs in radians include the normal `(0.65, 0.15)`, shallow corrections, higher eyes and views across the opposite side. The final pair is `(0.76, 0.48)`. The search stops early when the minimum cost of a later candidate is already at least the best cost seen.

`exterior_choice` is a CPU-only helper with no dependency on a framebuffer. It accepts proposed cameras, body boxes in world coordinates, immutable draw pointers and an optional alpha sampler. The host includes loaded static geometry, parked cars and nearby animated placements sampled at their default pose. Traffic in motion, passengers and the player vehicle are excluded. A sphere rejection per mesh instance and a prism around all eyes and body corners reduce the triangles before scoring. The algorithm retains both triangle orientations because thin sheets and double-sided trees are common.

For each body section, four staggered rows cover the visible side with 37 samples each and the visible end with 13 samples each. Side samples have weight one. End samples have weight 1.37 to protect the windscreen and destination. A sample outside 98.5 percent of either projection half-extent is a loss. Inside the viewport a two-sided ray test measures the strongest occluder strictly beyond the near plane and ending 5 cm before the target. An opaque hit costs one. Blended glazing costs 0.48 times its diffuse alpha and contributions below 0.10 are ignored. For cutouts the optional sampler uses barycentric UVs, repeat addressing, the selected seasonal image and the renderer’s strict alpha test above 128/255. A missing image costs 0.58. This is a nearest lookup at full resolution, so borders can differ from a filtered GPU result.

The final cost is weighted loss divided by total weight, plus zero for the default eye or `0.002 + 0.0005 × index` for alternatives. An empty scene keeps candidate zero. [The host tests](../tests/app/core.cpp) cover an opaque near wall, a narrow post, a wall behind the vehicle, glazing, alpha cutouts with and without a decoded mask and an empty scene. The fixed grid can miss a thin obstruction, and an enclosed stop can block all candidates. An actual camera move remains available to the driver in either case.

## Scheduled rail vehicles

The visual path has three separate inputs. [RailSpec](../native/assets/rail.hpp) describes one rigid OVH. The timetable and route layer supplies [RailCar and ScheduledTrain](../native/app/rail.hpp) in travel order with world transforms. [RailVisual](../native/assets/rolling_stock.hpp) samples one car into the same independent mesh, material, lamp, display and particle contracts as an ordinary vehicle. None of these types require the desktop backend.

### OVH geometry and attachments

`rail_spec(content, path)` reads only the OVH's text metadata. A missing file, non-OVH extension, malformed required value, incompatible type, invalid length or missing bogie offset returns an empty optional. The loader operates through the same installation-scoped resolver as geometry. It leaves the linked vehicle unopened so a cyclic declaration cannot cause recursion.

| OVH field | Use |
| --- | --- |
| `[type]` | The accepted rail value is 2. A complete specification also needs valid couplers and a bogie position. |
| `[coupling_front]` and `[coupling_back]` | Three components per record. The second is forward distance in metres. The front must be positive and the rear negative. The vehicle length is `front - back` in [1, 80] m. The visual datum is the authored origin, which can differ from the midpoint between the couplers. |
| `[couple_back]` | Resolve the sibling OVH path. The following `true`, `false`, `1` or `0` indicates reversed attachment. A missing target leaves an empty path. The A3 pairs name one another with reversed attachment. Their connected ends cannot start an additional tail chain. |
| `[boogies]` | Absolute longitudinal distance from the origin to one bogie pivot. Some ordinary freight wagons repeat a 9.5 m value from a longer coach. If the pivot falls beyond a coupler, use the mean absolute axle offset when plausible or 72% of the shorter end distance. |
| `[newachse]`, `achse_long` and `achse_raddurchmesser` | Up to 32 local axle positions and the first plausible wheel diameter between 0.2 and 2 m. |
| `[number]` | Optional sibling ORG file. Empty or comment rows are skipped. A paired unit uses the same stable row index for the two complementary number lists. |

For example, the A3 has couplers at ±6.415 m and bogies at ±3.785 m. A BR275 has couplers at +8.94 and −8.79 m and bogies at ±5.90 m. The latter's length is 17.73 m. Placing its model at the coupler midpoint would displace the geometry by 7.5 cm. The route producer supplies the actual vehicle transform including pitch and reversal.

### State and rendering

```cpp
openbus::assets::RailVisual type(content, library, car.vehicle, enable_standins);
openbus::assets::RailState state;
state.speed = train.speed;
state.metres = distance_travelled;
state.platform = train.platform;
state.doors = train.doors;
state.reversed = car.reversed;
state.headlights = car.headlights;
state.taillights = car.taillights;
state.braking = train.braking;
state.night = night;
state.number_index = pair_index;
state.destination = train.destination;
state.line = train.line;
auto frame = type.sample(state, projected_ratio);
for (const auto& part : frame.parts) {
    auto object_to_world = car.transform * part.transform;
    // Use part.mesh and the same material and text bindings as a bus.
}
```

Cache the visual type by canonical OVH path. Each call creates fresh per-car state. The input destination and line are string views valid through the call. The [presentation layer](../native/app/presentation.cpp) derives projected ratio from coupler length divided by camera distance, clamped to [0.01, 1]. It queries the AI viewpoint and retries full detail when a distant LOD yields no pieces. It preserves the authored near-detail light records when a far A3 body has no repeated flares. The headlight and taillight booleans refer to the physical first and last car. Reversal switches the local front and rear channels. Opposite ends facing an adjacent car stay dark. Driver-side and passenger-side lights and partial vehicle systems on add-on trains can differ.

`platform` uses −1 for left of travel, +1 for right, and zero for unknown. Unknown chooses right. Reversal swaps the model-local side. The clamped common door fraction supplies `door_1L` through `door_4L` or their right-side equivalents, including the extended tram channels. The A3 and BR275 mesh animations slide paired leaves by the values in their model CFGs. Wheel angles use signed travelled distance divided by wheel radius with a 0.25 m minimum radius. Traffic speed is supplied in metres per second and converted to km/h for the local `velocity` input. Diesel locomotives use a speed-derived traction estimate for `fx_freq`, `fx_vel`, `fx_alpha` and `fx_leben`. Their emitters move with the vehicle while detached smoke continues with the wind. The emitter controls, wheel phase and door fraction are visual approximations and do not run a second traction or brake simulation.

The stock A3 and BR275 configurations use the sibling `Berlin.hof`. Lookups prefer the station name after normalizing common rail prefixes and a trailing `Bhf.`. A BR275 text surface receives field zero of the HOF terminus. For A3 rolling blinds, field two supplies a TGA. For A3L 82 split flaps, field one supplies a BMP. Both paths use the shared `Vehicles/Anzeigen/A3` directory. The resolver accepts only basenames from the HOF and verifies that the image resolves inside the installation. The selected image is steady. The blind and flap transitions are not animated. Unknown destinations keep their supplied text where a text surface exists. The actual A3 and BR275 number lists come from their ORG declarations.

### Optional rolling-stock substitutes

[rail_bodies.cpp](../native/assets/rail_bodies.cpp) constructs a visual substitute only when the AI mesh list is empty, at least one declared mesh failed and substitutes are enabled. A deliberate empty connector remains empty. A recognized family and plausible dimensions are both required. No unavailable mesh payload or proprietary livery artwork enters these builders. The couplers set length and alignment. The silhouettes, colors, roof profiles, glazing and equipment are original approximations. Disable them with `--no-standins`.

| Family | Approximate geometry |
| --- | --- |
| Bm238 and DGBgqe | Coach half-width 1.414 m. A one-level coach has eaves at 3.73 m and a shallow 0.265 m roof arch. Double-deck eaves are at 4.18 m with two rows of windows. A separate short bellows section connects the DGBgqe cars. |
| BR218 and BR243 | Two-ended motor body, 2.82 m wide with 3.82 m eaves. End lamps follow independent light positions. Diesel roof stacks use the supplied emitter tips. Electric units have folded collectors. |
| Gueterwagen | Original braced open wagons, empty or with irregular bulk loads, and a cylindrical tank wagon with a 1.246 m radius tank, end caps and top walkway. |
| Selected HH109 and Chicago units | Compact multiple-unit shell, 2.68 m wide with 3.24 m eaves. The generator excludes intentional empty placeholders and unfamiliar components. |

Running gear is kept inside the declared length. A 0.218 m end clearance normally separates shells from their couplers. Motor vehicles use 0.55 m, compact units 0.316 m. Wagon and coach couplers, buffers and paired wheel assemblies share the same local coordinate convention. Generated passenger panes receive warm emission at night through per-frame material copies. Lenses respond to the corresponding end channels. Replacement doors remain fixed. Generated geometry supplies no passenger simulation, rail authority, traction, electrical contact or collision behavior.

### Regression checks

The [rail test](../tests/assets/rail.cpp) takes no arguments for the synthetic suite or one GAME directory to inspect installed rolling stock. The synthetic case verifies an asymmetric coupler pair, correction of an implausible bogie position, reversed and cyclic references, path containment, HOF target pictures, night maps, door animation and wheel direction. Each generated body is checked for finite vertices, material ranges, triangle winding and a budget below 3,000 triangles.

The installation survey visits regular OVH files directly in each vehicle family directory. The supplied files yielded 151 accepted rigid references across 23 families, including 57 with a resolved rear attachment. Both near and distant sampling returned geometry for 145 references. There were 88 authored bodies and 57 optional substitutes. The six remaining files were explicit empty HH109 or Chicago connector variants. All 52 accepted references across the nine Berlin families produced geometry. Twenty-three references had at least one night texture and 159 unique base, night or destination images decoded. Those counts can change with installed add-ons. Excluded malformed, unusual shared-bogie and non-rail OVHs are outside this denominator.

`--inspect-frame` and the desktop report print `rail_models` and `rail_substitutes`. The former counts car placements with renderable geometry inside the configured range in the current frame, before frustum clipping. The latter is a subset. Neither count describes the total number of timetable departures.

These test starts isolate one stopped train. The samples used a June 1992 date, no bus service, a 500 m range and two simulation ticks. The visible-car counts are pre-cull submissions, so the train may be to the side or behind a chosen camera. Some camera positions also contain parked road vehicles.

| Map | Entry | Time | Service | Opening side | Submitted cars | Generated cars |
| --- | ---: | --- | --- | --- | ---: | ---: |
| Grundorf | 6 | 05:01:48 | RB | Right | 4 | 4 |
| Berlin-Spandau | 44 | 05:01:16 | RB | Left | 10 | 10 |
| Berlin-Spandau | 49 | 04:03:36 | S5 | Left | 6 | 0 |
| Berlin-Spandau | 41 | 04:05:55 | U1 | Left | 8 | 0 |

```sh
build/assets-local/omsi-native --game-dir "$GAME" --map Berlin-Spandau \
    --spawn 41 --time 04:05:55 --schedule none --cars 0 --walkers 0 \
    --buses 0 --trains 4 --range 500 --inspect-frame --frames 2
```

A map update can change the nearest station, platform side or timetable. The assembled car count tests scheduler and importer integration. [Rail regression tests](../tests/assets/rail.cpp) independently verify transform changes caused by the platform and door fraction.

## Paint schemes

[livery.cpp](../native/assets/livery.cpp) uses the change group and folder in each `[CTC]` record. Its `[CTCTexture]` records connect repaint slot identifiers to authored material names. The first call to `Model::liveries()` scans the specified directories in sorted filename order. A CTI `[item]` contributes its display name, slot and relative file. Additional items of the same name and group merge into the same livery. A later assignment to the same texture key wins. A following `[setvar]` contributes a lowercase script key and a numeric initial value. A missing file produces a warning. Catalogues that contain neither usable textures nor variables are filtered out.

```cpp
auto d91 = library.model("Vehicles/MAN_SD202/MAN_D91.bus");
const auto& choices = d91->liveries();
if (!choices.empty()) {
    const auto& selected = choices.front();
    for (const auto& [name, value] : selected.variables)
        machine.locals[name] = value;  // once when selecting this paint scheme
    auto instances = d91->instances(machine.locals);
    for (auto& instance : instances)
        openbus::assets::apply_livery(instance, selected);
}
```

Apply the livery after sampling model materials and before binding dynamic displays. The helper replaces matching primary textures and matching light, environment, bump and transparency channels. It preserves the immutable source mesh. A resolved DDS secondary channel can match an unambiguous original texture stem. The application decides when to apply variables and how to select, save or randomize schemes. Empty catalogues leave the original materials available. This code does not interpret proprietary repaint build recipes, generate edited textures or write back to the installation.

## Character motion

`Model::human_rig(screen_ratio)` provides a read-only inspection snapshot for tools that need joint-level control. A configuration without linked human joints returns an empty optional. With a linked rig, `HumanRig::joints` holds the converted hip, knee, waist, shoulder, elbow, neck, wrist and finger positions plus the authored gait parameters. Each `RigPart` carries an immutable unposed instance, a map from bone names to the original integer `[setbone]` identifiers and a shared immutable skin. Parts without vertex weights can have a null skin. The snapshot uses the AI viewpoint and the requested LOD. Every `SkinWeight::index` refers to the returned rest mesh’s current vertex order after import and any invalid-position filtering. Consumers can pose a new mesh without mutating the shared cache, the script state or the walk cycle.

`Model::dependencies()` is intended for offline tools such as the [editor file inventory](editor.md#map-survey). It prepares eligible parts at every LOD, returning unique mesh and texture resources with their role and availability state. It resolves ordinary texture bindings without loading image pixels. Missing resource names remain as authored. Installed names are canonical paths. A rejected or protected mesh appears as unreadable with no attempt to recover data from it. The call populates the model’s normal lazy mesh cache and failed-part count. Use a temporary library per inspected model for a large survey.

[human.cpp](../native/assets/human.cpp) uses the supplied HUM configuration, CFG bone assignments and readable O3D weights. `[humangeom]` supplies nominal dimensions, `[links]` describes one side of the joint chain and the importer mirrors its lateral coordinates, `[seatheight]` establishes the seat datum, and `[walk_param]` supplies stride and motion modifiers. The negative `[setbone]` values associate names with specific body regions.

| Values | Left and right or centre segment |
| --- | --- |
| -2, -3 | Thighs |
| -4, -5 | Lower legs, including feet |
| -6, -7 | Upper arms |
| -8, -9 | Forearms |
| -10, -11, -12 | Pelvis, trunk and head |
| -13, -14 | Hands |

The motion curves and joint solver are an original approximation. A walk cycle covers two steps. Convert distance to phase by dividing metres travelled by `model->info().stride`. The phase wraps in either direction, including negative values. The sampler rounds to one of 24 reusable phases. The standing and seated poses have separate cache entries. The cache is per loaded component, so multiple agents at the same LOD and phase share a vertex buffer.

During stance the foot target travels backwards at a constant rate relative to the moving body. A smooth forward return and vertical lift form the swing arc. A two-link solver uses the measured thigh and shin lengths, constrains target distance to the reachable interval and directs the knee forward. The pelvis shifts laterally and rotates against the trunk. The arms swing opposite the legs with elbow flexion. Each lower-leg group extends to the toes. The importer blends a level-foot transform across the ankle region to keep the sole near the ground.

Skinning normalizes valid influences per vertex, blends transformed positions and normals, and preserves the original mesh topology, UVs and materials. Some exporters retained weight records referencing deleted vertices. Those records are counted internally and skipped before indexing any array. Unweighted vertices follow the pelvis. Standing and walking are ground-relative. A seated figure is relative to the cushion plane, so its legs extend below local zero. The ordinary `instances()` path still provides the authored bind pose.

The current scope covers the negative human joint identifiers above. Vehicle articulation uses component transforms. Generic character rigs, cloth simulation, hand placement on vehicle controls, transition blends, slope-aware foot contacts and seated collision avoidance still need separate behavior or animation work.

## Explicit mesh replacements and optional scenery

A replacement is registered on a library before the original component is first loaded. It can be generated by the caller or read from a separate content root owned by the user. The target must resolve within the game installation. The helper validates index and draw ranges. A second replacement or a replacement after that mesh is cached raises a logic error. The original file is never changed.

```cpp
openbus::Content authored_root(my_content_directory);
openbus::assets::Library authored(authored_root);
openbus::assets::Library game_assets(content);
auto replacement = authored.mesh("Model/MyLamp.x");
game_assets.override_mesh("Sceneryobjects/MyPack/Model/Lamp.o3d", replacement);
auto lamp = game_assets.model("Sceneryobjects/MyPack/Lamp.sco");
```

The target path in this example is illustrative. For a moving component, pass an optional third argument containing the replacement's local animation origin. For supplied replacement textures from a second root the renderer needs an image-provider callback that routes each path to its owning library. The game library rejects out-of-root image reads. A geometry-only substitute using material colors needs no second image provider.

[standins.cpp](../native/assets/standins.cpp) provides an independent opt-in helper. It reads only `ModelInfo`. No source geometry, protected payload or texture files enter the builder. The application can cache one generated mesh by model source and draw it with the object's ordinary world transform.

```cpp
auto pieces = model->instances(values, ratio);
if (pieces.empty() && model->failed_mesh_count() > 0) {
    if (auto generated = openbus::assets::standin(model->info())) {
        auto bindings = openbus::assets::standin_bindings(*generated, model->info().night_mode);
        // Draw generated with these bindings at the object's world transform.
    }
}
```

The optional geometry is for visual continuity. It supplies no replacement collision, navigation, timetable or traffic logic. The helper declines editor-only objects, trees, route helpers, road surfaces, crossings and unrecognized categories. The original designs use simple solid colors and repeated geometric details such as window frames, walls, roofs and pavement furniture. Their dimensions are inferred unless explicit metadata supplies a usable extent or lamp position.

| Category | Approximate local dimensions and origin |
| --- | --- |
| Ordinary residential buildings | Ground-centred, 9 to 12 m wide and 8 to 9.8 m deep. Two 2.85 m storeys. Gable lights, dormers on Haus02 and a 2.94 m roof rise on Haus03 vary the skyline. The usual roof rise is 2.45 m. Medium and large DDR houses use three and four storeys. |
| Modular rows | Length follows the horizontal attachment pitch with a 7 cm separation. Pitches from 7 m up to 50 m are accepted, defaulting to 15 m. Older residential rows use 10.8 m depth and four storeys. Other rows use 9.9 m depth and three or four storeys. The tall row with a 21.64 m smoke outlet uses seven storeys. Workshops are 13.8 m deep and 5.25 m high. |
| Industrial and agricultural buildings | Barns use 16 to 22.75 m façades and paired timber gates. Storage halls use 30 × 15 m footprints. The long concrete barracks use 45 or 70 m lengths from the descriptive names. The separate industrial stack rises 36.25 m and has its own maintenance door and lamp. |
| Seasonal farm scenery | A 1.38 m long, 0.65 m radius cylindrical bale with two retaining bands. Each pasture group contains five original low-detail cattle in standing or grazing poses. The 110 Berlin bales and nine pasture groups disappear from November through March. |
| Clocks | Werbeuhr uses two 0.42 m radius luminous faces centred 3.08 m above the base. Uhrenwuerfel has four 0.398 m radius faces centred at 3.33 m. Each has twelve hour ticks and two independent hands. |
| Garages | Single or six-bay garages use the specified module width if plausible, otherwise 3 m per bay. Depth is 5.6 m plus roof overhang. |
| Higher-density buildings | High rises default to nine storeys, schools to three, shops to one. The helper also constructs separate church, signal tower and watchtower forms. Plausible declared extents take precedence for the main volume. |
| Lamps and poles | Ground-centred. The first useful enhanced-light position sets the nominal luminaire height, with up to four separate heads. The default height is 5.4 m. Traffic signal masts are about 3.5 m, overhead arms about 5.55 m. Pole sleeves and bollards extend 0.32 m below the reference pavement. |
| Signal housings | Car housings are about 0.88 m high, pedestrian housings 0.58 m. Lenses face local +Z near the supplied light positions. A rear collar extends to -0.49 m toward the adjacent support. Materials named `signal_red`, `signal_amber`, and `signal_green` let the application drive emission from traffic logic. |
| Selected street signs | Stop octagons, yield symbols, priority triangles, priority road diamonds, two-digit speeds, dead ends, passing arrows, no entry, parking restrictions, railway barriers, narrowing roads and children crossing use colored polygons. Passing arrows sit at 1.05 m. Signs containing `_mast` and the standalone DDR signs include a pole and sit at 2.57 m. The default height is 3.10 m for clearance above an adjacent signal. Four turning-priority signs receive an extra panel. |
| Furniture | A 1.88 m slatted bench, 0.68 m concrete bollard, two-sided illuminated underground station markers, utility boxes, bins, bottle banks, telephone kiosks, shelters, timetable plates, stop posts and stones. The stop column has two clamped text panels sharing slot zero. |
| Road works | Each weighted foot, 1 m or 2 m post, 2.50 m double rail, red or yellow beacon, warning triangle, excavation, pile and static tracked excavator has an independent origin. |
| Rail fittings | [railway.cpp](../native/assets/railway.cpp) builds third-rail supports and ramps, buffer stops, catenary masts, hangers, shunting markers, light housings and crossing signs. Semaphore-style geometry remains in [standins.cpp](../native/assets/standins.cpp). |

`standin_bindings` returns an empty vector when neither text nor night emission is needed, otherwise one entry per material. For the timetable slot, populate `text_index = 0` from the placement label and use clamp addressing. `night_emission` supplies warm room windows, dim curtain panels or brighter lamp diffusers. Apply the scene night factor in the backend. This keeps the shader independent of material names and lets a new renderer reuse the immutable daytime geometry.

Call `standin_attachments(info, seconds)` when drawing an optional clock case. The function returns two local transforms per face. Both hand meshes are shared between placements and frames. Postmultiply the placement by each local transform. For all other objects the attachment list is empty. The visible cases are ordinary meshes with lamp emission, so the same lighting contract applies.

For a house with a constant upward source the builder checks the emitter tip against the local roof plane. The stack must be inside the eaves, the opening at least 0.32 m above the roof and at most 5.9 m above it. The stack penetrates the roof by 0.63 m and ends in a separate capped opening 14 mm below the source. Roof pitch or depth can change for the residential variants to meet low or offset outlets. The memorial instead uses two raised stone supports with iron bowls beneath its flame and smoke pairs. `standin_supports_emitters(mesh, info)` verifies each supported static source lies within 0.16 m of a generated opening triangle's centroid. A partial match disables emission for the substitute so particles cannot hang in empty space.

### Building finishes and seasonal roofs

[The original surface generator](../native/assets/masonry.cpp) uses a closed list of texture keys. The [building builder](../native/assets/standins.cpp) projects textures onto the dominant wall or roof plane in metres. The [image resolver](../native/assets/library.cpp) serves these names directly in memory. Only the listed keys are recognized. They require no files and cannot substitute arbitrary directories or import a protected component.

| Key suffix following `:standin/` | Dimensions | Intended use |
|---|---|---|
| `plaster` | 512 × 512 | Fine grain and several repeatable weathering scales. Main colour follows the building palette |
| `brick` | 512 × 512 | Staggered 16 by 32 stretcher bond with recessed mortar and individual brick values |
| `concrete` | 512 × 512 | Foundation panels and exposed structural courses |
| `red-roof`, `umber-roof`, `slate-roof` | 256 × 256 each | Shaded courses with staggered ridges and variable tile colour |
| `snow-roof` | 256 × 256 | Shared snow cover for pitched roofs. `WinterSnow` and `WinterSnowfall` select it, ordinary winter retains the dry colour |
| `windows` | 512 × 512 | Sixteen padded panes with mullions, blinds, curtains and a fixed skyline |
| `entrance` | 128 × 256 | Framed wood, patterned glass and a lower kick plate |

The nine images use up to 5,373,952 CPU bytes in aggregate. Each is built once, on first request, shared safely across threads and kept immutable. Use the ordinary seasonal image loader when uploading them. The application and editor therefore share the same daytime material data. A backend caching by the original path must invalidate or reselect on snow changes.

A wall repeat spans 4.8 by 3.2 m. Pitched roof repeats span 3.84 m across the ridge and 4.8 m along the slope. The lower edge of each window has a separate projecting sill. Entrance canopies, lights and handles and low-rise rainwater pipes provide local relief. Occupancy variants keep the existing `room` and `curtain` channels, with emission modulated by the panes and declared night schedule. These are visual defaults. They do not identify any real building or alter placement bounds or vehicle routes.

The [tests](../tests/assets/assets.cpp) build a house without a content pack, exercise all source images and check the opaque alpha, padded window UVs, available snow variants and aggregate byte count. View the ordinary local sample with `--map Grundorf --spawn 0 --camera cab`. For a taller block, compare `--map Berlin-Spandau --spawn 0 --camera exterior` at noon and `--time 22:00:00`.

### Construction sites and rail clearances

The roadwork supports and lamps on these maps are separate placements. A generated plank includes neither foot nor beacon. The independent feet are 0.68 × 0.30 m. The upper plank is centred at 0.774 m with half-height 0.124 m so its top is about 0.90 m above the rail object's pivot. Posts on a sampled site were approximately 2.50 m apart. Each lamp has two faces at 0.216 m above its own origin, matching the two enhanced-light records. The presentation layer drives `rw_flash` for 0.20 s per cycle, with stable periods between 1.00 and 1.19 s. Red lamps stay lit. Digging marks use dark floor geometry and irregular shoulders over a 1.68 × 5.36 m footprint. The terrain and driveable surface stay intact.

Third-rail offsets follow the supplied spline profile coordinates. S-Bahn conductors use |X| about 1.57 m and Y from 0.584 to 0.729 m. Kleinprofil uses |X| about 1.12 m and Y from 0.498 to 0.708 m. The sign of X follows the side in the object's local name. Some right-side placements reuse a left-side model rotated 180°. The ramps extend 1.52 m toward local negative Z. Supports can repeat every 4.8 m, so the basic support uses just four small boxes. The wire spline spans 6.38 to 8.25 m. Hangers use those datums, cantilever masts stand about 3.10 m off centre or 5.20 m for the long form, and free-standing lattice towers rise 10.43 m at their supplied positions. Signal housings use distinct flare locations as apertures. Geometry supplies no aspect logic. The world representation retains bridge decks and all navigable paths.

The EW190 visual switch uses only ordinary `[path]` and `[third_rail]` records. Its `ModelInfo::turnout` list preserves start coordinates, heading in radians, signed radius, length and conductor offset. Only level kind-2 segments enter this list. The first nonzero radius separates the through track from the diverging route. Each route has at most three pieces, a 26–28 m total length and at most a 4 cm gap between consecutive centres. The builder discards unfamiliar layouts. The surveyed route endpoints are approximately `(0, 27.017)` and `(±1.822, 26.920)` in local X,Z. A synthetic test also checks both signs of curvature and rejects a displaced branch.

For distance `s` along an arc of radius `r`, the change of bearing is `a = s/r`. The displacement is a chord of length `2r sin(a/2)` along the starting bearing plus `a/2`. Straight segments use their stated length directly. A shared ballast bed and 45 ties widen between the two sampled lines. The rail heads sit 0.753 m either side of each centre, with top heights from the supplied paths, typically 0.449 m for S49 and 0.438 m for Kleinprofil. The branch head is raised 2 mm to avoid coincident faces at crossings. A 1.52 m ramp joins each conductor. If consecutive powered segments change lateral offset the first declared offset is retained to avoid a gap. These are fixed visual approximations. They do not operate switch blades, alter traffic paths or energize the track.

The placement check sampled the transformed feet against terrain and local road surfaces in Grundorf. Eighty-two small houses with a 1.10 m foundation below their local datum now reach the sampled surface. The 16 generated bollard feet reached about 7 cm into the ground. Nineteen signal housings had nearby posts roughly 0.43 to 0.48 m behind the origin. These are grounding checks against current native surfaces. They do not establish authored dimensions or exact alignment on other maps.

These standins deliberately have no branded artwork or copied building designs. They cannot provide accurate landmarks or surveyed footprints. A map author can use explicit mesh replacement for precise geometry.

### Urban street equipment and backgrounds

[streets.cpp](../native/assets/streets.cpp) contains original geometric approximations for a subset of the Chicago and Hamburg installations. Dispatch requires both a known group and a matching filename stem. The Chicago groups are `DBC Objects` and `DBC Buildings`. The Hamburg groups are `Objekte` with a relevant subgroup, `HVV`, `Gebaeude109` and `Gebaeude688`. A similarly named object in an unrelated collection does not inherit the dimensions. The helper remains subject to the ordinary stand-in gate. An available placement wins, and a placement hidden solely by script state gets no substitute. `--no-standins` suppresses this scenery too.

The design separates the attachment point from the visible apparatus. A signal head has no full-height pole of its own. Chicago extension rods run 4, 5.46, 6.98 or 8.48 m along local negative Z. Their pole sockets, the paired heads, the street-name blades and the pedestrian signs have independent transforms. Hamburg M5B arms are centred at Y 5.795 m along positive X, matching a local attachment at X 3.738 m. Pole variants cover 4, 5, 6, 8 and 12 m heights. The arm and post dimensions between sockets are estimates. Sleeves extend below the mounting level to reduce visible gaps.

- `[light_enh_2]` on SCO files supplies local lens position, direction, RGB and a controller variable. The parser retains recognized `red`, `yellow`, `green`, `green_arrow`, `walk` and `dontwalk` entries in `ModelInfo::signal_lenses`. The casing builder accepts at most eight nearby, approximately horizontal lenses. A head with no suitable metadata is left out.
- Normal signal apertures have a radius of 0.111 m in a roughly 0.294 m square shield. The forward vector sets the emitting face. The right vector is the cross product of that normal with the local up axis. Chicago left and right arrow variants and the Hamburg directional and pedestrian variants use geometric symbols. When a walk and stop pair share a point, a lateral offset of 0.135 m to either side separates the two figures.
- The diagnostic names `signal_red`, `signal_amber` and `signal_green` describe activation phases. Their light colour can differ from the phase name. [Presentation::scenery](../native/app/presentation.cpp) gets the phase from the parent junction and enables red at 0–5, amber at 3–5 and 9–11, green at 6–8. A missing binding stays dark. The walk and arrow aliases use green. The stop-hand alias uses red. No independent turn timer or pedestrian cycle is inferred.
- `standin_signal_color(info, channel)` returns the active material emission. For the first matching valid lens, it normalizes the three RGB channels by the largest value, squares each for an approximate linear-light conversion and scales the result by 2 for red or amber and 1.6 for green. A minimum channel of at least 75 percent of the maximum denotes a near-white aperture with a gain of 1.55. Thus a Hamburg bus signal can display a white horizontal stop bar and a white vertical or diagonal proceed bar. A, T and V indicators and the small intervening light are geometric approximations. Ordinary colour defaults cover models without these records. The renderer still uses the separate light attachments for flares.
- Standard, globe, paired, wall-mounted and wire-hung fixtures use the supplied bulb offsets. LHD1 explicitly includes posts. Other wire fixtures can rely on separate poles or adjacent buildings. Across 566 LSSS placements the measured median pivot was 4.05 m above terrain, so that pole extends down by 4.05 m plus 0.38 m below its nominal base. The LSSS2 variant shares the light offset but has a median pivot around 0.95 m below ground. It uses the normal base. These placement statistics cannot identify an elevated platform everywhere.
- Generated street and stop label surfaces blend over their physical plaques with clamped UVs and no depth writes. An empty source label list supplies blank glyph textures in both the editor and the simulator, leaving the backing visible. Imported scenery keeps its material's alpha mode.
- Fixed speed, turn, parking, stop, bus and warning plates use an original 3 × 5 stencil or geometric arrows and symbols. Variable street and stop names use the supplied text slots and [OFT lookup](#images-and-display-fonts). The helper maps `label_0` through `label_7` to clamped texture indices. Each sign creates only the slots it declares. For a small name strip the UV rectangle samples a centre band of the larger text bitmap. Extremely long names can still be compressed. Dual-name blades, route numbers and destination strips use separate surfaces. The schedule strokes on a stop post are decorative.
- Shelters use transparent glass, timber benches and warm fixtures. Chicago and Hamburg variants are approximately 4.94 m and 3.86 m wide including roof overhang. Tree grates, hydrants, mailboxes, litter bins, cones, utility cabinets and advertising drums fill a subset of the remaining pavement placements.

The background profiles cover selected `houses_small_*` and `houses_mid_*` sets and recurring Hamburg `*_background*` blocks. The builder uses repeated origins with a consistent height above terrain and clearance from nearby vehicle paths. It leaves out variants with contradictory pivots or appreciable risk of obstructing a street. A local profile stores an estimated centre-to-roof height, foundation depth, width and depth. For the smaller Chicago blocks those roof offsets are 3.5–9 m. For the four towers they range from 33.5–72.5 m. The ten recurring Hamburg profiles use 6.4–13 m. Geometry consists of simple wall volumes, parapets, inset window patterns, doors and raised service rooms. The pattern and palette depend only on the stem. Warm windows follow the ordinary night schedule. The largest sampled tower has 2,172 triangles. Footprints and heights are estimates and can differ substantially at specific sites.

#### Street coverage and visual check

The optional `--audit-streets` mode scans base MAP files directly. It counts each resolved line ending in `.sco` once, including repeated references in different records. It excludes editor objects, surfaces, models with a visible default part, and models that have no failed components. It does not expand repetitions along a spline or apply a dated overlay. The remaining references form the unavailable count. The following columns count successful substitutes and overlapping categories within that set. The white column includes any signal with a bright neutral channel, including a walk indication.

| Map | Unavailable | Covered | Signals | White | Fixtures | Text labels | Background blocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| DBC_Map | 11,681 | 10,382 | 2,325 | 876 | 3,244 | 454 | 283 |
| Hamburg109 | 12,866 | 11,247 | 1,317 | 22 | 2,127 | 0 | 215 |
| Hamburg109_2 | 13,492 | 11,984 | 1,479 | 53 | 2,120 | 581 | 208 |

For an application-level comparison the following command uses the first entry, the ordinary D92, a fixed range, no traffic and no selected route. Use the built-in Diligent Vulkan desktop provider. The blank destination in this check follows `--schedule none`.

```sh
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy OPENBUS_VULKAN_SOFTWARE=1 \
MESA_SHADER_CACHE_DISABLE=true build/omsi-native --game-dir "$GAME" \
  --map DBC_Map --schedule none --range 380 --camera exterior \
  --frames 1 --size 992x558 --no-ui --no-audio --no-traffic --hidden \
  --capture build/chicago-check.png
```

The application counts actual placements in its loaded tiles, including repetitions, parking and unavailable surfaces. Before adding these street profiles the three starts reported 1,924, 1,269 and 863 unresolved objects in the table order. With the profiles the corresponding counts were 85, 193 and 72. The loaded object counts stayed at 2,540, 1,976 and 1,613. These values include existing substitutes elsewhere in the scene. A run with `--no-standins` disables all categories and therefore need not reproduce the earlier baseline. The native offscreen check also exercised the [initial exterior view](#initial-exterior-view) near lamp posts, station canopies and foliage. No installation data or captured game images are included in the repository deliverables.

## Standalone renderer calibration

[calibration.hpp](../tests/assets/calibration.hpp) constructs an original synthetic scene without any installation or window. Include the test header and link `omsi_render` to get the same frame in a backend test.

```cpp
const openbus::render::Frame frame = openbus::test::calibration_scene();
auto stats = device.render(frame);
auto pixels = device.capture();
```

The fixture contains seven draws, five immutable meshes and 196 triangles. It uses a 1024×640 frame, 47° vertical perspective, 0.07 m near plane and 50 m far plane. Red, green and blue arrows point one metre along native +X, +Y and +Z respectively. A slate grid marks metre intervals. Three roofed markers share geometry. Two share materials. The third replaces orange with teal. Nonuniform scale and yaw expose wrong normal transformations. A two-sided test card uses a generated 64×64 image with red top-left, green top-right, blue bottom-left and yellow bottom-right. Its circular centre is transparent. A blue glass pane uses straight alpha 0.43.

The optional [GLB fixture target](../tests/assets/gltf_fixture.cpp) accepts a single fresh output filename ending in `.glb`. It writes only this fixed synthetic test scene. It cannot take an installation directory or source file as input. It is excluded from default builds and links to the frame contract, libpng and the optional nlohmann_json CMake package, version 3.7 or newer. The separate checker target also requires Python 3.10 or newer.

```sh
cmake --build build/assets-local --target assets-check-gltf
build/assets-local/native/assets/assets-gltf-fixture build/assets-local/reference.glb
```

The writer stores a self-contained glTF 2.0 binary with indexed triangles, position bounds, normals, UVs, PNG, materials and a perspective camera. Let S be a diagonal matrix with entries (1, 1, −1, 1). Geometry and normals reflect on Z. The second and third index of each triangle swap to preserve facing. Transforms and camera pose use `S * native * S`, so the camera looks down local −Z in the right-handed scene. UVs remain top-left. Base colors, emissive factors, cutout and blend states carry over. Metallic is zero and roughness uses the approximation `sqrt(2 / (power + 2))`. The original lighting environment, shading model and fog are outside the conversion. Compare projected geometry, culling, orientation and material assignments before comparing pixel brightness.

[check_gltf.py](../tests/assets/check_gltf.py) independently checks the chunk table, buffer ranges, alignment, indices, vertex bounds, winding against normals, transforms, camera direction, geometry reuse, material choices and embedded PNG, including its chunk checksums, pixel filters, corner colors and alpha hole. It also checks rejection of overwrites and unexpected arguments. Its temporary file is removed automatically. This is a fixture-specific structural check and does not claim general glTF conformance.

## Implementation evidence and limits

The following addresses are identifiers in the local Ghidra analysis of the supplied executable. Other builds can move these routines. The repository's [recovered metadata](../recovered/metadata/) and [per-function analysis](../recovered/src/) were used to check layouts and semantics. The runtime has no dependency on those generated files.

| Local analysis evidence | Behavior checked |
| --- | --- |
| `0056c7b4`, `007c5a4c`, `007c6c34`, TX2O3D mesh and material records | Mesh sections and the distinction between authored geometry and origin matrices, checked alongside readable files |
| `005efb98`, command references at `005efddc`, `005f0bf9`, `005f189d` | Model configuration dispatch, mesh, level and viewpoint records |
| `005ef910` and `005fe57c` | First qualifying threshold with last-level fallback, bit-mask acceptance and zero-mask behavior |
| `005ef1a8`, `005ef248`, `005ef2e0`, `005ef378`, `005ef470` | Translation, X/Z/Y origin rotations, matrix composition and use of the mesh origin |
| `005fc664` and the 24-byte TAnimation record | Target scaling, offset, delay, speed cap, motion order, parent composition and rounded visibility |
| `005f4766`, `005f4a44`, `007c2e98` | Material selection, base snapshots and one-based script choices |
| `005f02db`, `005f050c`, `005f0e06` | CTC groups, slot names and item records |
| `005f2c06`, `005f3211`, `005f3c8d`, `005f41be` | Flare, directional flare, spot and interior light records |
| [`[smoke]` dispatch](../recovered/src/mc_complobj/TComplObj.c#L5356), [extended record dispatch](../recovered/src/mc_complobj/TComplObj.c#L5814) and [option parser](../recovered/src/mc_complobj/TComplObj.c#L6196) | Legacy field stride, reserved slot, default 100 m calculation distance, extended mean and variation pairs |
| [`TRauchInst.PreCalc`](../recovered/src/mc_partikel/TRauchInst.c#L101), `005a150c` and `00404c48` | Normalized direction, speed spread, source velocity and 20 times the natural logarithm of the retention factor. The x87 helper loads ln(2) before multiplying by log₂ of the input. |
| [Particle update](../recovered/src/mc_partikel/TPartikelemitter_New.c#L119) and [birth cap](../recovered/src/mc_partikel/TPartikelemitter_New.c#L223) | Horizontal wind, exponential drag and the 100-particle update limit. Read-only Ghidra checks of the 80-bit constants at `005a2b78` and `005a18cc` give the 9.81 acceleration and 0.1 retention floor. |
| `007b432c`, references at `007b6e0e`, `007b7101`, TMapLight record `00568c28` | Static map-light position, color, radius and receiver exclusion |
| `007912c8`, [TMap.GetSeason](../recovered/src/mc_mapclass/TMap.c#L9029), TMapSeason record `00777b78` | Calendar intervals, default summer and overlap precedence |
| `007f787c`, `007f93f8`, [TTextureMan.LoadTexture](../recovered/src/mc_texMan/TTextureMan.c), TTextureItem record `007f68d0` | Seasonal companion paths and fallback ordering |
| `007860b0`, [TMap.loadGlobalFile](../recovered/src/mc_mapclass/TMap.c#L5794), `007b9478` | Parking list names, numbered lists, stock fallback and marker type. Vehicle selection and fallback geometry are original implementations. |
| `005d6140`, `005d646a`, TOFTChar, TOFT and TOFTTex records | Font names, character rectangles, right-minus-left advance component and text metadata |
| `00624b40` and THumanBeing fields | Human dimensions, joint records and configuration defaults. The procedural walk solver is newly authored. |

Remaining work includes unsupported image and X encodings, generic skinning beyond the known human rigs, more complete material shader behavior, smooth per-instance lamp history, missing user content and optional geometry for more categories. Native import covers these data paths only. It does not establish complete application equivalence. No code is provided for protected mesh decoding.
