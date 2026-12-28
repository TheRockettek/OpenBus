#!/usr/bin/env python3
"""Exercise the installed SD84 cab and optionally compare it with a local reference PNG."""

import argparse
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(ok, message):
    if not ok:
        raise AssertionError(message)


def compare(capture, reference, unreflected):
    """Report pixel differences in client coordinates without alignment or color correction."""
    from PIL import Image, ImageChops

    actual = Image.open(capture).convert("RGB")
    original = Image.open(reference).convert("RGB")
    check(actual.size == (946, 672), f"unexpected capture size {actual.size}")
    if original.size == (950, 693):  # 2 px frame and 19 px title bar
        original = original.crop((2, 19, 948, 691))
    check(original.size == actual.size, f"unexpected reference size {original.size}")
    regions = {
        "client": (0, 0, 946, 672),
        "dashboard": (250, 495, 730, 672),
        "gauges": (255, 519, 580, 633),
        "odometer": (435, 594, 483, 607),
        "warning lamps": (376, 505, 470, 534),
        "IBIS": (642, 457, 766, 545),
        "left mirror": (5, 295, 42, 596),
        "steering wheel": (259, 469, 712, 520),
        "road through glass": (420, 307, 552, 439),
        "sky through glass": (350, 18, 500, 88),
    }

    def error(original_crop, box):
        difference = ImageChops.difference(original_crop, actual.crop(box))
        histogram = difference.histogram()
        return sum((i % 256)*n for i, n in enumerate(histogram)) / sum(histogram)

    print("Region                   mean absolute RGB error, 0–255")
    for label, box in regions.items():
        crop = original.crop(box)
        print(f"{label:23} {error(crop, box):6.2f}")

    # The scores above always use the supplied coordinates. Search only
    # the mechanical regions separately to detect a camera or FOV drift.
    for label in ("gauges", "warning lamps", "IBIS", "left mirror", "steering wheel"):
        box = regions[label]
        crop = original.crop(box)
        x, y, right, bottom = box
        _, dx, dy = min((error(crop, (x+i, y+j, right+i, bottom+j)), i, j)
                        for i in range(-4, 5) for j in range(-4, 5))
        print(f"{label:23} best offset ({dx}, {dy}) px")
        check(max(abs(dx), abs(dy)) <= 2, f"{label} shifted beyond two pixels")

    delta = ImageChops.difference(actual, Image.open(unreflected).convert("RGB"))
    red, green, blue = delta.split()
    mask = ImageChops.lighter(ImageChops.lighter(red, green), blue).point(lambda n: 255 if n > 5 else 0)
    count, bounds = mask.histogram()[255], mask.getbbox()
    print(f"Mirror signal covers {count} pixels in {bounds}")
    check(8000 < count < 15000 and bounds and bounds[0] == 0 and 295 <= bounds[1] <= 305
          and 48 <= bounds[2] <= 56 and 570 <= bounds[3] <= 590, "unexpected active mirror extent")


def variables(report):
    rows = json.loads(report.read_text(encoding="utf-8"))["tables"]["scripts"]["rows"]
    return {name: value for scope, name, value, _ in rows if scope == "local"}


def expect(observed, **fields):
    for name, value in fields.items():
        actual = float(observed[name])
        check(math.isclose(actual, value, abs_tol=.001), f"{name} expected {value}, got {actual}")


