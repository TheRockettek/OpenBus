#!/usr/bin/env python3
"""Local OpenBus visual checks with isolated native desktop captures.

The HTML stays next to the captures. A supplied reference directory is read
only. No launcher or original game executable is required.
"""

import argparse
import hashlib
import html
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from urllib.parse import quote

from PIL import Image, ImageChops, ImageStat

import waiting


ROOT = Path(__file__).resolve().parents[2]
SURFACE = (27, 32, 38)
CONTROL = (48, 58, 68)
ACCENT = (145, 202, 255)
BACKGROUND = (16, 20, 24)
START = {
    "header": (30, 14, 448, 55), "driver": (33, 117, 430, 188),
    "departure": (31, 230, 443, 369), "journey": (31, 393, 443, 538),
    "map choice": (504, 84, 916, 152), "map preview": (512, 178, 908, 463),
    "information": (504, 489, 909, 619), "commands": (31, 661, 917, 704),
}
NIGHT = {
    "sky": (250, 33, 640, 98), "horizon": (300, 115, 446, 139),
    "field": (260, 188, 380, 246), "unlit cobbles": (338, 431, 624, 563),
    "road": (496, 334, 616, 400), "left light pool": (353, 310, 391, 332),
    "shelter": (667, 279, 703, 297), "right light pool": (701, 312, 741, 329),
}
CAB = {
    "sky": (292, 35, 454, 84), "road": (403, 313, 517, 374),
    "kerb": (565, 276, 621, 304), "mirror": (25, 242, 71, 273),
    "dashboard": (250, 495, 730, 672), "gauges": (255, 519, 580, 633),
    "odometer": (435, 594, 483, 607), "warning lamps": (376, 505, 470, 534),
    "IBIS": (642, 457, 766, 545),
}
# Boxes are in the common client, with the right and bottom edges exclusive.
REFERENCE = {
    "start": ("gl-grundorf/menu.png", None, START),
    "pause": ("test.png", None, {f"button {i+1}": (22, 124+60*i, 398, 172+60*i) for i in range(5)}),
    "night": ("gl-grundorf/scene-14.png", (2, 19, 948, 691), NIGHT),
    "cab": ("gl-cab/cab.png", (2, 19, 948, 691), CAB),
}
CLIENT = {"pause": (366, 90, 786, 586)}
DESCRIPTIONS = {
    "herne": "London, Herne Hill Station", "streatham": "London, Streatham Station",
    "angle": "D92 rear panel, high eye", "rear": "D92 rear panel and glazing",
    "quarter": "D92 rear quarter and side windows", "other": "D92 opposite rear quarter",
    "grundorf-4176": "Grundorf, approach to junction 4176",
    "berlin-linie5-road": "Berlin, double lane beside the bus stop, terrain hidden",
    "start": "Start screen", "wide": "Start screen at widescreen aspect",
    "daytime": "Day and time", "pause": "Pause menu", "small": "Pause at minimum window size",
    "night": "Grundorf at 21:33", "cab": "Berlin, line 5 in the rain",
    "drive": "Default driver view", "clear": "Same driver view with UI suppressed",
    "actions": "Alt commands", "settings": "Options", "service": "Service selection",
}


def picture(path, size=None):
    with Image.open(path) as im:
        if im.format != "PNG" or size and im.size != size:
            raise ValueError(f"unexpected format or size of {path}, got {im.format} {im.size}")
        return im.convert("RGB")


def difference(a, b):
    if a.size != b.size:
        raise ValueError(f"the two clients have different sizes {a.size} and {b.size}")
    diff = ImageChops.difference(a, b)
    stats = ImageStat.Stat(diff)
    r, g, blue = diff.split()
    n = a.width * a.height
    exact = ImageChops.lighter(ImageChops.lighter(r, g), blue).histogram()[0]
    return {"mae": round(sum(stats.mean)/3, 3), "exact_pct": round(100*exact/n, 3),
            "reference_median": ImageStat.Stat(a).median, "linux_median": ImageStat.Stat(b).median}


def compare(name, original, current):
    if name in CLIENT:
        current = current.crop(CLIENT[name])
    _, crop, regions = REFERENCE[name]
    if crop and original.size == (950, 693):
        original = original.crop(crop)
    result = {"whole client": difference(original, current)}
    for label, box in regions.items():
        result[label] = difference(original.crop(box), current.crop(box))
    return result


