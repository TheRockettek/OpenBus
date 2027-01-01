# Sky, local time and lighting

[Driving](native.md) · [Situations and weather](situation.md) · [Rendering and Diligent](rendering.md) · [Ghidra analysis](recovery.md)

## Check a map without starting a bus

Use `--inspect-sky` to query the native sky at a local calendar date and clock time. It reads map and environment data, so a graphics card, audio device, vehicle model and running Windows process are unnecessary.

```sh
./omsi-linux --map Grundorf --date 1992-06-01 --time 12:00 --inspect-sky
./omsi-linux --map Grundorf --date 1992-12-21 --time 12:00 --inspect-sky
./omsi-linux --map Project_Numazu --date 1992-06-01 --time 12:00 --inspect-sky
./omsi-linux --weather Bodennebel.owt --time 07:00 --inspect-sky
```

The last two commands need the corresponding local add-on or preset. The tool accepts an imported situation to select its map, date, clock and weather. Explicit overrides follow the [import rules](situation.md). The report takes the selected local time before any mission or vehicle warm-up. A live run with `--match-trip` can subsequently set a departure time if the command omits `--time`.

The first rows describe the requested instant. The remaining table contains 24 tab-separated observations, one for each whole local hour of that date, including 00:00. The table is useful for finding candidate hours for a render or comparing an original map with a custom site. For the exact time of an event, sample a smaller interval around the hour.

| Field | Meaning |
|---|---|
| `latitude`, `longitude` | North and east positive, degrees |
| `timezone_hours` | Base offset added to UTC to obtain standard local time |
| `dst_hours`, `dst_intervals` | Additional offset at this instant and number of dated intervals in the file |
| `stars`, `sky_warnings` | Valid catalogue entries and number of diagnostics. Read standard error for individual messages |
| `sun_altitude_deg`, `moon_altitude_deg` | Elevation in degrees. Zero at the geometric horizon, positive above it |
| `sun_azimuth_deg`, `moon_azimuth_deg` | Bearing around world up, clockwise from north. East is 90°, south 180° and west 270°. At a pole of the local sky the bearing has no practical meaning |
| `moon_lit_fraction` | Geometric fraction of the lunar face illuminated by the sun. Clouds, altitude and twilight affect how much is visible |
| `sun_vector`, `moon_vector` | Unit XYZ vectors pointing from the observer toward the body, independent of camera position |
| `twilight_low_deg`, `twilight_high_deg` | Lower and upper solar elevation knots in the installed environment |
| `panorama`, `overlay`, `blend` | Filenames used for the background and the overlay weight from zero to one. At a boundary the files can be identical |
| `direct_rgb`, `overhead_rgb`, `ambient_rgb` | Effective display RGB multipliers after cloud, precipitation and preset brightness |
| `fog_density` | Inverse metres in a squared exponential distance function |
| `starlight` | Scalar transmission before view-dependent horizon and cloud masking |

The normal session summary prints a smaller set of values after the last simulated tick. Its `moon_height` is the normalized Y coordinate. Apply arcsine and convert to degrees to compare it with `moon_altitude_deg`. The simulation clock advances during a finite drive. At 50 Hz a 20-frame sample ends 0.4 seconds after the starting instant.

### Reference observations

The following checks were measured against the installed Grundorf site. They test the native implementation of the recovered algorithm. The simulated sky is unsuitable for real astronomical predictions.

| Date and local time | Additional hours | Sun altitude | Sun bearing | Expected plate |
|---|---:|---:|---:|---|
| 1992-06-01 00:00 | 1 | −14.5243° | 344.6886° | Twilight mixed toward night |
| 1992-06-01 12:00 | 1 | +56.8113° | 152.1614° | Day |
| 1992-06-01 21:10 | 1 | −0.1601° | 307.6205° | Twilight with about 0.89% night |
| 1992-12-21 12:00 | 0 | +14.6854° | About 177.46° | Day |

The June noon sun direction is approximately `(0.255626, 0.836872, −0.484046)`. The moon at the same instant is near `(0.487720, 0.798380, −0.353156)` with about 1.8% of its disc illuminated. At this site and date the midnight sun remains above the −18° twilight threshold. For a darker star test use winter.

## Where each value comes from

