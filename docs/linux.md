# Optional comparison with the Windows build

The native program is described in the [Linux runtime guide](native.md). This page only concerns the separate historical comparison launcher.

The launcher uses the installed Steam client, OMSI 2 (App ID 252530), Proton Experimental and its matching Steam Linux Runtime. Run it as your normal desktop user. The tested setup was EndeavourOS, AMD Radeon 760M, XWayland, Proton Experimental 11.0-100 and SteamLinuxRuntime_4. The Python launcher uses the standard library. No global Wine settings, Steam launch options or Windows DLL replacements are required.

## Start a session

```sh
./omsi-proton check
./omsi-proton --list-situations
./omsi-proton play --situation "Linie 5"
```

Choose **Load latest state of map** and click **Start!**. The first run may spend time cloning the content, setting up Proton and loading the map. The test profile opened Berlin-Spandau with a player bus in the rain. Use **Esc** for the game menu and quit through the menu to keep the latest save.

```sh
./omsi-proton play
```

Without a situation, a new profile starts on Grundorf. Its existing last state can be dark or have no player bus. Use the Line 5 example for a repeatable cab view. The launcher starts in windowed mode.

## Profile behavior

| Command or setting | Behavior |
| --- | --- |
| `check` | Locates the installation and tools, prints the executable digest, renderer and Steam status. |
| `prepare` | Creates a profile without opening a game window. |
| `play --dry-run` | Prints the launch command without preparing or starting the game. |
| `--profile "/path/with space"` | Selects a dedicated folder outside the original game. Use a fresh path for an independent save or a changed installation. |
| `--game-dir PATH` or `OPENBUS_DIR` | Overrides the location of OMSI 2. Additional Steam libraries are detected from `libraryfolders.vdf`. |
| `--steam-root PATH` | Selects the client directory that contains `steamapps`. |
| `--proton PATH` and `--runtime PATH` | Override the directories containing `proton` and `run`. |
| `--dxvk` | Uses Vulkan. It rendered during one test, but another run produced a black frame. WineD3D over OpenGL is the default. |
| `--no-mesh-fix` | Leaves the copied scenery meshes unchanged. Use the same flag when reusing this profile. |

The default locations are `$XDG_DATA_HOME/omsi-linux` and `$XDG_DATA_HOME/omsi-linux-situations/<situation>`. If unset, the data root is `$HOME/.local/share`. On a first launch the launcher clones the required trees into a temporary directory, then moves the completed profile into place. It requests Linux `FICLONE` for separate inodes sharing storage. An unsupported filesystem falls back to copying bytes. This installation had about 99 GB of logical content. Allow additional space for the prefix, shader cache and any modified files. Prefer a location on the same Btrfs filesystem as the Steam library.

Inside each profile, `game/` contains the private files, `compat/` holds the Proton prefix and `shader/` holds the shader cache. The profile records its source directory, executable SHA-256, initial situation and adjusted files in `omsi-profile.json`. The launcher rejects a changed executable, different scenario, mismatched mesh preference and an unrelated nonempty profile. The lock prevents two play sessions from using one profile simultaneously. A profile is a snapshot. Content updates and newly installed add-ons require a fresh profile. Existing profiles and saves are retained.

On first creation, an optional situation and its weather file seed the private map's `laststn.osn` and `laststn.osn.owt`. For a save with a player vehicle, a recognized camera mode is set to `0` for the cab. On later launches, selecting **Load latest state of map** resumes progress. To restart from the installed copy use a fresh `--profile`. Plugins and third-party launcher applications aren't copied. Add-ons that require them may not work. A private profile isolates the files OMSI normally writes in its game directory. It is not a security sandbox for arbitrary extensions.

## Compatibility changes

- The copied `options.cfg` points at the chosen map. Setting `[sound_noreverb]` avoids an unsupported Waves Reverb effect. The voice and sound quality were not tested.
- Some text `.x` scenery meshes use integer literals in floating-point material fields. Wine's D3DXOF reader rejected a test mesh with result `0x88760362`. Writing equivalent decimal literals in those eleven material slots returned success. Only the copied text meshes under `Sceneryobjects` are eligible. The test installation had 64 adjusted files. The change removed the 27 X-file loading warnings observed on the earlier Grundorf run.
- The launcher sets `PROTON_USE_WINED3D=1` and `PROTON_USE_XALIA=0` for this session. The standard Steam client and game authentication remain in use.

## Verification and original files

A private XWayland test started the game through this launcher, loaded **Linie 5**, displayed the cockpit and traffic, paused, entered the menu and quit normally with process status 0. The OMSI log recorded 40 warnings and no errors. Most warnings concerned missing textures. Others involved sounds, station links, clouds, terrain cutting and a Direct3D device reset that recovered. The test did not cover a full route or all add-ons. The [local cab capture](../build/validation/cab.png) and [game log](../build/validation/line5.log) document the run.

Earlier development builds linked content folders. OMSI wrote [60 generated files in the Steam folder](early-test-writes.tsv), including map caches, lightmaps, terrain files, hole data, texture caches and temporary schedules. File creation and modification times identify 47 pre-existing files and 13 new files. The previous contents of the 47 files were not backed up, so the list records writes, not a byte-level comparison. They were left in place. The original executable, options, game log and the last-situation and weather files for both test maps were checked separately and retained their initial hashes.

After switching to private copies, the audited run cloned 234,641 files. Before and after inventories matched for 245,949 original files and directories. The audit checked inode, size, mode and modification and change timestamps, plus 99 content hashes for the executable, settings, log, situations and weather. This comparison used a baseline recorded **after** the earlier writes.

To repeat the check with no other application changing the game folder, select a new audit filename outside that folder.

```sh
game="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
mkdir -p build
python3 tests/source_audit.py record "$game" build/before-play.json
./omsi-proton play --situation "Linie 5"
python3 tests/source_audit.py compare "$game" build/before-play.json
```

The recording step refuses to overwrite a previous audit. If Steam is updating the game or you change files concurrently, the comparison will report those changes too.
