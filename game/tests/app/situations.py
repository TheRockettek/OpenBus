#!/usr/bin/env python3
"""Read-only installed situation survey. Report per-file gaps without hiding failures."""
import argparse
import csv
import io
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--frames", type=int, default=10)
    parser.add_argument("--resume", action="store_true", help="compare a restored run with a direct run")
    parser.add_argument("--desktop", action="store_true", help="also try to draw each exterior")
    parser.add_argument("--all-views", action="store_true", help="capture each of the five camera modes")
    parser.add_argument("--require-all", action="store_true", help="exit nonzero on any reported gap")
    opts = parser.parse_args()
    if opts.frames <= 0:
        parser.error("choose a positive tick count")
    game = opts.game_dir.resolve()
    host = opts.build.resolve() / "omsi-native"
    env = dict(os.environ, OPENBUS_DIR=str(game), SDL_VIDEO_DRIVER="offscreen",
               MESA_SHADER_CACHE_DISABLE="true", OPENBUS_VULKAN_SOFTWARE="1", SDL_AUDIO_DRIVER="dummy")
    with tempfile.TemporaryDirectory(prefix="native-situations-") as work:
        home = Path(work)

        def run(*args):
            result = subprocess.run([host, *map(str, args)], text=True, errors="replace", env=env,
                                    cwd=home, capture_output=True, timeout=240)
            if result.returncode:
                msg = (result.stderr.strip().splitlines() or [str(result.returncode)])[-1]
                raise RuntimeError(msg.replace(str(game), "GAME"))
            return result.stdout

        rows = list(csv.DictReader(io.StringIO(run("--list-situations")), delimiter="\t"))
        if not rows:
            raise RuntimeError("no situations were listed")
        output = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
        output.writerow(("file", "date", "bus", "line", "service", "unhandled", "surface", "views", "substitutes", "result"))
        started = complete = 0
        for i, row in enumerate(rows):
            base = ["--situation", row["file"]]
            trail = ["--frames", opts.frames]
            one = home / f"{i}.omsi"
            result = "ok"
            views, substitutes = [], []
            metrics = {}
            service = ""
            try:
                text = run(*base, "--headless", *trail, "--save", one)
                started += 1
                service = next((x.split(" | ")[-1] for x in text.splitlines() if x.startswith("Map ")), "")
                metrics = dict(re.findall(r"(?:^|\s)([a-z0-9_]+)=([^\s]+)", text, re.MULTILINE))
                if metrics.get("ticks") != str(opts.frames):
                    raise RuntimeError("incomplete simulation")
                if opts.resume:
                    two, direct = home / f"{i}-next.omsi", home / f"{i}-direct.omsi"
                    run("--headless", "--resume", one, *trail, "--save", two)
                    run(*base, "--headless", "--frames", 2*opts.frames, "--save", direct)
                    if two.read_bytes() != direct.read_bytes():
                        raise RuntimeError("journal mismatch")
                if opts.desktop or opts.all_views:
                    modes = ("exterior", "cab", "passenger", "map", "free") if opts.all_views else ("exterior",)
                    for view in modes:
                        frame = home / f"{i}-{view}.png"
                        log = run("--hidden", "--no-audio", "--resume", one, "--size", "640x360",
                                  "--capture", frame, "--camera", view)
                        if frame.stat().st_size < 4000 or not re.search(r"visible=[1-9]", log):
                            raise RuntimeError(f"no visible geometry in {view}")
                        views.append(view)
                        if "vehicle_substitute=1" in log:
                            substitutes.append(view)
                if metrics.get("unhandled") != "0" or metrics.get("missing_surface_ticks") != "0":
                    raise RuntimeError("vehicle needs investigation")
                complete += 1
            except (RuntimeError, subprocess.TimeoutExpired) as ex:
                result = str(ex)
            output.writerow((row["file"], row["date"], row["vehicle"], row["line"], service,
                             metrics.get("unhandled"), metrics.get("missing_surface_ticks"), len(views), len(substitutes), result))
            sys.stdout.flush()
        print(f"{started}/{len(rows)} started, {complete}/{len(rows)} passed requested checks", file=sys.stderr)
        return int(opts.require_all and complete < len(rows))


if __name__ == "__main__":
    raise SystemExit(main())
