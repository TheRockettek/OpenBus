# Changing the date, time and weather

[Driving guide](native.md) · [Original OWT and OSN records](situation.md) · [Cab and climate](cab.md) · [Sky and lighting](sky.md) · [Replay format](architecture.md#native-journey-format)

There are three points at which you can set conditions. Startup options give a reproducible first tick. **F10 → Conditions** prepares a new service and can select the date-specific map and timetable. **Shift + F6** or the **Weather** button on the Left Alt grid edits the current journey. For a clock-only change use **Time** on that grid. The start screen offers the same compact date and time dialog with `--menu-page daytime`. The last option is useful when driving the same bus through different weather or comparing two light levels without losing the route.

## NOAA station weather

Enable **Settings > General > Use nearest METAR** or `--auto-metar` to request one NOAA observation when starting a fresh journey. Installed situations, explicit weather files and restored journeys keep their weather. A failed request keeps the existing conditions. The simulator records applied weather in the journey for offline replay.

Open **Shift + F6 > METAR** or `--sheet metar`. The dropdown starts at the closest station to the bus on a `[worldcoordinates]` map. Other maps use the sky location. Type a four-character code or use the arrows and select a row. **Nearest** restores the suggestion. **F5** fetches the preview. Review the other tabs and press **Apply**. The observation time is UTC and does not change the journey clock.

The reader uses [NOAA station reports](https://tgftp.nws.noaa.gov/data/observations/metar/stations/) named `CODE.TXT`. It reads temperature, dew point, wind, visibility, pressure, cloud cover and base, and approximates precipitation intensity. It ignores trends and remarks. Reports older than 30 days or with the wrong station are rejected. Windows uses WinHTTP. Linux builds need libcurl discoverable via pkg-config for downloads.

The 30 December 2026 catalogue contains 5,708 of 7,320 supplied stations with NOAA file updates in the preceding 30 days. HKGO also had a recent update but lacked valid coordinates in the supplied list. To refresh, save the NOAA directory listing and run `python tools/metar_stations.py metar_station_details.csv build/metar-index.html native/app/metar_stations.inc` before rebuilding.

## Change conditions during a drive

```sh
./omsi-linux --weather Sturm.owt --sheet weather
./omsi-linux --date 1992-02-29 --time 06:10 --weather 'Starker Schneefall.owt'
./omsi-linux --menu-page conditions
```

The panel opens on a copy of the current state. The simulation pauses. The graph on the right shows local solar elevation over 24 hours, using the selected date and map. The vertical line marks the proposed clock. Amber marks positive solar elevation. The readout below the graph shows the proposed precipitation type, temperature, effective visibility, wind and cloud layer. The road behind the panel remains at the original settings until you apply the change.

| Action | Keyboard | Pointer | Gamepad |
|---|---|---|---|
| Switch tabs | Tab, Page Up or Page Down | Click a tab heading | Shoulders |
| Select a row | Up or Down | Hover or wheel | D-pad up or down |
| Decrease or increase | Left or Right | Click the label or value half of a row | D-pad left or right |
| Apply and resume | Enter | Apply | South |
| Discard the preview | Esc | Cancel | East |
| Store the preview as local weather | Ctrl + S | Save | Use the keyboard or pointer |
| Reload the local weather slot | Ctrl + L | Recall | Use the keyboard or pointer |

### Date and time

The first row cycles through the original weather at panel opening and the installed presets in the Weather folder. A preset changes the draft's weather fields only. The time remains under your control. Changing the year or month clamps a date such as February 29 to the last valid day of the selected month. Changing the day can cross a month or year. The four time rows adjust hours, minutes, seconds and quarter hours, wrapping at midnight within the selected calendar date.

Applying a new calendar value updates the bus clock, date, seasonal textures, sun, stars and running traffic. Changing the clock resynchronizes scheduled vehicles. Current service selection and already selected Chrono layers remain in place. To change a date-specific building, diversion or timetable, start a new service on the desired date through F10. Use [the Chrono guide](chrono.md) for the selection rules.

### Sky and air

Temperature and dew point use °C. The panel adjusts them by one degree. The vehicle limits the applied dew point to ambient temperature when it derives humidity. A draft without a dew point uses the default relative humidity until an explicit value is supplied. Pressure is retained in hPa as weather data. It has no separate engine power correction. Wind speed changes by 0.5 m/s and direction by five degrees. The bearing describes where the air comes from. A 90° wind therefore carries precipitation toward negative X. Set a nonzero speed when checking the direction of travel.

The cloud row cycles through generated clouds, no named layer and the installed cloud definitions. Changing the definition also picks a suggested cloud fraction. The next two rows adjust the base height in 50 m steps and cloud cover in steps of 0.05. The sun, shadows and atmospheric colours also depend on the fraction. Intense precipitation can increase effective cover above the selected value. A texture can have its own local gaps even at a high cloud fraction.

### Precipitation and road surface

Select **By temperature**, **Rain** or **Snow**. By temperature uses snow at or below 0 °C. The intensity row moves in steps of 0.05. A zero value is dry. The panel includes an Auto visibility value as well as a series of fixed distances from 5 to 100,000 metres. The lightness multiplier is independent of the distance. **Road wetness** is a normalized fraction. Snow cover cycles between none, ground only, and ground plus road. Surface moisture and coverage preserve the other two OWT ground values. They are descriptive values in this implementation. They do not implement a water balance or a tyre simulation.

The vehicle controller receives temperature, precipitation amount, wind, humidity and the resolved street condition. A rainy road can remain wet after the intensity reaches zero when the wetness field is positive. Automatic season selection gives a snow-covered road or active snowfall precedence over ordinary seasonal dates. A fixed `--season` remains a manual texture override. The weather does not itself switch a wiper motor on. Press **V** or use **Y** to operate the cab controls.

## Control the same values from the command line

```sh
./omsi-linux --list-weather --language DEU
./omsi-linux --list-clouds
./omsi-linux --weather Sturm.owt --inspect-weather
./omsi-linux --weather Sturm.owt --wind-from 90 --wind-speed 5 \
    --precipitation snow --rain 0.6 --temperature -2 --dewpoint -5 \
    --visibility 1000 --cloud-type 'Cumulus 3' --cloud-height 200 --inspect-weather
./omsi-linux --cloud-type 'Overcast 1' --rain 0.4 --wetness 0.75 \
    --lightness 0.9 --time 17:30 --camera cab
```

| Option | Range or interpretation |
|---|---|
| `--date YYYY-MM-DD`, `--time HH:MM[:SS]` | Valid Gregorian date from 0001 through 9999 and a 24-hour local clock |
| `--weather FILE` | Installed OWT path. A bare filename is also searched for under Weather |
| `--user-weather FILE` | Explicit external OWT. Choose only one input preset |
| `--temperature C` | −60 to 65 |
| `--dewpoint C` | −100 to 65 |
| `--pressure HPA` | 400 to 1,200 |
| `--wind-speed MPS`, `--wind-from DEG` | 0–80 m/s and 0–360°. Either value can be changed independently |
| `--cloud-type NAME` | A name from `--list-clouds` or `none` |
| `--cloud-height M` | Cloud base from 0 through 20,000 metres |
| `--cloud N` | Cloud cover from 0 through 1 |
| `--rain N` | Precipitation amount from 0 through 1 for either rain or snow |
| `--precipitation TYPE` | `auto`, `rain` or `snow`. This selects the phase. Set the amount separately |
| `--visibility M` | Clear-air visibility from 5 to 100,000 metres |
| `--lightness N` | 0–2 light multiplier |
| `--wetness N` | 0–1 residual wetness |
| `--snow-cover MODE` | `none`, `ground` or `road`. Road selects both ground and road |
| `--inspect-weather` | Resolve and report parameters without building a vehicle or opening a window |
| `--save-weather FILE` | Export the active profile on normal exit, or immediately with `--inspect-weather` |

An explicit value overrides a field in a situation or preset. Specifying temperature resets an imported phase to automatic unless you choose a phase explicitly. A named layer selects a cover value unless you also set `--cloud`. Installed names are matched without case. `--cloud-type none` has no texture and starts with zero cover. Setting a nonzero cover manually can still produce generated cloud.

## Store and recall a local preset

```sh
./omsi-linux --weather Sturm.owt --wind-from 90 --wind-speed 5 \
    --save-weather build/east-wind.owt --inspect-weather
./omsi-linux --user-weather build/east-wind.owt --inspect-weather
./omsi-linux --user-weather build/east-wind.owt --camera cab
```

The panel's one local slot is `$XDG_CONFIG_HOME/omsi-native/weather.owt`, with `$HOME/.config/omsi-native/weather.owt` as the fallback. **Save** writes the current draft. **Recall** loads it into the draft. You can cancel the draft after saving. The stored file remains on disk. A preset contains weather only. Use **F7** for the full drive, calendar and working simulation.

External files must be regular files of at most 256 KiB with an OWT extension. An explicit input is resolved in its own directory. The application only takes the numeric settings and name of the layer from the preset. Textures are selected through the installed catalogue. The writer rejects output paths under the content root, links and unrelated existing files. Its untagged first line `OMSI-NATIVE-WEATHER 1` identifies replaceable exports. It emits CRLF line endings followed by the standard name, description, fog, wind, temperature, pressure, cloud, precipitation, ground and optional snow fields. No installed presets are edited. Tests read these files back with the Linux OWT parser. Original Windows import has not been tested.

The OWT fields do not represent every internal value exactly. Export rounds intensity to a byte and uses one cloud name for a continuous fraction. A generated layer selects the closest band by the thresholds 0.14, 0.4, 0.65 and 0.89. With no explicit visibility, export uses 50,000 metres. An unspecified dew point is written as temperature minus 10 °C. A dry export uses precipitation kind 0. The normalized road value is multiplied by 255. Direction is derived from the horizontal vector, so calm weather has no persistent bearing. Use a native checkpoint for an exact simulation continuation.

## Implementation and evidence

The Ghidra MCP analysis of `/Omsi.exe` and the [typed reference](recovery.md) link the controls to these operations.

| Address | Behaviour used in the port |
|---|---|
| `00753224` | `TWeather.SetFogDensity` uses the precipitation kind and byte rate to shorten visibility |
| `0075352c` | `TWeather.Calculate` computes the wind vector, combines it with precipitation and derives humidity |
| `00753658`, `00753f5c` | `loadWeather` and `saveWeather` establish the OWT tags, order and optional snow fields |
| `00754768` | `loadCloudType` reads `Weather/clouds.cfg` |
| `00754d84`, `00754f48` and `007557d8` | Weather refresh, cloud rendering and precipitation rendering in the reference |
| `006832d4`, `0068298c` and `00680e18` | Form bindings for choosing, applying and saving weather |
| `00757268` and `007573e0` | Date and time form setup and a clock action |

### Visibility and cloud sampling

For an intensity `r` the Linux host calculates the integer `rate = round(255 r)`. With a positive rate, the visibility limit in metres is `100000 / rate` for rain and `20000 / rate` for snow. The host uses the smaller of the explicit clear-air distance and that limit. A zero clear-air selection means to use the host atmosphere and apply just the precipitation limit. The renderer combines the resulting extinction with the sky's own haze. A dry record can contain a nonzero raw rate. The reader checks the kind before inferring precipitation.

For example, the development copy of `Sturm.owt` reports 9 °C, a 9 °C dew point, pressure 1013 hPa, 18.9165 m/s wind from 209°, a 700 m clear-air distance and rate 132. In rain the rate limit is about 758 m and the effective distance stays at 700 m. Changing just the phase to snow gives about 151.515 m. These numbers are observable with `--inspect-weather`.

Each `[cloudtype]` gives a name, local texture filename, repeat distance in metres and either `sct` or `ovc`. The development catalogue has three Cumulus layers with a 2,000 m period and one Overcast layer with a 1,000 m period. A scattered texture stores coverage in alpha. The overcast texture uses RGB luminance to vary dense cover. The native reference shader uses an independent plane projection. It does not reproduce every Direct3D draw state or the original mesh tessellation.

The [Diligent renderer](rendering.md) uses the same `render::Environment` in all cameras. For each camera subtract wind velocity times clock seconds from camera X and Z. Divide those offsets by the texture period and reduce them to one repeat before uploading floats. Determine the layer height by adding the base height to the vehicle centre Y and subtracting camera Y, with a minimum of 5 m. For an upward unit view direction `v`, add `v.xz / v.y` times height over period to the two offsets. Fade out the projection near the horizon. Preserve the texture's alpha when decoding its colour channels and attenuate star transmission by the resulting opacity. With no eligible texture use the generated cloud field.

### Code and verification

- [Atmosphere conversion and validation](../native/app/atmosphere.cpp) owns wind, visibility, preset conversion, export, the cloud catalogue and the canonical event encoding.
- [Weather panel](../native/app/weather_panel.cpp) separates preview, apply and external file actions. The panel uses the same CPU solar altitude helper as the normal sky.
- [Session](../native/app/session.cpp) and [journey](../native/app/journey.cpp) record full atmosphere and calendar changes. They replay values independently of the external weather file. See [the observation fields](architecture.md#observation-record-and-divergence).
- [Presentation](../native/app/presentation.cpp) attaches the selected texture to the frame. [The Diligent provider](../native/render/diligent/device.cpp) and [the sky shader](../native/render/diligent/shaders/sky.frag) sample it for the main view and mirrors.
- [Portable host tests](../tests/app/core.cpp) cover wind, snow and rain caps, explicit phase overrides, export, unrelated paths and invalid values. [Display tests](../tests/render/display.cpp) switch between an opaque layer, a gap and an overcast texture while observing one projected star. [SDL input tests](../tests/app/controls.cpp) exercise cancel, preview, changed date, apply and replay.
