# Vehicle audio on Linux

The native `omsi_audio` target plays local WAV effects for the bus, attached vehicles, nearby traffic, pedestrians, weather and mapped scenery. It also plays installed spoken announcements and passenger voices. The bus scripts already decide when a relay clicks, the engine cranks, the driver sounds the horn or IBIS announces a stop. The sound configuration determines which recordings respond, their gain curves, position, pitch and conditions. The native implementation reads those definitions and mixes the selected sources at 48,000 stereo frames per second. No game recording is shipped in the project.

## Public API and ownership

Use [audio.hpp](../native/audio/audio.hpp) for both offline rendering and desktop playback.

| Type | Purpose |
| --- | --- |
| `openbus::audio::Mixer` | Single-threaded offline mixer with a caller-provided output span |
| `openbus::audio::Player` | Main-thread control of the same mixer with an SDL3 playback stream |
| `openbus::audio::Stats` | Counters for graph loading, events, decoded storage and output |

The constructor takes the installation-scoped `Content` resolver and an absolute `.bus` file. The loader selects the player `[sound]` configuration. One player owns a primary graph, optional trailer and nearby vehicle graphs, registered scenery sounds, a shared waveform cache and separate speech queues. If the user selects another bus, detach the old event sink, destroy its player, construct the new graph and attach the new sink. All file lookup stays within the selected installation. Windows separators and filename case go through the shared resolver.

```cpp
#include "audio/audio.hpp"
#include "vehicle/vehicle.hpp"

void play_bus(const openbus::Content& content, const openbus::vehicle::Config& config) {
    openbus::audio::Player player(content, config.bus);
    openbus::vehicle::Bus bus(config);
    bus.set_event_sink([&](std::string_view kind, std::string_view payload) {
        player.event(kind, payload);
    });

    const auto& spec = bus.spec();
    const auto listener = spec.driver_cameras.at(spec.default_camera).position;
    // Call these from the main loop, using the elapsed real frame duration.
    bus.step(0.02f, {});
    player.update(bus.machine(), listener, true, 0.6f, false);
}
```

The player in this example outlives the bus callback. A missing or unusable playback device causes construction to throw. The desktop host can show the diagnostic and retain a working simulation without sound. Selecting a camera changes the listener's **vehicle-local** position. If a free camera has a world-space position, apply the inverse vehicle transform first. The `cab` flag selects internal or external viewpoint filtering. Master volume is clamped to 0 through 1. Pause outputs silence and freezes clip cursors. Zero volume mutes the output while the clips advance.

Call `event` on the simulation thread as notifications arrive. Call `update` once after advancing the bus and before drawing the next frame. The VM produces `sound` with a trigger identifier, or `soundfile` with a trigger identifier and a path separated by one space. The latter path can itself contain spaces. The mixer copies the identifier and resolves a dynamic file immediately. The active graph receives the pending trigger on the next `update`. The additional `voice` and `step` kinds use the speech and footfall handlers below.

A deterministic driver can instantiate `Mixer` without opening a device. Call `update` with the same arguments and then `render(std::span<float>)`. Buffer order is left, right, left, right. A 20 ms simulation tick corresponds to 960 frames, so an output block of `std::array<float,1920>` covers one tick exactly. The caller owns the destination buffer. Every call writes the whole span. Use an even element count.

## How the graph works

[graph.cpp](../native/audio/graph.cpp) reads configuration lines and constructs a node per authored source. It preserves empty filenames, which allow IBIS and other handlers to supply recordings at run time. Each node carries the following optional controls.

| Directive | Native behavior |
| --- | --- |
| `[sound]` | File and scalar gain. A fixed-rate source plays at its WAV rate |
| `[loopsound]` | File, authored sample rate, control variable, reference value and gain. The control changes pitch and playback duration |
| `[3d]` | X, Z, Y position and full-volume radius in metres |
| `[dir]` | Normalized local direction used by the internal direction control |
| `[viewpoint]` | Bit 1 exterior and bit 2 cabin. Zero is unrestricted. Exterior-only nodes can leak into the cab via `Snd_OutsideVol` |
| `[volcurve]` and `[pnt]` | Variable and piecewise linear response. Multiple curves multiply the node's scalar gain |
| `[conditionSingle]` and `[conditionInt]` | Variable, reference and numeric comparison operator. All required conditions must pass |
| `[conditionBool]` | Variable and expected zero or nonzero state |
| `[trigger]` | One-shot event identifier. Multiple triggers can address one clip |
| `[noloop]` | An untriggered source plays once on a false-to-true condition edge |
| `[onlyone]` | Selects a single audible placement for a shared scenery clip. Priority follows increasing listener distance |
| `[next_random]` | Selects the next node using the bus identifier, selector and half-open range |

Both source forms normally repeat until gated. A triggered source plays once per delivered event. A repeated trigger on the same node restarts its voice. Multiple triggers reaching the same node between updates coalesce into its latest pending clip. Different nodes can sound simultaneously. Conditions apply to continuously evaluated nodes. The original trigger dispatch bypasses those gates.

Numeric comparison ordinals follow the analyzed `TBoolClass.Funktion` switch. In order, 0 is unequal, 1 equal, 2 less than, 3 greater than, 4 less than or equal and 5 greater than or equal. Curves clamp to their first or last ordinate outside the control domain. Variable `-1` measures seconds since gate activation. Variable `-2` is the directional cosine toward the listener. Ordinary variable names are compared using the VM's key normalization.

### Mixing and spatial response

[profile.cpp](../native/audio/profile.cpp) reads WAV data through SDL3. A native-endian signed 16-bit mono source occupies two bytes per source frame and a signed 16-bit stereo source occupies four. The mixer promotes each channel to float by dividing by 32,768 and repeats mono into both output channels at mix time. Other valid inputs are converted once to stereo float at their native rate through SDL3. These take eight bytes per source frame. The format dispatch runs once per voice per block. A path cache shares decoded data across graph definitions. Each definition still has its own independent phase, gain and rate. A fixed-rate clip advances by `file_rate / 48000` source frames for each output frame. For a pitch-controlled clip the advance is `configured_rate × abs(control) / reference / 48000`. Commands below 100 Hz mute that source. Interpolation between adjacent source samples and short gain and rate ramps avoid hard transitions when the VM updates.

