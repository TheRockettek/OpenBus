"""Optional end-to-end editor checks against read-only local Grundorf data."""
from pathlib import Path
import argparse
import os
import re
import subprocess
import tempfile


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--desktop", action="store_true")
    args = parser.parse_args()
    root = args.game_dir.resolve(strict=True)
    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy",
               OPENBUS_VULKAN_SOFTWARE="1", MESA_SHADER_CACHE_DISABLE="true")

    if os.name == "nt":
        env.pop("SDL_VIDEO_DRIVER", None)
        env.pop("OPENBUS_VULKAN_SOFTWARE", None)

    def run(binary, *argv, batch=None, reject=None):
        cmd = [args.build / (binary + ".exe" if os.name == "nt" else binary), "--game-dir", root, *argv]
        proc = subprocess.run(cmd, env=env, input=batch, capture_output=True, text=True, encoding="utf-8", timeout=180)
        log = proc.stdout + proc.stderr
        if reject:
            check(proc.returncode != 0 and reject in log, f"expected rejection {reject}\n{log[-1024:]}")
        else:
            check(proc.returncode == 0, f"{cmd} failed\n{log[-1024:]}")
        return log

    def editor(*argv, **kwargs):
        return run("omsi-editor", "--headless", *argv, **kwargs)

    def host(*argv, **kwargs):
        return run("omsi-native", "--headless", *argv, **kwargs)

    def files():
        # Metadata only. The native loader is responsible for the content reads.
        return {p: (s.st_size, s.st_mtime_ns) for p in (root / "maps/Grundorf").rglob("*")
                if p.is_file() and (s := p.stat())}

    with tempfile.TemporaryDirectory(prefix="omsi-editor-probe-") as tmp:
        folder = Path(tmp)
        path, checkpoint, other = [folder / p for p in ("bank.omproject", "edited.omj", "empty.omproject")]
        before = files()
        check(before, "Grundorf map missing")
        report = editor("--map", "Grundorf", "--batch", "-", batch="""
validate map
seams map
stitch map
tracks map
links map
trim-links map
find "#118"
dependencies map "Tree_Small_08"
lightmaps map
""")
        check("survey=validate tiles=19 failed=0 unavailable=0" in report and
              "duplicates=0 dangling=0 seams=0" in report, "unexpected Grundorf diagnostics")
        check("survey=stitch scope=map tiles=19 unavailable=0 failed=0 duplicates=0 changed=0 samples=0" in report
              and "dirty=0" in report, "seam-free map should keep its history")
        check("tracks=3 links=14 entries=188 invalid=0 disconnected=0 empty=0" in report,
              "Grundorf timetable path survey")
        check("survey=trim-links scope=map tiles=19 unavailable=0 failed=0 splines=60 "
              "duplicates=0 protected=0 invalid=0" in report, "unexpected spline link correction")
        check("object tile=1,2 id=118 repetition=0" in report and
              "Tree_Small_08.tga" in report, "tree lookup or texture dependency failed")
        match = re.search(r"compared=(\d+) components=(\d+) active=(\d+) exact=(\d+)", report)
        check(match and int(match[1]) == 19 and int(match[2]) == 411825 and int(match[3]) > 0 and
              int(match[4]) >= int(match[2]) * .99, "Grundorf lighting differs from source")
        report = editor("--map", "Grundorf", "--new", path, "--batch", "-", batch="""
tile 1 2
sample 215 150
raise 215 150 12 0.75
sample 215 150
paint 1 215 150 6 0.75
add "Sceneryobjects/Trees_MC/Tree_Small_08.sco" 218 152
select 118
move 191 141 0 27
""")
        check("height=9.75 " in report and "paint=1" in report, "missing terrain changes")
        saved = path.read_bytes()
        check(len(saved) < 8192, "project unexpectedly large")
        editor("--project", path, "--command", "undo")
        editor("--project", path, "--save", "--batch", "-",
               batch="undo\nmove 10 20\n", reject="batch line 2")
        check(path.read_bytes() == saved, "failed batch or preview replaced the journal")
        report = editor("--project", path, "--command", "objects Tree_Small_08")
        check("x=191 z=141 " in report and "x=218 z=152 " in report, "missing placement edits")
        viewport = ["--no-traffic", "--range", "300", "--frames", "2", "--inspect-frame"]
        base = host(*viewport)
        edited = host(*viewport, "--project", path, "--save", checkpoint)
        check("frame_check=passed" in edited and "map_project=1" in edited, "host rejected project")
        count = lambda s: int(re.search(r"\bobjects=(\d+)", s)[1])
        check(count(edited) == count(base) + 1, "host placement count mismatch")
        check("ticks=5 " in host("--project", path, "--resume", checkpoint, "--frames", "3"),
              "could not resume edited checkpoint")
        host("--resume", checkpoint, "--frames", "1", reject="project")
        editor("--map", "Grundorf", "--new", other)
        host("--project", other, "--resume", checkpoint, "--frames", "1", reject="project")
        # A project can add ground without a .map, road network or entry
        # point. The old folder is still the timetable and asset namespace.
        extension, replay = folder / "field.omproject", folder / "field.omj"
        report = editor("--map", "Grundorf", "--new", extension, "--batch", "-", batch="""
newtile 2 1 8
title "Brookfield · Süd"
description "An added piece of ground." "An original project."
layer add "Texture/str_asphdrk.bmp" "Texture/noise_low.bmp" 18 4 256
paint 2 150 150 36
add "Sceneryobjects/Trees_MC/Tree_Small_08.sco" 165 161
sample 150 150
layers
""")
        check("height=8 " in report and "pixels=256" in report and "layers=3" in report,
              "custom ground definition was lost")
        check(extension.stat().st_size < 2048, "generated content leaked into the journal")
        summary = host("--project", extension, "--list")
        check("Brookfield · Süd" in summary and "An original project." in summary, "host map properties")
        check("\t2\t1\t300\t1\tproject_tile_2_1.map" in host("--project", extension, "--list-tiles"),
              "virtual entry absent")
        site = ["--project", extension, "--place", "2", "1", "150", "150", "0", "--schedule", "none"]
        placed = host(*site, *viewport, "--save", replay)
        check("frame_check=passed" in placed and "map_warnings=0" in placed and
              "missing_surface_ticks=0" in placed and count(placed) >= 1, "host could not use new tile")
        resumed = host("--project", extension, "--resume", replay, "--frames", "2", "--inspect-frame")
        check("ticks=4 " in resumed and "missing_surface_ticks=0" in resumed, "new tile checkpoint replay")
        editor("--project", extension, "--command", "tile 2 1", "--command", "newtile 2 1 10",
               reject="occupied")
        report = editor("--map", "Grundorf", "--batch", "-", batch="""
origin 52.525 13.405 12
geo 0 0
locate 52.525 13.405
coverage map
profile 2440 11276
""")
        check("origin=local" in report and "coverage tiles=19" in report and
              "profile world=2440,11276" in report and "available=1" in report,
              "geographic projection failed")
        converted = folder / "world.omproject"
        report = editor("--map", "Grundorf", "--new", converted, "--batch", "-", batch="""
convert 52.525 13.405 12
atlas 2440 11276
""")
        target = "survey=target world=2440,11276 tiles=4 entries=309 samples=3721 gaps=0 triangles=7200"
        check("survey=atlas tiles=19 sources=19 unavailable=0 duplicates=0 warnings=0 failed=0 "
              "entries=1854 objects=1196 splines=60 paths=577 stops=14 spawns=7" in report and
              target in report, "world tile conversion failed")
        check(converted.stat().st_size < 512 and
              target in editor("--project", converted, "--command", "atlas 2440 11276"),
              "external project failed to reconstruct world tile index")
        after = host("--project", converted, *viewport)
        check("frame_check=passed" in after and count(after) == count(base),
              "world tile conversion changed the native metric scene")
        if args.desktop:
            flags = ["--hidden", "--size", "992x558", "--frames", "1"]
            capture = folder / "preview.png"
            preview = run("omsi-editor", *flags, "--project", path,
                          "--command", "select 118", "--capture", capture)
            check("missing_textures=0" in preview and capture.read_bytes().startswith(b"\x89PNG"),
                  "editor preview failed")
            for name, launch in (
                ("browser", ["--browse", "Trees_MC/Tree_Small_08.sco"]),
                ("survey", ["--report", "find #118"]),
                ("grid", ["--command", "convert 52.525 13.405 12"]),
                ("atlas", ["--command", "convert 52.525 13.405 12", "--report", "atlas 2440 11276"]),
                ("night", ["--spawn", "3", "--command", "preview night"]),
            ):
                rendered = run("omsi-editor", *flags, "--map", "Grundorf", *launch,
                               "--capture", folder / f"{name}.png")
                check("missing_textures=0" in rendered and (folder / f"{name}.png").stat().st_size > 1024,
                      f"{name} preview failed")
            display = run("omsi-editor", *flags, "--project", extension, "--command", "tile 2 1",
                          "--capture", folder / "extension.png")
            check("missing_textures=0" in display and "warnings=0" in display and "models=1" in display,
                  "editor could not render the generated surface")
            drive = run("omsi-native", *site, *flags, "--camera", "exterior", "--no-audio",
                        "--no-traffic", "--range", "300", "--capture", folder / "extension-host.png")
            check("missing_textures=0" in drive and (folder / "extension-host.png").stat().st_size > 1024,
                  "host could not render the generated surface")
            # Isolate one paint stroke. Only the generated mask and ground draw change.
            editor("--project", other, "--command", "paint 0 202 136 9", "--save")
            shots, calls = [], []
            for i, project in enumerate(([], ["--project", other])):
                file = folder / f"frame-{i}.png"
                output = run("omsi-native", *flags, *project, "--no-ui", "--no-audio",
                             "--no-traffic", "--range", "300", "--capture", file)
                check("missing_textures=0" in output, "unbound paint mask")
                calls.append(int(re.search(r"\bdraw_calls=(\d+)", output)[1]))
                shots.append(file.read_bytes())
            check(shots[0] != shots[1] and calls[1] == calls[0] + 1, "paint overlay absent")
        check(before == files(), "installed map metadata changed")
        print(f"editor probe passed, journal {len(saved)} bytes, {count(base)} to {count(edited)} objects, "
              f"generated tile project {extension.stat().st_size} bytes")


if __name__ == "__main__":
    main()
