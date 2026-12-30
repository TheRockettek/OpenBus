"""Local, self-contained layout for comparing existing ride captures."""
from html import escape
from urllib.parse import quote


def case_panel(case, result):
    name = quote(case["ride"], safe="")
    title = escape(case["ride"].replace("-", " ").title())
    effect = escape(case.get("response", "all three responses").replace("-", " "))
    fitted = case.get("response") == "junction-grades"
    label = "Fitted" if fitted else "100%"
    if fitted:
        effect = "junction slopes"
    if case.get("response") == "auto-clearance":
        effect = "AUTO clearance"
        label = "Predictive"
    before, after = result["vanilla"], result["full"]
    rows = []
    for i, (old, new) in enumerate(zip(before["load_N"], after["load_N"], strict=True)):
        wheel = f"{i // 2} {'left' if i % 2 == 0 else 'right'}"
        rows.append(f"<tr><th scope=row>{wheel}</th><td>{old:,.0f}</td><td>{new:,.0f}</td>"
                    f"<td>{new - old:+,.0f}</td></tr>")
    rear = ""
    if case.get("min_tail_riders"):
        rear = (f'<li><b>{after["tail_riders"]} in rear section</b>'
                f'Rear load change {result["tail_load_change_N"] / 1000:+.2f} kN</li>')
    if "height_span_m" in before:
        rear = (f'<li><b>{before["height_span_m"] * 1000:.0f} → '
                f'{after["height_span_m"] * 1000:.0f} mm</b>Road height range at the wheels</li>')
    if "left_shift_m" in result:
        rear += (f'<li><b>{result["left_shift_m"] * 100:.1f} cm left</b>'
                'Front axle displacement from Vanilla</li>')
    return f"""
<section>
  <h2>{title}</h2>
  <p>{escape(case["purpose"])} · Tick {case["frames"]:,}</p>
  <div class="compare">
    <div>
      <div class="image">
        <img src="{name}-full.png" alt="{title} with {effect} enabled" loading="lazy">
        <img class="base" src="{name}-vanilla.png" alt="{title} in Vanilla" loading="lazy">
      </div>
      <input type="range" value="50" min="0" max="100" aria-label="Vanilla share for {title}">
      <div class="ends"><a href="{name}-vanilla.png">Vanilla</a>
        <a href="{name}-full.png">{label} · {effect}</a></div>
    </div>
    <div>
      <ul>
        <li><b>{before["speed_mps"] * 3.6:.2f} → {after["speed_mps"] * 3.6:.2f} km/h</b>
          Speed at capture</li>
        <li><b>{before["onboard"]} → {after["onboard"]} riders</b>
          Distance {before["distance_m"]:.2f} → {after["distance_m"]:.2f} m</li>
        {rear}
      </ul>
      <table>
        <caption>Wheel loads in newtons</caption>
        <thead><tr><th>Axle</th><th>Vanilla</th><th>{label}</th><th>Change</th></tr></thead>
        <tbody>{"".join(rows)}</tbody>
      </table>
      <p>{result["enabled_changed_pixels"]:,} changed pixels with {effect} enabled</p>
      <a href="{name}-comparison.json">Measurements</a> ·
      <a href="{name}-off.png">Off control</a> ·
      <a href="{name}-full.json">Scene</a>
    </div>
  </div>
</section>"""


def document(comparisons):
    """Called only after the runner has verified all controls in the group."""
    panels = "".join(case_panel(case, result) for case, result in comparisons)
    return """<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>OpenBus ride comparison</title>
<style>
*{box-sizing:border-box} body{margin:0;background:#101a24;color:#d7e1ea;font:16px/1.45 system-ui,sans-serif}
main{margin:auto;padding:clamp(14px,3vw,46px);max-width:1520px}a{color:#9ed6ff;text-underline-offset:.2em}
h1,h2,caption,b{color:#fff}h1,h2,p{margin:0 0 .6rem}h1{font-size:clamp(26px,3vw,40px)}
section{margin:2rem 0;padding-top:1.5rem;border-top:1px solid #38536a}
section p,li{color:#b3c6d8}small{color:#84e6bf;font-weight:650;letter-spacing:.07em}
.compare{display:grid;grid-template-columns:minmax(0,1.8fr) minmax(350px,1fr);gap:2rem;margin-top:1rem}
.image{position:relative;--split:50%;border-radius:6px;overflow:hidden}
.image::after{content:"";position:absolute;inset:0 auto 0 var(--split);border-left:2px solid white}
img{width:100%;display:block}.base{position:absolute;inset:0;clip-path:inset(0 calc(100% - var(--split)) 0 0)}
input{width:100%;margin:10px 0 0;accent-color:#9ed6ff;cursor:ew-resize;min-height:24px}
.ends{display:flex;justify-content:space-between;gap:1rem}.ends a:last-child{text-align:right}
ul{margin:0;padding:0;display:flex;flex-wrap:wrap;gap:.7rem 1.6rem;list-style:none}
li,table{font-size:14px}b{display:block;font-size:17px}
table{border-collapse:collapse;width:100%;margin:1rem 0;font-variant-numeric:tabular-nums}
th,td{border-bottom:1px solid #38536a;padding:.38rem;text-align:right}th:first-child,caption{text-align:left}
caption{font-weight:650;margin-bottom:.4rem}td:last-child{color:#9ed6ff}
@media(max-width:900px){.compare{grid-template-columns:1fr;gap:1.2rem}}
</style>
<main>
<small>OPENBUS · DRIVING CHECKS</small>
<h1>Ride comparison</h1>
<p>All disabled controls matched Vanilla in image, wheel data and draw counts.</p>
<p>Drag the slider or use the arrow keys to compare each pair. The left side shows Vanilla.</p>
""" + panels + """
</main>
<script>
for (const slider of document.querySelectorAll("input[type=range]")) {
  function show() { slider.previousElementSibling.style.setProperty("--split", slider.value + "%"); }
  slider.addEventListener("input", show);
  show();
}
</script>
</html>
"""