The distance gain is `min(1, full_volume_radius / distance)`. A source at the listener has unity distance gain. The offset along the camera's world-space right axis determines equal-power stereo balance. Volume and attenuation multiply the source, and the mixer sums all voices before applying master gain. The output stays linear up to magnitude 0.8 and approaches full scale smoothly above that level. This limits large transients without wrapping a PCM integer.

A `soundfile` notification can select an installed `.wav` under the vehicle sound directory or a relative path such as a stop in `Vehicles/Announcements`. The resolver rejects path escapes. Dynamic files are decoded on first use and cached. Missing clips remain silent. The cache accepts at most 8,192 decoded files and 512 MiB of sample storage, with a 64 MiB limit per source file and a maximum of 4,096 definitions. This player excludes radio and music sources. It does not download recordings or search outside the installation.

### Stop announcements

The [vehicle host](vehicle.md#following-an-ordered-stop-list) handles an explicit forward stop advance in three steps. It first publishes the incoming timetable index. It then emits an optional `announcement` hint and operates the installed IBIS button. Finally it synchronizes the depot route cursor. The hint allows vehicles with different panel conventions to use the installed map's named recording if the script fails to find a playable file. A plain `soundfile` event remains sufficient for vehicles with working script playback.

The following conditions apply to the hint.

1. The selected stop must differ from the preceding stand. A pass-through schedule entry with `stopping == 2` requests silent IBIS progression and suppresses this hint. The HOF needs a nonempty first global string, the announcement subdirectory, and a bus stop ID identical to the scheduled name.
2. The script must declare a dynamic interior speaker from [the recognized list](../native/vehicle/announcement.hpp). These are `ev_ibis_ansagen`, `ev_efad_ansage`, `msid_announcement` and `nextstop_announcement`. The host checks main busbar or ELFA2 power and respects recognized silent and EFAD mode flags. A sound graph alone cannot enable a historical vehicle without announcement code.
3. The event payload contains comma-separated speaker IDs, a space, `1` for the target or last scheduled stop and `0` otherwise, a space, the script's monotonic `gettime` in seconds, a space, the HOF folder, a tab, then the stop ID. The time must be finite and nonnegative. Both file components must fit in 255 bytes. Directory separators, colon, control characters and dot components are rejected.
4. The first speaker shared with a loaded head or attached graph is eligible. A candidate must exist directly under `Vehicles/Announcements/<folder>/`. A terminal first tries `<stop>_#terminus.wav`. Every stop can use the exact `<stop>.wav`. The event thread does the file lookup and decoding. There is no fuzzy basename search or substitute from another map.
5. An available dynamic script request on a matching PA channel supersedes the candidate. Automatic panel logic may run one tick later than dispatch, so the mixer waits until `gettime` advances before starting a candidate. A renderer that draws twice between simulation ticks cannot cause two starts. A sustained identical script request within 250 ms of its previous assertion continues playing the first copy. A different file starts immediately.

The intended unit is a service request and a graph binding. A channel can fan out to several physical speakers. Multiple rapid driver advances can replace a pending announcement. A paused update preserves the pending candidate. `Stats::announcements` counts accepted interior PA requests, and `announcement_fallbacks` is the subset bound through the HOF rule. These counters do not guarantee that the whole clip finished, that camera gain was nonzero or that a physical speaker was present. A missing raw script path still contributes to `dropped` even when the HOF resolves a replacement. The stop hint itself does not increment the ordinary `events` count.

### Coupled and nearby vehicles

`Mixer::configure` and `Player::configure` accept a `SceneConfig` at startup. This contains the optional trailer definition, a representative bus definition for `[sound_ai]` and a flag enabling `Sounds/AI_Cars/sound.cfg`. The desktop defaults to the D92 service graph when a particular bus lacks a playable AI definition. It uses the vehicle-specific registration below for known models. Each source resolves its clips relative to its own graph. A missing optional graph increments the unavailable counter and leaves the main vehicle operational. Canonical filenames share one decoded cache, even across several definitions and moving instances.

For longer consists, `SceneConfig::trailer` still names the first linked body. Add every subsequent filename in order to `SceneConfig::additional_trailers`. The first filename is required whenever the list is nonempty. The graph loader accepts up to 31 attached definitions. Each uses its own sound graph and world transform with shared script variables. An event can match several bodies, including a sound at two symmetric positions. The mixer routes it once to each applicable graph and counts one incoming event. A failed optional graph leaves the other bodies active.

The final, optional argument of `update` is a `Scene` with the main and trailer world-space poses, the camera right axis and a borrowed span of `Mobile` actors. The ordinary listener argument remains vehicle-local. The mixer transforms this position into world coordinates and evaluates source positions and direction vectors in their own section's pose. The driver's left and right therefore follow the camera when looking out a side window or facing a following vehicle. With the default empty scene all transforms are identity.

Supply the world matrices for the second and subsequent attached bodies through `Scene::additional_trailers`. The ordering matches the file list. A missing pose falls back to the first rear matrix. The spans are borrowed only for the duration of the update. The audio thread receives derived voice parameters and never dereferences a scene span.

```cpp
std::vector<openbus::audio::Mobile> actors;
actors.push_back({17, false, car_pose, 8.2f});
actors.push_back({18, true, other_bus_pose, 0.0f, 0.8f, true});
openbus::audio::Scene scene{head_pose, rear_pose, camera_right, actors};
player.update(bus.machine(), local_ear, inside, volume, paused, scene);
```

IDs are stable within a class. A bus and car may reuse the same numeric ID. Speed is metres per second, the door fraction runs from zero to one and the braking bit comes from the scheduler. The span needs to remain valid only during the call. The main VM drives all player sections. Named triggers are dispatched to every matching definition in each section. Dynamic filenames are resolved against each graph separately.

[traffic_audio.cpp](../native/audio/traffic_audio.cpp) finds the closest twelve valid vehicles within 65 m of the ear without sorting the entire world. It matches retained IDs before assigning free slots. This preserves wheel phase and engine loops through changes in distance ordering. Vehicles fade over the outer 15 m and receive additional cabin attenuation. An actor leaving the set ramps down. A different ID taking its channel starts with a fresh playback state.

The scheduler supplies position, speed and braking. The mixer converts metres per second into kilometres per hour, and estimates wheel RPM as `30 × speed / (π × radius)` with 0.51 m for buses and 0.31 m for cars. Changes in speed over consecutive samples estimate throttle and braking. Idle and gear bands provide engine pitch for AI buses and generic road graphs. A continuous bus door animation crossing 0.02 upward, 0.98 downward or 0.02 downward can emit opening, closing or closed-stop sounds respectively. A newly observed bus does not replay an old opening event. Model-specific `.ovh` scripts may override these variables as described below.

A moving traffic source receives a bounded Doppler adjustment. Let `u` be the unit vector from ear to actor, `vL` the ear velocity and `vS` the actor velocity. The rate multiplier is `(343 + dot(vL,u)) / (343 + dot(vS,u))`, using metres and seconds and still air near 20 °C. The multiplier is clamped between 0.8 and 1.25. Coincident motion leaves pitch unchanged. The estimate uses the same actor ID over a 1 to 250 ms interval. New slots, source or ear jumps beyond 80 m/s, ranges under 1 m and stale samples use unity. Repeated draws at the same simulation time preserve the previous factor. Motor and wheel pitch curves still set the underlying sample rate. This adjustment applies to nearby traffic only. Passenger audio, the cab, linked bodies and rain retain their native source rates.

The optional environment also resolves `Sounds/rain_outside.wav`. A positive `weather_precipitation` system value drives it when `preciptype` is one. Other hosts without that system value fall back to `preciprate`. This separates falling rain from the speed and orientation of the player's windscreen. Snow and dry weather silence it. The `streetcond` value reaches the traffic tyre and wet-lane curves.

Supply `Scene::listener_height` in metres above the sampled surface at the camera. A negative or unavailable height leaves the clamped intensity `a` unchanged. With positive rain and known positive height `h`, the level becomes `min(1, 5.1 × a / h)`. Ground level gives unity under active rain. The [original weather code](../recovered/src/mc_weather/TWeather.c#L1641) reads height above the map and applies an x87 coefficient of 0.02 at `00756404` to the precipitation byte in [0,255]. Our normalized input multiplies by 255 before that factor. The native exterior level then multiplies by 0.35. The interior uses `0.045 + 0.20 × Snd_OutsideVol`. The Linux map sampler estimates surface height under the camera. A roof or overlapping road can therefore change the level differently from the Windows map query.

### Model-specific road and rail traffic

Call `player.profile(path, policy)` on the main thread before submitting a `Mobile`. Supply the actual definition used to draw the actor. The returned `std::uint16_t` handle belongs to this mixer instance. Zero indicates that no profile could be selected. The desktop resolves each visible road vehicle through the same model index as the renderer. It supplies each car of a scheduled rail consist separately, including unpowered coaches. Every car has its own world matrix, platform side and stable identity.

```cpp
openbus::audio::Mobile coach;
coach.id = train_id + car_index;
coach.transform = car_world;
coach.speed = speed_metres_per_second;
coach.doors = door_fraction;
coach.braking = braking;
coach.profile = player.profile(car_file, openbus::ScriptPolicy::Installed);
coach.rail = true;
coach.left = (platform_side < 0) != car_reversed;
```

The identity key consists of `id`, `bus`, `rail` and `profile`. Schedule changes can reuse an ID for a different model without retaining the old controller or its voice positions. A zero or out-of-range profile uses the configured generic road graph for that class. An unvoiced rail car remains silent. The closest twelve vehicles share one budget across all classes. The desktop registers a vehicle profile only within the 65 m listening radius. Every eight simulation ticks it also checks vehicles within 150 m for read-ahead. A worker can resolve their sound graphs, scripts and WAV files while they approach. Eight pending or prepared definitions share a 64 MiB staging budget for decoded clips, with at most 32 MiB per sound bank. If a result is late or missing, the ordinary profile lookup runs immediately. The `audio_prefetched` counter reports successfully registered profiles that consumed prepared input.

1. A `.bus` registration resolves `[sound_ai]`. The player bus's `[sound]` remains independent. A `.ovh` registration resolves `[sound]` and can also supply a script controller. Both use the installation-scoped resolver. The normal loader requires the declared filename.
2. One installed-content exception covers `BR146_X10` coaches `DABpza785`, `DBpbzfa766` and `DBpza780` with their optional `_high` variants. Those six definitions name `Sound\sound.cfg` and `script\RE160.osc`. When that named graph is missing, the local `Sound/sound_wagen.cfg` is accepted. The installed definitions, controller and alternate graph compared byte-for-byte with the corresponding `RE160_X10` files. A real `sound.cfg` wins if present. Strict mode disables this alias.
3. The profile cache retains successful and failed lookups, up to 1,024 input paths per policy, with at most 128 successful registrations shared between both policies. Each traffic graph contains at most 256 nodes and must have at least one decoded static clip. Equivalent canonical graph paths share a bank of immutable nodes and default bindings. Each selected actor keeps separate pending triggers, gates, loop cursors, velocity history and script state. File reads and WAV decoding happen before the SDL stream lock. The mixer retains decoded data across environment reconfiguration.
4. For a `.ovh` in a direct model folder beneath `Vehicles` with `[script]`, registration attempts `Program::vehicle` with the requested policy. See [script compatibility](compatibility.md) for the bounded shared `Scripts` search in installed mode. A suitable program provides `frame_ai` or, if absent, `frame`. A `.bus` AI profile only uses scheduler and engine estimates. The full simulated bus continues running its own scripts separately.
5. A selected script receives its own `Machine` with the decimal actor ID as vehicle number. `NrSpecRandom` and `[next_random]` use the decimal value of `id % 100000`. This preserves deterministic variation even for timetable IDs carrying high namespace bits that exceed the original character-code accumulator. Its seed is `id + 1`. The first sample runs `init` if present, followed by one frame. Subsequent calls advance in multiples of 20 ms with at most 13 passes per update. The desktop defaults to 10 Hz at all listening distances, with door and priority transitions promoted to the native cadence. The sound preferences independently set the script interval and optionally enable a 50 Hz near radius. A backward seek or a gap of more than 250 ms between samples restarts that controller. Initialization has a 50,000 instruction budget and each frame has 20,000. A redraw without elapsed simulation time preserves phase. `traffic_script_calls` counts the actual frame invocations. These are application-thread operations under the stream lock. The SDL pull callback only mixes the resulting voices.
6. The machine receives the player's system clock and weather with `Timegap` equal to the selected interval in seconds. Only inputs that the script never writes are refreshed from the scheduler estimates. A default `VehicleHost` supplies the empty-depot, no-font, no-ticket and free-drive callback results, including zero delay. This preserves numeric and string stack consumption when a local train controller also queries a destination display. The controller's `sound` events target that actor's graph. It cannot load dynamic audio paths, alter the player machine or send trigger events to another actor.
7. A rejected program, unsupported callback or execution failure falls back to the supplied graph with estimated physical inputs. A runtime failure retires the script until the slot is reassigned. Controllers do not control the traffic trajectories. A successful model load alone does not imply its script executed or any particular sound played.

Rail control inputs include speed, throttle, brake, the platform side in the local body frame, four door positions and rates per side, and open or close commands through `CCR_*` variables. A rising or held nonzero door fraction supplies the open command for the platform side. A falling fraction releases it and applies the close command. Nominal shoe voltage is 750 V, raised to 800 V for a controller writing `CCW_800V`. These are simplified assumptions for sound. There is no live power network or per-coach electrical cable simulator. A rail graph without a controller receives closing and latch events on the selected side. The original [road and rail update](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L10238) also uses track events for joint sounds. This mixer does not infer a rail joint, wheel flange or contact shoe transition from elapsed time.

### Traffic warnings and priority vehicles

The [road vehicle path update](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L7017) computes a normal stopping-distance reference. The [horn branch](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L7641) checks speed, clearance relative to that reference, elapsed milliseconds and an explicit permission bit before sending `ev_AI_Horn`. Ghidra's read of x87 operand `007dccf4` gives the threshold 0.3. The [vehicle constructor](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L259) sets a default standard braking parameter of 1.6 and [the vehicle loader](../recovered/src/mc_roadvehicle/TRoadVehicle.c#L1054) reads an override from the first number under `[ai_brakeperformance]`.

The [native traffic scheduler](../native/world/traffic.cpp) supplies `Mobile::horn_distance` in metres only for an eligible obstruction. The default −1 disables the request. A negative value keeps ordinary stops and an unknown clearance quiet. With a nonnegative value, a selected road car can ask its own graph to play `ev_AI_Horn` when all of these conditions hold.

- Forward speed exceeds 10 km/h.
- For speed `v` in m/s and the authored positive standard brake parameter `b`, the clearance is strictly below `0.3 × (v² / b + v)`.
- More than one simulated second has elapsed since the last accepted warning request for the selected car.

The native branch uses `b` directly. The recovered vehicle model also varies the standard braking parameter with driver behavior and available friction. The live AI scheduler does not reconstruct all those fields. A detected time rewind restarts the cooldown. Bus and rail actors do not use this road-car request. Registration never adds a horn to a graph without that trigger. `traffic_horns` counts successful local bindings.

For a priority vehicle, set `Mobile::priority_warning` when its route approaches a conflict. This populates `TrafficPriorityWarningNeeded` as observed in the [public bindings](../recovered/src/mc_roadvehicle/TRoadVehicleInst.c#L1500) and [path controller](../recovered/src/mc_path/TTrafficPathManager.c#L1524). A model's installed script decides whether to sound a warning and for how long. The native road blinker ordinal uses 1 for left and 2 for right as in the renderer. These populate `AI_Blinker_L` and `AI_Blinker_R`. All three inputs respect the rule that a script-owned output is never overwritten by an estimate.

### Pedestrian sound outside the vehicle

The original [human instance setup](../recovered/src/mc_human/THumanBeingInst.c#L65) references `Sounds/Passengers/sound.cfg`. The environment keeps up to eight nodes triggered by `step` from that file. Filenames must be simple `Step_` or `Step-` family WAV basenames directly inside the passenger folder, with the manufacturer prefixes accepted for cabin footsteps. The tested graph assigns `Step_04.wav` at the feet with gain 1 and radius 1 m. Its separate voice placeholder is excluded. Missing or invalid content leaves the outdoor layer silent. Spoken requests continue through the voice packs.

Submit `Scene::walkers` as a borrowed span of `Walker{id, feet, cycle}`. Use world-space metres at the ground, matching the scene's world transforms. The desktop reserves bit 63 of the ID for [platform riders](passengers.md), so a nearby street walker can have the same low ID. Moving platform riders supply their exact stride phase in `[0,1)`. A negative cycle selects distance tracking at a nominal 1.38 m per complete stride. Every half cycle produces one ground contact. A contact belongs to that world point for its duration, even if the walker takes another step or boards the vehicle.

The tracker retains the nearest twelve distinct actors within 14 m, independent of traffic slots. A new identity, phase mode change, missing actor, backward time jump or interval above 250 ms starts a fresh baseline. Horizontal travel must exceed 0.5 mm and remain within `3 m/s × dt + 4 mm`. A phase jump above half a cycle is ignored. These checks suppress camera cuts, idle movements, repeated draws and teleports. Eight rotating footfall channels overlap as needed. The source level is 0.34 outside and `0.04 + 0.18 × snd_outsidevol` inside, before graph gain and attenuation. The last four metres of the selection range fade to silence. The separate cabin `step` events retain their section-specific floor sample and local coordinates.

### Scenery sound and clock events

The tile loader retains a `world::Instance::sound` flag for every object with an authored `[sound]` declaration. A scene can use a sound cube even when its `[onlyeditor]` marker mesh is invisible to drivers. A conventional object may also have an engine, crossing bell, gate motor or activity noise. Sound discovery and playback are independent of model visibility. The recovered [object parser](../recovered/src/mc_complMapObj/TComplMapObj.c#L1876), [instance sound initialization](../recovered/src/mc_complMapObj/TComplMapObjInst.c#L1395) and [trigger delivery](../recovered/src/mc_complMapObj/TComplMapObjInst.c#L189) show how a placement acquires a sound pack and forwards script events.

The [desktop adapter](../native/app/desktop.cpp) collects sound placements whenever the loaded tile revision changes. A renderer or another host can follow the same sequence.

1. Call `player.configure({})` once to enable scene layers, including rain. Fill in any additional trailer and road sound settings before this call.
2. For each placement with a sound flag, pass its installation-resolved `.sco` file to `player.ambience(object.file, policy)`. Use `ScriptPolicy::Installed` or `ScriptPolicy::Strict` consistently with the rest of the simulation. Keep the returned 16-bit profile for this player's lifetime. Zero means the object has no usable sound pack. The `Mixer` class supports the same calls without opening an audio device.
3. Preserve a unique 64-bit `Emitter::id` per placement. The desktop uses the tile index in the high word and the one-based position within that tile in the low word. Several repeated objects can share the same authored map ID. Reusing that ID alone could make one placement's sound or clock continue on another. Compute `transform` as the tile-origin translation multiplied by the placement's local-to-tile transform.
4. On each update supply `signal` as the actual local aspect ordinal or −1 for an unbound placement. The renderer obtains the lighting schedule using `player.ambience_mode(profile)`. The value is the object's `[NightMapMode]` in [0,4], defaulting to zero. Feed the current scheduled occupancy into `in_use` and lighting factor into `night`. Use the authored map object ID for the deterministic opening and closing times. This keeps the school and building sound gates consistent with their lights.
5. Pass an array of these records as `Scene::emitters`. The span need only outlive the call to `update`. Sound packs and actor clocks stay under the player's ownership. Removing a record from the array releases that actor's slot and ramps the voice gain toward zero.

The [ambient controller](../native/audio/ambient.cpp) presents `TrafficLightPhase`, `InUse`, `NightLightA`, `NightLightB`, `NightLightC`, `NightLight`, `PrecipType` and `StreetCond` to each placement. An absent occupancy value defaults to false. A negative night factor uses the host's `nightlighta` system input if available and otherwise tests `sunalt < −3` degrees. The placement's own controller maps additional system variables into local variables. The Grundorf forest and field use their own mapping for time, solar altitude and day of year. A crossing can use the current signal phase to release a locally named one-shot.

Each selected scripted actor owns a separate machine. Its seed is one plus the XOR of both halves of the placement identity, truncated to 32 bits. The machine receives a copy of the player's system variables, runs `init` once when present and advances `frame` using elapsed simulation time. The desktop defaults to 10 Hz at all listening distances, with optional faster near updates and signal changes promoted to the native cadence. The first update computes one 20 ms frame. At most 13 frames are processed per update. The limits are 50,000 instructions for initialization and 20,000 for each frame. Redrawing an unchanged simulation tick preserves the controller state and produces no extra frame event. `ambient_script_calls` counts actual frame invocations. A backward seek, elapsed interval longer than 250 ms or discrepancy of at least 300 ms between civil and simulation time reinitializes the actor, accounting for midnight wrap. Leaving and re-entering the selected area also reinitializes the actor. A runtime exception or unresolved callback disables that actor's script. The static graph remains available. Only `sound` events directed to the actor's own graph are accepted. Dynamic filenames, playlists and music sources remain excluded.

The mixer evaluates the nearest 16 eligible placements. For each registered profile the admission radius starts at 40 m and grows to the maximum of `length(local offset) + 10 × radius` over its voices, capped at 360 m. Gain falls linearly to zero over the outer 20% of that radius. The local clip still uses its own position, conditions and distance attenuation. An absent `[3d]` full-volume radius uses 3 m for a world object. The native mix scales the result by 0.4 outdoors. In the cab it applies the additional factor `0.12 + 0.55 × Snd_OutsideVol`. The thresholds and cab gain are host tuning choices.

The [sound pack reader](../recovered/src/mc_sound/TSoundPack.c#L564) recognizes `[onlyone]`. The [original voice registry](../recovered/src/mc_sound/TSound.c#L113) checks the filename. The Linux mixer shares one cached clip per canonical path, then selects the first audible owner of a marked clip in increasing placement distance order. Other nearby marked copies stay muted. This prevents, for example, several identical fireworks recordings on neighboring buildings from summing at the listener. It applies to the scenery set only.

The loader accepts local `.sco` files beneath `Sceneryobjects` and their static `.cfg` graphs. It accepts at most 64 nodes per scenery graph, 128 loaded profiles per player, and 1,024 cached path lookups per policy, including failed lookups. Missing recordings, a filtered soundtrack or a malformed optional script leave the rest of the scene usable. Directory containment, sample cache limits and file-size checks apply to each source.

### Speech and footsteps

[SpeechConfig](../native/audio/audio.hpp) supplies a map folder, ticket pack, seed and four local positions for the driver, entrance, counter and exit. `speech(config)` indexes the ticket pack's ordinary WAV voice directories. It resolves `humans.txt` and `drivers.txt` references through each selected `.hum` file's `[voice]` field. When a map lacks usable passenger profiles the full local pack is available to passengers. Missing drivers leave driver speech unavailable. Directory scans skip symlinks and use bounds of 256 profile entries, 1,024 files per profile and 64 matching map entries per role.

[The speech catalog](../native/audio/speech.cpp) accepts named greeting, ticket, thanks, complaint, repetition and farewell cues. A `voice` event has a numeric actor, a space and a cue such as `17 ticket_2`. The `voice_at` form prepends a zero-based physical section and local X, Y, Z in metres. Section 0 is the head. Sections 1 to 31 select successive linked poses. Each coordinate must be finite with magnitude at most 100. A valid `voice_at` position follows the selected body for the life of the line. The default positions still apply to ordinary `voice` events. Actor zero selects the driver. `driver_hello`, `driver_thanks` and `driver_pardon` are application trigger names. A positive boarding ordinal selects the passenger. The catalog chooses an available profile and variant deterministically, remembering up to 256 actor selections in a direct-mapped table. A reduced-fare request that exists only in a different profile may change that passenger's selection. The catalog distinguishes `Ticket_2.wav`, which asks for fare 2, and `Ticket_4_2.wav`, which supplies variant 2 of fare 4. A missing time-of-day greeting can fall back to `hello`. Cabin heat, humidity, cold, darkness and delay may instead select a [boarding complaint](ticketing.md#complaints-at-boarding). Farewell files are optional. The catalog never interprets a cue as a filename.

The driver and passenger have separate active voices. Each has up to four queued lines. On overflow a requested ticket may displace an older non-request. Other overflows are counted and dropped. The next line begins on the first synchronized update after its predecessor ends. Speech originates at mouth height near the relevant service point. The actor name and ticket selection come from [the fare desk](ticketing.md) and [the cabin](passengers.md). `THumanBeingInst.SaySomething` at `00625d20` and `THumanBeingInst.Calculate` at `0062a750` in [the recovery](../recovered/src/mc_human/THumanBeingInst.c) supply the reference for installed speech and event categories. The queue and profile retention rules are native decisions.

A walking rider crossing either half of a gait cycle on a tagged link emits a `step` notification. The payload contains section, local X, Y and Z, then the authored step filename. The receiver validates finite coordinates, a simple WAV basename containing `step_` or `step-`, including `HHStep_` and `London Step-` and a direct file in `Sounds/Passengers`. It resolves the step on the simulation thread and keeps up to eight pending footfalls per synchronized update. Eight short voices rotate through accepted impacts. The section pose determines where the foot is heard. No recording is synthesized for a missing step pack.

### SDL3 transport

[audio.cpp](../native/audio/audio.cpp) owns a reference to the SDL audio subsystem, a mixer and a playback stream. Destruction closes the stream before releasing the mixer and subsystem. The SDL callback supplies at most 1,024 stereo float frames per internal block and repeats until it has satisfied the current request. It can keep the motor and fan running while a slower video frame is rendering.

The callback reads only immutable clip data and the channel state. The main thread owns configuration, VM lookups and event file resolution. A separate reader may prepare candidate profiles and cannot register a voice or touch the callback. A stream lock serializes channel parameter updates with rendering. Game file lookup, memory allocation for new WAV data and script execution are outside the sample loop. Render counters use atomics so the main thread can read statistics without inspecting a changing audio buffer. The standalone `Mixer` expects all operations on one thread.

## Build and tests

Enable the desktop option so that the root CMake project discovers SDL3 and supplies `PkgConfig::SDL3`. A testing build also creates a fixture test and an installed-data test.

```sh
cmake -S . -B build/vehicle-audio -DOPENBUS_BUILD_DESKTOP=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/vehicle-audio --target audio-test audio-drive audio-speech audio-traffic audio-ambience
ctest --test-dir build/vehicle-audio -R '^audio$' --output-on-failure
game="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
build/vehicle-audio/native/audio/audio-drive "$game"
build/vehicle-audio/native/audio/audio-speech "$game"
build/vehicle-audio/native/audio/audio-traffic "$game" > build/vehicle-audio/traffic.tsv
build/vehicle-audio/native/audio/audio-traffic "$game" --strict > build/vehicle-audio/traffic-strict.tsv
build/vehicle-audio/native/audio/audio-ambience "$game" > build/vehicle-audio/ambient.tsv
build/vehicle-audio/native/audio/audio-ambience "$game" --strict > build/vehicle-audio/ambient-strict.tsv
```

The automatic test creates a small constant-amplitude measurement signal inside the test build directory. It checks 16-bit mono and stereo storage, signed channel separation, 8-bit conversion, sample sharing, interpolation, gain curves, gate edges, viewpoint masks, stereo attenuation, trigger aliases, pitch, pause, missing files, dynamic replacement and directory containment. CTest configures `SDL_AUDIO_DRIVER=dummy` and `SDL_AUDIODRIVER=dummy` for the stream check. The test explicitly requires the dummy device and never sends its measurement signal to speakers.

The installed test uses the original vehicle scripts and editable content, mixes small blocks in memory and reports aggregate levels. It exercises idle, the horn switch, front doors, acceleration and braking. The D92 additionally checks that an IBIS stop event selects a new recording. No sample files are written. This release run used a cabin listener, then an external viewpoint while braking, at master volume 0.65.

| Vehicle | Nodes | Decoded WAVs | Missing references | Output frames | Idle RMS | Horn RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| D92 | 140 | 122 | 2 | 1,056,000 | 0.0134 | 0.2081 |
| SD77 | 123 | 111 | 1 | 960,000 | 0.0274 | 0.2090 |
| EN92 | 156 | 127 | 5 | 960,000 | 0.0124 | 0.2081 |

The D92 run retained 38,165,582 bytes of sample data including the Nordspitze announcement. The same clips took 79,901,520 bytes when all input used stereo float storage. The compact path reduced this by 52.2% at the same measured idle and horn levels. The SD77 retained 28,499,484 bytes and the EN92 retained 38,839,064 bytes. The D92 configuration referenced two unavailable recordings. Of 39 notifications, 11 had no matching available clip, including some switch events that the active configuration leaves unassigned. A different content installation or vehicle number can change active voices and levels.

The installed GN92 environment check exercised 64 rear-section nodes and 44 car and service-bus nodes, two nearby vehicles, one pedestrian and rain. It reached 20 simultaneous audible voices. The VHA32598 exercise loaded 14 middle and 23 rear nodes, accepted 18 events and reached 15 simultaneous voices. A synthetic extension plays an identical pulse from opposite sides of the listener and checks equal channel amplitude. A step at the second trailer must sound on that side alone. The separate D92 speech check played 30 driver and passenger lines across six cue names, exercised eight ticket purchases and heard ten tagged passenger steps. The tested Grundorf and Berlin 1 selection had no missing or dropped requested utterances.

The PA check uses the first departure as its clock and advances every Grundorf 76 timetable entry. It updates the mixer both immediately after the button and after each of five 20 ms ticks. The D92, IVECO, NRM, Hamburg PVG, London B5LH and Numazu fixtures each accepted six direct requests. Hamburg HHA used four supplied paths and two local replacements. The C2, Dennis Enviro500MMC, non-London Masterbus G3 and YCV Streetdeck each used six exact local replacements. The SD77 stayed silent. The synthetic PA test also covers a speaker fitted only to the trailer, invalid folders, wrong speaker IDs, unrecognized stops, terminal variants, duplicate requests and pause. The traffic test verifies that a 100 ms synthetic pulse lasts 4,800 frames at rest, approximately 4,320 frames with a source approaching at 34.3 m/s and approximately 5,280 frames while receding at that speed.

For a full service check, use the [fleet guide](compatibility.md#passenger-and-announcement-probe). The `--fleet` option reads the tab-separated output of `vehicle-fleet` on standard input and reports per-vehicle measurements.

### Traffic and pedestrian measurements

The installed exercise also assigned model handles to the following nearby actors. Each row gives the highest number of traffic voices mixed at once in 180 steps at 50 Hz. It exercises acceleration, braking and door opening. Each `.ovh` drew from its own script without callback or graph errors. The D92 used its `[sound_ai]` graph with scheduler inputs. The channel count records activity, independent of waveform loudness.

| Profiles | Peak moving-source voices in the same order |
| --- | --- |
| BR275, BR875, BR218, BR243, BR132, A3L 67 K | 6, 5, 7, 7, 4, 8 |
| DBpza780 under BR146_X10, BR481_highA, CR4000_F | 4, 5, 3 |
| Citroën BX, Trabant, D92 | 2, 3, 12 |

The separate `audio-traffic` census processes installed direct-child `.ovh` definitions in filename order and skips type 3 aircraft. It creates a new mixer at 32 registered profiles or over 256 MiB of decoded sample data. Each declared graph gets 150 simulated updates at 50 Hz, starting near the listener, accelerating from 8 m/s, braking, then opening the left side doors. The mixer renders each block to memory, checks every stereo sample is finite and within full scale and records the highest count of traffic voices after the first three frames. The output columns are path, actor group, load or activity result, peak moving voices, scripted actor count on the last frame, the change in script errors and the number of accepted horn events. `active` means at least one traffic voice mixed. It cannot establish the authenticity of every sound or every controller branch.

| Group in this installation | Found | Declared sound | Active installed | Scripted installed | Active strict | Scripted strict |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rail, type 2 | 173 | 148 | 148 | 140 | 142 | 134 |
| Other, excluding type 3 | 92 | 91 | 90 | 89 | 90 | 16 |

From update 60 through 65 the survey supplies a two-metre authorized obstruction clearance. Road actors also receive a priority warning on updates 65 through 69. In both policies 72 road profiles each accepted exactly one horn event. No rail profile emitted a road horn. The separate X10 `Ambulanz_active.ovh` test sends one priority pulse at 10 m/s. Mixed voices changed from two to three on the pulse, remained at three after 2.7 seconds and returned to two after 4.2 seconds. This is consistent with the installed controller's 30-metre release timer. The synthetic test covers strict speed, distance and cooldown boundaries, reverse motion, no permission, a time redraw and signal direction.

One electric Hyundai demo profile references an absent `Sounds/AI_Cars/sound_e.cfg`. The eight MI79 variants call a missing `wl_numbers` macro and one Audi demo declares two scripts but supplies one. Their nine graphs remain usable through speed and brake inputs. Strict policy also excludes the six coach filename repairs and the installed shared scripts used by 73 additional road models. Models with no `[sound]` declaration are a separate count. Some of those are unpowered sections or static decorations.

The installed outdoor pedestrian test moved a walker by 2.6 cm per frame for 180 updates and observed six contacts. The synthetic test additionally checks phase wrap, opposite ears, reused low IDs, a reordered span, repeated timing, stationary movement, jumps, seeks, closed-cab attenuation and the actor cap.

### Installed scenery measurements

The [installed ambient test](../tests/audio/ambience.cpp) first registers the original Grundorf forest, rooster and field objects on the D92 mixer. It positions one emitter four metres from the ear and tests the authored time and weather gates. The test uses 1992 as a leap year, daytime solar altitude of 20° at 08:00, 60° at 12:30, −1° at 04:00 and −10° at 23:00. For a map check, the forest marker 8783 in `maps/Grundorf/tile_1_2.map` is near tile-local X = 153.103 m, Z = 158.739 m. Marker 8788 is near X = 194.622 m, Z = 185.781 m. Solar altitude in regular driving comes from the active map's sky and calendar.

| Installed object | Expected effect |
| --- | --- |
| `Generic/sound_forest.sco` | One active voice at 08:00 and 23:00 on June 1, silent at 12:30 and on December 1 at 08:00 |
| `Generic/sound_cock.sco` | One call at 04:00, no second event 300 ms later or on the 18:00 observation |
| `Generic/sound_field.sco` | One voice at 08:00, silent at 23:00 |

The second pass scans regular `.sco` files under `Sceneryobjects`, skipping symlinks. It includes records with a direct `[sound]` line, regardless of whether a particular journey visits them. In sorted path order it starts a fresh mixer at 24 registered profiles or over 160 MiB of sample storage. Every loaded object is the sole placement. This tests reachability of each sound without interference from other objects or the 16-placement limit.

Each observation comprises three 100 ms updates and mixer blocks. The clock starts at 08:00 on June 1, 1992, with signal phase 0. It changes to 6 after 300 ms and to 9 after 600 ms. Additional observations use 23:00 with phase 1, 04:00 with phase 6, 10:00 in rain, 21:32 on Wednesday June 3 and 23:59:30 on December 31. A scripted profile still silent after those observations receives up to 12 continuous seconds from 08:00. This permits pending clock intervals to complete before the first activity event. Occupancy uses a fixed 08:00–14:00 daylight test window on the June dates for modes 2 to 4. The normal desktop uses the separate map calendar, working days, holidays and per-building variation.

| Measured profile count | Installed | Strict |
| --- | ---: | ---: |
| Object declarations | 107 | 107 |
| Loadable sound packs | 99 | 96 |
| Explicit compatibility replacements in that set | 3 | 0 |
| At least one active voice | 98 | 95 |
| Active controller on final observation | 76 | 73 |
| At least one accepted trigger | 37 | 36 |
| Controller error during registration or execution | 0 | 0 |
| Excluded graphs | 6 | 6 |
| Unavailable graphs or recordings | 2 | 5 |

The output columns are path, status, peak active voice count, controller present on the last observation, accepted named events, controller errors, additional cache bytes and registered replacement flag. A shared clip already cached by another object can account for zero additional bytes. A voice counts as active when the mixer processed it at a nonzero gain, even if that section of the source happens to be silent. These probes confirm graph, clock and event behavior. They cannot establish an exact audible match for each recording, weather transition or route.

Installed policy permits three substitutions only after the object's declared sound configuration fails to resolve. Strict policy always uses the original declaration. The checks live in [ambient.cpp](../native/audio/ambient.cpp). All candidate object paths are fixed, local and resolved through `Content`. The checks ignore case, exterior whitespace, blank rows and full comment lines in the compared declarations.

- The Numazu `NewRainy_cube.sco` has a missing graph and a configuration filename listed as its script. Its sibling `NewRainy_cube1.sco` must match the complete declaration after correcting only those two references. A local file already satisfying the original script reference prevents the substitution.
- The Numazu vendor's `Sidewalk Signal Numazu LED 01.sco` must match the full `TrafficLight` version, including the signal script name. This selects that graph and supplies its controller only when the vendor's controller is missing. A different version in the project root has different signal thresholds and is ineligible.
- The X10 Fehrbelliner `Ubahn_Rsp_05.sco` shares the graph with `Buildings_MC/Ubahn_Rsp_05.sco`. The rows from `[varnamelist]` through `[fixed]` and the local escalator script text must match. This retains the local script and permits different object categories, display names and detail settings.

The remaining unavailable entries are a DBC fountain with no playable `fountain.wav` and the Numazu convenience-store cube with a missing configuration. A differently named convenience-store graph references an excluded entrance melody. The Yorkshire `Soundcube waves.sco` is the only loaded graph silent throughout these observations. Both its nodes require `play_waves` and its object has no corresponding controller. No artificial activation is supplied.

Synthetic tests cover the unbound school, explicit day and night gates, the solar fallback, a phase-6 signal edge, seasonal gating, an independent host machine, stable identity across a reordered span, a paused civil clock, a time seek, nearest placement selection, `[onlyone]` transfer, a mismatched alternate definition, a strict rejection and a successful installed repair.

The scene counters help separate a quiet area from a broken graph. `ambient_profiles` counts loaded profiles and `ambient_replacements` the matched subset using a corrected declaration. `ambient_errors` counts unsuccessful registrations. `ambient_skipped` counts filtered graphs. `ambient_nearby` and `ambient_scripted` count selected placements and the subset with running controllers. `ambient_script_errors` counts controller load or runtime failures. `ambient_events` counts accepted local triggers. `ambient_active` gives mixed scenery voices in the latest audio block. Cumulative counts belong to this player, so opening another journey starts a fresh set.

## Diagnostics, evidence and remaining work

`trailer_nodes` and `traffic_nodes` count linked-section and generic road graph definitions. `profiles` counts successful registrations and `profile_errors` counts failed uncached loads. `nearby` counts all selected vehicles. `rail_nearby` and `scripted_nearby` give the rail and scripted subsets, which can overlap. `traffic_active` counts mixed traffic voices in the most recent block. `traffic_script_errors` accumulates rejected profiles' scripts and controller failures during assignment. It can increase when a failed actor is selected again. A usable graph survives a script failure. `walkers_nearby` reports selected outdoor identities and `outdoor_steps` counts started outdoor pulses. `spoken`, `speech_missing` and `speech_dropped` separate delivered speech from unavailable and displaced lines. `footsteps` counts started cabin footfalls while `steps_dropped` identifies invalid, unavailable or excess requests.

`stats()` reports total source definitions, decoded files, unavailable files, decoded bytes, audible voices in the previous block, incoming sound events, dropped events and mixed frames. An available source can be shared by several nodes. A missing file can be requested by several events. Nodes, decoded file counts, and event counts therefore have different denominators. If the frame counter stays at zero, check pause and SDL device selection first. If frames advance but voice count stays at zero, inspect the selected viewpoint, the engine speed variable and the graph conditions. A silent announcement with a working engine points to the route, depot name, event payload or local announcement path.

The analysis used the local Ghidra export in `recovered/src/mc_sound` and the condition evaluator in `mc_hilfsfunktionen`. The table identifies the examined Windows build for reproducibility.

| Original routine | Address | Observed behavior |
| --- | --- | --- |
| `TSoundPack.loadConfig` | `0074d878` | Source fields, directives, random selection and volume curves |
| `TSoundPack.triggerSounds` | `0074f3ec` | Named triggers and optional replacement filenames |
| `TSound.load` | `0074ff2c` | Local waveform source and playback buffer |
| `TSound.aktualisiere` | `00750444` | Conditions, viewpoint, elapsed time, pitch scaling, attenuation and loop transitions |
| `TBoolClass.Funktion` | `007f02b4` | Boolean conjunction and comparison ordinals |

The Linux transport, stereo balance, ramp lengths and limiter are independent implementation choices. DirectSound effects, environmental reverberation, complete per-vehicle traction physics for AI, cross-vehicle `[onlyone]` arbitration and legacy loading priorities remain outside this module. A missing effect cannot supply a clip. The vehicle-specific coach configuration and bounded HOF rules above resolve known local aliases. The simulation continues when a graph or controller is unavailable.
