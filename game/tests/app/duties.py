"""Exercise scheduled handover through the native host and journal."""
from __future__ import annotations

import csv
import re


def test_duties(run, metrics, require, out, berlin):
    def rows(*args):
        return list(csv.DictReader(run(*args).splitlines(), delimiter="\t"))

    start = ["--time", "04:08:10"]
    table = rows(*start, "--list-duties")
    require(len(table) == 1 and table[0]["line"] == "76" and table[0]["file"] == "76.ttl", "active trip")
    d = table[0]
    require(d["next_stop"] == "Nordspitze" and d["stop"] == "2" and 11.5 < float(d["kmh"]) < 12.0,
            "recorded clock and platform")
    stops = rows(*start, "--duty-stops", d["id"])
    require([s["index"] for s in stops] == [str(i) for i in range(2, 8)] and stops[1]["stop"] == "Elsterplatz"
            and stops[1]["arrival"] == "04:10:11" and stops[1]["relief"] == "1", "remaining relief rows")
    options = [*start, "--take-duty", d["id"]]
    run("--take-duty", 0, status=1)
    run(*start, "--take-duty", 123456, status=1)
    run(*options, "--spawn", 0, status=1)
    run(*options, "--schedule", "none", status=1)
    run(*options, "--match-trip", status=1)
    run(*options, "--cold", status=1)
    run(*options, "--headless", "--manual", "--frames", 2, status=1)
    run("--relief-stop", 1, status=1)
    for i in (0, 1, 8, 100):
        run(*options, "--headless", "--relief-stop", i, "--frames", 1, status=1)

    part = out / "service-half.omsi"
    resumed = out / "service-end.omsi"
    full = out / "service-full.omsi"
    started = metrics(run(*options, "--headless", "--frames", 325, "--autodrive", "--save", part),
                      duty_stop=2, duty_object=129, duty_service_day="1992-06-01", duty_clock="04:08:10",
                      traction_ready=1, scheduled_buses=0, peak_scheduled_buses=0)
    require(3.2 < float(started["duty_speed_mps"]) < 3.3, "rolling start speed")
    metrics(run("--headless", "--resume", part, "--frames", 275, "--save", resumed), ticks=600)
    run(*options, "--headless", "--autodrive", "--frames", 600, "--save", full)
    require(resumed.read_bytes() == full.read_bytes(), "moving service replay")
    text = part.read_text()
    state = re.search(r'^@duty "D1 [^"\n]+"$', text, flags=re.MULTILINE)
    require(state and len(re.findall("^@duty ", text, flags=re.MULTILINE)) == 1, "one handoff record")
    bad = out / "service-invalid.omsi"
    for replacement in (state[0].replace(" 129 ", " 128 "), state[0].replace("1992-06-01", "1992-05-31"),
                        state[0].replace("D1 ", "D3 "), state[0] + "\n" + state[0]):
        bad.write_text(text.replace(state[0], replacement))
        run("--headless", "--resume", bad, status=1)
    run("--headless", "--resume", part, "--take-duty", d["id"], status=1)
    book = out / "relief.logbook"
    metrics(run(*options, "--verify-trip", "--stop-report", "--collisions", "--logbook", book),
            trip_verification="passed", served=6, calls=6, scheduled_buses=0, impacts=0)
    metrics(run("--inspect-driver", "--logbook", book), native_completed=1, native_stops=6)
    metrics(run(*options, "--relief-stop", 3, "--verify-trip", "--stop-report"),
            trip_verification="passed", served=5, calls=5, duty_stop=3, duty_object=763, duty_clock="04:10:11")
    metrics(run(*options, "--trip-count", 2, "--verify-trip", "--stop-report"),
            trip_verification="passed", served=12, calls=12, tour_trips=2)
    if berlin:
        clock = ["--map", "Berlin-Spandau", "--date", "1992-06-01", "--time", "00:01"]
        night = rows(*clock, "--list-duties")
        require(len(night) >= 2, "Berlin overnight timetable")
        previous = next(d for d in night if d["service_day"] == "1992-05-31" and d["boarding"] == "1")
        later = rows(*clock, "--duty-stops", previous["id"])
        require(later and later[0]["departure"].startswith("24:"), "24-hour label")
        metrics(run(*clock, "--take-duty", previous["id"], "--headless", "--frames", 12, "--save", part),
                duty_clock="00:01:00", duty_service_day="1992-05-31")
        metrics(run("--resume", part, "--headless", "--frames", 12), ticks=24, duty_service_day="1992-05-31")
    print("Live departures, rolling start, relief, onward service, driver credit and recovery passed", flush=True)