def coverage(im, region, condition):
    sample = im.crop(region)
    pixels = sample.get_flattened_data() if hasattr(sample, "get_flattened_data") else sample.getdata()
    return round(sum(condition(*p) for p in pixels) / (sample.width * sample.height), 6)


def rear_checks(im, high):
    # Authored paint is warm at this exposure. Exposed cobbles are neutral
    # and the rear glass ghost introduces a second, much darker green level.
    # Measure the lamps and ink separately to reject a featureless rectangle.
    center = (400, 180, 650, 338) if high else (455, 305, 610, 326)
    edge = (816, 254, 919, 344) if high else (827, 300, 896, 354)
    number = (880, 215, 944, 247) if high else (847, 228, 902, 253)
    stop = (182, 377, 206, 407) if high else (211, 382, 232, 406)
    lamp = (860, 380, 887, 409) if high else (835, 381, 857, 408)
    plate = (447, 384, 619, 403) if high else (458, 389, 603, 409)
    def paint(r, g, b):
        return r - b > 24 and r > g > b
    center_ratio = coverage(im, center, paint)
    edge_ratio = coverage(im, edge, paint)
    number_ratio = coverage(im, number, lambda r,g,b: max(r,g,b) < 55)
    red_left = coverage(im, stop, lambda r,g,b: r > g+20 and r > b+12)
    red_right = coverage(im, lamp, lambda r,g,b: r > g+20 and r > b+12)
    plate_dark = coverage(im, plate, lambda r,g,b: g < 60)
    ghost = ImageStat.Stat(im.crop((505, 111, 585, 184))).stddev[1]
    return {
        "pass": center_ratio > .98 and edge_ratio > .72 and .10 < number_ratio < .5 and
                red_left > .7 and red_right > .7 and .08 < plate_dark < .68 and (high or ghost < 6),
        "paint_center": center_ratio, "paint_right": edge_ratio, "fleet_number_ink": number_ratio,
        "red_left": red_left, "red_right": red_right, "plate_ink": plate_dark,
        "upper_panel_green_stddev": round(ghost, 3),
    }


def pause_checks(im):
    # Measure painted buttons independently at normal and minimum window size.
    # The first and last rows must fit completely, including the quit action.
    scale = min(1., im.width / 424, im.height / 392)
    x = int((im.width - 420 * scale) / 2)
    y = int((im.height - 388 * scale) / 2)
    left, right = round(x + 22*scale), round(x + 398*scale)
    valid, spans, text = True, [], []
    rgb = im.load()
    for i in range(5):
        top = round(y + (70 + 60*i)*scale)
        bottom = round(y + (118 + 60*i)*scale)
        spans.append(sum(rgb[u, top] == CONTROL for u in range(left, right)))
        text.append(coverage(im, (left, top, right, bottom), lambda r,g,b: min(r,g,b)>165))
        valid &= (rgb[left-1,top] == rgb[right,top] == rgb[left,top-1] ==
                  rgb[left,bottom] == SURFACE and rgb[right-1,bottom-1] == CONTROL)
    return {"pass": valid and spans == [right-left]*5 and all(.006 < n < .14 for n in text),
            "widths": spans, "text_fraction": text}


def startup_checks(im):
    rgb = im.load()
    margins = [(12, 80), (460, 381), (908, 632)]
    primary = coverage(im, (682, 668, 909, 700), lambda r,g,b: (r,g,b) == ACCENT)
    buttons = coverage(im, (36, 668, 404, 700), lambda r,g,b: (r,g,b) == CONTROL)
    contrast = {key: round(sum(ImageStat.Stat(im.crop(START[key])).stddev)/3, 2)
                for key in ("header", "driver", "departure", "map preview", "information")}
    return {"pass": all(rgb[p] == SURFACE for p in margins) and primary > .75 and
                    buttons > .7 and min(contrast.values()) > 12,
            "action_coverage": primary, "command_coverage": buttons, "content_stddev": contrast}