def run_tests(args, scratch):
    env = dict(os.environ, HOME=str(scratch), XDG_STATE_HOME=str(scratch),
               XDG_CONFIG_HOME=str(scratch), SDL_AUDIO_DRIVER="dummy")
    env.setdefault("SDL_VIDEO_DRIVER", "offscreen")
    env.setdefault("OPENBUS_VULKAN_SOFTWARE", "1")
    host, game = args.host.resolve(), args.game.resolve()
    base = ("--situation", "Linie 5.osn")

    def run(*flags, ticks=30, report=None, capture=None, reject=False):
        command = [host, "--game-dir", game, "--no-audio", "--no-ui", "--camera", "cab",
                   "--size", "946x672", "--frames", str(ticks), *flags]
        if capture:
            command.extend(["--hidden", "--capture", capture])
        else:
            command.append("--headless")
        if report:
            command.extend(["--scene-report", report])
        result = subprocess.run(command, env=env, cwd=scratch, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
        check((result.returncode > 0 if reject else result.returncode == 0),
              (command, result.returncode, result.stdout[-1200:]))
        if reject:
            return {}
        values = dict(re.findall(r"(?:^|\s)([a-z0-9_]+)=([^\s]+)", result.stdout, re.MULTILINE))
        check(values["unhandled"] == "0" and values["missing_surface_ticks"] == "0", result.stdout[-800:])
        return values

    saved = scratch / "parked.omsi"
    report = scratch / "cab.json"
    capture = args.capture.resolve() if args.capture else scratch / "cab.png" if args.reference else None
    observed = run(*base, "--save", saved, report=report, capture=capture)
    expect(observed, engine_on=0, traction_ready=0, ignition_power=1, cranking=0, starting=0,
           terminal_line=0, terminal_route=0, terminal_destination=231, fuel_l=111, parking=1)
    local = variables(report)
    expect(local, kmcounter_km=152207, kmcounter_m=886, cp_odometer_01=8.86,
           cp_odometer_100000=1, cp_odometer_10000=15, cp_odometer_1000=152,
           cp_odometer_100=1522, cp_odometer_10=15220, cp_odometer_1=152207,
           ibis_routeindex=-1, ibis_terminuscode=231, engine_n=0, cp_schluessel_rot=.5,
           rain_window_front_wetness=1, rain_window_norm_wetness=1, rain_window_wiped_wetness=1)
    voltage = local["elec_busbar_main"]
    check(.85 < voltage < .95, f"unexpected parked voltage {voltage}")
    expect(local, cockpit_light_batterie=voltage, cockpit_light_masterfailure=voltage,
           cockpit_light_feststellbremse=voltage, lights_stand=voltage**2,
           lights_rueck=voltage**2, lights_abbl=0, lights_terminus=1, cockpit_oeldruck=0)
    if args.reference:
        unreflected = scratch / "no-mirrors.png"
        run(*base, "--no-mirrors", capture=unreflected)
        compare(capture, args.reference, unreflected)

    resumed, direct = scratch / "continued.omsi", scratch / "direct.omsi"
    run("--resume", saved, "--save", resumed)
    run(*base, "--save", direct, ticks=60)
    check(resumed.read_bytes() == direct.read_bytes(), "parked cab changed on resume")
    lines = saved.read_text().splitlines()
    row = next(i for i, line in enumerate(lines) if line.startswith("@instruments "))
    check(lines[row].split()[1:] == ["152207.886", "1", "1", "1", "1", "1", "111", "231"],
          f"unexpected initial readings {lines[row]}")
    for field, bad in ((1, "nan"), (2, "-1"), (4, "1.1"), (6, "2"), (7, "-2"), (8, "1000000")):
        malformed = lines[row].split()
        malformed[field] = bad
        broken = scratch / "invalid.omsi"
        broken.write_text("\n".join(lines[:row] + [" ".join(malformed)] + lines[row+1:]) + "\n")
        run("--resume", broken, reject=True)
    expect(run(*base, "--number", "3343"), engine_on=1, traction_ready=1)
    expect(run(*base, "--cold"), engine_on=0, ignition_power=0)
    expect(run(*base, "--demo"), engine_on=1, traction_ready=1)
    expect(run(*base, "--fuel", ".5", "--rain", "0", report=report), fuel_l=125, engine_on=0)
    expect(variables(report), rain_window_front_wetness=0, rain_window_norm_wetness=0,
           rain_window_wiped_wetness=0)
    print("SD84 odometer, lamps, glass, IBIS, replay and override checks passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("--capture", type=Path, help="render a PNG in the requested output location")
    parser.add_argument("--reference", type=Path, help="score a 946x672 client or 950x693 window PNG using Pillow")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="omsi-cab-") as folder:
        run_tests(args, Path(folder))


if __name__ == "__main__":
    main()
