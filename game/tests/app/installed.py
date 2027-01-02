#!/usr/bin/env python3
"""End-to-end, opt-in checks for the native runtime and local content."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import math
from pathlib import Path
import os
import re
import struct
import subprocess
import tempfile
import zlib

from overlays import test_timetable_overlay
from outputs import protected_output
from benchmarks import test_benchmarks
from duties import test_duties
from reports import test_reports

ROOT = Path(__file__).resolve().parents[2]


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def png(file, width, height):
    data = file.read_bytes()
    require(data.startswith(b"\x89PNG\r\n\x1a\n"), "PNG signature")
    pos = 8
    parts = []
    while pos + 12 <= len(data):
        size, tag = struct.unpack_from(">I4s", data, pos)
        end = pos + 8 + size
        require(end + 4 <= len(data), "PNG chunk extent")
        require(zlib.crc32(data[pos+4:end]) == struct.unpack_from(">I", data, end)[0], "PNG checksum")
        if tag == b"IHDR":
            require(struct.unpack_from(">IIBB", data, pos+8) == (width, height, 8, 6), "RGBA8 capture extent")
        if tag == b"IDAT":
            parts.append(data[pos+8:end])
        pos = end + 4
        if tag == b"IEND":
            break
    pixels = zlib.decompress(b"".join(parts))
    require(len(pixels) == (4 * width + 1) * height, "PNG row count")
    require(len(set(pixels)) > 64 and len(data) > 5000, "capture has little image detail")
    return data


def test(game, build, out, desktop, berlin):
    exe = build / ("omsi-native.exe" if os.name == "nt" else "omsi-native")
    env = dict(os.environ, OPENBUS_DIR=str(game), SDL_VIDEO_DRIVER="offscreen",
               MESA_SHADER_CACHE_DISABLE="true", OPENBUS_VULKAN_SOFTWARE="1", SDL_AUDIO_DRIVER="dummy")
    env["XDG_STATE_HOME"] = str(out / "state")
    if os.name == "nt":
        env.pop("SDL_VIDEO_DRIVER", None)
        env.pop("OPENBUS_VULKAN_SOFTWARE", None)
        require(exe.read_bytes()[:2] == b"MZ", "a Windows PE executable is required")
    else:
        require(exe.read_bytes()[:4] == b"\x7fELF", "a Linux ELF executable is required")
        deps = subprocess.run(["readelf", "-d", exe], text=True, check=True, capture_output=True).stdout.lower()
        require(not any(item in deps for item in ("wine", "proton", ".dll")), "compatibility dependency")

    def run(*args, status=0, program=exe):
        cmd = [str(program), *map(str, args)]
        result = subprocess.run(cmd, cwd=out, env=env, timeout=285, text=True, encoding="utf-8", capture_output=True)
        require(result.returncode == status, f"{cmd} exited {result.returncode}, expected {status}\n"
                f"{result.stdout[-1300:]}\n{result.stderr[-1300:]}")
        if status == 1:
            require("omsi-native:" in result.stderr, "failure was not diagnosed by the native host")
        return result.stdout

    def metrics(text, **expected):
        values = dict(re.findall(r"(?:^|\s)([a-z0-9_]+)=([^\s]+)", text, re.MULTILINE))
        for key, value in expected.items():
            require(values.get(key) == str(value), f"expected {key}={value}\n{text[-1200:]}")
        return values

    test_benchmarks(run, metrics, require, out, desktop)
    test_duties(run, metrics, require, out, berlin)
    test_reports(run, metrics, require, out, game, desktop)
    require(len(run("--list-saves").splitlines()) == 1, "empty save list")
    run("--headless", "--frames", 430, "--autodrive", "--save-slot", "Spätdienst 1")
    metrics(run("--headless", "--load-slot", "Spätdienst 1", "--frames", 70, "--save-slot", "quick"), ticks=500)
    direct = out / "direct-slot.omsi"
    run("--headless", "--frames", 500, "--autodrive", "--save", direct)
    stored = out / "state/omsi-native/quick.omsi"
    require(direct.read_bytes() == stored.read_bytes(), "named replay")
    saved = {row["name"]: row for row in csv.DictReader(run("--list-saves").splitlines(), delimiter="\t")}
    require(saved["quick"]["ticks"] == "500" and saved["Spätdienst 1"]["clock"] == "12:00:08",
            "journey preview")
    require(len(run("--list-cards").splitlines()) == 1, "empty driver list")
    portrait = out / "portrait.tga"
    portrait.write_bytes(bytes((0, 0, 2)) + bytes(9) + struct.pack("<HHBB", 8, 4, 24, 32) + bytes(range(96)))
    created = metrics(run("--create-card", "Route Ü", "--birthday", "1968-02-29", "--gender", "F",
                           "--date", "1990-01-01", "--portrait", portrait), revision=1, portrait=1)
    identity = created["card_id"]
    folder = out / "state/omsi-native/drivers"
    card, book = folder / (identity + ".omd"), folder / (identity + ".logbook")
    original = card.read_bytes()
    require(protected_output(card) and len(original) > 65536 and str(portrait).encode() not in original,
            "portrait storage")
    run("--create-card", "Route Ü", status=1)
    run("--edit-card", identity, "--portrait", direct, status=1)
    run("--edit-card", identity, "--birthday", "1989-02-29", status=1)
    run("--headless", "--frames", 10, "--trace", card, status=1)
    require(card.read_bytes() == original, "a rejected operation damaged the driver card")
    metrics(run("--inspect-driver", "--driver-card", identity), native_journeys=0, portrait=1)
    saved_card = out / "card.omsi"
    run("--headless", "--driver-card", "Route Ü", "--autodrive", "--frames", 180, "--save", saved_card)
    saved_data = saved_card.read_bytes()
    require(("card-" + identity).encode() in saved_data and b"1968-02-29" not in saved_data and
            "Route Ü".encode() not in saved_data and str(book).encode() not in saved_data, "saved driver metadata")
    require(not book.exists(), "zero-stop drive recorded")
    run("--create-card", "Second")
    run("--headless", "--driver-card", "Second", "--resume", saved_card, "--frames", 5, status=1)
    run("--headless", "--resume", saved_card, "--frames", 5)
    require(not book.exists(), "unexpected recording")
    metrics(run("--edit-card", identity, "--card-name", "Evening"), portrait=1, revision=2)
    run("--headless", "--driver-card", "Evening", "--resume", saved_card, "--frames", 20)
    metrics(run("--driver-card", identity, "--inspect-driver"), native_journeys=0, native_ticks=0,
            revision=2, portrait=1, marker="F", hired="1990-01-01", birthday="1968-02-29")
    require(not book.exists(), "zero-stop continuation recorded")
    metrics(run("--edit-card", "Evening", "--archived", "yes"), revision=3, archived=1)
    run("--driver-card", "Evening", "--headless", "--frames", 1, status=1)
    metrics(run("--edit-card", identity, "--archived", "no"), revision=4, archived=0, portrait=1)
    require(not book.exists(), "archive affected logbook")
    listing = run("--list-cards")
    require("Evening" in listing and "Route Ü" not in listing and "1968-02-29" not in listing, "card list privacy")
    print("Driver cards, portrait, identity, interrupted duty and checkpoint privacy passed", flush=True)
    run("--headless", "--coupling", 1, "--frames", 1, status=1)
    controls_profile = ROOT / "examples/wheel.controls"
    require("axis steer 0" in run("--check-controls", controls_profile), "controls profile")
    sample_profile = out / "wheel.controls"
    sample_profile.write_bytes(controls_profile.read_bytes())
    run("--headless", "--frames", 1, "--controls", sample_profile, "--trace", sample_profile, status=1)
    require(sample_profile.read_bytes() == controls_profile.read_bytes(), "profile protection")
    originals = run("--list-presets").splitlines()
    require(originals and originals[0].startswith("preset\tsettings"), "option preset inventory")
    choices = [line.split("\t")[0] for line in originals[1:]]
    for preset_name in choices:
        values=run("--inspect-settings", "--preset", preset_name, "--volume", .375, "--no-traffic")
        require(all(v in values for v in ("volume=0.375 (command line)", "cars=0 (command line)",
                                          "buses=0 (command line)")),
                "preset override precedence")
    portable = out/"tuning.omsp"
    clone = out/"copied.omsp"
    args=["--max-fps", 60, "--particle-limit", 0, "--mirror-size", 128, "--no-traffic-audio",
          "--ticket-mode", 0, "--passenger-factor", 140]
    run("--inspect-settings", *args, "--save-settings", portable)
    run("--inspect-settings", "--settings", portable, "--save-settings", clone)
    require(portable.read_bytes()==clone.read_bytes(), "preference round trip")
    metrics(run("--settings", portable, "--headless", "--frames", 1), ticket_mode=0, passenger_factor=140)
    run("--headless", "--settings", portable, "--trace", portable, "--frames", 1, status=1)
    require(portable.read_bytes()==clone.read_bytes(), "active settings overwritten")
    run("--inspect-settings", "--preset", "../options.cfg", status=1)
    profiles = run("--list-drivers").splitlines()
    if "OMSI-Fan.odr" in profiles:
        # Exercise a read-only import without printing private driver data.
        profile = game / "Drivers" / "OMSI-Fan.odr"
        before = profile.read_bytes()
        text = run("--driver", profile.name, "--inspect-driver")
        require("imported=1" in text and "original_hectometres=" in text, "read stock ODR")
        require(profile.read_bytes() == before, "driver profile changed")
    run("--driver", "../Drivers/No.odr", "--inspect-driver", status=1)
    run("--driver", "Invalid\nname", "--inspect-driver", status=1)
    run("--headless", "--frames", 1, "--logbook", sample_profile, status=1)
    require(sample_profile.read_bytes() == controls_profile.read_bytes(), "unrelated logbook path")
    log = out / "native.logbook"
    run("--headless", "--frames", 1, "--logbook", log, "--trace", log, status=1)
    run("--headless", "--dewpoint", "-101", status=1)
    maps = run("--list-maps").splitlines()
    buses = run("--list-buses").splitlines()
    require("Grundorf" in maps and "MAN_SD202/MAN_D92.bus" in buses, "reference data missing")
    summer = run("--inspect-sky", "--date", "1992-06-01", "--time", "12:00")
    sunlight = metrics(summer, sky_warnings=0, dst_hours=1, timezone_hours=1)
    require(len([s for s in summer.splitlines() if re.match(r"^\d\d:\d\d\t", s)]) == 24, "hourly sky")
    require(math.isclose(float(sunlight["sun_altitude_deg"]), 56.81127, abs_tol=.001), "Grundorf summer sun")
    winter = metrics(run("--inspect-sky", "--date", "1992-12-21", "--time", "12:00"), dst_hours=0)
    require(math.isclose(float(winter["sun_altitude_deg"]), 14.68536, abs_tol=.001), "Grundorf winter sun")
    require("Nordspitze Bauernhof" in run("--list"), "spawn catalog")
    require("76\tyes\t" in run("--list-lines"), "timetable catalog")
    require("Bauernhof" in run("--list-lines", "--schedule", "76.ttl"), "service detail")
    for bus in ("London Citybus 200/C200_Voith_10.8m.bus", "London Citybus 200/C200_ZF_10.8m.bus",
                "London E200MMC/E200MMC_DD_LDN.bus"):
        if not (game / "Vehicles" / bus).is_file():
            continue
        trace = out / (Path(bus).stem + "-doors.csv")
        result = run("--headless", "--map", "Grundorf", "--bus", "Vehicles/" + bus,
                     "--schedule", "76.ttl", "--tour", 0, "--trip", 0, "--time", "04:07",
                     "--spawn", 0, "--cars", 0, "--walkers", 0, "--buses", 0,
                     "--passenger-factor", 200, "--autodrive", "--frames", 18000, "--trace", trace)
        metrics(result, served=8, onboard=0)
        with trace.open(encoding="utf-8") as stream:
            call = [row for row in csv.DictReader(stream) if row["stop_index"] == "3"]
        front, rear = (next((int(r["tick"]) for r in call if float(r[door]) > .1), None)
                       for door in ("front", "rear"))
        require(front is not None and rear is not None and 0 <= rear - front < 100,
                f"{bus} should open the rear exit without waiting for a front-door retry")
    require("7602\t76\t107" in run("--list-routes"), "depot return route code")
    terminal = ["--drive", ROOT / "examples/terminal.drive"]
    metrics(run("--headless", *terminal, "--frames", 200), terminal="IBIS", terminal_printer=1,
            terminal_line=76, terminal_route=2, terminal_destination=107, unhandled=0)
    climate = ["--drive", ROOT / "examples/climate.drive", "--rain", ".6",
               "--temperature", 20, "--dewpoint", 10]
    air_csv = out / "air.csv"
    air = metrics(run("--headless", *climate, "--frames", 405, "--trace", air_csv), heater_on=1,
                  defrost_on=1, wiper_mode=0, wiper_modes=3, unhandled=0)
    require(abs(float(air["outside_rh"])-.52517)<.0001 and abs(float(air["outside_water_g_m3"])-9.076)<.01,
            "dew point conversion")
    with air_csv.open() as f:
        samples = list(csv.DictReader(f))
    require(int(samples[34]["wiper_mode"]) == 2 and
            max(float(x["wiper_position"]) for x in samples) > .8 and
            float(samples[-1]["wiper_position"]) < .05, "wiper cycles")
    require(float(air["fan_setting"]) > 0 and float(air["temp_setting"]) > 0, "climate settings")
    require("107\t0\tBauernhof" in run("--list-destinations"), "depot destination list")
    require("76 Bauernhof" in run("--headless", "--frames", 1, "--destination", 107, "--line", 76),
            "explicit destination sign")
    run("--headless", "--frames", 1, "--destination", 999999, status=1)
    # A project records the original sample as well as the replacement. Its
    # canonical contents, never a pathname from the save, bind a resume.
    project = out / "small.omproject"
    baseline = ('OMSI-NATIVE-MAP 1\nmap "Grundorf" 1\nbegin "Test slope"\n'
                'vertex 1 2 43 30 9 9.75\nend\nfinish 1 1\n')
    project.write_text(baseline)
    saved_map, continued, direct = (out / f"edit-{i}.omsi" for i in range(3))
    metrics(run("--headless", "--project", project, "--frames", 20, "--save", saved_map), ticks=20)
    require("\n@project " in saved_map.read_text() and baseline in saved_map.read_text(), "project payload")
    run("--headless", "--resume", saved_map, status=1)
    run("--headless", "--project", project, "--frames", 1, "--trace", project, status=1)
    require(project.read_text() == baseline, "project unexpectedly changed")
    project.write_text(baseline.replace("9.75", "9.25"))
    run("--headless", "--resume", saved_map, "--project", project, status=1)
    project.write_text(baseline)
    run("--headless", "--project", project, "--resume", saved_map, "--frames", 30, "--save", continued)
    run("--headless", "--project", project, "--frames", 50, "--save", direct)
    require(continued.read_bytes() == direct.read_bytes(), "project replay changed")
    if berlin:
        run("--headless", "--project", project, "--map", "Berlin-Spandau", "--frames", 0, status=1)

    tutorials = run("--list-tutorials").splitlines()[1:]
    run("--language", "../", "--list-tutorials", status=1)
    if tutorials:
        counts = {}
        for row in tutorials:
            number, count, pictures, languages, situation, title = row.split("\t")
            require(int(count) and int(pictures) <= int(count) and title, "tutorial catalog")
            for language in languages.split(","):
                table = run("--tutorial", number, "--language", language, "--list-lessons")
                pages = list(csv.DictReader(table.splitlines(), delimiter="\t"))
                ids = [int(p["page"]) for p in pages]
                require(ids == sorted(set(ids)) and len(ids)>0, "lesson order")
                require(all(int(p["paragraphs"]) or p["title"] for p in pages), "visible lesson body")
                counts[number, language] = len(ids)
        print(f"Loaded {len(tutorials)} courses with {sum(counts.values())} localized pages", flush=True)
        if ("1", "ENG") in counts:
            vehicles = run("--tutorial", 1, "--list-situation-vehicles")
            require("1749" in vehicles and "MAN_SD80.bus" in vehicles, "tutorial vehicle inventory")
            run("--tutorial", 1, "--situation-vehicle", 65535, "--headless", status=1)
            run("--tutorial", 1, "--lesson", 999999, "--headless", status=1)
            args = ["--tutorial", 1, "--lesson", 2300, "--language", "eng"]
            course_save = out/"course.omsi"
            metrics(run("--headless", *args, "--frames", 25, "--save", course_save), tutorial=1, lesson=2300)
            require("\n@lesson 1 2300 ENG 1\n" in course_save.read_text(), "bookmark header")
            run("--headless", "--resume", course_save, "--frames", 25, "--save", continued)
            run("--headless", *args, "--frames", 50, "--save", direct)
            require(continued.read_bytes() == direct.read_bytes(), "course replay changed")
            course_save.write_text(course_save.read_text().replace("2300 ENG", "2300 ../"))
            run("--headless", "--resume", course_save, status=1)
            metrics(run("--inspect-frame", *args), ticks=0, frame_check="passed")
    situations = run("--list-situations")
    weather = run("--list-weather")
    if "Bodennebel.owt" in weather:
        metrics(run("--headless", "--frames", 2, "--weather", "Bodennebel.owt"), unhandled=0)
    if "Sturm.owt" in weather:
        preset=out/"storm.owt"
        stock=run("--weather", "Sturm.owt", "--save-weather", preset, "--inspect-weather")
        require(preset.read_bytes().startswith(b"OMSI-NATIVE-WEATHER 1\r\n"), "external weather signature")
        require(stock==run("--user-weather", preset, "--inspect-weather"), "weather round trip")
        override=metrics(run("--user-weather", preset, "--cloud-type", "Cumulus 1", "--precipitation", "snow",
                             "--wind-from", 0, "--wind-speed", 5, "--inspect-weather"),
                         precipitation="snow", wind_mps=5, wind_from_deg=0, rate=132, cloud_texture=1)
        require(abs(float(override["effective_visibility_m"])-20000/132)<.001, "snow visibility")
        run("--weather", "Sturm.owt", "--save-weather", sample_profile, "--inspect-weather", status=1)
        require(sample_profile.read_bytes()==controls_profile.read_bytes(), "unrelated weather path")
    require("\t1\t2\t300\t1\t" in run("--list-tiles"), "Grundorf tile width")
    run("--place", 1, 2, 300, 0, 0, "--headless", "--frames", 1, status=1)
    run("--place", 326, 195, 0, 0, -180, "--headless", "--frames", 1, status=1)
    forest=["--place", 1, 2, 153.103, 158.739, 0, "--time", "08:00"]
    metrics(run("--headless", *forest, "--frames", 5), on_depot=0, missing_surface_ticks=0)
    timetable_overlay=test_timetable_overlay(run, metrics, out, require)
    workshops=run("--list-workshops")
    require("3193\tfuel\t1\t1\t" in workshops, "Grundorf station")
    run("--workshop", 0xffffffff, "--headless", "--frames", 1, status=1)
    metrics(run("--workshop", 3193, "--fuel", 0, "--headless", "--frames", 1),
            fuel_l=0, on_depot=1, tank_l=250, wear_lifespan=3)
    maintenance=["--workshop", 3193, "--fuel", .25, "--wear", 2, "--time", "23:00",
                 "--drive", ROOT / "examples/maintenance.drive"]
    filling=metrics(run("--headless", *maintenance, "--frames", 300),
                    on_depot=1, refuelling=1, wear_lifespan=2)
    require(.25<float(filling["fuel_fraction"])<1, "tank failed to fill")
    metrics(run("--headless", *maintenance, "--frames", 375), repair_minutes=75, callout_minutes=0,
            engine_fault=1, refuelling=0, date="1992-06-01")
    metrics(run("--headless", *maintenance, "--frames", 500), repair_minutes=0, engine_fault=0,
            on_depot=1, date="1992-06-02", unhandled=0)
    if berlin:
        require("656570\tdepot\t" in run("--map", "Berlin-Spandau", "--list-workshops"), "Spandau depot")
        metrics(run("--map", "Berlin-Spandau", "--workshop", 656570, "--headless", "--frames", 2),
                on_depot=1, missing_surface_ticks=0)
        require("137\tyes" in run("--map", "Berlin-Spandau", "--chrono", "--date", "1994-07-07",
                                    "--list-lines"), "Chrono 137 effective catalogue")
        require("137 Freudstr" in run("--headless", "--map", "Berlin-Spandau", "--chrono",
                                       "--date", "1994-07-07", "--schedule", "137.ttl", "--tour", 5,
                                       "--trip", 11, "--frames", 5, "--match-trip"), "Chrono 137 selection")
        if "Nur für Fortgeschrittene.osn" in situations:
            report=run("--headless", "--frames", 10, "--situation", "Nur für Fortgeschrittene.osn")
            require("137 Freudstr" in report, "import active Chrono timetable")
            metrics(report, date="1994-07-07", vehicle_sections=2, unhandled=0)
        if "Linie 5.osn" in situations:
            report=run("--headless", "--frames", 1, "--situation", "Linie 5.osn", "--verbose")
            require('Destination "5" "Nervenklinik"' in report and "NERVENKLINIK" in report,
                    "import free drive sign")
    print(f"Local inventories have {len(maps)} maps and {len(buses)} bus files. Testing the reference cases.", flush=True)

    metrics(run("--headless", "--frames", 100, "--date", "1992-02-28", "--time", "23:59:59"),
            ticks=100, date="1992-02-29", local_time="00:00:01", unhandled=0)
    metrics(run("--headless", "--frames", 10, "--no-traffic"), agents=0, scheduled_buses=0, scheduled_trains=0)
    train = ["--spawn", 6, "--time", "05:01:48", "--schedule", "none", "--buses", 0, "--trains", 4]
    rail = metrics(run("--inspect-frame", *train, "--frames", 1, "--camera", "map", "--size", "800x480"),
                   scheduled_trains=1, scheduled_buses=0, unhandled=0)
    require(int(rail["rail_models"]) >= 4, "scheduled Grundorf train formation")
    if berlin:
        # The exterior camera culls the tail of the eight-car formation.
        metro = metrics(run("--inspect-frame", "--map", "Berlin-Spandau", "--spawn", 41,
                            "--time", "04:05:55", "--schedule", "none", "--buses", 0, "--trains", 4,
                            "--camera", "map"),
                        scheduled_buses=0, unhandled=0)
        require(int(metro["rail_models"]) >= 4 and int(metro["scheduled_trains"]) > 0, "Berlin morning U1")
    cpu = metrics(run("--inspect-frame", "--size", "800x480", "--camera", "cab"),
                  frame_check="passed", mirrors=1, ticks=1)
    require(int(cpu["contact_shadows"]) >= 5 and int(cpu["retarder_levels"]) == 1, "D92 contacts and retarder")
    metrics(run("--inspect-frame", "--sheet", "equipment", "--no-shadows"), ticks=0, contact_shadows=0)
    require(int(cpu["draws"]) == int(cpu["visible"]) + int(cpu["culled"]), "CPU cull total")
    require(int(cpu["draw_calls"]) == int(cpu["opaque"]) + int(cpu["transparent"]), "CPU packet total")
    require(int(cpu["mirror_triangles"]) > 1000 and int(cpu["image_bytes"]) > 0, "CPU mirrors and display")
    require(int(cpu["mesh_bytes"]) == int(cpu["vertices"])*32 + int(cpu["indices"])*4, "geometry stride")
    metrics(run("--inspect-frame", "--sheet", "destination", "--camera", "cab", "--no-mirrors", "--no-shadows"),
            ticks=0, mirrors=0, shadow_calls=0)
    run("--headless", "--trip-count", 2, "--schedule", "none", status=1)
    run("--headless", "--trip-count", 256, status=1)
    metrics(run("--verify-trip", "--frames", 25, status=2), ticks=25, completed=0, trip_verification="failed")
    metrics(run("--verify-trip", "--schedule", "none", status=2), trip_verification="failed")
    run("--headless", "--capture", out/"bad.png", status=1)
    run("--headless", "--trace", out/"same", "--save", out/"same", status=1)
    run("--bus", "../absent.bus", "--headless", status=1)
    run("--date", "1993-02-29", "--headless", status=1)
    run("--headless", "--spawn", "1000", status=1)
    run("--headless", "--demo", "--autodrive", status=1)
    run("--headless", "--drive", out/"unknown", status=1)

    def trip(name, expected, minimum, maximum, *args):
        trace = out / f"{name}.csv"
        audit = out / f"{name}.json"
        report = run("--verify-trip", "--trace", trace, "--route-audit", audit, *args)
        v = metrics(report, completed=1, parked=1, parking=1, gear="N", served=expected,
                    expected_stops=expected, onboard=0, missing_surface_ticks=0, unhandled=0,
                    fare_pending=0, trip_verification="passed")
        require(minimum < float(v["distance_m"]) < maximum, f"{name} route length")
        require(v["boarded"] == v["alighted"] and int(v["boarded"]) > 0, f"{name} passenger balance")
        details = json.loads(audit.read_text(encoding="utf-8"))
        require(details["end_reason"] == "parked" and details["parked"]
                and details["ticks"] == int(v["ticks"])
                and details["wheel_samples"] == 4 * details["ticks"]
                and details["served"] == details["expected"] == expected
                and not details["omitted_samples"], f"{name} route audit incomplete")
        visits = details["visits"]
        require([call["stop"] for call in visits] == list(range(expected))
                and sum(call["boarded"] for call in visits) == int(v["boarded"])
                and sum(call["alighted"] for call in visits) == int(v["alighted"])
                and visits[-1]["onboard"] == 0, f"{name} stop audit inconsistent")
        total = sum(int(v[key]) for key in ("tickets_sold", "passes", "stamped"))
        require(total == int(v["boarded"]) and int(v["fare_mistakes"]) == 0, f"{name} fare balance")
        seen = set()
        queued = inside = 0
        distance = 0
        with trace.open() as f:
            for i, row in enumerate(csv.DictReader(f)):
                require(int(row["tick"]) == i and int(row["missing_surface"]) == 0, f"{name} step {i}")
                require(all(math.isfinite(float(n)) for k, n in row.items() if k != "gear"), f"nonfinite step {i}")
                require(abs(float(row["time_s"]) - .02*(i+1)) < .001, "fixed step drift")
                require(0 <= float(row["local_time_s"]) < 86400 and -90 <= float(row["sun_altitude_deg"]) <= 90,
                        f"{name} local clock and sun")
                require(int(row["signals_passed"]) >= int(row["red_entries"]) >= 0 and
                        (int(row["signal_index"]) < 0) == (int(row["signal_aspect"]) < 0) and
                        (int(row["lane_match"]) != 0) == (float(row["speed_limit_kmh"]) > 0),
                        f"{name} lane and signal accounting")
                queued = max(queued, int(row["platform_riders"]))
                inside = max(inside, int(row["cabin_riders"]))
                current = float(row["distance_m"])
                require(0 <= current-distance <= 1, f"travel discontinuity at {i}")
                distance = current
                require(0 <= int(row["onboard"]) <= int(v["capacity"]), "capacity exceeded")
                if float(row["front"]) > .65:
                    seen.add(int(row["stop_index"]))
                    require(abs(float(row["speed_kmh"])) < 1, "driving with open front doors")
        require(row["signals_passed"] == v["signals_passed"] and row["red_entries"] == v["red_entries"] and
                row["overspeed_events"] == v["overspeed_events"], f"{name} road summary")
        require(queued and inside, f"{name} lacks platform or cabin passengers")
        require(seen == set(range(expected)), f"{name} front-door stop coverage {seen}")
        require(i+1 == int(v["ticks"]) and abs(distance-float(v["distance_m"])) < .001, "trace summary")
        print(f'{name} passed {expected} stops, {distance:.2f} m, {total} boardings, '
              f'{v["tickets_sold"]} sales, {v["ticks"]} ticks', flush=True)

    trip("Grundorf-76", 8, 1278, 1300)
    trip("Grundorf-return", 7, 1275, 1300, "--trip", 1, "--match-trip")
    report=run("--verify-trip", "--collisions", "--route-audit", out / "collisions.json")
    metrics(report, trip_verification="passed", impacts=0, contact_ticks=0)
    require(int(metrics(report)["collision_boxes"])>15,"collision broad phase")
    checks = json.loads((out / "collisions.json").read_text(encoding="utf-8"))
    require(checks["body_checks"] and not checks["guide_issues"] and not checks["events"],
            "unexpected Grundorf route contact")
    if berlin:
        trip("Berlin-5", 30, 10600, 10750, "--map", "Berlin-Spandau", "--match-trip")
        fitted = out / "Berlin-5-graded.json"
        report = run("--verify-trip", "--map", "Berlin-Spandau", "--match-trip",
                     "--seed", 1, "--junction-grades", "--collisions", "--route-audit", fitted)
        metrics(report, trip_verification="passed", served=30, onboard=0, parked=1, missing_surface_ticks=0)
        audit = json.loads(fitted.read_text(encoding="utf-8"))
        require(audit["junction_grades"] and audit["body_checks"] and not audit["events"]
                and not audit["guide_issues"] and not audit["omitted_samples"]
                and audit["max_step_m"] < .18 and audit["max_travel_m"] < .35
                and audit["wheel_samples"] == 4 * audit["ticks"],
                "Fitted Berlin line 5 has a step, missing contact or excessive wheel travel")
        print(f'Berlin-5 fitted maximum step {audit["max_step_m"]:.3f} m, '
              f'maximum travel {audit["max_travel_m"]:.3f} m', flush=True)

    # The 8P bridge link spans disconnected sets of streamed visual tiles.
    # A low drawing range must never truncate the authoritative timetable.
    kowloon_hof = "Vehicles/Dennis_Enviro500MMC/HK West Kowloon.hof"
    for kowloon_bus, livery in (("Vehicles/Dennis_Eniro500/ATE_MKI_voith.bus", ("--livery", "Replay")),
                                ("Vehicles/Dennis_Enviro400/E400_KMB.bus", ()),
                                ("Vehicles/Dennis_Enviro500MMC/E500MMCFL_KMB_128_RAS.bus", ())):
        if not all((game / path).is_file() for path in (kowloon_bus, kowloon_hof,
                                                       "maps/HK West Kowloon/TTData/8P.ttl")):
            continue
        audit = out / "kowloon.json"
        report = run("--verify-trip", "--stop-report", "--route-audit", audit,
                     "--frames", 90000, "--map", "HK West Kowloon",
                     "--bus", kowloon_bus, "--hof", kowloon_hof, *livery,
                     "--schedule", "8P.ttl", "--tour", 1, "--trip", 30,
                     "--spawn", 9, "--time", "13:30", "--range", 250,
                     "--cars", 0, "--walkers", 0, "--buses", 0, "--trains", 0)
        values = metrics(report, trip_verification="passed", served=5, parked=1,
                         onboard=0, missing_surface_ticks=0, moving_open=0)
        require(int(values["boarded"]) > 0 and values["boarded"] == values["alighted"],
                f"Kowloon 8P passenger balance for {kowloon_bus}")
        checks = json.loads(audit.read_text(encoding="utf-8"))
        require(checks["end_reason"] == "frame_limit" and checks["parked"]
                and len(checks["visits"]) == 5 and not checks["guide_issues"]
                and not checks["missing_surface_ticks"] and not checks["omitted_samples"],
                f"Kowloon audit for {kowloon_bus}")

    # A booked duty retains its own ID across checkpoints. An older replay,
    # a repeated load and a second process must not duplicate or lose entries.
    started = out / "logged.omsi"
    ended = out / "completed.omsi"
    shared = ["--logbook", log]
    run("--headless", "--driver", "Sample driver", "--autodrive", "--match-trip", "--hold-for-time",
        "--frames", 8000, "--save", started, *shared)
    require(str(log).encode() not in started.read_bytes(), "private logbook path in journal")
    original = log.read_bytes()
    require(protected_output(log), "logbook permissions")
    metrics(run("--inspect-driver", *shared), native_journeys=1, native_ticks=8000)
    run("--headless", "--resume", started, "--frames", 1)
    run("--headless", "--resume", started, "--driver", "Other", *shared, status=1)
    run("--headless", "--resume", started, "--logbook", started, status=1)
    require(original == log.read_bytes(), "unexpected write without an explicit compatible logbook")
    timed = run("--resume", started, "--verify-trip", "--stop-report", "--save", ended, *shared)
    logged = metrics(timed, calls=8, logbook_entries=1, early_calls=0, trip_verification="passed", moving_open=0)
    visits = [line.split("\t") for line in timed.splitlines() if line.startswith("call\t")]
    require(len(visits) == 8 and all(int(v[5]) >= 0 for v in visits), "timetable hold")
    require(sum(int(v[7]) for v in visits) == sum(int(v[8]) for v in visits) == int(logged["boarded"]),
            "per-call passenger accounting")
    require(all(int(v[9]) >= 0 for v in visits) and int(visits[-1][9]) == 0, "final occupancy")
    final_book = log.read_bytes()
    require(original != final_book, "continued duty was not saved")
    for checkpoint in (ended, started):
        run("--headless", "--resume", checkpoint, *shared)
    require(final_book == log.read_bytes(), "duplicate or shortened duty")
    active = metrics(run("--inspect-driver", *shared), native_journeys=1, native_completed=1, native_stops=8,
                     native_ticks=logged["ticks"], automatic_ticks=logged["ticks"],
                     native_boarded=logged["boarded"], revenue_minor=logged["revenue_minor"])
    require(abs(float(active["native_metres"])-float(logged["distance_m"])) < .002, "log mileage")
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda n: run("--headless", "--frames", n, *shared), [3, 5]))
    metrics(run("--inspect-driver", *shared), native_journeys=1, native_ticks=int(logged["ticks"]))
    print("Driver import, climate, timed calls, logbook merge, concurrent writers and rewind passed", flush=True)

    metrics(run("--headless", "--no-map-demand", "--frames", 1), map_demand=0, demand_multiplier=1)
    morning=metrics(run("--headless", "--time", "07:00", "--frames", 1), map_demand=1)
    require(abs(float(morning["demand_multiplier"])-1.2)<.01, "morning demand")
    metrics(run("--ticket-mode", 2, "--headless", "--autodrive", "--frames", 3100), tickets_sold=1, fare_pending=0)
    metrics(run("--ticket-mode", 0, "--headless", "--autodrive", "--frames", 3100), tickets_sold=0, fare_pending=0)
    metrics(run("--passenger-factor", 0, "--headless", "--autodrive", "--frames", 3100), boarded=0, tickets_sold=0)
    through = ["--match-trip", "--trip-count", 2, "--autodrive"]
    through_report = run("--verify-trip", "--trip-count", 2, "--match-trip")
    metrics(through_report, trip_verification="passed", served=14, service_index=1, tour_trips=2, current_trip=1)
    journals = [
        ("through", through, 24000, 46000),
        ("auto", ["--autodrive"], 3100, 6000),
        ("response", ["--autodrive", "--passenger-factor", 350, "--rain", .7,
                      "--precipitation", "rain", "--tyre-response", 75,
                      "--suspension-response", 85, "--passenger-balance", 100,
                      "--junction-grades"], 6000, 8000),
        ("demo", ["--demo", "--player-script-hz", 50], 316, 700),
        ("script60", ["--demo", "--player-script-hz", 60], 317, 701),
        ("adaptive", ["--demo", "--traffic-model", "adaptive", "--cars", 70,
                      "--traffic-interval", 2, "--player-script-hz", 25], 317, 701),
        ("seamless-manual", ["--demo", "--seamless-traffic", "--cars", 70], 317, 701),
        ("seamless-auto", ["--autodrive", "--traffic-model", "adaptive", "--seamless-traffic", "--cars", 70], 317, 701),
        ("terminal", terminal, 125, 200),
        ("climate", climate, 75, 405),
        ("maintenance", maintenance, 375, 500),
        ("placement", forest, 5, 10),
        ("density", ["--autodrive", "--passenger-factor", 125, "--no-map-demand", "--ticket-mode", 0], 2800, 3050),
        ("rail", train, 40, 100),
        ("drive", ["--drive", ROOT / "tests/app/lamps.drive"], 3, 100),
        ("solid", ["--demo", "--collisions", "--no-standins", "--destination", 107, "--line", "76"], 42, 100),
    ]
    if berlin:
        # Save just before the front wheels reach the graded Seegefelder junction.
        journals.append(("junction", [
            "--map", "Berlin-Spandau", "--bus", "MAN_SD202/MAN_D92.bus",
            "--time", "12:00", "--schedule", "none", "--seed", 1,
            "--place", 2400, 11280, 84, 198.85, 285.498, "--range", 180,
            "--auto-start-bus", "--no-traffic", "--junction-grades",
            "--drive", ROOT / "tests/quality/berlin-junction.drive"], 370, 530))
        # Save during a steering correction, between the 10 Hz predictions.
        journals.append(("clearance", [
            "--map", "Berlin-Spandau", "--schedule", "5 & 5N.ttl", "--tour", 0,
            "--trip", 0, "--trip-count", 2, "--match-trip", "--seed", 1,
            "--autodrive", "--collisions", "--junction-grades", "--auto-clearance"], 10607, 10800))
    if "Sturm.owt" in weather:
        journals.append(("storm", ["--user-weather", preset, "--wind-from", 35, "--pressure", 1003], 20, 50))
    if "Bodennebel.owt" in weather:
        journals.append(("weather", ["--weather", "Bodennebel.owt", "--demo"], 48, 85))
    if berlin and "Linie 5.osn" in situations:
        journals.append(("situation", ["--situation", "Linie 5.osn", "--demo"], 150, 450))
    if "VanHool_A3xx/VHA32598_Main.bus" in buses:
        journals.append(("multi", ["--bus", "VanHool_A3xx/VHA32598_Main.bus", "--demo"], 200, 350))
    manual_bus = "CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus"
    run("--headless", "--manual", "--frames", 1, status=1)
    run("--headless", "--drive", ROOT / "examples/manual.drive", "--frames", 1, status=1)
    if manual_bus in buses:
        manual = ["--bus", manual_bus, "--manual", "--drive", ROOT / "examples/manual.drive"]
        journals.append(("gearbox", manual, 186, 800))
        trace = out / "gears.csv"
        metrics(run("--headless", *manual, "--frames", 800, "--trace", trace),
                manual_gear=0, gear="N", parking=1, unhandled=0, missing_surface_ticks=0)
        with trace.open() as src:
            updates = list(csv.DictReader(src))
        for tick, gear in [(179, 1), (292, 2), (462, 0), (609, -1), (799, 0)]:
            row = updates[tick]
            require(int(row["manual_gear"]) == gear and int(row["transmission_gear"]) == gear,
                    f"wrong manual gear at {tick}")
        require(float(updates[292]["speed_kmh"]) > 15 and float(updates[609]["speed_kmh"]) < -4,
                "manual gearbox direction")
        require(float(updates[192]["clutch"]) > .8 and float(updates[292]["clutch"]) < .01, "clutch travel")
    for label, args, cut, end in journals:
        if label in ("demo", "script60", "adaptive", "seamless-manual", "seamless-auto"):
            args = ["--trains", 0, "--tyre-response", 0, "--suspension-response", 0,
                    "--passenger-balance", 0, "--no-junction-grades", "--no-auto-indicators",
                    "--traffic-model", "vanilla", "--no-seamless-traffic", *args]
        elif label in ("junction", "clearance"):
            args = ["--tyre-response", 0, "--suspension-response", 0, "--passenger-balance", 0, *args]
        elif label == "response":
            args = ["--trains", 0, *args]
        first, restored, direct = (out / f"{label}-{n}.omsi" for n in range(3))
        run("--headless", *args, "--frames", cut, "--save", first)
        report = metrics(run("--headless", "--resume", first), ticks=cut)
        if label == "rail":
            require(first.read_bytes().startswith(b"OMSI_NATIVE_JOURNEY 17"), "seeded train journal")
        if label == "response":
            require((report["tyre_response"], report["suspension_response"],
                     report["passenger_balance"]) == ("75", "85", "100")
                    and int(report["onboard"]) > 0, "loaded passenger response on replay")
            lines = first.read_text(encoding="utf-8").splitlines()
            require(lines[0] == "OMSI_NATIVE_JOURNEY 16" and lines[8] == "0 75 85 100 1 0",
                    "response journal must preserve lights independently")
            bad = out / "bad-response.omsi"
            for invalid in ("0 75 85", "1 101 0 0 0 0", "0 0 0 101 1 0",
                            "0 0 -1 0 0 0", "0 0 0 0 2 0", "0 0 0 0 0 2"):
                lines[8] = invalid
                bad.write_text("\n".join(lines) + "\n", encoding="utf-8")
                run("--headless", "--resume", bad, status=1)
        if label == "through":
            require(report["service_index"] == "1" and float(report["layover_s"]) > 300,
                    "expected terminal layover")
        t = out / "continuation.csv"
        run("--headless", "--resume", first, "--frames", end-cut, "--save", restored, "--trace", t)
        with t.open() as f:
            rows = list(csv.DictReader(f))
        require(len(rows) == end-cut and int(rows[0]["tick"]) == cut, "replay leaked into trace")
        if label in ("junction", "clearance"):
            require(report["junction_grades"] == "1" and report["auto_clearance"] == str(int(label == "clearance"))
                    and all(report[k] == "0" for k in
                    ("tyre_response", "suspension_response", "passenger_balance")),
                    f"{label} save did not restore its independent driving settings")
            straight = out / f"{label}-direct.csv"
            run("--headless", *args, "--frames", end, "--save", direct, "--trace", straight)
            with straight.open() as f:
                require(list(csv.DictReader(f))[cut:] == rows, f"{label} changed after resume")
        else:
            run("--headless", *args, "--frames", end, "--save", direct)
        require(restored.read_bytes() == direct.read_bytes(), f"{label} diverged after resume")
        require(str(game).encode() not in first.read_bytes(), "absolute content path in save")
        if label == "script60":
            lines = first.read_text().splitlines()
            require(lines[0] == "OMSI_NATIVE_JOURNEY 11" and lines[7].endswith(" 60"), "60 Hz journal rate")
        if label == "adaptive":
            lines = first.read_text().splitlines()
            require(lines[0] == "OMSI_NATIVE_JOURNEY 12" and lines[7].endswith(" 2 25 1"),
                    "adaptive model, traffic and player cadence")
        if label.startswith("seamless-"):
            lines = first.read_text().splitlines()
            expected_model = "1" if label == "seamless-auto" else "0"
            require(lines[0] == "OMSI_NATIVE_JOURNEY 13" and
                    lines[7].endswith(f" 60 {expected_model} 1"), "seamless spawning journal")
        if label == "demo":
            # The unchanged base selection can be represented in all older
            # journals. Retain only the observation columns each reader knows.
            lines = first.read_text().splitlines()
            require(lines[0] == "OMSI_NATIVE_JOURNEY 9" and lines[11] == "0", "journal header")
            # The traffic update interval was appended in v9. The older
            # journal readers expect this field to be absent.
            lines[7], interval = lines[7].rsplit(" ", 1)
            require(interval == "1", "unexpected demo traffic interval")
            lines[0] = "OMSI_NATIVE_JOURNEY 8"
            legacy = out / "legacy-8.omsi"
            legacy.write_text("\n".join(lines) + "\n")
            metrics(run("--headless", "--resume", legacy), ticks=cut, map_demand=1)
            require(lines.pop(-2) == "@instruments -1 -1 -1 -1 0 0 -1 -1", "unexpected initial instruments")
            lines[0] = "OMSI_NATIVE_JOURNEY 7"
            legacy = out / "legacy-7.omsi"
            legacy.write_text("\n".join(lines) + "\n")
            metrics(run("--headless", "--resume", legacy), ticks=cut, map_demand=0)
            lines[-1] = lines[-1].rsplit(" | ", 1)[0]  # v7 maintenance and atmosphere
            lines[0] = "OMSI_NATIVE_JOURNEY 6"
            legacy = out / "legacy-6.omsi"
            legacy.write_text("\n".join(lines) + "\n")
            metrics(run("--headless", "--resume", legacy), ticks=cut)
            require(lines.pop(12) == '-999 0 "" ""', "unexpected default weather or history")
            lines[-1] = lines[-1].rsplit(" | ", 1)[0]  # v6 climate and duty summary
            lines[0] = "OMSI_NATIVE_JOURNEY 5"
            legacy = out / "legacy-5.omsi"
            legacy.write_text("\n".join(lines) + "\n")
            metrics(run("--headless", "--resume", legacy), ticks=cut)
            lines[7] = lines[7].rsplit(" ", 1)[0]  # v5 train limit
            lines[-1] = lines[-1].rsplit(" ", 1)[0]  # v5 train count
            for version, count in ((1, 8), (2, 10), (3, 11), (4, 12)):
                old = lines[:count] + lines[12:]
                old[0] = f"OMSI_NATIVE_JOURNEY {version}"
                if version < 4:
                    old[-1] = " ".join(old[-1].split()[:35]) if version < 3 else old[-1].rsplit(" ", 4)[0]
                legacy = out / f"legacy-{version}.omsi"
                legacy.write_text("\n".join(old) + "\n")
                metrics(run("--headless", "--resume", legacy), ticks=cut)
        bad = out / "bad.omsi"
        for data in (b"invalid-header\n", first.read_bytes()[:-60], first.read_bytes()+b"tail\n"):
            bad.write_bytes(data)
            run("--headless", "--resume", bad, status=1)
        run("--headless", "--resume", first, "--seed", 4, status=1)
        run("--headless", "--resume", first, "--trace", first, status=1)
    print("Native journeys passed automatic, demo, timed commands, malformed data and trace isolation", flush=True)
    if not desktop:
        return

    def capture(name, *args, **expected):
        path = out / f"{name}.png"
        text = run("--hidden", "--size", "800x480", "--capture", path, *args)
        v = metrics(text, missing_surface_ticks=0, unhandled=0, **expected)
        require(int(v["triangles"]) > 1000 and int(v["draw_calls"]) > 20, "no substantial scene")
        return png(path, 800, 480), v

    load_pixels, _ = capture("load-slots", "--sheet", "load", "--no-audio", ticks=0)
    save_pixels, _ = capture("save-slots", "--sheet", "save", "--no-audio", ticks=0)
    require(load_pixels != save_pixels, "slot browser tabs")
    driver_pixels, _ = capture("driver-card", "--sheet", "drivers", "--driver-card", "Evening", "--no-audio", ticks=0)
    require(driver_pixels != save_pixels, "driver browser display")
    duty_pixels, search = capture("scheduled", "--time", "04:08:10", "--schedule", "none",
                                  "--sheet", "duties", "--no-audio", ticks=0, scheduled_buses=1)
    require(duty_pixels != driver_pixels and int(search["actor_builds"]) > 0, "live duty and actor display")
    inspector_pixels, _ = capture("inspector", "--sheet", "inspector", "--no-audio", ticks=0)
    require(inspector_pixels != driver_pixels, "inspector display")
    _, rail_render = capture("rail", *train, "--frames", 1, "--camera", "map", "--no-audio", scheduled_trains=1)
    for field in ("rail_models", "rail_substitutes", "draw_calls", "visible", "triangles"):
        require(rail[field] == rail_render[field], f"rail frame mismatch in {field}")
    _, gpu = capture("same-cab", "--camera", "cab", "--no-audio")
    sequence = ("--camera", "cab", "--no-audio", "--frames", 12, "--autodrive")
    last_trace, full_trace = out / "last.csv", out / "history.csv"
    _, last = capture("last", *sequence, "--trace", last_trace, ticks=12)
    capture("history", *sequence, "--trace", full_trace, "--render-every-frame",
            ticks=12, rendered_frames=12)
    require("rendered_frames" not in last and last_trace.read_bytes() == full_trace.read_bytes(),
            "hidden presentation changed the simulation or the default diagnostics")
    for field in ("visible", "culled", "mirrors", "triangles", "draw_calls", "mirror_triangles",
                  "service_models", "vehicle_substitute", "vehicle_body", "interactions"):
        require(cpu[field] == gpu[field], f"planner and GPU disagree on {field}")
    summer, _ = capture("june", "--no-audio", "--no-ui", season=0)
    winter, _ = capture("winter", "--date", "1992-01-10", "--temperature", -4, "--rain", .4,
                        "--no-audio", "--no-ui", season=6)
    require(summer != winter, "identical summer and snow captures")
    _, cab = capture("cab", "--camera", "cab", "--diagnostics", mirrors=1)
    require(int(cab["interactions"]) > 40 and int(cab["sound_nodes"]) > 10 and
            int(cab["clips"]) > 10, "D92 clickables and sound")
    capture("sale", "--ticket-mode", 2, "--autodrive", "--frames", 3100, "--camera", "cab", fare_pending=0)
    forms = [capture(sheet, "--sheet", sheet, "--no-audio", ticks=0)[0]
             for sheet in ("new-driver", "metar", "settings-general")]
    require(len(set(forms)) == len(forms), "driver, station and assistance panels must differ")
    editor, _ = capture("overlay-editor", "--hud-editor", "--no-audio", ticks=0)
    require(editor not in forms, "overlay editor is distinct from the settings tabs")
    remap = out / "hud.controls"
    remap.write_text('OMSI_NATIVE_CONTROLS 1\nkey "K" auto-drive 2\nkey "U" parking 0\nkey "F1" cab 0\n')
    original, _ = capture("hud-native", "--controls", "none", "--no-audio")
    rebound, _ = capture("hud-remap", "--controls", remap, "--no-audio")
    require(original != rebound, "remapping changes visible departure keys")
    setup, _ = capture("setup", "--menu", "--no-audio", ticks=0)
    settings, _ = capture("conditions", "--menu-page", "conditions", "--no-audio", ticks=0)
    saved, _ = capture("situations", "--menu-page", "situations", "--no-audio", ticks=0)
    custom_menu, _ = capture("custom-timetable", "--menu", "--timetable-project", timetable_overlay,
                             "--schedule", "Training.ttl", "--no-audio", ticks=0)
    require(custom_menu!=setup, "external timetable menu")
    lessons, _ = capture("lessons", "--menu-page", "tutorials", "--no-audio", ticks=0)
    require(len({setup, settings, saved, lessons})==4, "service chooser pages")
    if tutorials and ("1", "ENG") in counts:
        original, _ = capture("lesson", "--tutorial", 1, "--no-audio", ticks=0)
        practice, _ = capture("practice", "--tutorial", 1, "--no-ui", "--no-audio", ticks=1)
        require(len({lessons, original, practice}) == 3, "tutorial and practice screens")
    _, nature = capture("forest", *forest, "--camera", "exterior", "--frames", 50,
                        ambient_errors=0, ambient_script_errors=0)
    require(int(nature["ambient_profiles"])>0 and int(nature["ambient_scripted"])>0 and
            int(nature["ambient_active"])>0, "missing nearby scenery sounds")
    _, nearby = capture("rail-audio", "--autodrive", "--camera", "exterior", "--frames", 6360,
                        profile_errors=0, traffic_script_errors=0)
    require(int(nearby["audio_profiles"])>0 and int(nearby["rail_nearby"])>0 and
            int(nearby["scripted_nearby"])>0, "missing native traffic sound profiles")
    timetable, _ = capture("sheet", "--sheet", "timetable", "--no-audio", ticks=0)
    sign, _ = capture("dest", "--sheet", "destination", "--no-audio", ticks=0)
    duty, _ = capture("duty", "--resume", ended, "--sheet", "report", "--no-audio", ticks=logged["ticks"])
    climate_frame, _ = capture("climate", "--sheet", "climate", *climate, "--frames", 190, "--no-audio", ticks=190)
    opts, _ = capture("preferences", "--sheet", "settings", "--no-audio", ticks=0)
    require(opts!=climate_frame, "settings panel")
    _, quiet = capture("quiet-forest", *forest, "--no-traffic-audio", "--no-scenery-audio", "--frames", 5,
                       ambient_profiles=0, ambient_active=0, nearby=0)
    require(int(quiet["sound_nodes"])>0, "bus should keep its own controller")
    station, _ = capture("workshop", "--sheet", "maintenance", "--workshop", 3193, "--fuel", .25,
                         "--no-audio", ticks=0, on_depot=1)
    weather_frame, _ = capture("weather", "--sheet", "weather", "--no-audio", ticks=0)
    require(len({station,weather_frame,climate_frame})==3, "maintenance and weather panel")
    held_frame, _ = capture("hold", "--resume", started, "--no-audio")
    require(len({duty, climate_frame, held_frame, sign, timetable}) == 5, "distinct service and climate panels")
    require("ordinal" in run("--list-inputs", "--controls", "none"), "device list")
    require("clutch=" in run("--monitor-inputs", "--frames", 1, "--controls", "none"), "device monitor")
    devices, _ = capture("inputs", "--input-setup", "--controls", "none", "--no-audio", ticks=0)
    require(devices != timetable, "input setup panel")
    keypad, _ = capture("terminal", "--terminal", *terminal, "--frames", 200, "--no-audio",
                        terminal="IBIS", terminal_route=2, ticks=200)
    require(len({keypad, timetable, sign}) == 3, "terminal, timetable and sign panels")
    if "VanHool_A3xx/VHA32598_Main.bus" in buses:
        door_csv = out / "door-four.csv"
        metrics(run("--headless", "--bus", "VanHool_A3xx/VHA32598_Main.bus", "--drive", ROOT / "examples/doors.drive",
                    "--trace", door_csv, "--frames", 600), door_count=5, unhandled=0)
        with door_csv.open() as stream:
            openings = list(csv.DictReader(stream))
        peaks = [max(float(r[f"door_{i}"]) for r in openings) for i in range(1, 6)]
        turning = out / "joint-turn.csv"
        args = ["--headless", "--bus", "VanHool_A3xx/VHA32598_Main.bus", "--no-traffic", "--frames", 950,
                "--drive", ROOT / "examples/coupling.drive"]
        metrics(run(*args, "--trace", turning, "--coupling", 2), vehicle_sections=3, pin_load_valid=1,
                missing_surface_ticks=0)
        original = out / "joint-plain.csv"
        run(*args, "--trace", original)
        require(original.read_bytes() == turning.read_bytes(), "instrumentation changed observed motion")
        with turning.open() as stream:
            turns = list(csv.DictReader(stream))
        for n in (1, 2):
            prefix = f"joint{n}_"
            require(max(abs(float(r[prefix+"yaw_rad"])) for r in turns) > .005, "articulation turn")
            for row in turns:
                require(row[prefix+"valid"] == "1", "joint force validity")
                world = math.hypot(*(float(row[prefix+"world_"+axis+"_n"]) for axis in "xyz"))
                local = math.hypot(*(float(row[prefix+"parent_"+axis+"_n"]) for axis in "xyz"))
                require(math.isfinite(world) and math.isclose(world, local, abs_tol=.05, rel_tol=1e-6),
                        "world and local reaction magnitudes")
        require(peaks[3]>.8 and max(peaks[:3]+peaks[4:])<.05 and float(openings[-1]["door_4"])<.1,
                f"door four isolation failed {peaks}")
        _, multi = capture("multi", "--bus", "VanHool_A3xx/VHA32598_Main.bus", "--demo", "--frames", 160,
                           "--coupling", 2, vehicle_sections=3, vehicle_substitute=0, pin_load_valid=1)
        require(int(multi["trailer_nodes"])>0, "trailer sound graphs")
    if berlin and "Nur für Fortgeschrittene.osn" in situations:
        saved_cab = ("--situation", "Nur für Fortgeschrittene.osn", "--camera", "cab", "--frames", 150)
        _, modern = capture("date-overlay", *saved_cab, vehicle_sections=2)
        require(int(modern["trailer_nodes"])>0 and int(modern["traffic_nodes"])>0, "spatial voices")
        if modern["vehicle_substitute"]=="1":
            # The second panel first enters the projected view in the wide cab.
            wide = metrics(run("--hidden", "--size", "1600x400", "--no-audio", *saved_cab), mirrors=2)
            require(int(modern["interactions"]) >= 9 and modern["mirrors"] == "1" and
                    0 < int(modern["mirror_triangles"]) < int(wide["mirror_triangles"]), "substitute cab")
            run("--hidden", "--situation", "Nur für Fortgeschrittene.osn", "--no-standins",
                "--camera", "cab", status=1)
    if berlin:
        # At Ruhleben the map camera includes a scheduled bus as well as
        # parked cars. A running service can otherwise be outside the view.
        _, city = capture("berlin", "--map", "Berlin-Spandau", "--schedule", "none", "--time", "12:00",
                          "--spawn", 41, "--camera", "map", "--no-audio")
        require(int(city["parked_cars"]) > 50 and int(city["service_models"]) > 0, "Berlin traffic")
    if "VanHool_A120_AG280/VHAG280-1979_Main.bus" in buses:
        capture("articulation", "--bus", "VanHool_A120_AG280/VHAG280-1979_Main.bus", "--demo",
                "--frames", 220, "--no-audio", capacity=137)
    # Optional add-ons with only a shell or only dashboard instruments in
    # the local test installation. Repaired or custom content may be complete.
    for name, bus, expected in (
            ("shell-low", "HH109_Stadtbus_HHA/HHStadtbus_HHA.bus", "hybrid"),
            ("shell-high", "MB_O305/O305_E2H_84.bus", "hybrid"),
            ("instruments", "DBC_Chicago_Citybus/DBC_Citybus_40LF.bus", "generated")):
        if bus not in buses:
            continue
        args = ("--bus", bus, "--no-traffic", "--no-ui", "--no-audio", "--camera", "cab")
        _, augmented = capture(name, *args)
        if augmented["vehicle_body"] == "complete":
            continue
        if augmented["vehicle_body"] == "partial" and int(augmented["interactions"]) > 0:
            # A locally repaired interactive dashboard must remain in use.
            original = metrics(run("--inspect-frame", *args, "--no-standins"),
                               vehicle_substitute=0, vehicle_body="partial")
            require(augmented["vehicle_substitute"] == "0" and
                    original["interactions"] == augmented["interactions"],
                    f"{name} altered interactive controls")
            continue
        require(augmented["vehicle_body"] == expected and augmented["vehicle_substitute"] == "1"
                and int(augmented["interactions"]) >= 9, f"{name} structural fallback")
        plain = metrics(run("--inspect-frame", *args, "--no-standins"),
                        vehicle_substitute=0, vehicle_body="partial")
        require(int(plain["interactions"]) == 0, f"{name} original interactive controls were lost")
    controls = build / ("controls-verify.exe" if os.name == "nt" else "controls-verify")
    require(controls.exists(), "build the controls-verify target first")
    print(run(game, out/"manual.omsi", program=controls).strip().splitlines()[-1])
    print("Offscreen Vulkan captures, mirrors, sound graph, season, menus and sales passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, default=os.environ.get("OPENBUS_DIR"))
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--desktop", action="store_true")
    parser.add_argument("--berlin", action="store_true")
    args = parser.parse_args()
    if args.game_dir is None:
        parser.error("supply --game-dir or set OPENBUS_DIR")
    with tempfile.TemporaryDirectory(prefix="omsi-native-") as temp:
        test(args.game_dir.resolve(), args.build.resolve(), Path(temp), args.desktop, args.berlin)
