"""Acceptance criteria and an offline comparison for complete driving services."""
from collections import Counter
from html import escape
import math
from urllib.parse import quote


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


MODES = {"vanilla": [], "fitted": ["--junction-grades"],
         "predictive": ["--junction-grades", "--auto-clearance"]}


def inspect(audit, expected, mode):
    require(audit["schema"] == "openbus-route-audit/v1" and audit["map"] == "Berlin-Spandau"
            and audit["body_checks"] and audit["junction_grades"] is (mode != "vanilla")
            and audit["auto_clearance"] is (mode == "predictive")
            and not any(audit[k] for k in ("tyre_response", "suspension_response", "passenger_balance")),
            f"{mode} has the wrong map or driving settings")
    require(audit["end_reason"] == "parked" and audit["parked"] and not audit["resets"]
            and audit["served"] == audit["expected"] == expected and not audit["guide_issues"],
            f"{mode} missed scheduled calls or failed to park")
    visits = audit["visits"]
    require(expected > 0 and [v["stop"] for v in visits] == list(range(expected)),
            f"{mode} has missing stop records")
    require(sum(v["boarded"] for v in visits) == audit["boarded"] == audit["alighted"]
            == sum(v["alighted"] for v in visits) > 0 and audit["onboard"] == 0,
            f"{mode} has inconsistent passenger totals")
    require(audit["wheel_samples"] == 4 * audit["ticks"] > 0 and not audit["missing_surface_ticks"]
            and not audit["omitted_samples"] and not audit["impacts"],
            f"{mode} has incomplete contact data or an impact")
    require(all(math.isfinite(audit[k]) and audit[k] >= 0
                for k in ("max_step_m", "max_travel_m", "max_axle_split_m", "distance_m"))
            and audit["distance_m"] > 0, f"{mode} has invalid wheel data or distance")
    wheels, overlaps = [], []
    for event in audit["events"]:
        if event["kind"] == "auto_overlap":
            tile = event["tile"]
            overlaps.append({"tile": tile["index"], "object": event["object"], "tick": event["peak"]})
        else:
            require(event["kind"] in ("step_m", "travel_m", "right_minus_left_m"),
                    f"{mode} has an unexpected event")
            wheels.append(event)
    return {"from": visits[0]["name"], "to": visits[-1]["name"], "calls": expected,
            "distance_m": audit["distance_m"], "boarded": audit["boarded"], "ticks": audit["ticks"],
            "step_m": audit["max_step_m"], "travel_m": audit["max_travel_m"],
            "wheel_events": len(wheels), "overlaps": overlaps}


def compare(case, vanilla, fitted, predictive):
    before = inspect(vanilla, case["calls"], "vanilla")
    after = inspect(fitted, case["calls"], "fitted")
    preview = inspect(predictive, case["calls"], "predictive")

    def identity(audit):
        return (audit["bus"], audit["schedule"], [(v["name"], v["run"]) for v in audit["visits"]])

    def bodies(data):
        return Counter((e["tile"], e["object"]) for e in data["overlaps"])

    def passenger_counts(audit):
        return [(v["boarded"], v["alighted"]) for v in audit["visits"]]

    require(identity(vanilla) == identity(fitted) == identity(predictive) and
            all(abs(before["distance_m"] - r["distance_m"]) < .01 * before["distance_m"]
                for r in (after, preview)),
            "The runs used different vehicles, services, stops or route lengths")
    for label, data in (("Fitted", after), ("Predictive", preview)):
        require(data["wheel_events"] == 0 and data["step_m"] < .18 and data["travel_m"] < .35,
                f'{label} needs review. Peak step {data["step_m"]:.3f} m, '
                f'peak travel {data["travel_m"]:.3f} m, {data["wheel_events"]} wheel events')
    require(bodies(after) <= bodies(before), "Fitted service introduced a new or repeated body overlap")
    require(not preview["overlaps"], "Predictive AUTO still has a body overlap")
    require(passenger_counts(fitted) == passenger_counts(predictive),
            "Predictive AUTO changed boarding or alighting counts at a stop")
    return {"vanilla": before, "fitted": after, "predictive": preview}