[Sky definitions](../native/render/sky.hpp) and [the implementation](../native/render/sky.cpp) build against the CPU scene and content readers. The public [frame](../native/render/frame.hpp) includes all values a graphics provider needs. The [session](../native/app/session.cpp) constructs one `Sky` after resolving the active map. The [frame producer](../native/app/presentation.cpp) evaluates it with the current simulation time, then applies visibility and lightness from the weather profile.

The same `Sky::altitude` function supplies the vehicle configuration's `sun_altitude` callback. A script can read `(L.S.SunAlt)` in degrees. The [vehicle clock](../native/vehicle/vehicle.cpp) updates it at initialization, on ticks, on explicit changes and through date rollover. The cash desk can use it for lighting. The automatic test driver checks the starting elevation against 5° when deciding whether to switch on the headlights. The driver retains control of the switch.

### Site and civil clock

The optional input is `maps/<selected folder>/timezone.txt`. [Content](../native/content.cpp) restricts file lookup to the installation. File references may use backslashes and case-insensitive names. Active tags start at column zero. The reader accepts a dot decimal separator. Each value has its own line.

| Tag | Following values in order | Accepted domain |
|---|---|---|
| `[timezone]` | Standard offset in hours | −24 through +24 including fractions |
| `[location]` | Latitude, longitude | ±90 and ±180 degrees |
| `[DST]` | First date, last date, start hour, end hour, additional hours | Valid `YYYYMMDD` dates from years 1000 through 9999, hours 0 through 24, difference ±24 |

A fictional example with a transition on each side of New Year illustrates the layout.

```text
[timezone]
5.5
[location]
-20
32
[DST]
19921101
19930307
1.5
2
0.5
```

At 01:29 on 1 November the base offset is 5.5. At 01:30 the additional half hour applies. On 7 March the offset returns to 5.5 at 02:00. For dates inside the interval, the offset applies for the whole day. Intervals are read in order and the first matching date range wins. The end hour is exclusive. A reversed interval, invalid civil date, out-of-range value or more than 4,096 intervals rejects the site file as a unit. Other inputs remain available.

If no site file exists the loader uses the defaults in `TMap.loadGlobalFile`, 52.505039° N, 13.278183° E, UTC+1, zero daylight intervals. A file can override just one field. The native clock has no dependency on the computer's `TZ`, current year or daylight rules. In particular a named city with no override can show the default Berlin sky. The native simulation keeps a continuous civil clock when driving through a changeover. It recalculates the sky offset at the defined hour. It does not skip or repeat a simulation hour, duplicate departures or track which occurrence of a repeated local time was loaded.

The local inspection reported all 14 maps without a sky warning. The following groups reflect the inspected files. An updated collection can differ.

| Installed selection | Site and dated intervals |
|---|---|
| Grundorf | Explicit latitude and longitude near the defaults, UTC+1, 40 intervals |
| Berlin-Spandau, Berlin 300, Hamburg109, Hamburg109_2, X10 Berlin | Default coordinates, UTC+1, 40 intervals each |
| BRT Berlin | Default coordinates, UTC+1, 41 intervals |
| Project_Numazu | 35.101147° N, 138.85863° E, UTC+9, no daylight intervals |
| DBC_Map, Express 91.06, HK West Kowloon, London, Muenchen_DEMO_1,02, Yorkshire | No local site file. The default applies |

### Original code used for comparison

Use the addresses with the [recovery guide](recovery.md) and the local analysis browser. The native code reads data directly and contains no D3DX call. These addresses refer to the studied executable only.

| Address | Original role | Native counterpart |
|---|---|---|
| `007860b0` | `TMap.loadGlobalFile`, defaults and adjacent time-zone file | `Site::read` and field initializers |
| `00707b94` | `TProgMan.SetTime`, date, clock and daylight interval selection | Vehicle civil clock and `Site::daylight` |
| `007f4bd8` | Signed day number relative to the turn of 2000 | Difference of two `std::chrono::sys_days` values plus one |
| `005d9c70` | `THimmel.LoadFromFile`, environment and light stops | `settings` |
| `005d8b80` | `THimmel.Calculate`, sidereal angle, solar orbit and lunar matrices | `observe` and `Sky::sample` |
| `005d8548` | `TGestirn.Calculate`, local azimuth, elevation and position | Cartesian direction in `observe` |
| `005d78d0`, `005d832c` | `TObjStars.GenerateObject` and `Calculate` | Catalogue import and `equator_to_world` |
| `005dba40` | RGB evaluation for primary, secondary and diffuse light | `Sky::interpolate` |
| `005d8f48`, `005d9a18` | `THimmel.Render` and separate solar effect | Star pass, panorama blend and native shader effects |

