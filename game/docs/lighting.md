# Exterior lighting and matched camera checks

[Sky and local time](sky.md) · [Drawing order and materials](rendering.md) · [Situation import](situation.md)

The original Grundorf night view has a dark blue sky, almost black fields and small pools of light across the cobbles. In the earlier Linux view even the unlit paving was brighter than a pool of light in the reference. The lamps were already present. Applying linear-light shading to coefficients authored for display RGB lifted the whole street. This chapter records how to reproduce the comparison and how to preserve it when changing graphics providers.

## Reproduce the views

Use a [desktop build](build.md) and the local content installation. Set `GAME` to that installation. These commands write PNGs to the build directory. They use SDL's offscreen driver and Mesa software rendering. They neither start a Windows process nor write into the content tree.

```sh
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
export OPENBUS_VULKAN_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true

./build/omsi-native --hidden --no-ui --no-audio --no-traffic --size 946x672 \
  --frames 1 --map Grundorf --time 21:33 --date 1992-03-16 \
  --user-weather "$GAME/maps/Grundorf/laststn.osn.owt" --hide player,contacts \
  --look-at tile 1 2 174.792030 21.851536 195.536571 192.624335 9.000002 149.425743 45 \
  --capture build/grundorf-night.png

./build/omsi-native --hidden --no-ui --no-audio --no-traffic --size 946x672 \
  --frames 30 --situation 'Linie 5.osn' --camera cab \
  --capture build/berlin-rain.png
```

The first camera comes from the local `maps/Grundorf/laststn.osn`. This file and its weather companion can change when a session is saved. The recorded centre tile was (1, 2). The map camera targeted (192.624335, 9.000002, 149.425743) at a distance of 51.081912 m with yaw 158.857165° and pitch −14.571431°. The eye is the target minus the forward vector times that distance. The 45° vertical field of view was matched against the visible junction. The second view uses the saved SD84 cab at about 15:10:40 on 29 September 1986, 700 m visibility, lightness 0.5 and the Cumulus 3 layer at 50 m.

The local original captures were `build/lab/gl-grundorf/scene-14.png` and `build/lab/gl-cab/cab.png`. Both include a window frame. For those 950 × 693 images start at (2, 19) and take 946 × 672 pixels. The native files already have this size. The comparison uses no resizing, sharpening or colour adjustment. Coordinates below are relative to the upper left of the client, with the right and bottom boundaries excluded. Compute each channel's median independently and truncate any fractional byte.

## Recorded observations

The first two numeric columns are the original client and the earlier native renderer. The last column is an offscreen Linux capture after the material ordering, weather and lighting changes. The Berlin view also includes instrument, precipitation and road changes made during this comparison. Values describe these specific files and scenes. They are useful for diagnosing a drift in exposure, not as exact expectations for a different driver or save.

| Region and rectangle | Original RGB | Earlier native RGB | Updated native RGB |
|---|---|---|---|
| Grundorf sky (250,33)–(640,98) | 0,0,24 | 15,17,35 | 0,0,25 |
| Sky at horizon (300,115)–(446,139) | 0,0,25 | 30,34,49 | 0,0,25 |
| Field (260,188)–(380,246) | 4,5,4 | 27,31,24 | 5,6,6 |
| Unlit cobbles (338,431)–(624,563) | 9,9,14 | 47,49,62 | 10,10,15 |
| Left lamp (353,310)–(391,332) | 25,25,30 | 68,69,81 | 26,25,32 |
| Shelter pool (667,279)–(703,297) | 42,38,39 | 81,80,89 | 37,34,39 |
| Right lamp (701,312)–(741,329) | 40,33,29 | 83,77,79 | 41,35,31 |
| Berlin through glass, sky (292,35)–(454,84) | 93,95,98 | 106,109,113 | 98,102,106 |
| Trees (267,151)–(341,184) | 34,41,33 | 44,48,45 | 39,43,38 |
| Asphalt (403,313)–(517,374) | 46,46,48 | 58,60,62 | 49,51,54 |
| Kerb (565,276)–(621,304) | 64,63,64 | 76,78,80 | 62,63,66 |
| Mirror (25,242)–(71,273) | 19,19,20 | 20,20,19 | 19,19,19 |

