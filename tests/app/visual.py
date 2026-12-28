#!/usr/bin/env python3
"""Local visual checks. Read installed content through the native ELF host only.

The HTML stays next to the captures. A supplied reference directory is read
only. Neither the launcher nor the Windows program is part of these checks.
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
ORANGE = (255, 126, 21)
RUST = (150, 42, 3)
GOLD = (255, 170, 0)
PAUSE = ((46, 51), (136, 49), (224, 49), (312, 49), (400, 49))
START = {
    "banner": (0, 0, 390, 90), "portrait": (23, 145, 137, 297),
    "driver": (158, 160, 446, 276), "time": (60, 350, 413, 469),
    "map choice": (540, 15, 891, 155), "map preview": (540, 199, 891, 465),
    "information": (540, 526, 891, 677), "commands": (0, 698, 950, 730),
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
    "pause": ("test.png", None, {f"button {i+1}": (30, y, 385, y+h) for i, (y, h) in enumerate(PAUSE)}),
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
    client = im.crop(CLIENT["pause"])
    rgb = client.load()
    spans, text, valid = [], [], True
    for y, height in PAUSE:
        spans.append(sum(rgb[x, y] == RUST for x in range(420)))
        text.append(coverage(client, (30, y, 385, y+height), lambda r,g,b: min(r,g,b)>180))
        valid &= (rgb[29,y] == rgb[385,y] == rgb[30,y-1] == rgb[30,y+height] == ORANGE and
                  rgb[30,y] == rgb[384,y+height-1] == RUST)
    return {"pass": valid and spans == [355]*5 and all(.012 < n < .14 for n in text),
            "widths": spans, "white_text_fraction": text}


def startup_checks(im):
    rgb = im.load()
    dividers = ((472, 43), (475, 397), (474, 630), (284, 315), (835, 481), (735, 692))
    blank = ((448, 231), (360, 302), (42, 546), (912, 176))
    palette = all(rgb[p] == ORANGE for p in dividers) and all(rgb[p] == GOLD for p in blank)
    contrast = {key: round(sum(ImageStat.Stat(im.crop(START[key])).stddev)/3, 2)
                for key in ("banner", "portrait", "map preview")}
    ink = coverage(im, (544, 528, 868, 568), lambda r,g,b: g < 130)
    return {"pass": palette and min(contrast.values()) > 18 and ink > .02,
            "palette_and_dividers": palette, "content_stddev": contrast, "description_ink": ink}


def cases(game):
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
        "cab": ((946, 672), ["--no-ui", "--situation", "Linie 5.osn", "--camera", "cab", "--frames", "30"]),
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
    target = work / f"{name}.png"
    flags = ["--hidden", "--no-audio", "--no-traffic", "--size", f"{size[0]}x{size[1]}", *args]
    if name in waiting.STOPS:
        flags += ["--scene-report", f"{name}.json"]
    run = subprocess.run([host, "--game-dir", game, *flags, "--capture", target],
                         env=env, cwd=folder, capture_output=True, text=True, errors="replace", timeout=240)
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
<title>Native Linux visual review</title>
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
</style><header><h1>Native Linux visual review</h1>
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
            parts.append(figure(view["before"], "Earlier Linux build"))
        parts.append(figure(f"{name}.png", "Current Linux build", CLIENT.get(name)))
        parts.append("</div>")
        if "errors" in view:
            rows = [("Region", "MAE", "Exact %", "Original median", "Linux median")]
            for region, result in view["errors"].items():
                rows.append((region, result["mae"], result["exact_pct"],
                             result["reference_median"], result["linux_median"]))
            parts.append(table(rows))
        if check:
            rows = [("Measurement", "Earlier Linux build", "Current Linux build")]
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
        good = pixels[182, 377] == pixels[1183, 377] == (26, 21, 17)
        good &= pixels[183, 377] == pixels[1182, 377] == GOLD and pixels[683, 377] == ORANGE
        return {"pass": good, "left_margin": 183, "right_margin": 183}
    if name == "small":
        # No part of the quit row may be lost at the minimum 480 x 270.
        spans = [sum(frame.getpixel((x, y)) == RUST for x in range(480)) for y in (26, 75, 123, 171, 219)]
        return {"pass": all(191 <= width <= 195 for width in spans), "widths": spans}
    return None


def run(args, host, game, output, work):
    views = {}
    evidence = {"binary": hashlib.sha256(host.read_bytes()).hexdigest(), "views": views}
    for name, (size, flags) in cases(game).items():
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
                            "--game-dir", game, "--build", host.parent, "--output", work],
                           cwd=work, timeout=540)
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
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--reference", type=Path, help="local folder of original captures, see docs/visual-parity.md")
    parser.add_argument("--before", type=Path, help="optional earlier Linux captures with matching filenames")
    args = parser.parse_args()
    game = args.game_dir.resolve(strict=True)
    host = (args.build/"omsi-native").resolve(strict=True)
    output = args.output.resolve()
    for tree in (game, args.reference, args.before):
        if tree and (tree.resolve() == output or tree.resolve() in output.parents):
            parser.error("the report needs a separate directory outside the installation and input images")
    with host.open("rb") as binary:
        if binary.read(4) != b"\x7fELF":
            parser.error("expected a native ELF host")
    sys.dont_write_bytecode = True
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="capture-", dir=output) as work:
        return run(args, host, game, output, Path(work))


if __name__ == "__main__":
    raise SystemExit(main())
