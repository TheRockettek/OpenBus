#!/usr/bin/env python3
"""Read two fixed OpenBus captures and test the specific pavement defects.

Requires Pillow for pixel access and the user's local Grundorf and Berlin
content. The companion world-verify test examines geometry on every tile.
"""

import argparse
import json
import os
from pathlib import Path
from statistics import median
import subprocess
import tempfile

from PIL import Image


def longest_run(flags):
    longest = count = 0
    for flag in flags:
        count = count + 1 if flag else 0
        longest = max(longest, count)
    return longest


def grundorf(pixel):
    # The line projects from approximately (180, 201) to (1200, 298).
    # Avoid both real kerbs. Sample the concrete and asphalt independently
    # so a uniformly dark or unloaded view cannot pass as a clean join.
    concrete, asphalt, blocked = [], [], []
    for x in range(260, 1060):
        y = round(184 + .095 * x)
        upper = median(pixel[x, y - i][1] for i in range(24, 37))
        lower = median(pixel[x, y + i][1] for i in range(6, 19))
        concrete.append(upper)
        asphalt.append(lower)
        # A real wall appears as a third, darker band on the concrete
        # side. Require a sustained band to reject individual texels.
        blocked.append(sum(pixel[x, y - i][1] < lower - 10 for i in range(3, 15)) >= 8)
    run = longest_run(blocked)
    contrast = median(concrete) - median(asphalt)
    return {
        "pass": contrast >= 25 and run < 6 and sum(blocked) < 12,
        "concrete_minus_asphalt": contrast,
        "sampled_columns": len(blocked),
        "dark_columns": sum(blocked),
        "longest_dark_run_px": run,
    }


def berlin(pixel):
    # Hide the terrain to make a hole expose the sky regardless of the
    # installed ground textures. Use the same frame to establish the sky
    # level and an unaffected strip of adjacent asphalt. Ignore rain streaks.
    sky = median(pixel[x, y][1] for x in range(375, 500) for y in range(5, 55))
    asphalt = median(pixel[x, y][1] for x in range(450, 520) for y in range(300, 490))
    limit = (sky + asphalt) * .5
    bright = total = run = 0
    for y in range(300, 490):
        row = [pixel[x, y][1] > limit for x in range(110, 430)]
        bright += sum(row)
        total += len(row)
        run = max(run, longest_run(row))
    # The original 946 x 672 client view places the top of the right
    # kerb at these seven X coordinates. Take medians along its direction to
    # reject rain and require a sustained step into the lighter pavement.
    errors = []
    for y, expected in zip(range(260, 411, 25), (519, 543, 567, 591, 615, 639, 662)):
        centre = 500 + round(.95 * (y - 240))

        def sample(x):
            return median(pixel[x + i, y + i][1] for i in range(-5, 6))

        lane = median(sample(x) for x in range(centre - 40, centre - 25))
        walk = median(sample(x) for x in range(centre + 32, centre + 45))
        threshold = lane + .8 * (walk - lane)
        found = next((x for x in range(centre - 12, centre + 31)
                      if all(sample(x + offset) >= threshold for offset in range(3))), None)
        if found is not None and walk - lane >= 5:
            errors.append(abs(expected - found))
    maximum = max(errors, default=None)
    return {
        "pass": (sky - asphalt >= 25 and bright / total < .005 and run < 12
                 and len(errors) == 7 and maximum <= 6),
        "sky_minus_asphalt": sky - asphalt,
        "sampled_pixels": total,
        "bright_pixels": bright,
        "longest_bright_run_px": run,
        "kerb_samples": len(errors),
        "maximum_kerb_error_px": maximum,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--situation-dir", type=Path, help="Folder of saved situations inside the game root")
    parser.add_argument("--build", type=Path, required=True, help="directory containing omsi-native")
    parser.add_argument("--output", type=Path, required=True, help="write captures and road-checks.json here")
    args = parser.parse_args()
    game = args.game_dir.resolve(strict=True)
    situation = "Linie 5.osn"
    if args.situation_dir is not None:
        folder = (game / args.situation_dir).resolve(strict=True)
        if not folder.is_dir() or not folder.is_relative_to(game):
            parser.error("Situation directory must exist inside the game root")
        situation = (folder / situation).relative_to(game).as_posix()
    host = (args.build / ("omsi-native.exe" if os.name == "nt" else "omsi-native")).resolve(strict=True)
    output = args.output.resolve()
    if output == game or game in output.parents:
        parser.error("choose an output directory outside the game installation")
    with host.open("rb") as binary:
        signature = b"MZ" if os.name == "nt" else b"\x7fELF"
        if binary.read(len(signature)) != signature:
            parser.error("expected an OpenBus executable for this platform")
    output.mkdir(parents=True, exist_ok=True)
    checks = {}
    views = (
        ("grundorf-4176.png", (1260, 448), grundorf,
         ("--map", "Grundorf", "--spawn", "3", "--look-at", "tile", "0", "-1",
          "248.3", "2.4", "97.2", "249.59", "0.1", "91.8", "34")),
        ("berlin-linie5-road.png", (946, 672), berlin,
         ("--situation", situation, "--camera", "cab", "--hide", "terrain,player")),
    )
    with tempfile.TemporaryDirectory(prefix="road-views-", dir=output) as work:
        env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy",
                   OPENBUS_VULKAN_SOFTWARE="1", MESA_SHADER_CACHE_DISABLE="true", XDG_STATE_HOME=work)
        if os.name == "nt":
            env.pop("SDL_VIDEO_DRIVER", None)
            env.pop("OPENBUS_VULKAN_SOFTWARE", None)
        for name, size, measure, camera in views:
            frame = Path(work) / name
            command = [host, "--game-dir", game, "--hidden", "--size", f"{size[0]}x{size[1]}",
                       "--frames", "1", "--range", "350", "--no-traffic", "--no-audio", "--no-ui",
                       *camera, "--capture", frame]
            result = subprocess.run(command, env=env, cwd=work, capture_output=True, text=True,
                                    errors="replace", timeout=240)
            if result.returncode:
                status = f"signal {-result.returncode}" if result.returncode < 0 else f"exit {result.returncode}"
                raise RuntimeError(f"{name} capture failed ({status})\n"
                                   f"{result.stdout[-800:]}\n{result.stderr[-800:]}")
            with Image.open(frame) as image:
                if image.size != size or image.mode not in ("RGB", "RGBA"):
                    raise RuntimeError(f"{name} needs an RGB or RGBA frame at {size}")
                checks[name] = measure(image.load())
            frame.replace(output / name)
            print(name, checks[name])
    (output / "road-checks.json").write_text(json.dumps(checks, indent=2) + "\n", encoding="utf-8")
    return 0 if all(check["pass"] for check in checks.values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
