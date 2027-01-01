"""Opt-in checks for the native timetable writer, planner and editor."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
from xml.etree import ElementTree


def require(ok, why):
    if not ok:
        raise RuntimeError(why)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game-dir", required=True, type=Path)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--desktop", action="store_true")
    parser.add_argument("--berlin", action="store_true")
    opts = parser.parse_args()
    tool = opts.build.resolve() / ("omsi-timetable.exe" if os.name == "nt" else "omsi-timetable")
    host = opts.build.resolve() / ("omsi-native.exe" if os.name == "nt" else "omsi-native")
    game = opts.game_dir.resolve(strict=True)
    env = dict(os.environ, OPENBUS_DIR=str(game), SDL_VIDEO_DRIVER="offscreen",
               OPENBUS_VULKAN_SOFTWARE="1", MESA_SHADER_CACHE_DISABLE="true")
    if os.name == "nt":
        env.pop("SDL_VIDEO_DRIVER", None)
        env.pop("OPENBUS_VULKAN_SOFTWARE", None)
    with tempfile.TemporaryDirectory(prefix="omsi-timetable-") as folder:
        def run(*args, executable=tool, expected=0):
            cmd = [str(executable), "--game-dir", str(game), *map(str, args)]
            result = subprocess.run(cmd, cwd=folder, env=env, capture_output=True, text=True, timeout=240)
            require(result.returncode == expected,
                    f"{' '.join(cmd)} failed\n{result.stdout[-500:]}\n{result.stderr[-500:]}")
            return result.stdout

        out = Path(folder)
        stations = run("--connect", 108, 4890)
        require(stations.strip() == "stations 108 104 129 763 841 4887 4889 4890", "unexpected station path")
        require("Bauernhof" in run("--next", 108), "missing next station")
        script = out / "tour.txt"
        script.write_text("""trip Out 76 Krankenhaus 108
connect Out 4890
profile Out Normal 420
copy-profile Out 0 Express
timing Out 1 3 165 165 pass
line Local76 player 1
tour Local76 Practice Busses all
repeat Local76 0 04:07 00:30 3 Out 0 0 76_Kk-BH 0 900
""", encoding="utf-8")
        project = out / "training.omt"
        message = run("--script", script, "--show", "--save", project, "--diagram", "Local76", "tour.svg",
                      "--export", "export")
        require("runs=6 rows=8" in message and "mode=2" in message, "missing chart or timing override")
        require({item.name for item in (out / "export").iterdir()} == {"Out.ttp", "Local76.ttl"},
                "expected only authored definitions")
        revision = re.search(r"revision=([0-9a-f]{16})", message)
        require(revision, "missing project revision")
        chart = ElementTree.parse(out / "tour.svg")
        points = chart.findall(".//{http://www.w3.org/2000/svg}circle")
        require(len(points) >= 36, "chart has too few matched stops")
        run("--project", project, "--validate")
        run("--project", project, "--command", "remove-stop Out 3", "--save", project, expected=1)
        run("--project", project, "--export", "export", expected=1)
        run("--project", project, "--diagram", "Local76", "tour.svg", expected=1)
        args = ["--timetable-project", project, "--schedule", "Local76.ttl"]
        listed = run(*args, "--list-lines", executable=host)
        require("04:07" in listed and "05:22" in listed, "host did not read the generated departures")
        drive = run(*args, "--headless", "--match-trip", "--trip-count", 2, "--collisions", "--verify-trip",
                    executable=host)
        counts = dict(re.findall(r"(\w+)=(\S+)", drive))
        for key, expected in {"trip_verification": "passed", "served": "14", "onboard": "0",
                              "timetable_project": revision[1], "contact_ticks": "0", "overspeed_events": "0",
                              "red_entries": "0", "tour_trips": "2"}.items():
            require(counts.get(key) == expected, f"{key} differs in the edited service")
        continuation = run("--command", "track Start", "--command", "append-path Start 4 99 0",
                           "--next-path", "Start", "--markers", 4)
        require("object=101 slot=0" in continuation and "Bauernhof" in continuation, "track assistant")
        run("--command", "track Bad", "--command", "append-path Bad 4 99 0",
            "--command", "append-path Bad 2 4182 1", "--save", "gap.omt", expected=1)
        require(not (out / "gap.omt").exists(), "disconnected track was published")
        tracks = out / "tracks.omt"
        script.write_text("""import-trip 76_BH-Kk Linked
