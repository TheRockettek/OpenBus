"""Render a local before/after gallery using the OpenBus desktop executable."""

import argparse
from html import escape
from pathlib import Path
import subprocess


# Keep the same map, clock, camera, simulation tick and output size for each pair.
CASES = [
    ("Shadows", "Look under the bus and along the road.", "--no-shadows", ""),
    ("World render scale", "Compare the lettering and edges of the bus at 50% and 100%.", "--render-scale 50", ""),
    ("HDR tone mapping", "Compare the bright sky and the darker side of the bus.", "", "--hdr"),
    ("Height fog", "Notice how the distant buildings fade into the air.", "", "--height-fog 0.8"),
    ("Atmospheric scattering", "Compare the sky colour and distant scenery.", "", "--scattering 1"),
    ("Panini projection", "Look at the windows and buildings near the edges of the frame.", "", "--panini 1"),
    ("Ambient occlusion", "Look at the shading where wheels, panels and the road meet.", "", "--ao 1"),
    ("Bloom", "Bright areas glow into nearby pixels. This example uses a low threshold.", "", "--bloom 0.8 --bloom-threshold 0.5 --bloom-radius 10"),
]
PAGE = """<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>OpenBus | Graphics comparisons</title>
<style>
*{box-sizing:border-box}body{margin:3vh auto;padding:0 18px;max-width:1280px;background:#11171e;color:#f1f6fa;font:16px system-ui}
header,footer{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
b{color:#92cbfa}h1{font-size:clamp(21px,3vw,30px);margin:8px 0}p{color:#bacdda}
select,button{background:#233341;color:white;padding:10px 14px;border:1px solid #4c6376;border-radius:6px;font:inherit}
figure{position:relative;margin:16px 0;touch-action:pan-y;cursor:ew-resize;--split:50%}
img{display:block;width:100%}#after{position:absolute;inset:0;clip-path:inset(0 0 0 var(--split))}
figure:after{content:"";position:absolute;top:0;bottom:0;left:var(--split);width:2px;background:white}
input{width:100%;accent-color:#92cbfa;margin:0 0 16px}button{cursor:pointer}
</style>
<header><div><b>OpenBus &nbsp; / &nbsp; Grundorf</b><h1>Graphics comparisons</h1></div>
<select id="choice" aria-label="Setting">OPTIONS</select></header>
<p id="note"></p>
<figure><img draggable="false" id="before" alt="Before"><img draggable="false" id="after" alt="After"></figure>
<input id="split" type="range" aria-label="Comparison divider" value="50">
<footer><button id="left"></button><button id="reset">Split view</button><button id="right"></button></footer>
<p>Drag across the image or move the slider. Choose Before or After to see the whole image.</p>
<script>
const get=id=>document.getElementById(id), fig=document.querySelector("figure"), slider=get("split");
function move(value){slider.value=value;fig.style.setProperty("--split",slider.value+"%")}
function show(){const option=get("choice").selectedOptions[0], data=option.dataset;
 get("before").src=data.a;get("after").src=data.b;get("note").textContent=data.note;
 get("left").textContent="Before  /  "+data.left;get("right").textContent="After  /  "+data.right;move(50)}
function drag(e){const r=fig.getBoundingClientRect();move((e.clientX-r.left)/r.width*100)}
fig.onpointerdown=e=>{fig.setPointerCapture(e.pointerId);drag(e)};
fig.onpointermove=e=>{if(fig.hasPointerCapture(e.pointerId))drag(e)};
get("choice").onchange=show;slider.oninput=()=>move(slider.value);
get("left").onclick=()=>move(100);get("right").onclick=()=>move(0);get("reset").onclick=()=>move(50);show()
</script></html>"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("game_dir", type=Path)
    parser.add_argument("output", type=Path, help="New local directory outside the installation")
    args = parser.parse_args()
    game = args.game_dir.resolve(strict=True)
    host = args.executable.resolve(strict=True)
    folder = args.output.resolve()
    if folder.is_relative_to(game):
        parser.error("Choose an output directory outside the installation")
    folder.mkdir(parents=True, exist_ok=False)
    images = {}

    def render(flags):
        if flags not in images:
            path = folder / f"view-{len(images)}.png"
            subprocess.run([host, "--game-dir", game, "--hidden", "--offline", "--no-audio",
                            "--map", "Grundorf", "--camera", "exterior", "--size", "1280x720",
                            "--no-ui", "--no-traffic", "--frames", "12", *flags.split(),
                            "--capture", path], check=True, timeout=120)
            images[flags] = path
        return images[flags]

    choices = []
    for title, note, before, after in CASES:
        a, b = render(before), render(after)
        if a.read_bytes() == b.read_bytes():
            print(f"Skipping {title}, no visible difference")
            continue
        if title == "World render scale":
            left, right = "50%", "100%"
        else:
            left = "Off"
            right = {"Height fog": "80%", "Bloom": "80%", "Ambient occlusion": "100%",
                     "Atmospheric scattering": "100%", "Panini projection": "100%"}.get(title, "On")
        choices.append(f'<option data-a="{a.name}" data-b="{b.name}" data-note="{escape(note)}" '
                       f'data-left="{left}" data-right="{right}">{escape(title)}</option>')
    if not choices:
        raise RuntimeError("No comparison produced a different image")
    (folder / "index.html").write_text(PAGE.replace("OPTIONS", "".join(choices)), encoding="utf-8")
    print(f"{len(choices)} comparisons in {folder}")


if __name__ == "__main__":
    main()