def panel(row):
    name = quote(row["id"], safe="")
    title = escape(row["title"])
    if row["status"] != "pass":
        return (f'<section><h2>{title}</h2><p class="warn">Review · {escape(row["error"])}</p>'
                f'<p>See the available {name} logs and audits in this folder.</p></section>')

    before, after, preview = row["vanilla"], row["fitted"], row["predictive"]
    def series(key, label, scale):
        lines = []
        for mode, data in (("Vanilla", before), ("Fitted", after), ("Predictive", preview)):
            width = min(100, data[key] / scale * 100)
            lines.append(f'<div class="bar"><span>{mode}</span><div><i style="width:{width:.3f}%"></i></div>'
                         f'<b>{data[key]:.3f} m</b></div>')
        return f'<div><h3>{label}</h3>{"".join(lines)}</div>'

    notes = "".join(f'<p class="warn">Overlap cleared in Predictive · '
                    f'Tile {int(e["tile"])} · Object {int(e["object"])} · Fitted tick {int(e["tick"]):,}</p>'
                    for e in after["overlaps"])
    return f"""<section>
<h2>{title}</h2>
<p>{escape(after["from"])} → {escape(after["to"])} · {after["calls"]} calls · {after["distance_m"]/1000:.2f} km</p>
<div class="pair">{series("step_m", "Largest road step", 3)}{series("travel_m", "Peak absolute wheel travel", 2)}</div>
<p>Wheel events <strong>{before["wheel_events"]} → {after["wheel_events"]} → {preview["wheel_events"]}</strong>
 · Predicted overlaps <strong>{len(before["overlaps"])} → {len(after["overlaps"])} → {len(preview["overlaps"])}</strong>
 · Boardings {before["boarded"]} → {after["boarded"]} → {preview["boarded"]}</p>
<p>Boarding and alighting counts matched Fitted at every stop.
Travel time changed by {(preview['ticks']-after['ticks'])*.02:+.2f} s.</p>
{notes}
<a href="{name}-vanilla.json">Vanilla audit</a> · <a href="{name}-fitted.json">Fitted audit</a> ·
<a href="{name}-predictive.json">Predictive audit</a>
</section>"""


def document(results):
    passed = [r for r in results if r["status"] == "pass"]
    calls = sum(r["fitted"]["calls"] for r in passed)
    return f"""<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>OpenBus · Berlin service checks</title>
<style>
*{{box-sizing:border-box}}body{{margin:0;background:#101a24;color:#c7d4e1;font:16px/1.5 system-ui,sans-serif}}
main{{margin:auto;max-width:1120px;padding:clamp(14px,4vw,48px)}}h1,h2,h3,p{{margin:0 0 .6rem}}
h1,h2,strong,b{{color:#fff}}h1{{font-size:clamp(26px,4vw,40px)}}h2{{font-size:22px}}h3{{font-size:15px}}
section{{padding:1.4rem 0;border-top:1px solid #425465;margin-top:1.5rem}}
.pair{{display:grid;grid-template-columns:1fr 1fr;gap:1.4rem;margin:1.1rem 0}}
.bar{{display:grid;grid-template-columns:70px 1fr 70px;align-items:center;gap:10px;font-size:14px}}
.bar div{{height:10px;background:#2b4154}}i{{display:block;height:100%;background:#90caff}}
.bar:nth-child(3) i{{background:#c6b0ff}}
.bar:last-child i{{background:#78dfbb}}b{{font-variant-numeric:tabular-nums;text-align:right}}
a{{color:#9ed6ff}}.warn{{color:#ffc56f}}small{{color:#83ebc4;font-weight:700;letter-spacing:.07em}}
@media(max-width:680px){{.pair{{grid-template-columns:1fr}}}}
</style>
<main><small>OPENBUS · ROUTE AUDITS</small><h1>Berlin service checks</h1>
<p><strong>{len(passed)} of {len(results)} services passed</strong> · {calls} scheduled calls per mode across passing services</p>
<p>Vanilla → Fitted junction slopes → Fitted with Predictive AUTO clearance.
Both fitted runs must finish with every wheel sampled, no wheel warnings, road steps under 18 cm and wheel travel under 35 cm.</p>
<p>Each run checks the swept body during AUTO without applying collision forces.
Predictive must clear all overlaps and retain each stop’s boarding and alighting counts.
<a href="manifest.json">Run settings</a> · <a href="results.json">Results</a></p>
{"".join(panel(r) for r in results)}</main></html>"""