def cases(game, situation_dir=None):
    situation = "Linie 5.osn"
    if situation_dir is not None:
        folder = (game / situation_dir).resolve(strict=True)
        if not folder.is_dir() or not folder.is_relative_to(game):
            raise ValueError("Situation directory must exist inside the game root")
        situation = (folder / situation).relative_to(game).as_posix()
    cameras = {
        "angle": "0 2.35 -10 0 1.03 -5.8 19", "rear": "0 1.25 -10 0 1 -5 22",
        "quarter": "-4.8 2.4 -10.4 0 1.1 -4.9 28", "other": "4.8 2.4 -10.4 0 1.1 -4.9 28",
    }
    out = {name: ((1070, 516), ["--no-ui", "--frames", "25", "--look-at", "bus", *coords.split()])
           for name, coords in cameras.items()}
    start = ["--menu", "--map", "Grundorf"]
    if (game / "Drivers/OMSI-Fan.odr").is_file():
        start += ["--driver", "OMSI-Fan.odr"]
    out.update({
        "start": ((950, 730), start),
        "wide": ((1366, 768), start), "daytime": ((1000, 768), ["--menu-page", "daytime"]),
        "pause": ((1152, 676), ["--sheet", "pause"]), "small": ((480, 270), ["--sheet", "pause"]),
        "drive": ((1152, 675), ["--camera", "cab", "--frames", "80"]),
        "clear": ((1152, 675), ["--camera", "cab", "--frames", "80", "--no-ui"]),
        "night": ((946, 672), ["--no-ui", "--frames", "1", "--map", "Grundorf", "--time", "21:33",
                              "--date", "1992-03-16", "--user-weather", str(game/"maps/Grundorf/laststn.osn.owt"),
                              "--hide", "player,contacts", "--look-at", "tile", "1", "2",
                              "174.792030", "21.851536", "195.536571", "192.624335", "9.000002", "149.425743", "45"]),
        "cab": ((946, 672), ["--no-ui", "--situation", situation, "--camera", "cab", "--frames", "30"]),
        "actions": ((1152, 675), ["--sheet", "actions"]),
        "settings": ((1152, 675), ["--sheet", "settings"]),
        "service": ((1152, 675), ["--menu-page", "service"]),
    })
    out.update(waiting.cases(game))
    return out


def snapshot(host, game, work, name, size, args):
    folder = work / "state"
    folder.mkdir(exist_ok=True)
    env = dict(os.environ, HOME=str(folder), XDG_STATE_HOME=str(folder), XDG_DATA_HOME=str(folder),
               XDG_CONFIG_HOME=str(folder), XDG_CACHE_HOME=str(folder), SDL_VIDEO_DRIVER="offscreen",
               SDL_AUDIO_DRIVER="dummy", OPENBUS_VULKAN_SOFTWARE="1", MESA_SHADER_CACHE_DISABLE="true")
    if os.name == "nt":
        env.pop("SDL_VIDEO_DRIVER", None)
        env.pop("OPENBUS_VULKAN_SOFTWARE", None)
    target = work / f"{name}.png"
    flags = ["--hidden", "--no-audio", "--no-traffic", "--size", f"{size[0]}x{size[1]}", *args]
    if name in waiting.STOPS:
        flags += ["--scene-report", f"{name}.json"]
    run = subprocess.run([host, "--game-dir", game, *flags, "--capture", target],
                         env=env, cwd=folder, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=240)
    if run.returncode or not target.is_file():
        raise RuntimeError(f"{name} could not render\n{run.stdout[-1000:]}\n{run.stderr[-1000:]}")
    frame = picture(target, size)
    stats = dict(re.findall(r"\b(substitutes|unresolved|asset_warnings|missing_textures|vehicle_body"
                            r"|visible|draw_calls|triangles|mirrors|vehicle_substitute|interactions)=(\w+)", run.stdout))
    if name in {"angle", "rear", "quarter", "other", "drive", "clear", "cab"}:
        # The SD84 inventory includes unavailable parts even with the real
        # driver view present. Keep that fact visible in the evidence.
        allowed = ("complete", "partial") if name == "cab" else ("complete",)
        if stats.get("vehicle_substitute") != "0" or stats.get("vehicle_body") not in allowed:
            raise RuntimeError(f"{name} needs the installed vehicle, got {stats}")
        if name == "cab" and ("SD200 - SD84" not in run.stdout or stats.get("mirrors") != "1"
                              or int(stats.get("interactions", 0)) < 40):
            raise RuntimeError(f"driver view unavailable, got {stats}")
    return frame, {"args": [s.replace(str(game), "$GAME") for s in flags], "scene": stats}


def relative(path, output):
    return quote(os.path.relpath(path, output))


def table(rows):
    return "<table>" + "".join("<tr>"+"".join(f"<td>{html.escape(str(cell))}</td>" for cell in row)
                               + "</tr>" for row in rows) + "</table>"