## Position equations

The scene has +X east, +Y up and +Z north for these calculations. The local forward direction for a vehicle at heading zero is +Z. The CPU scene stores column-major matrices acting on column vectors. Translation has no effect on a direction. All angles below are in radians after converting site coordinates from degrees.

Let `d` be the one-based day of the civil year, `t` wall-clock seconds since midnight, `Z` the site's UTC offset in hours, `S` the current daylight offset in hours, `λ` longitude, `φ` latitude and `ε = 0.4090877233749509`. The 6.69 hour term and tilt come from the original floating-point constants. The calculation keeps a 365-day denominator on leap years. A phase of zero corresponds to ordinal 80.

```text
sidereal = (t / 3600 + 6.69 + 24 d / 365 − Z − S) π / 12 + λ
orbit    = 2 π (d − 80) / 365
ra       = atan2(cos(ε) sin(orbit), cos(orbit))
dec      = sin(ε) sin(orbit)
H        = sidereal − ra
south    = cos(dec) cos(H)
sun.x    = −sin(H) cos(dec)
sun.y    = south cos(φ) + sin(dec) sin(φ)
sun.z    = sin(dec) cos(φ) − south sin(φ)
elev     = asin(clamp(sun.y, −1, +1))
```

`atan2` preserves the quadrant correction in the original ratio and branch. The declination term is the sine product itself. Taking its arcsine before computing `south` changes the summer and winter data. The Cartesian form also removes an unnecessary division around the zenith. The direction is already unit length within floating-point tolerance. CPU intermediates use double precision and final directions use floats. The combinations of Delphi Single and x87 extended values in the reference can produce small differences.

### Lunar orbit

Let `days` be the signed civil date difference from 1 January 2000, plus 1, plus `t / 86400`. In this convention 31 December 1999 midnight is zero. The epoch offset is easy to miss when replacing the signed integer arithmetic with a calendar library.

```text
node  = 2 π (0.6239 + days / 6789)
orbit = 2 π (0.5709 + days / 27.322) + node
E     = Rx(π/2 − φ) Ry(sidereal)
M     = E Rz(ε) Ry(node) Rz(0.08979719) Ry(−orbit)
moon  = normalize(M (0, 0, −1))
lit   = clamp((1 − dot(sun, moon)) / 2, 0, 1)
```

The rotation at the right acts first. This reverses the written order of the original D3DX row-vector products. Angles are reduced before conversion to float. `E` also rotates the star catalogue and `M` supplies the local lunar frame. The moon is a shaded disc in the sky ray pass. The shader computes the visible hemisphere's normal, rotates it into the world, and uses its dot product with the sun to locate the terminator. Sampling the available `Texture/mond.bmp` gives the surface its markings. The apparent radius uses the approximate size-to-distance ratio of the supplied model. The scalar `moonlight` for the glow also takes account of phase, cloud, twilight and horizon altitude. That factor is a native exposure model.

## Reading the environment

The optional root file `envir.cfg` contains the following records. Missing records keep the constructor's defaults. Invalid numeric data rolls back that file and produces a diagnostic. The presence of a bad site or unavailable star catalogue does not invalidate the light curves.

| Tag | Structure and effect |
|---|---|
| `[sky_textures]` | Three installation-relative filenames in day, twilight and night order |
| `[twilight_start_end]` | Two numbers in degrees. The first lies strictly between −90 and 0. The second lies strictly between 0 and 90 |
| `[lightcolor_A]` | Fifteen numbers, five RGB triplets for directional solar light |
| `[lightcolor_B]` | Fifteen numbers for the overhead source |
| `[lightcolor_C]` | Fifteen numbers for diffuse ambient light |

Within each triplet the order is red, green, blue. Channels are bounded to 0 through 255 and normalized by 255. The five knots for all three curves are −90°, the lower boundary, 0°, the upper boundary and +90°. `Sky::interpolate` selects the adjacent pair around the current solar altitude and linearly interpolates all channels. At a knot it returns that stop's value. In the local installation the twilight boundaries are −18° and +10°.

