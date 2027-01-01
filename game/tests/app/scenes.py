#!/usr/bin/env python3
"""Enumerate installed entry points or player bus profiles and validate fresh native frames."""
import argparse
import csv
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

FIELDS = ("frame_check", "ticks", "vehicle_sections", "vehicle_substitute", "vehicle_body", "objects", "unresolved",
          "substitutes", "draws", "visible", "draw_calls", "triangles", "unique_meshes", "generated_images",
          "interactions", "mirrors", "lights", "particles", "terminal", "terminal_printer", "unhandled", "missing_surface_ticks",
          "missing_textures", "map_warnings", "asset_warnings", "sky_warnings", "contact_shadows", "stars")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--build", type=Path, default=Path("build"))
    sources = parser.add_mutually_exclusive_group(required=True)
    sources.add_argument("--maps", action="store_true", help="every authored entry point in each map")
    sources.add_argument("--buses", action="store_true", help="each bus file, including unplayable AI and trailers")
    sources.add_argument("--fleet", type=Path, help="only controlled or single-door player profiles in a fleet TSV")
    parser.add_argument("--views", nargs="+", choices=["exterior", "cab", "passenger", "free", "map"])
    parser.add_argument("--frames", type=int, default=25)
    parser.add_argument("--range", type=int, default=250)
    parser.add_argument("--render", action="store_true", help="also render and check a software Vulkan image")
    parser.add_argument("--filter", default="", help="case-insensitive substring of selection")
    parser.add_argument("--require-all", action="store_true")
    parser.add_argument("--shard", default="1/1", metavar="K/N",
                        help="only process selection numbers K, K+N, K+2N, ... (one-based)")
    opts = parser.parse_args()
    if not (1 <= opts.frames <= 20000000 and 80 <= opts.range <= 1200):
        parser.error("invalid frame count or range")
    try:
        shard_id, partitions = map(int, opts.shard.split("/"))
        if not 1 <= shard_id <= partitions <= 1024:
            raise ValueError()
    except ValueError:
        parser.error("use --shard K/N with 1 <= K <= N <= 1024")
    root = opts.game_dir.resolve(strict=True)
    host = (opts.build/"omsi-native").resolve(strict=True)
    env = dict(os.environ, OPENBUS_DIR=str(root), SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy",
               OPENBUS_VULKAN_SOFTWARE="1", MESA_SHADER_CACHE_DISABLE="true")
    views = opts.views or (["exterior"] if opts.maps else ["cab"])
    with tempfile.TemporaryDirectory(prefix="omsi-scenes-") as tmp:
        def run(*args):
            result = subprocess.run([host, *map(str, args)], env=env, cwd=tmp, text=True, errors="replace",
                                    capture_output=True, timeout=180)
            if result.returncode:
                lines = result.stderr.strip().splitlines()
                raise RuntimeError((lines[-1] if lines else "exit "+str(result.returncode)).replace(str(root), "GAME"))
            return result.stdout

        def selections():
            if opts.maps:
                for name in run("--list-maps").splitlines():
                    try:
                        rows = run("--map", name, "--list").splitlines()[1:]
                        if not rows:
                            raise RuntimeError("no map entries")
                        for raw in rows:
                            index, _, stop = raw.split("\t", 2)
                            yield name, index, stop, ["--map", name, "--spawn", index], ""
                    except (ValueError, RuntimeError, subprocess.TimeoutExpired) as error:
                        yield name, "", "", [], str(error)
            else:
                if opts.fleet:
                    with opts.fleet.open(encoding="utf-8") as file:
                        buses = [r[1].removeprefix("Vehicles/") for r in csv.reader(file, delimiter="\t")
                                 if r and r[0] in {"controlled", "single-door"}]
                else:
                    buses = run("--list-buses").splitlines()
                for bus in buses:
                    yield bus, "", "", ["--bus", bus], ""

        def metrics(text):
            return dict(re.findall(r"(?:^|\s)([a-z0-9_]+)=([^\s]+)", text, re.MULTILINE))

        result = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
        result.writerow(("selection", "spawn", "entry", "view", *FIELDS, "status"))
        failed = total = 0
        for number, (name, index, entry, args, issue) in enumerate(selections()):
            if number % partitions != shard_id-1:
                continue
            if opts.filter.casefold() not in (name+" "+entry).casefold():
                continue
            for view in views:
                total += 1
                status = "ok"
                data = {}
                try:
                    if issue:
                        raise RuntimeError(issue)
                    cmd = [*args, "--frames", opts.frames, "--range", opts.range, "--schedule", "none",
                           "--buses", 0, "--trains", 0, "--camera", view, "--size", "640x360", "--no-audio", "--no-ui"]
                    data = metrics(run(*cmd, "--inspect-frame"))
                    if (data["frame_check"] != "passed" or int(data["ticks"]) != opts.frames or
                            int(data["triangles"]) < 1 or int(data["visible"]) < 1):
                        raise RuntimeError("incomplete or empty frame")
                    if opts.render:
                        frame = Path(tmp) / f"{total}.png"
                        other = metrics(run(*cmd, "--hidden", "--capture", frame))
                        for key in ("visible", "draw_calls", "triangles", "mirrors", "mirror_triangles", "interactions",
                                    "vehicle_substitute", "vehicle_body", "stars", "sky_warnings", "unhandled", "missing_surface_ticks"):
                            if other[key] != data[key]:
                                raise RuntimeError(f"CPU and GPU {key} differ")
                        data["missing_textures"] = other["missing_textures"]
                        if frame.stat().st_size < 4000 or frame.read_bytes()[:8] != b"\x89PNG\r\n\x1a\n":
                            raise RuntimeError("capture needs review")
                        frame.unlink()
                    if data["unhandled"] != "0" or data["missing_surface_ticks"] != "0":
                        raise RuntimeError("vehicle or surface needs review")
                except (OSError, ValueError, KeyError, RuntimeError, subprocess.TimeoutExpired) as ex:
                    status = str(ex).replace("\n", " ").replace("\t", " ")
                    failed += 1
                result.writerow((name, index, entry, view, *(data.get(k, "") for k in FIELDS), status))
                sys.stdout.flush()
        print(f"{total-failed}/{total} frames passed", file=sys.stderr)
        return int(total == 0 or (opts.require_all and failed != 0))


if __name__ == "__main__":
    sys.exit(main())