def write_report(data, work, output):
    def figure(url, caption, window=None):
        frame = f' style="aspect-ratio:{window[2]-window[0]}/{window[3]-window[1]}"' if window else ""
        cls = ' class="pause"' if window == CLIENT["pause"] else ' class="client"' if window else ""
        return (f'<figure><figcaption>{caption}</figcaption><div{frame}>'
                f'<img{cls} src="{url}" alt="{caption}"></div></figure>')

    parts = ["""<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src 'self' file:; style-src 'unsafe-inline'">
<title>OpenBus visual review</title>
<style>
html {font:16px/1.45 system-ui,sans-serif; color:#24201b;background:#fff}
body {margin:0 auto;max-width:1500px;padding:1.8em 3vw}
p {max-width:86ch} code,pre,td {font:14px/1.5 monospace;overflow-wrap:anywhere}
pre {white-space:pre-wrap;max-width:108ch}
a {color:#782900} header {border-top:6px solid #ff7e15} h2 {margin-bottom:0}
header,section {padding-bottom:1.4em;border-bottom:1px solid #9c9388}
nav {display:flex;gap:.4em 1.4em;flex-wrap:wrap}
.pair {display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:1em}
figure {margin:1em 0 0} figcaption {font-weight:600;margin-bottom:.35em}
figure div {overflow:hidden;position:relative} img {display:block;width:100%}
img.pause,img.client {position:absolute;left:0;top:0}
img.pause {width:274.285714%;margin:-21.428571% 0 0 -87.142857%}
img.client {width:100.422833%;margin:-2.008456% 0 0 -.211416%}
table {border-collapse:collapse;margin:.6em 0;display:block;overflow:auto}
td {padding:.24em 1.2em .24em .4em;border-bottom:1px solid #ddd;white-space:nowrap}
tr:first-child td {font-weight:bold;background:#f4f2ee}
.pass {color:#13612a} .fail {color:#a41018}
@media(max-width:760px){.pair {display:block}body{padding:1em 3vw}}
</style><header><h1>OpenBus visual review</h1>
<p>Checks target individual defects. A passing check does not establish full visual parity.
Images marked for review have no numeric acceptance test. Open an image in a new tab for full size.</p>
<p>The mean absolute error (MAE) is the mean distance between corresponding RGB channels on a
0–255 scale. Lower is better. Exact pixels require all channels to match. No registration,
resizing, brightness adjustment or exclusion of differing text is performed in the comparison.</p>""",
             f'<p>Executable SHA-256 <code>{data["binary"]}</code></p><nav>']
    for name in data["views"]:
        parts.append(f'<a href="#{name}">{html.escape(DESCRIPTIONS[name])}</a>')
    parts.append("</nav></header>")
    for name, view in data["views"].items():
        parts.append(f'<section id="{name}"><h2>{html.escape(DESCRIPTIONS[name])}</h2>')
        check = view.get("check")
        if check:
            label = "Pass" if check["pass"] else "Fail"
            parts.append(f'<strong class="{label.lower()}">{label}</strong>')
        else:
            parts.append("Review")
        if view.get("scene", {}).get("vehicle_body") == "partial":
            parts.append("<p>The installed vehicle is partially readable. Missing parts are included in this comparison.</p>")
        parts.append('<div class="pair">')
        if "original" in view:
            parts.append(figure(view["original"], "Original client", view.get("crop")))
        elif "before" in view:
            parts.append(figure(view["before"], "Earlier OpenBus build"))
        parts.append(figure(f"{name}.png", "Current OpenBus build", CLIENT.get(name)))
        parts.append("</div>")
        if "errors" in view:
            rows = [("Region", "MAE", "Exact %", "Original median", "OpenBus median")]
            for region, result in view["errors"].items():
                rows.append((region, result["mae"], result["exact_pct"],
                             result["reference_median"], result["linux_median"]))
            parts.append(table(rows))
        if check:
            rows = [("Measurement", "Earlier OpenBus build", "Current OpenBus build")]
            for key, value in check.items():
                rows.append((key, view.get("before_check", {}).get(key, "–"), value))
            parts.append(table(rows))
        if "args" in view:
            parts.append("<details><summary>Arguments and scene counters</summary><pre>" +
                         html.escape(json.dumps({k:view[k] for k in ("args", "scene")}, indent=2)) +
                         "</pre></details>")
        parts.append('</section>')
    parts.append("</html>\n")
    (work/"index.html").write_text("\n".join(parts), encoding="utf-8")
    (work/"visual.json").write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    for path in sorted(work.iterdir(), key=lambda p:p.name=="index.html"):
        if path.is_file() and path.suffix in (".json", ".html", ".png"):
            path.replace(output/path.name)