The twilight panorama is the base within either interval. Below the horizon its overlay is the night panorama with weight `altitude / lower`. Above it the overlay is the day panorama with weight `altitude / upper`. The weight is clamped. The loader binds a single file at either extreme. The shader locates the warm horizontal part by the difference between view and solar azimuth. Vertical coordinates vary with elevation, with a margin to avoid sampling the opposite edge. When a required panorama path fails to resolve, the analytic gradient supplies the sky. An error decoding a resolved resource is also counted by the graphics provider's missing-texture diagnostics.

### Weather and illumination

`Sky::sample` retains the three interpolated RGB triplets in `Environment::light_curves`. `Environment::haze` uses them to calculate light at the selected visibility, solar altitude, weather lightness and cloud opacity. [Exterior lighting](lighting.md) gives the equations, the recovered routines, tests and matched camera measurements.

The primary direction is the solar vector. Overhead intensity varies with the positive up component of the surface normal. The diffuse component reaches all sides. These coefficients multiply display RGB. A backend that samples textures in linear colour must account for this when combining lights. Applying gamma correction to a dim display value twice produces a bright blue night and washes out street lights.

The native distance haze is a separate approximation. It uses the greater of `0.0012 + 0.00085 × cloud + 0.004 × rain` and `1.731 / visibility_metres` when visibility is positive. Here `cloud` is the larger of clamped cloud cover and 0.95 times clamped precipitation. The fog colour comes from the combined weather lights. Moon glow and stars affect the background independently.