The normal player bus was also checked without the map camera or hidden player. The [D92 rear-panel check](rendering.md#d92-rear-panel-regression) covers the paint behind the fleet number, registration plate and lights. For the front, use `--look-at bus -4 2.5 13 0 2 0 35` at 946 × 672. The destination display, driver, handrails, windows, body markings and lamps remain visible. To isolate map lighting, add `lights,ground-lights` to the hidden layers. Hiding the baked layer alone can expose the local-lamp fallback.

## Weather coefficients

The following addresses refer to the local recovered application. The native implementation lives in [sky.cpp](../native/render/sky.cpp), [frame.cpp](../native/render/frame.cpp) and the [frame producer](../native/app/presentation.cpp).

| Routine | Evidence used |
|---|---|
| `THimmel.Calculate` at `005d8b80` and helper `005dba40` | Interpolate the three RGB curves from `envir.cfg` at the solar altitude |
| `TWeather.RenderClouds` at `00754f48` | Ramp solar visibility across the horizon, intersect the cloud layer and attenuate the result by the sampled alpha |
| `TWeather.SetFogDensity` at `00753224` and helper `00752d38` | Effective visibility and lightness, transmission, scattering and separate instantaneous and twilight samples |
| `TProgMan.TransformEnvirLight` at `00708acc` and `SetEnvirLight` at `007089b0` | Solar and overhead directional sources plus diffuse ambient illumination |

Let A, B and C be the normalized, interpolated solar, overhead and ambient RGB curves. Let `sat` clamp each component into [0, 1]. Lightness L has a floor of 0.8 during active snowfall. Otherwise an overcast layer limits L to 0.7. The effective visibility V is measured in metres. The host's zero visibility argument means unlimited range in this calculation.

```text
t = sat((solar_altitude_radians + 0.02) / 0.04) × (1 − opacity)
f = 2^(−1000 / V) for V > 0, otherwise 1
exposure = t + (1 − t) × 0.9 × L
transmission = f × (0.3 + 0.7 × t)
scatter = 0.2 + 0.8 × (1 − t)
p = sat((1 − scatter) × transmission)
direct = A × p × exposure
overhead = B × sat(scatter × transmission) × exposure
ambient = C × sat(1 − 0.45 × p) × exposure
LightAll = sat(ambient + 0.5 × (direct + overhead))
```

The weather field at offset `0xac` holds the mean of the three LightAll channels. `Environment::brightness()` returns this value. The twilight switch at `0xb0` evaluates the same expression with t fixed to 0.5 for a named scattered layer or zero for an overcast layer. With no named cloud layer it follows the instantaneous value. This distinction keeps [night-map gates](rendering.md#building-occupancy-and-night-maps) stable under passing clouds.

## Texture handling and transfer to the renderer

The host caches the selected scattered cloud sheet and samples it under the sun once for the frame. The projected UV is the cloud origin plus the horizontal solar direction times the relative height divided by the vertical solar component. The sampler wraps at both edges and interpolates the four nearest alpha bytes. Some installed 32-bit TGA sheets have zero descriptor alpha bits but still contain varying fourth bytes. An image reader that fills these bytes with 255 changes the lighting. The CPU sky inspector uses a nominal origin because it has no live camera.

The [world shader](../native/render/diligent/shaders/surface.frag) multiplies overhead by the positive vertical normal component and directional light by the positive solar incidence and shadow visibility. It adds the applicable local lamps and baked ground lighting before applying the colour transfer. For sampled weather, clamp this sum into [0, 1], then raise it to 2.2 before multiplying by linear albedo. A switched material light map operates on the display-space sum before this conversion. Synthetic frames without light curves already supply linear coefficients. The sky uses a separate sRGB output transfer and keeps the night panorama down to the horizon.

## Road markings at night

Some maps place arrows as separate scenery objects. When these miss the baked street lighting, they can appear darker than the asphalt outside the headlight beam. OpenBus now applies the same ground lighting as the road and suppresses shadows cast by the paint. Headlights still add light locally. This happens automatically and leaves collision geometry and scenery visibility settings unchanged.

The check covers static scenery meshes whose vertices lie within 1 cm of the first vertex's local height and whose local up axis remains near vertical. The mesh bounds centre must be within 15 cm of a road surface on its tile, or terrain where no road is found. Raised, animated or irregular markings may still use ordinary scenery lighting. `[nomaplighting]` remains authoritative.

For a night comparison, use `--time 23:00 --no-ui --no-traffic --size 960x600` with either view below. Compare the arrows with the adjoining lane stripes, then repeat with `--place -11 25 139 194 156 --auto-lights --frames 12` replacing the Grande Porto placement.

- `--map "Grande Porto 2022" --place -11 25 140 193 156 --look-at tile -11 25 140 88 190 145 78 179 45`
- `--map Lipawa --place 0 1 150 150 0 --look-at tile 0 1 181 84 -34 196 70 -34 52`

## Tests and remaining differences

```sh
cmake --build build --target assets-test sky-test plan-test display-test
ctest --test-dir build -R '^(assets|sky|render-plan|display)$' --output-on-failure
```

- [Image tests](../tests/assets/assets.cpp) preserve all three synthetic alpha values when the TGA descriptor says zero.
- [Sky tests](../tests/render/sky.cpp) exercise the horizon ramp, one-kilometre transmission, snow and overcast limits, transparent and opaque texels, repeat seams, wind and both brightness samples.
- [Frame tests](../tests/render/contract.cpp) validate the light curves and ordering independently of the GPU.
- [Display tests](../tests/render/display.cpp) check sky output, dark surface response, lamp contribution and the no-depth-write panel with separate material layers.

The original cloud projection uses a mesh. The native projection uses a plane and derives movement from the current wind and local clock. A weather history with wind changes can therefore shift the pattern. The original sets linear vertex fog at `008257cc` and its distance at `00753224`. The current [distance haze](sky.md#weather-and-illumination) still uses a squared exponential approximation. Distant contrast, wet glass, individual trees, local illumination of vehicles and the exact shelter poster can differ. The two captures establish a narrower exposure error in the measured regions. They do not establish complete visual parity.