def check_view(name, frame, work):
    if name in {"rear", "angle"}:
        return rear_checks(frame, name=="angle")
    if name == "start":
        return startup_checks(frame)
    if name == "pause":
        return pause_checks(frame)
    if name == "clear":
        stats = difference(picture(work/"drive.png"), frame)
        return {"pass": stats["exact_pct"] == 100 and stats["mae"] == 0, **stats}
    if name == "wide":
        pixels = frame.load()
        good = pixels[182, 377] == pixels[1183, 377] == BACKGROUND
        good &= pixels[183, 377] == pixels[1182, 377] == SURFACE
        good &= pixels[682, 377] == (70, 82, 94)
        return {"pass": good, "left_margin": 183, "right_margin": 183}
    if name == "small":
        return pause_checks(frame)
    return None


def run(args, host, game, output, work):
    views = {}
    evidence = {"binary": hashlib.sha256(host.read_bytes()).hexdigest(), "views": views}
    for name, (size, flags) in cases(game, args.situation_dir).items():
        frame, view = snapshot(host, game, work, name, size, flags)
        views[name] = view
        check = check_view(name, frame, work)
        if name in waiting.STOPS:
            check = waiting.check(game, name, work/"state"/f"{name}.json")
        if check is not None:
            view["check"] = check
        if args.reference and name in REFERENCE:
            source, crop, _ = REFERENCE[name]
            ref = (args.reference/source).resolve(strict=True)
            original = picture(ref)
            view["original"] = relative(ref, output)
            if crop and original.size == (950, 693):
                view["crop"] = crop
            view["errors"] = compare(name, original, frame)
        print(name, check if check else "review", flush=True)
    roads = subprocess.run([sys.executable, ROOT/"tests/world/road_views.py",
                            "--game-dir", game, "--build", host.parent, "--output", work,
                            *(["--situation-dir", args.situation_dir] if args.situation_dir else [])],
                           cwd=work, timeout=295)
    if not (work/"road-checks.json").is_file():
        raise RuntimeError(f"road views failed with code {roads.returncode}")
    road_data = json.loads((work/"road-checks.json").read_text(encoding="utf-8"))
    for name, check in road_data.items():
        views[Path(name).stem] = {"check": check}
    if args.before:
        for name, view in views.items():
            path = args.before / f"{name}.png"
            if path.is_file() and "original" not in view and name != "clear":
                old = picture(path, picture(work/f"{name}.png").size)
                view["before"] = relative(path, output)
                prior = check_view(name, old, work)
                if name in waiting.STOPS and path.with_suffix(".json").is_file():
                    prior = waiting.check(game, name, path.with_suffix(".json"))
                if name in ("grundorf-4176", "berlin-linie5-road"):
                    sys.path.insert(0, str(ROOT/"tests/world"))
                    import road_views
                    prior = (road_views.grundorf if name.startswith("grundorf") else road_views.berlin)(old.load())
                if prior:
                    view["before_check"] = prior
    if evidence["binary"] != hashlib.sha256(host.read_bytes()).hexdigest():
        raise RuntimeError("the executable changed during comparison, rerun on one build")
    write_report(evidence, work, output)
    print(output/"index.html", flush=True)
    return 1 if roads.returncode or any("check" in v and not v["check"]["pass"] for v in views.values()) else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--situation-dir", type=Path, help="Folder of saved situations inside the game root")
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--reference", type=Path, help="local folder of original captures, see docs/visual-parity.md")
    parser.add_argument("--before", type=Path, help="optional earlier OpenBus captures with matching filenames")
    args = parser.parse_args()
    game = args.game_dir.resolve(strict=True)
    host = (args.build/("omsi-native.exe" if os.name == "nt" else "omsi-native")).resolve(strict=True)
    output = args.output.resolve()
    for tree in (game, args.reference, args.before):
        if tree and (tree.resolve() == output or tree.resolve() in output.parents):
            parser.error("the report needs a separate directory outside the installation and input images")
    with host.open("rb") as binary:
        signature = b"MZ" if os.name == "nt" else b"\x7fELF"
        if binary.read(len(signature)) != signature:
            parser.error("expected an OpenBus executable for this platform")
    sys.dont_write_bytecode = True
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="capture-", dir=output) as work:
        return run(args, host, game, output, Path(work))


if __name__ == "__main__":
    raise SystemExit(main())