derive-track Linked Outbound
remove-trip Linked
track-trip FromFarm 76 Krankenhaus Outbound
collect-stops FromFarm
profile FromFarm Day 420
import-track 76_Kk-BH Inbound
track-trip ToFarm 76 Bauernhof Inbound
collect-stops ToFarm
profile ToFarm Day 420
line Loop player
tour Loop Practice Depot all
append Loop 0 FromFarm 0 12:10
append Loop 0 ToFarm 0 12:25
group Depot depot Grundorf
depot-bus Depot Vehicles/MAN_SD202/MAN_D92.bus 7001
group NormalCars weighted
member NormalCars Vehicles/Citr_BX/BX.ovh 8
member NormalCars Vehicles/VW_T3/VW_T3_Van.ovh 2
import-group Regionalbahn
""", encoding="utf-8")
        report = run("--script", script, "--save", tracks, "--track-stops", "Outbound")
        require(report.count("entry=") == 8 and "4890\t" in report, "physical marker projection")
        run("--project", tracks, "--validate")
        run("--project", tracks, "--command", "clear-group NormalCars", "--save", tracks, expected=1)
        drive = run("--timetable-project", tracks, "--schedule", "Loop.ttl", "--headless", "--match-trip",
                    "--trip-count", 2, "--collisions", "--verify-trip", executable=host)
        counts = dict(re.findall(r"(\w+)=(\S+)", drive))
        for key, expected in {"trip_verification": "passed", "served": "14", "onboard": "0",
                              "contact_ticks": "0", "overspeed_events": "0", "red_entries": "0",
                              "tour_trips": "2"}.items():
            require(counts.get(key) == expected, f"{key} differs on the projected motor tracks")
        require(int(counts["boarded"]) > 0 and counts["boarded"] == counts["alighted"], "boarding imbalance")
        frame = run("--timetable-project", tracks, "--schedule", "none", "--inspect-frame", "--spawn", 6,
                    "--time", "05:01:48", "--trains", 4, "--buses", 0, "--cars", 0, "--walkers", 0,
                    "--camera", "map",
                    executable=host)
        require("scheduled_trains=1" in frame and "rail_models=4 " in frame, "project rail group")
        loop = out / "loop.omt"
        route = run("--command", "route-track Round 4 108 2 4890 4 108",
                    "--command", "track-trip Test 76 Bauernhof Round", "--command", "collect-stops Test",
                    "--command", "profile Test Normal 840", "--command", "line Road",
                    "--command", "tour Road A Busses all", "--command", "append Road 0 Test 0 12:10",
                    "--show", "--save", loop)
        require('Track "Round" paths=80' in route and route.count("mode=") == 14, "loop path search")
        def verify_search(manifest, count):
            log = run("--timetable-project", manifest, "--schedule", "Road.ttl", "--headless", "--match-trip",
                      "--collisions", "--verify-trip", executable=host)
            metrics = dict(re.findall(r"(\w+)=(\S+)", log))
            for key, value in {"trip_verification": "passed", "served": str(count), "onboard": "0",
                               "contact_ticks": "0", "overspeed_events": "0", "red_entries": "0"}.items():
                require(metrics.get(key) == value, f"unexpected {key} on route from physical markers")
        verify_search(loop, 14)
        if opts.berlin:
            for name, flags in (("5 & 5N", []), ("130 & N30", ["--chrono", "1991-06-03"])):
                manifest = out / (name + ".omt")
                run("--map", "Berlin-Spandau", *flags, "--import-line", name,
                    "--diagram", name, name + ".svg", "--save", manifest)
                run("--project", manifest, "--validate")
                listed = run("--timetable-project", manifest, "--schedule", name + ".ttl",
                             "--list-lines", executable=host)
                require("U Ruhleben" in listed, "missing active Berlin service")
            run("--map", "Berlin-Spandau", "--import-group", "Hof Spandau", "--validate")
            roster = out / "berlin.omt"
            run("--map", "Berlin-Spandau", "--command", 'group "Hof Spandau" depot',
                "--command", 'depot-bus "Hof Spandau" Vehicles/MAN_SD202/MAN_D92.bus 7712 B-7',
                "--save", roster)
            frame = run("--timetable-project", roster, "--schedule", "none", "--inspect-frame", "--spawn", 36,
                        "--time", "12:10:00", "--date", "1992-06-01", "--buses", 8, "--cars", 0, "--walkers", 0,
                        executable=host)
            require(re.search(r"\bservice_models=[1-9]", frame) and "service_substitutes=0" in frame,
                    "missing project depot models")
            study = out / "ruh.omt"
            run("--map", "Berlin-Spandau", "--command",
                'route-trip Study Access 5 "Krematorium Ruhleben" 213 3219288 213 3219275 207 2749460',
                "--command", "profile Study Day 220", "--command", "line Road",
                "--command", 'tour Road Base "Hof Spandau" all', "--command", "append Road 0 Study 0 05:11",
                "--save", study)
            verify_search(study, 3)
        if opts.desktop:
            captures = set()
            pages = ("tours", "trips", "diagram", "checks", "tracks", "fleet")
            for page in pages:
                name = out / (page + ".png")
                source = tracks if page in ("tracks", "fleet") else project
                run("--editor", "--project", source, "--page", page, "--hidden", "--frames", 2,
                    "--width", 936, "--height", 585, "--capture", name)
                png = name.read_bytes()
                require(len(png) > 12000 and png.startswith(b"\x89PNG"), "empty workbench capture")
                captures.add(png)
            require(len(captures) == len(pages), "workbench panels rendered identically")
        print("Validated linked and projected services, grouped vehicles, chart, project round trip and",
              45 if opts.berlin else 42, "visits.")


if __name__ == "__main__":
    main()