The actual brightness uses the current opacity over the sun. A separate twilight sample for named cloud types keeps the street lights stable as clouds move. Calendar and occupancy checks then decide which buildings can be lit. See [building occupancy](rendering.md#building-occupancy-and-night-maps).

## Star catalogue and graphics passes

The optional `helper/stars.dat` text catalogue has one entry per line. Whitespace separates right ascension in degrees, declination in degrees, positive relative brightness and a spectral letter. The reader accepts right ascension in [0, 360] and declination in [−90, 90]. Empty lines are ignored. Invalid records are counted in one warning. More than 65,535 valid entries rejects the catalogue. The inspected root supplied 5,079 usable stars.

For right ascension `a` and declination `b` the unit direction before local rotation is `(sin(a) cos(b), sin(b), −cos(a) cos(b))`. Set `p = 4 sqrt(relative brightness)`. The stored diameter is `min(2, p)`. Spectral RGB values carry the multiplier `min(1, p)`. A missing class in the palette uses white.

| Spectral class | Reference RGB bytes |
|---|---|
| A | 240, 244, 255 |
| B | 224, 217, 255 |
| F | 254, 255, 225 |
| G | 255, 252, 185 |
| K | 255, 228, 147 |
| M | 255, 198, 147 |
| O | 209, 198, 255 |
| W | 215, 205, 255 |

[The Diligent implementation](../native/render/diligent/device.cpp) retains a weak reference to the immutable catalogue. Replacement invalidates the GPU copy. A cache reset drops that identity so the next visible night uploads it again. Star records are three floats for direction, three floats for display colour and one for diameter. The code supplies individual attribute offsets and the actual structure stride. The [star vertex shader](../native/render/diligent/shaders/stars.vert) expands each instance to a camera-facing quad so diameter control is independent of native point-size support.

For every main and mirror view, the following operations occur before drawing world geometry.

1. Clear colour to opaque black and depth to far. Disable depth testing and culling.
2. When `starlight` is positive and the catalogue is available, transform each direction with `projection × view × equator_to_world` and homogeneous W zero. Translation drops out. Project points at a constant clip depth and vary diameter with image height. The stars remain fixed as the camera position changes.
3. Cast the full-screen ray from the camera's right, up and forward axes. Sample the panoramas, apply the analytic gradient and add the disc and halo along the solar direction. The optional `Texture/sonne.bmp` supplies the radial profile. An analytic disc supplies a fallback.
4. Shade the moon, attenuate the background stars across its visible surface and apply a small glow. Intersect the view ray with the moving cloud plane and sample the selected texture. The fallback uses five octaves of moving cloud noise. Cloud opacity, moon coverage, the horizon and the global star factor yield transmission `T`.
5. Composite sky colour with source factor one and destination factor `T`. The shader emits alpha `1 − T`. Use separate alpha blending so the cleared destination remains opaque. With no stars this pass writes the sky directly. Restore regular straight-alpha blending for subsequent transparent surfaces and UI.
6. Restore world lighting, shadow depth and material texture bindings. Some slots used by the background have different uses in the mesh shader. Bind the completed shadow depth target before drawing meshes.

The [sky](../native/render/diligent/shaders/sky.frag) and [star](../native/render/diligent/shaders/stars.frag) shaders produce the background. Sky plate, moon and solar textures use the ordinary colour decoder. The renderer's world triangle counts cover submitted mesh parts. They exclude this background triangle and the instanced star quads. `--inspect-frame` counts referenced background texture paths among its external resources. The uploaded texture count depends on the current view, fog, current transition and resource cache.

## Ground contact

Directional shadows depend on sun position. A second, short-range term accounts for less sky light reaching pavement under a nearby vehicle. It is useful in overcast and night conditions. It uses receiver coordinates instead of a textured polygon laid on the road, so it follows corners, banks and sloping road triangles.

- `Frame::contacts` carries at most 32 descriptors with a world centre, unit direction, positive half extents and strength from zero to one. Player sections and axle pairs are considered first. Any remaining slots select nearby traffic, trains, parked vehicles and people on the platform by distance. Waiting and walking riders use different footprint lengths.
- The main bus and trailers use the loaded chassis size and axle positions. Traffic dimensions come from the active agents. Scheduled bus footprints assume 2.48 by 11.4 metres, rail vehicles use a nominal 2.65 metre width and their own car length. Parked vehicles use transformed bounds of their available meshes.
- Project the vector from the centre to the fragment onto the forward and lateral axes. The third axis is the normal of this approximate ground plane. The signed distance to a rounded rectangle fades the edges, and a separate distance along the normal fades over 0.18 to 0.66 metres. This rejects an unrelated elevated road. Near-vertical normals on a receiver are suppressed.
- Overlap uses the strongest occlusion at a pixel. Repeated wheels therefore do not multiply a dark patch into black. Local lamp, cabin and emissive light are separate. The effect fades by 62 metres from the main camera.
- `Draw::ground` marks terrain, road meshes and applicable junctions. The pass never paints a vehicle or building just because it entered a screen-space bounding rectangle. A map view and `--no-shadows` clear the descriptors. `--inspect-frame` reports `contact_shadows` including any tyre descriptors.

## Verification

```sh
cmake --build build --target sky-test plan-test display-test --parallel 4
ctest --test-dir build --output-on-failure -R '^(sky|render-plan|display)$'
./omsi-linux --inspect-frame --time 12:00 --camera exterior
./omsi-linux --inspect-frame --time 12:00 --camera exterior --no-shadows
```

`display-test` needs the desktop reference backend. CPU-only builds can use the first two targets. The [sky fixture](../tests/render/sky.cpp) checks known values, local shift edges, cross-year intervals, the orbital epoch, the celestial pole, both geographic poles, invalid dates and temporary input files. The [graphics fixture](../tests/render/display.cpp) checks a blend between two generated plates, a projected star before and after rotation, full and new lunar phases, ground classification, contact strength and separation across decks. The [installed checks](../tests/app/installed.py) include the two noon readings.

For a visual comparison, use an existing output directory outside the installation. The following set works in an offscreen Mesa environment.

```sh
mkdir -p build/validation
export SDL_VIDEO_DRIVER=offscreen OPENBUS_VULKAN_SOFTWARE=1
./omsi-linux --hidden --frames 20 --no-ui --no-audio --cloud .1 --time 12:00 \
  --capture build/validation/sky-noon.png
./omsi-linux --hidden --frames 20 --no-ui --no-audio --cloud .1 --time 21:10 \
  --capture build/validation/sky-dusk.png
./omsi-linux --hidden --frames 20 --no-ui --no-audio --cloud .1 --time 00:16 \
  --date 1992-12-10 --capture build/validation/sky-winter-night.png
```

If the solar angle differs by roughly an hour, inspect the standard offset, date and the active `[DST]` record. If a gradient is visible without the expected sunset colours, inspect the two plate names and `sky_warnings`. If stars are absent, compare `stars`, the hourly `starlight`, precipitation, camera pitch and cloud cover. If the sky is correct but objects are too dark, check weather brightness, receiver normals and the source texture's colour space. If shadows extend across vehicles, inspect `ground` classification and the receiver height. If the image looks correct on the primary view but fails in a mirror, compare camera orientation, background texture slots and blend restoration before changing any physics.
